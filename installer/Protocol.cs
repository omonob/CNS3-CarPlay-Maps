// SPDX-License-Identifier: MIT
// Project protocol, not an OEM interface. Never accepts a destination or command from a peer.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace Cns3.Installer {
    internal static class Data {
        internal static string Hash(byte[] bytes) {
            using (var sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(bytes)).Replace("-", "").ToLowerInvariant();
        }
        internal static byte[] Embedded(string name, int limit) {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)) {
                if (s == null || s.Length < 1 || s.Length > limit) throw new InvalidDataException();
                using (var m = new MemoryStream()) {
                    s.CopyTo(m);
                    return m.ToArray();
                }
            }
        }
        internal static bool Hex(string s, int n) {
            return s != null && s.Length == n && s.All(c => (c >= 'a' && c <= 'f') || (c >= '0' && c <= '9'));
        }
        internal static string NewId() {
            var bytes = new byte[16];
            using (var random = RandomNumberGenerator.Create()) random.GetBytes(bytes);
            return BitConverter.ToString(bytes).Replace("-", "").ToLowerInvariant();
        }
    }

    internal sealed class Edition {
        internal readonly string Version, Mu, Components, Digest;
        internal readonly byte[] Bytes;

        private Edition(string line) {
            var v = line.Split('|');
            if (v.Length != 5 || !(new[] {"0436","0916","0919"}).Contains(v[0]) ||
                v[1] != (v[0]=="0436" ? "0463" : v[0]) || !Data.Hex(v[2],64) || !Data.Hex(v[3],64))
                throw new InvalidDataException();
            Version=v[0]; Mu=v[1]; Components=v[2]; Digest=v[3];
            Bytes=Data.Embedded("Maps.Lib."+Version,1024*1024);
            if (v[4]!=Bytes.Length.ToString(CultureInfo.InvariantCulture) || Digest!=Data.Hash(Bytes)
                || Bytes.Length<64 || Bytes[0]!=127 || Bytes[1]!=69 || Bytes[2]!=76 || Bytes[3]!=70
                || Bytes[4]!=2 || Bytes[5]!=1 || Bytes[16]!=3 || Bytes[17]!=0 || Bytes[18]!=183 || Bytes[19]!=0)
                throw new InvalidDataException();
        }

        internal static Edition[] Load() {
            var catalog = Encoding.ASCII.GetString(Data.Embedded("Maps.Catalog",2048));
            var items = catalog.TrimEnd('\n').Split('\n').Select(s=>new Edition(s)).ToArray();
            if ((items.Length!=3 && items.Length!=1) || items.Select(e=>e.Version).Distinct().Count()!=items.Length)
                throw new InvalidDataException();
            return items;
        }

        internal string Label { get { return Version=="0436" ? "0436 / MU 0463" : Version; } }
        internal string Identity {
            get {return Version+" "+Mu+" 320 1 "+Components+" "+Digest+" "+Bytes.Length.ToString(CultureInfo.InvariantCulture);}
        }
        public override string ToString() { return Label; }
    }

    internal enum Step { Package, Connect, Host, Transfer, Receipt }
    internal enum Mode { Check, Install }

    internal sealed class Refusal : Exception {
        internal string Reason { get; private set; }
        internal Refusal(string code, string text) : base(text) { Reason = code; }
    }

    // Installation is not an upload to a guessed file path. A host grants a one-time
    // ticket, must keep it alive, and is the only party allowed to activate the payload.
    internal interface IDrop {
        byte[] Read(string path, int limit);
        void EnsureDirectory(string path);
        void CreateOnly(string path, byte[] data);
        void Publish(string temp, string committed);
        void RemoveOwnPart(string temp);
    }

    internal sealed class Grant {
        internal string Ticket;
        internal long Beat;
        internal Edition Profile;
        internal static string Line(byte[] bytes) {
            if (bytes==null || bytes.Length<2 || bytes.Length>512 || bytes[bytes.Length-1]!=10)
                throw new Refusal("format","宿主消息不完整。");
            for (int i=0; i<bytes.Length-1; ++i) {
                if (bytes[i]<32 || bytes[i]>126) throw new Refusal("format","宿主消息格式不符。");
            }
            return Encoding.ASCII.GetString(bytes,0,bytes.Length-1);
        }
        internal static Grant Parse(byte[] bytes, Edition[] selected) {
            if (bytes==null) throw new Refusal("no-host","未发现可用宿主。需要车机端应用先开启本项目的安装接收功能。");
            string line=Line(bytes);
            if (line=="CNS3-MAPS/1 DENIED") throw new Refusal("denied","宿主拒绝本次安装，请先在车机端确认。");
            if (line=="CNS3-MAPS/1 BUSY") throw new Refusal("busy","宿主正在处理其他任务，请稍后再试。");
            string[] p=line.Split(' ');
            long seq;
            if (p.Length!=11 || p[0]!="CNS3-MAPS/1" || p[1]!="READY" ||
                !Data.Hex(p[2],32) || p[2].All(c=>c=='0') || p[3].StartsWith("0",StringComparison.Ordinal) ||
                !long.TryParse(p[3],NumberStyles.None,CultureInfo.InvariantCulture,out seq) || seq<1)
                throw new Refusal("format","未收到规范的安装授权。");
            Edition e=selected.SingleOrDefault(x=>x.Version==p[4]);
            if (e==null || String.Join(" ",p.Skip(4))!=e.Identity)
                throw new Refusal("mismatch","宿主确认的版本、MU、仪表、ABI 或文件摘要与此包不符。");
            return new Grant {Ticket=p[2],Beat=seq,Profile=e};
        }
    }

    internal sealed class InstallFlow {
        internal const string Base="/run/cns3-carplay-maps/install-v1";
        private const string Inbox=Base+"/inbox", Results=Base+"/results";
        private readonly IDrop drop;
        private readonly Edition[] editions;
        private readonly Action<Step,string> progress;
        private readonly CancellationToken cancel;
        private readonly int waitMs, receiptMs;
        internal bool Started {get; private set;}
        internal bool HandedOff {get; private set;}
        internal bool PartLeft {get; private set;}
        internal string Received {get; private set;}
        internal InstallFlow(IDrop channel, Edition[] packages, Action<Step,string> notify,
                             CancellationToken token, int heartbeatMs=4500, int responseMs=30000) {
            drop=channel; editions=packages; progress=notify; cancel=token;
            waitMs=heartbeatMs; receiptMs=responseMs;
        }

        private Grant Refresh(Grant prior) {
            var timer=Stopwatch.StartNew();
            while (timer.ElapsedMilliseconds < waitMs) {
                cancel.ThrowIfCancellationRequested();
                Grant fresh=Grant.Parse(drop.Read(Base+"/ready",512),editions);
                if (fresh.Ticket!=prior.Ticket || fresh.Profile!=prior.Profile || fresh.Beat<prior.Beat)
                    throw new Refusal("changed","本次授权已变更或失效。");
                if (timer.ElapsedMilliseconds>=waitMs) break;
                if (fresh.Beat>prior.Beat) return fresh;
                if (cancel.WaitHandle.WaitOne(175)) cancel.ThrowIfCancellationRequested();
            }
            throw new Refusal("stale","未收到持续更新的宿主确认；静态标记不能用于安装。");
        }

        private void CheckBytes(string path, Edition profile) {
            var bytes=drop.Read(path,profile.Bytes.Length);
            if (bytes==null || bytes.Length!=profile.Bytes.Length || Data.Hash(bytes)!=profile.Digest)
                throw new Refusal("readback","回读数据与所选桥接库不一致。");
        }

        internal string Execute(Mode mode) {
            progress(Step.Host,"核对宿主授权、目标版本和心跳");
            cancel.ThrowIfCancellationRequested();
            var grant=Grant.Parse(drop.Read(Base+"/ready",512),editions);
            var e=grant.Profile;
            Received=e.Label;
            drop.EnsureDirectory(Inbox);
            drop.EnsureDirectory(Results);
            grant=Refresh(grant);
            if (mode==Mode.Check) return "宿主已确认 "+e.Label+"，仅检查，未发送安装文件。";
            if (mode!=Mode.Install || e.Digest!=Data.Hash(e.Bytes))
                throw new Refusal("payload","内置文件校验未通过。");

            string batch=grant.Ticket+"-"+Data.NewId();
            string stem=Inbox+"/"+batch;
            string temp=stem+".part", ready=stem+".ready", result=Results+"/"+batch;
            bool own=false;
            progress(Step.Transfer,"宿主确认 "+e.Label+"，正在发送并回读桥接库");
            cancel.ThrowIfCancellationRequested();
            // Reconfirm immediately before opening our first output file. Neither
            // a previous "Check" run nor a cached grant can authorize a transfer.
            grant=Refresh(grant);
            cancel.ThrowIfCancellationRequested();
            try {
                // A new exclusive file only. No mkdir, overwrite, shell, chmod or OEM writes.
                Started=true;
                drop.CreateOnly(temp,e.Bytes);
                own=true;
                CheckBytes(temp,e);
                grant=Refresh(grant);
                cancel.ThrowIfCancellationRequested();
                HandedOff=true; // a lost reply to rename is ambiguous: never retry automatically
                drop.Publish(temp,ready);
                own=false;
            } finally {
                if (own && !HandedOff) {
                    try {drop.RemoveOwnPart(temp);} catch {PartLeft=true;}
                }
            }
            progress(Step.Receipt,"等待宿主提交回执，并回读实际安装副本");
            var timer=Stopwatch.StartNew();
            while (timer.ElapsedMilliseconds<receiptMs) {
                cancel.ThrowIfCancellationRequested();
                var raw=drop.Read(result+".result",512);
                if (timer.ElapsedMilliseconds>=receiptMs) break;
                if (raw!=null) {
                    string line=Grant.Line(raw);
                    string common="CNS3-MAPS/1 "+batch+" ";
                    if (line==common+"REJECTED") throw new Refusal("rejected","宿主已拒绝提交。");
                    if (line==common+"ROLLED_BACK") throw new Refusal("rollback","宿主报告已回退。");
                    bool same=line==common+"UNCHANGED "+e.Identity;
                    if (!same && line!=common+"COMMITTED "+e.Identity)
                        throw new Refusal("receipt","未收到与本次安装相符的提交回执。");
                    CheckBytes(result+".installed",e);
                    return e.Label+(same ? " 已是当前版本，回读一致。" : " 宿主已确认安装，回读一致。");
                }
                if (cancel.WaitHandle.WaitOne(225)) cancel.ThrowIfCancellationRequested();
            }
            throw new Refusal("timeout","等待宿主提交回执超时。");
        }
    }

    internal sealed class Destination {
        internal readonly string Ip, Username;
        internal readonly int Port;
        internal Destination(string ip, string port, string user) {
            var fields=(ip??"").Trim().Split('.');
            byte[] b=new byte[4];
            if (fields.Length!=4) throw InputError();
            for(int i=0;i<4;i++) {
                if (!byte.TryParse(fields[i], NumberStyles.None, CultureInfo.InvariantCulture, out b[i])
                    || fields[i]!=b[i].ToString(CultureInfo.InvariantCulture)) throw InputError();
            }
            if (!(b[0]==10 || b[0]==172 && b[1]>=16 && b[1]<32 || b[0]==192 && b[1]==168
                  || b[0]==127 && b[1]==0 && b[2]==0 && b[3]==1)
                || b[3]==255 || b[3]==0) throw InputError();
            Ip=String.Join(".",fields);
            int number;
            if (!int.TryParse((port??"").Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out number)
                || number<1 || number>65535) throw new Refusal("port","SSH 端口应为 1–65535 的整数。");
            Port=number;
            Username=(user??"").Trim();
            if (!Regex.IsMatch(Username,@"\A[A-Za-z0-9_][A-Za-z0-9_.-]{0,62}\z"))
                throw new Refusal("user","请填写有效的 SSH 账户名。");
        }
        private static Refusal InputError() {
            return new Refusal("ip","填写单台车机的局域网 IPv4 地址，端口请单独填写。");
        }
        public override string ToString() { return Ip+":"+Port.ToString(CultureInfo.InvariantCulture); }
    }
}
