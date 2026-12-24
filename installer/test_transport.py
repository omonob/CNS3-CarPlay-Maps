#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real SSH/SFTP client, ephemeral loopback only; a simulated host and in-memory store.
No firmware files, real credentials, external network, shell or device integration are used.
"""
import argparse
import hashlib
import json
import logging
import os
from pathlib import Path
import re
import secrets
import socket
import stat
import subprocess
import threading
import time

import paramiko as ssh

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BASE = '/run/cns3-carplay-maps/install-v1'
INBOX, RESULTS = BASE+'/inbox', BASE+'/results'
DIRS = {'/run', '/run/cns3-carplay-maps', BASE, INBOX, RESULTS}
TARGETS = json.loads((ROOT/'maps/profiles/index.json').read_bytes())['targets']
LOCAL = '127.0.0.1'


def expect(yes, label):
    if not yes:
        raise AssertionError(label)


def attrs(size=0, directory=False, dangerous=False):
    a = ssh.SFTPAttributes()
    a.st_mode = (stat.S_IFDIR | 0o750) if directory else (stat.S_IFREG | 0o640)
    if dangerous:
        a.st_mode |= 0o002
    a.st_size = size
    a.st_uid = a.st_gid = 1001
    a.st_atime = a.st_mtime = int(time.time())
    return a


class Example:
    """Non-deployable loopback fixture. It never loads a library or changes the OS."""
    def __init__(self, scenario, v):
        self.v = v
        self.scenario = scenario
        self.key = secrets.token_hex(16)
        self.pw = secrets.token_urlsafe(24)
        self.blob = (ROOT/'maps/release'/v/('libcns3-maps-'+v+'.so')).read_bytes()
        self.hash = hashlib.sha256(self.blob).hexdigest()
        t = TARGETS[v]
        self.fields = ' '.join((v,t['mu'],'320','1',t['components_sha256'],self.hash,str(len(self.blob))))
        self.events = []
        self.objects = {}
        self.tick = self.auths = 0
        self.faults = []

    def grant(self):
        if self.scenario=='frozen':
            tick=4
        else:
            tick=self.tick+1
        if self.scenario=='denied' or (self.scenario=='revoke' and 'create' in self.events) or (
                self.scenario=='withdraw-before' and self.tick>=2):
            return b'CNS3-MAPS/1 DENIED\n'
        desc = self.fields
        if self.scenario=='mismatch':
            desc=desc.replace(self.hash, 'f'*64)
        if self.scenario=='wrong-profile':
            desc=desc.replace(TARGETS[self.v]['components_sha256'],'d'*64)
        if self.scenario=='wrong-mu':
            desc=desc.replace(' '+TARGETS[self.v]['mu']+' ', ' 9999 ')
        ticket=self.key
        if self.scenario=='replace' and tick>1:
            ticket=secrets.token_hex(16)
        return f'CNS3-MAPS/1 READY {ticket} {tick} {desc}\n'.encode('ascii')

    def read_file(self,path,opened=False):
        if path==BASE+'/ready':
            if self.scenario in ('missing','absent-ready') or (self.scenario=='gone' and self.tick>=2):return None
            data=self.grant()
            if opened:self.tick+=1
            return data
        data=self.objects.get(path)
        if self.scenario=='damaged' and data and path.endswith('.part'):
            return b'-'*len(data)
        return data

    def publish(self,src,dst):
        if src not in self.objects or dst!=src[:-5]+'.ready' or dst in self.objects:
            self.faults.append('wrong rename')
            return ssh.SFTP_FAILURE
        buf=self.objects.pop(src)
        if buf!=self.blob:
            self.faults.append('payload mismatch')
            return ssh.SFTP_FAILURE
        self.objects[dst]=buf
        ident=dst.rsplit('/',1)[1].split('.')[0]
        self.events.append('publish')
        if self.scenario=='no-receipt':
            return ssh.SFTP_OK
        verb='COMMITTED '+self.fields
        if self.scenario=='rejected':verb='REJECTED'
        if self.scenario=='rollback':verb='ROLLED_BACK'
        if self.scenario=='duplicate':verb='UNCHANGED '+self.fields
        echo=ident if self.scenario!='other-receipt' else ident[:-32]+secrets.token_hex(16)
        self.objects[RESULTS+'/'+ident+'.result']=f'CNS3-MAPS/1 {echo} {verb}\n'.encode('ascii')
        if self.scenario not in ('rejected','rollback'):
            self.objects[RESULTS+'/'+ident+'.installed']=buf if self.scenario!='bad-active' else b'X'*len(buf)
        return ssh.SFTP_OK


class Login(ssh.ServerInterface):
    def __init__(self,ctx):
        self.ctx=ctx

    def get_allowed_auths(self,username):
        return 'password'

    def check_auth_password(self,username,password):
        self.ctx.auths+=1
        if username=='testclient' and password==self.ctx.pw:
            return ssh.AUTH_SUCCESSFUL
        return ssh.AUTH_FAILED

    def check_channel_request(self,kind,chanid):
        if kind!='session':
            self.ctx.faults.append('unexpected channel')
            return ssh.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED
        return ssh.OPEN_SUCCEEDED

    def check_channel_exec_request(self,channel,command):
        self.ctx.faults.append('shell command')
        return False

    def check_channel_shell_request(self,channel):
        self.ctx.faults.append('shell request')
        return False


class MemoryHandle(ssh.SFTPHandle):
    def __init__(self,ctx,path,data=None):
        super().__init__()
        self.ctx,self.path,self.data=ctx,path,data

    def stat(self):
        return attrs(len(self.data if self.data is not None else self.ctx.objects[self.path]))

    def read(self,offset,length):
        if self.data is None:return ssh.SFTP_PERMISSION_DENIED
        return self.data[offset:offset+length]

    def write(self,offset,data):
        if self.data is not None or offset!=len(self.ctx.objects[self.path]):
            self.ctx.faults.append('non-sequential write')
            return ssh.SFTP_FAILURE
        if self.ctx.scenario=='write-fault':return ssh.SFTP_FAILURE
        self.ctx.objects[self.path]+=data
        self.ctx.events.append('write')
        return ssh.SFTP_OK


class MemoryFS(ssh.SFTPServerInterface):
    def __init__(self,server):
        super().__init__(server)
        self.ctx=server.ctx

    def canonicalize(self,path):
        if path=='.':return '/home/testclient'
        if self.ctx.scenario=='redirect' and path==INBOX:return '/not-project'
        return path

    def stat(self,path):
        if self.ctx.scenario=='redirect' and path=='/not-project':
            return attrs(directory=True)
        if self.ctx.scenario=='missing' and path.startswith('/run/cns3-carplay-maps'):
            return ssh.SFTP_NO_SUCH_FILE
        if self.ctx.scenario=='missing-inbox' and path==INBOX:
            return ssh.SFTP_NO_SUCH_FILE
        if path in DIRS:
            return attrs(directory=True,dangerous=path==INBOX and self.ctx.scenario=='unsafe')
        data=self.ctx.read_file(path)
        return attrs(len(data)) if data is not None else ssh.SFTP_NO_SUCH_FILE

    lstat=stat

    def open(self,path,flags,attr):
        if flags & (os.O_WRONLY|os.O_RDWR|os.O_CREAT|os.O_TRUNC):
            self.ctx.events.append('create')
            valid=re.fullmatch(re.escape(INBOX+'/'+self.ctx.key+'-')+r'[a-f0-9]{32}\.part',path)
            if not valid or not (flags & os.O_CREAT and flags & os.O_EXCL) or self.ctx.tick<3 or path in self.ctx.objects:
                self.ctx.faults.append('unsafe create or no active grant')
                return ssh.SFTP_PERMISSION_DENIED
            if self.ctx.scenario=='permission':return ssh.SFTP_PERMISSION_DENIED
            self.ctx.objects[path]=b''
            return MemoryHandle(self.ctx,path)
        data=self.ctx.read_file(path,opened=True)
        if data is None:return ssh.SFTP_NO_SUCH_FILE
        if path.endswith('.installed'):self.ctx.events.append('read-active')
        if path.endswith('.part'):self.ctx.events.append('read-part')
        return MemoryHandle(self.ctx,path,data)

    def remove(self,path):
        if path not in self.ctx.objects or not path.endswith('.part'):
            self.ctx.faults.append('unexpected removal')
            return ssh.SFTP_PERMISSION_DENIED
        del self.ctx.objects[path]
        self.ctx.events.append('discard')
        return ssh.SFTP_OK

    def rename(self,oldpath,newpath):
        return self.ctx.publish(oldpath,newpath)

    def forbidden(self,*args):
        self.ctx.faults.append('unexpected operation')
        return ssh.SFTP_PERMISSION_DENIED

    mkdir=rmdir=chattr=readlink=symlink=list_folder=posix_rename=forbidden


def serve(listener,ctx,key):
    try:
        incoming,peer=listener.accept()
        expect(peer[0]==LOCAL,'non-local client')
        with incoming:
            with ssh.Transport(incoming) as transport:
                transport.add_server_key(key)
                if ctx.scenario!='no-sftp':
                    transport.set_subsystem_handler('sftp',ssh.SFTPServer,MemoryFS)
                transport.start_server(server=Login(ctx))
                while transport.is_active():
                    time.sleep(.01)
    except (EOFError,ConnectionResetError,ssh.SSHException):
        pass
    except Exception as exc:
        ctx.faults.append(type(exc).__name__)


def trial(driver,version,case,want,key,mode='install'):
    expect(driver.name=='Tests.exe' and driver.is_file(),'build test harness first')
    ctx=Example(case,version)
    fingerprint=key.fingerprint if case!='wrong-key' else 'different'
    pw=ctx.pw if case!='auth' else secrets.token_hex(8)
    with socket.socket(socket.AF_INET,socket.SOCK_STREAM) as listener:
        listener.bind((LOCAL,0))
        listener.listen(1)
        listener.settimeout(8)
        task=threading.Thread(target=serve,args=(listener,ctx,key),daemon=True)
        task.start()
        proc=subprocess.run([str(driver),'loopback',str(listener.getsockname()[1]),mode,fingerprint],
                            timeout=25,input=pw+'\n',text=True,capture_output=True)
        task.join(9)
        expect(not task.is_alive(),'transport did not disconnect')
    label=f'{driver.parent.parent.name}/{version}/{case}'
    expect(not ctx.faults,label+' '+str(ctx.faults))
    expect(proc.returncode==0 and pw not in proc.stdout+proc.stderr,label+' driver or redaction failure')
    fields=proc.stdout.strip().split()
    expect(len(fields)==5 and fields[0]=='RESULT' and fields[1]==want,
           label+' expected '+want+' received '+proc.stdout[:90])
    expect(ctx.auths==(0 if case=='wrong-key' else 1),label+' authentication count')
    expect(fields[2]=='1',label+' missing host fingerprint confirmation')
    if want in ('installed','receipt','readback','rejected','rollback','timeout','permission','io') or case=='revoke':
        expect(fields[3]=='1' and ctx.events.count('create')==1,label+' missing approved write attempt')
    else:
        expect(fields[3]=='0' and not ctx.events and not ctx.objects,label+' must leave server untouched')
    if want=='installed':
        expect(ctx.events.count('publish')==1 and ctx.events.count('read-active')==1 and
               ctx.events.index('read-part')<ctx.events.index('publish')<ctx.events.index('read-active'),
               label+' missing host commit or independent readback')
    if case in ('damaged','revoke','write-fault'):
        expect('publish' not in ctx.events and 'discard' in ctx.events and not ctx.objects,
               label+' stale partial file')
    print('PASS',label,want,'writes='+str(ctx.events.count('create')),flush=True)
    return dict(client=driver.parent.parent.name,firmware=version,case=case,expected=want,
                creates=ctx.events.count('create'),submits=ctx.events.count('publish'),
                active_reads=ctx.events.count('read-active'))


def main():
    logging.getLogger('paramiko').disabled=True
    logging.getLogger('paramiko.transport').setLevel(logging.CRITICAL)
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('--smoke',action='store_true')
    args=parser.parse_args()
    root=args.build.resolve()
    expect((ROOT/'build').resolve() in root.parents,'test build directory required')
    key=ssh.ECDSAKey.generate()
    checks=[]
    def one(client,v,case,expected,mode='install'):
        checks.append(trial(root/client/'tests'/'Tests.exe',v,case,expected,key,mode))
    one('auto','0919','missing','no-host')
    one('auto','0919','approved','installed')
    if args.smoke:return
    for case,want in [('wrong-key','fingerprint'),('auth','authentication'),('no-sftp','session'),
            ('denied','denied'),('frozen','stale'),('absent-ready','no-host'),('missing-inbox','incomplete'),
            ('withdraw-before','denied'),('gone','no-host'),
            ('unsafe','path'),('redirect','path'),('replace','changed'),('wrong-mu','mismatch'),
            ('wrong-profile','mismatch'),('mismatch','mismatch'),('permission','permission'),
            ('write-fault','io'),('revoke','denied'),('damaged','readback'),('rejected','rejected'),
            ('rollback','rollback'),('other-receipt','receipt'),('duplicate','installed'),
            ('no-receipt','timeout'),('bad-active','readback')]:
        one('auto','0436',case,want)
    for v in TARGETS:
        one('auto',v,'read-only','checked','check')
        if v!='0919':one('auto',v,'approved','installed')
        one(v,v,'missing','no-host')
        one(v,v,'denied','denied')
        one(v,v,'approved','installed')
        for wrong in TARGETS:
            if wrong!=v:one(v,wrong,'cross','mismatch')
    with (root/'transport.json').open('x',encoding='utf-8') as f:
        json.dump(checks,f,indent=2)
    print('PASS transport',len(checks),'zero writes',sum(not x['creates'] for x in checks))


if __name__=='__main__':
    main()
