#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Assemble only the four approved Windows clients; never collect the workspace."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import zipfile
from build import HERE, ROOT, EXE, SELECTIONS, need, p, put, vendor

NAMES = {'auto':'320-Network','0436':'0436-MU0463-320-Network',
         '0916':'0916-320-Network','0919':'0919-320-Network'}
OUTER = 'SHA256SUMS-Network.txt'


def client_notes(variant):
    text='自动匹配 0436（MU 0463）/ 0916 / 0919' if variant=='auto' else '单版 '+variant+('（MU 0463）' if variant=='0436' else '')
    return f"""CNS3 CarPlay Maps  |  R76  |  320 仪表  |  Windows 网络安装
{text}

前提：已有接入本项目 install-v1 协议、能确认安装的车机端宿主。
本包不包含该宿主，不会自行开启服务、替换原厂程序或重启车机。
如果只有 SSH 登录权限而没有宿主，程序会在传输前停止，不写入安装文件。

1. 对照发布页的 SHA256SUMS-Network.txt，完整解压本包。不要只取出 EXE。
2. Windows 10 / 11，.NET Framework 4.8。双击 CNS3-Install.exe。
3. 确认车机 IP（默认 192.168.1.4）、SSH 端口（默认 22）、账户和密码。
   账户名可改，密码不保存。首次连接请用可信记录核对主机指纹。
4. 可直接点“一键安装”。“检查连接”只读，且不会授权下一次安装。
   匹配只以当前宿主的明确确认及内置版本记录为准，禁止跨版通用。
5. 等待宿主提交回执和安装副本回读。若已提交却结果不明，先在宿主侧核实，
   不要盲目重试。安装回执不代表仪表已经出图。

联系维护人员时可用“复制结果”，不包含密码、IP、主机指纹或本机路径。
开发文档：https://github.com/omonob/CNS3-CarPlay-Maps/tree/main/installer
运行库与许可：runtime/、licenses/、NOTICES.md、LICENSE
""".replace('\n','\r\n').encode('utf-8-sig')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('--cache',type=Path,default=ROOT/'build/nuget')
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args()
    build=args.build.resolve()
    dist=args.out.resolve()
    need((ROOT/'build').resolve() in build.parents and (ROOT/'build').resolve() in dist.parents
         and not dist.exists(), 'use a completed build and a new output directory below build/')
    runtime,notices,pins=vendor(args.cache,False)
    sources=p.approved_files()
    results=json.loads((build/'transport.json').read_bytes())
    need(len(results)==47 and sum(x['creates']==0 for x in results)==31,'transport regression missing')
    for edition in p.VERSIONS:
        need(any(x['client']==edition and x['case']=='missing' and not x['creates'] for x in results),
             'missing host not covered')
        need(any(x['client']==edition and x['case']=='approved' and x['active_reads']==1 for x in results),
             'approved case not covered')
    archives={}
    for edition in SELECTIONS:
        folder=build/edition/'package'
        driver=build/edition/'tests'/'Tests.exe'
        count=119 if edition=='auto' else 53
        reply=subprocess.check_output([str(driver),'unit'],timeout=30).decode('ascii').strip()
        need(reply=='PASS unit '+str(count)+' editions='+('3' if edition=='auto' else '1'),'unit tests failed')
        exe=(folder/EXE).read_bytes()
        need(exe.startswith(b'MZ') and exe.count(pins)==1 and b'Tests.exe' not in exe,'unexpected executable')
        for v in p.VERSIONS:
            lib=sources['maps/release/{0}/libcns3-maps-{0}.so'.format(v)]
            need(exe.count(lib)==int(edition in ('auto',v)),'library selection')
        files={EXE:exe, **runtime, **notices, 'LICENSE':sources['LICENSE'],
               'NOTICES.md':(HERE/'NOTICES.md').read_bytes(),'README.txt':client_notes(edition)}
        need(all((folder/name).read_bytes()==blob for name,blob in runtime.items()),'runtime mismatch')
        stem=p.PREFIX+NAMES[edition]
        raw=p.compress(stem,files)
        with zipfile.ZipFile(io.BytesIO(raw)) as z:
            need(z.testzip() is None and len(z.infolist())==len(files)+1,'incomplete archive')
            need(z.read(stem+'/'+p.SUMS)==p.sums(files),'checksum manifest')
            need(all(i.filename.startswith(stem+'/') and not i.extra and not i.comment for i in z.infolist()),
                 'unexpected zip metadata')
        archives[stem+'.zip']=raw
    archives[OUTER]=p.sums(archives)
    for name,raw in archives.items():
        put(dist/name,raw)
        print(name,len(raw),hashlib.sha256(raw).hexdigest())


if __name__=='__main__':
    main()
