// SPDX-License-Identifier: MIT
using System;
using System.IO;
using System.Net.Sockets;
using System.Text.RegularExpressions;
using System.Threading;
using Renci.SshNet;
using Renci.SshNet.Common;
using Renci.SshNet.Sftp;

namespace Cns3.Installer {
    // One SFTP session, one explicit endpoint. There is no shell fallback.
    internal sealed class SftpDrop : IDrop {
        private readonly SftpClient client;
        private string owned;
        private const string Root=InstallFlow.Base;
        private static readonly Regex InboxPart=new Regex(
            @"\A"+Regex.Escape(Root)+@"/inbox/[a-f0-9]{32}-[a-f0-9]{32}\.part\z");
        private static readonly Regex ReadOnly=new Regex(
            @"\A"+Regex.Escape(Root)+@"/(?:ready|results/[a-f0-9]{32}-[a-f0-9]{32}\.(?:result|installed))\z");

        internal SftpDrop(SftpClient c) {client=c;}
        private static Refusal BadPath() {return new Refusal("path","接收区不是预期的独立目录或普通文件，已停止。");}

        private ISftpFile Item(string p, bool dir) {
            var file=client.Get(p);
            bool inDrop=p==Root+"/inbox" || p.StartsWith(Root+"/inbox/",StringComparison.Ordinal);
            if (file.FullName!=p || file.IsSymbolicLink || file.OthersCanWrite || (!inDrop && file.GroupCanWrite) ||
                (dir ? !file.IsDirectory : !file.IsRegularFile)) throw BadPath();
            return file;
        }
        internal void RequireHost() {
            try {
                Item("/run",true);
                Item("/run/cns3-carplay-maps",true);
                Item(Root,true);
            } catch(SftpPathNotFoundException) {
                throw new Refusal("no-host","未发现支持本安装协议的宿主。SSH 登录成功不等于宿主已接入。");
            }
        }

        public void EnsureDirectory(string path) {
            if (path!=Root+"/inbox" && path!=Root+"/results") throw BadPath();
            try {Item(path,true);}
            catch(SftpPathNotFoundException) {throw new Refusal("incomplete","宿主没有准备好接收区或回执区。");}
        }
        public byte[] Read(string path, int limit) {
            if (!ReadOnly.IsMatch(path) && !(path==owned && InboxPart.IsMatch(path))) throw BadPath();
            if (limit<1 || limit>1024*1024) throw BadPath();
            try {
                var f=Item(path,false);
                if (f.Length<1 || f.Length>limit) throw new Refusal("size","宿主提供的数据长度不正确。");
                // A ready heartbeat may be atomically refreshed between lstat and open.
                using (var s=client.Open(path,FileMode.Open,FileAccess.Read))
                using (var buf=new MemoryStream()) {
                    var chunk=new byte[Math.Min(8192,limit+1)];
                    int n;
                    while ((n=s.Read(chunk,0,(int)Math.Min(chunk.Length,limit+1-buf.Length)))>0) {
                        buf.Write(chunk,0,n);
                        if (buf.Length>limit) throw new Refusal("size","宿主消息超出约定大小。");
                    }
                    return buf.ToArray();
                }
            } catch(SftpPathNotFoundException) {return null;}
        }
        public void CreateOnly(string path, byte[] bytes) {
            if (owned!=null || !InboxPart.IsMatch(path)) throw BadPath();
            EnsureDirectory(Root+"/inbox");
            try {
                using (var s=client.Open(path,FileMode.CreateNew,FileAccess.Write)) {
                    owned=path;
                    s.Write(bytes,0,bytes.Length);
                    s.Flush();
                }
            } catch {
                if (owned!=null) {
                    try {RemoveOwnPart(owned);}
                    catch {throw new Refusal("partial","传输中断，临时文件可能仍待宿主清理。");}
                }
                throw;
            }
        }
        public void Publish(string temp, string ready) {
            if (temp!=owned || !InboxPart.IsMatch(temp) || ready!=temp.Substring(0,temp.Length-5)+".ready")
                throw BadPath();
            EnsureDirectory(Root+"/inbox");
            Item(temp,false);
            if (client.Exists(ready)) throw new Refusal("collision","同一目标已存在，不会覆盖。");
            client.RenameFile(temp,ready,false);
            owned=null;
        }
        public void RemoveOwnPart(string temp) {
            if (owned!=temp || !InboxPart.IsMatch(temp)) throw BadPath();
            EnsureDirectory(Root+"/inbox");
            Item(temp,false);
            client.DeleteFile(temp);
            owned=null;
        }
    }

