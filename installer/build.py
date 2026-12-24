#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the host-gated Windows client from pinned .NET Framework packages."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import urllib.request
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TOOLS = ROOT / 'tools'
sys.path.insert(0, str(TOOLS))
import build_packages as p

EXE = 'CNS3-Install.exe'
SELECTIONS = ('auto', '0436', '0916', '0919')
SOURCES = ('Protocol.cs', 'Network.cs', 'Window.cs')


def sha256(b):
    return hashlib.sha256(b).hexdigest()


def need(value, message):
    if not value:
        raise ValueError(message)


def put(path, data):
    path.parent.mkdir(exist_ok=True, parents=True)
    with path.open('xb') as f:
        f.write(data)


def load_json(name):
    return json.loads((HERE / name).read_bytes())


def vendor(cache, restore):
    lock, identities = load_json('dependencies.json'), load_json('assemblies.json')
    blobs, notices, redirects = {}, {}, []
    need(len(lock) == len(identities) == 13, 'incorrect package list')
    copyright_text = (HERE / 'SSH.NET-LICENSE.txt').read_bytes()
    need(sha256(copyright_text) == '84c79a38515de2833a7c353395e04056c0cbd77545d450fe216d569e1570b78e',
         'unexpected SSH.NET license')
    notices['licenses/SSH.NET.txt'] = copyright_text
    for name, row in sorted(lock.items()):
        version = row['version']
        need(re.fullmatch(r'[A-Za-z0-9.]+', name) and re.fullmatch(r'[0-9.]+', version), 'package id')
        file = name.lower() + '.' + version + '.nupkg'
        package = cache / file
        if not package.exists() and restore:
            url = 'https://api.nuget.org/v3-flatcontainer/{}/{}/{}'.format(name.lower(), version, file)
            with urllib.request.urlopen(url, timeout=60) as response:
                raw = response.read(32 * 1024 * 1024)
            need(sha256(raw) == row['sha256'], 'download digest: ' + name)
            put(package, raw)
        need(package.is_file() and sha256(package.read_bytes()) == row['sha256'],
             'place the pinned NuGet package in cache or use --restore: ' + file)
        with zipfile.ZipFile(package) as z:
            need('.signature.p7s' in z.namelist() and z.testzip() is None, 'damaged archive: ' + file)
            dll = z.read(row['lib'])
            need(sha256(dll) == row['libsha'] and dll.startswith(b'MZ'), 'wrong dependency: ' + name)
            key = Path(row['lib']).stem
            need(key in identities and 'runtime/' + key + '.dll' not in blobs, 'assembly id')
            blobs['runtime/' + key + '.dll'] = dll
            for entry in z.namelist():
                if entry.upper() in ('LICENSE.TXT', 'LICENSE.MD', 'THIRD-PARTY-NOTICES.TXT'):
                    notices['licenses/' + name + '-' + Path(entry).name] = z.read(entry)
        raw_ver, token = identities[key]
        need(re.fullmatch('[a-f0-9]{16}', token) and re.fullmatch('[0-9.]+', raw_ver), 'assembly version')
        redirects.append('  <dependentAssembly><assemblyIdentity name="{}" publicKeyToken="{}" culture="neutral"/>'
                         '<bindingRedirect oldVersion="0.0.0.0-{}" newVersion="{}"/></dependentAssembly>'
                         .format(key, token, raw_ver, raw_ver))
    config = ('<?xml version="1.0" encoding="utf-8"?>\n<configuration>\n'
              ' <startup><supportedRuntime version="v4.0" sku=".NETFramework,Version=v4.8"/></startup>\n'
              ' <runtime><assemblyBinding xmlns="urn:schemas-microsoft-com:asm.v1">\n'
              '  <probing privatePath="runtime"/>\n' + '\n'.join(redirects) +
              '\n </assemblyBinding></runtime>\n</configuration>\n').encode()
    blobs[EXE + '.config'] = config
    pins = ''.join(sha256(data)+'|'+name+'\n' for name, data in sorted(blobs.items())).encode('ascii')
    notices['licenses/dependencies.json'] = (HERE / 'dependencies.json').read_bytes()
    return blobs, notices, pins


def compile_edition(output, csc, selection, runtime, pins, source, tests=False):
    files = {}
    target = 'Tests.exe' if tests else EXE
    bundle = output / selection / ('tests' if tests else 'package')
    for path, data in runtime.items():
        put(bundle / path, data)
    if tests:
        put(bundle / (target + '.config'), runtime[EXE + '.config'])
    fw = Path(os.environ['WINDIR']) / 'Microsoft.NET/Framework64/v4.0.30319'
    refs = ['mscorlib', 'System', 'System.Core', 'System.Drawing', 'System.Windows.Forms']
    args = [csc, '/nologo', '/noconfig', '/nostdlib+', '/langversion:7.3', '/codepage:65001',
            '/deterministic+', '/debug-', '/optimize+', '/platform:anycpu', '/warn:4', '/warnaserror+',
            '/utf8output', '/target:' + ('exe' if tests else 'winexe'),
            '/main:Cns3.Installer.' + ('Tests' if tests else 'Program'),
            '/win32manifest:installer/app.manifest', '/out:' + str(bundle / target)]
    args += ['/reference:' + str(fw / (name + '.dll')) for name in refs]
    args.append('/reference:' + str(bundle / 'runtime/Renci.SshNet.dll'))
    profiles = json.loads(source['maps/profiles/index.json'])['targets']
    validation = json.loads(source['maps/release/validation.json'])['targets']
    catalog = []
    for version in p.VERSIONS if selection == 'auto' else [selection]:
        profile = profiles[version]
        lib = 'maps/release/{0}/libcns3-maps-{0}.so'.format(version)
        digest = sha256(source[lib])
        need(digest == validation[version]['aarch64']['sha256'], 'payload mismatch')
        need(profile['components_sha256'] == sha256(source['maps/profiles/'+version+'.sha256']), 'profile mismatch')
        catalog.append('|'.join([version, profile['mu'], profile['components_sha256'], digest,
                                 str(len(source[lib]))]))
        args.append('/resource:' + lib + ',Maps.Lib.' + version)
    files['Maps.Catalog'] = ('\n'.join(catalog) + '\n').encode('ascii')
    files['Maps.Runtime'] = pins
    for name, data in files.items():
        path = bundle.parent / ('testdata' if tests else 'data') / name
        put(path, data)
        args.append('/resource:' + str(path) + ',' + name)
    args.extend('installer/' + name for name in SOURCES)
    if tests:
        args.append('installer/Tests.cs')
    subprocess.run(args, check=True, cwd=ROOT)
    exe = (bundle / target).read_bytes()
    need(all(exe.count(v) == 1 for v in files.values()), 'embedded manifest missing')
    need(exe.startswith(b'MZ') and b'.pdb' not in exe.lower(), 'unexpected executable metadata')
    for version in p.VERSIONS:
        lib = source['maps/release/{0}/libcns3-maps-{0}.so'.format(version)]
        need(exe.count(lib) == int(selection in ('auto', version)), 'wrong embedded bridge count')
    print(selection, target, sha256(exe), flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--csc', default='csc.exe')
    ap.add_argument('--cache', type=Path, default=ROOT/'build'/'nuget')
    ap.add_argument('--restore', action='store_true', help='fetch missing locked packages from NuGet.org')
    ap.add_argument('--out', type=Path, required=True, help='new directory below build/')
    ap.add_argument('--edition', choices=SELECTIONS, help='omit for all four clients')
    ap.add_argument('--tests', action='store_true', help='build separate test programs; not distributed')
    opt = ap.parse_args()
    out = opt.out.resolve()
    need((ROOT / 'build').resolve() in out.parents and not out.exists(), 'select a new subdirectory of build/')
    source = p.approved_files()
    blobs, notices, pins = vendor(opt.cache, opt.restore)
    for n, b in notices.items():
        put(out / n, b)
    for v in [opt.edition] if opt.edition else SELECTIONS:
        compile_edition(out, opt.csc, v, blobs, pins, source)
        if opt.tests:
            compile_edition(out, opt.csc, v, blobs, pins, source, True)


if __name__ == '__main__':
    main()