    internal sealed class Outcome {
        internal bool Ok, Started, HandedOff;
        internal string Code, Message;
        internal Step Last;
        internal string Description {
            get {
                if (Ok) return Message;
                if (!Started) return Message+" 未写入。";
                if (Code=="rejected" || Code=="rollback") return Message;
                if (HandedOff) return Message+" 结果未确认，请在宿主核对后再操作。";
                return Message+" 未发出提交请求。";
            }
        }
    }

    internal static class Network {
        // This method owns the short-lived password buffer and clears it on return.
        internal static Outcome Run(Destination dest, byte[] password, Edition[] choices, Mode mode,
            Func<string,string,bool> approveKey, Action<Step,string> progress, CancellationToken cancel,
            int heartbeatMs=4500, int receiptMs=30000) {
            InstallFlow flow=null;
            var result=new Outcome {Last=Step.Connect,Code="failed",Message="连接或读取失败。"};
            bool keyRejected=false, keyAccepted=false;
            string firstKey=null;
            Action<Step,string> report=(step,message)=>{result.Last=step;progress(step,message);};
            try {
                if (password==null || password.Length==0 || password.Length>1024)
                    throw new Refusal("password","请输入 SSH 密码。");
                if (choices==null || choices.Length==0 || approveKey==null ||
                   (mode!=Mode.Check && mode!=Mode.Install)) throw new Refusal("input","请确认所选版本。");
                cancel.ThrowIfCancellationRequested();
                report(Step.Connect,"连接指定设备，先核对 SSH 主机指纹");
                using(var info=new PasswordConnectionInfo(dest.Ip,dest.Port,dest.Username,password)) {
                    info.Timeout=TimeSpan.FromSeconds(30);
                    using(var client=new SftpClient(info)) {
                        client.OperationTimeout=TimeSpan.FromSeconds(6);
                        client.HostKeyReceived+=(sender,e)=>{
                            e.CanTrust=false;
                            string key="SHA256:"+e.FingerPrintSHA256;
                            bool same=firstKey!=null && firstKey==key && keyAccepted;
                            if (!cancel.IsCancellationRequested && !keyRejected &&
                                (same || (firstKey==null && approveKey(dest.ToString(),key)))) {
                                firstKey=key;
                                keyAccepted=true;
                                e.CanTrust=true;
                            } else keyRejected=true;
                        };
                        client.Connect();
                        if (!keyAccepted || keyRejected) throw new Refusal("fingerprint","SSH 主机指纹未获确认。");
                        cancel.ThrowIfCancellationRequested();
                        report(Step.Host,"SSH/SFTP 已连接，等待车机端宿主授权");
                        var channel=new SftpDrop(client);
                        channel.RequireHost();
                        flow=new InstallFlow(channel,choices,report,cancel,heartbeatMs,receiptMs);
                        result.Message=flow.Execute(mode);
                        result.Code=mode==Mode.Check ? "checked" : "installed";
                        result.Ok=true;
                    }
                }
            } catch(Exception ex) {
                result.Ok=false;
                if (keyRejected) {
                    result.Code="fingerprint";result.Message="未信任该主机指纹或指纹已变化，已断开。";
                } else if (ex is Refusal) {
                    result.Code=((Refusal)ex).Reason; result.Message=ex.Message;
                } else if (ex is OperationCanceledException) {
                    result.Code="cancelled";result.Message="已停止等待。";
                } else if (ex is SshAuthenticationException) {
                    result.Code="authentication";result.Message="SSH 认证失败。请核对账户和密码。";
                } else if (ex is SftpPermissionDeniedException) {
                    result.Code="permission";result.Message="该账户没有相应的接收区权限。";
                } else if (ex is SocketException || ex is SshOperationTimeoutException || ex is TimeoutException) {
                    result.Code="transport";result.Message="连接被拒绝或超时，请核对 IP 和 SSH 端口。";
                } else if (ex is SshException && result.Last==Step.Connect) {
                    result.Code="session";result.Message="未建立 SSH/SFTP 会话，请核对设备是否提供该服务。";
                } else if (ex is IOException || ex is SshException) {
                    result.Code="io";result.Message="传输中断或宿主文件不可读。";
                } else {
                    result.Code="internal"; result.Message="工具运行异常，请使用完整的原始发行包。";
                }
                // Do not expose raw server text, credential strings or local paths.
            } finally {
                if (password!=null) Array.Clear(password,0,password.Length);
                if (flow!=null) {
                    result.Started=flow.Started; result.HandedOff=flow.HandedOff;
                    if (flow.PartLeft) result.Message+=" 临时文件待宿主清理。";
                }
            }
            return result;
        }
    }
}
