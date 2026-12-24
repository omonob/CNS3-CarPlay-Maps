// SPDX-License-Identifier: MIT
// Compiled only into a test driver; never linked into CNS3-Install.exe.
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace Cns3.Installer {
    internal sealed class DryHost : IDrop {
        internal readonly Edition Profile;
        internal readonly string Scenario;
        internal int Beats,Writes,Publishes,Removes;
        internal string Part="",Name="";
        private byte[] pending;
        internal DryHost(Edition e,string scenario) {Profile=e;Scenario=scenario;}
        internal byte[] Line(string s){return Encoding.ASCII.GetBytes(s+"\n");}
        internal void Require(bool b) { if(!b)throw new InvalidOperationException("invalid request "+Scenario); }
        public void EnsureDirectory(string path) {
            Require(path==InstallFlow.Base+"/inbox" || path==InstallFlow.Base+"/results");
            if(Scenario=="missing-dir")throw new Refusal("incomplete","missing");
        }
        public byte[] Read(string path,int limit) {
            if(path==InstallFlow.Base+"/ready") {
                ++Beats;
                if(Scenario=="missing" || (Scenario=="lost-before" && Beats>=3))return null;
                if(Scenario=="busy") return Line("CNS3-MAPS/1 BUSY");
                if(Scenario=="denied" || (Scenario=="revoked" && Writes>0)) return Line("CNS3-MAPS/1 DENIED");
                if(Scenario=="odd")return new byte[]{0,64,10};
                string id=new string(Scenario=="changed" && Beats>1 ? 'd':'a',32);
                string seq=Scenario=="frozen"?"7":Beats.ToString(CultureInfo.InvariantCulture);
                string value=Profile.Identity;
                if(Scenario=="bad-mu")value=value.Replace(" "+Profile.Mu+" "," 0999 ");
                if(Scenario=="wrong-abi")value=value.Replace(" 320 1 "," 320 2 ");
                if(Scenario=="wrong-cluster")value=value.Replace(" 320 1 "," 321 1 ");
                if(Scenario=="bad-profile")value=value.Replace(Profile.Components,new string('b',64));
                if(Scenario=="bad-hash")value=value.Replace(Profile.Digest,new string('b',64));
                if(Scenario=="bad-count")value=value+"0";
                if(Scenario=="unsafe-id")id="../"+id;
                if(Scenario=="zero-id")id=new string('0',32);
                if(Scenario=="duplicate")value=value+"\nCNS3-MAPS/1 READY";
                return Line("CNS3-MAPS/1 READY "+id+" "+seq+" "+value);
            }
            if(path==Part) return Scenario=="corrupt"?new byte[]{0}:pending;
            Require(Name!="" && path.StartsWith(InstallFlow.Base+"/results/"+Name+".",StringComparison.Ordinal));
            if(path.EndsWith(".result",StringComparison.Ordinal)) {
                if(Scenario=="timeout")return null;
                string prefix="CNS3-MAPS/1 "+Name+" ";
                if(Scenario=="rejected")return Line(prefix+"REJECTED");
                if(Scenario=="rollback")return Line(prefix+"ROLLED_BACK");
                if(Scenario=="wrong-result")return Line(prefix+"COMMITTED "+Profile.Identity+"0");
                if(Scenario=="replay")return Line("CNS3-MAPS/1 "+Data.NewId()+" COMMITTED "+Profile.Identity);
                return Line(prefix+(Scenario=="unchanged"?"UNCHANGED ":"COMMITTED ")+Profile.Identity);
            }
            Require(path.EndsWith(".installed",StringComparison.Ordinal));
            return Scenario=="wrong-copy"?new byte[]{0}:pending;
        }
        public void CreateOnly(string path,byte[] bytes) {
            Require(Beats>=3 && Writes==0 && bytes.SequenceEqual(Profile.Bytes) && path.EndsWith(".part"));
            Part=path;pending=bytes;++Writes;
        }
        public void Publish(string temp,string ready) {
            Require(Writes==1 && Beats>=3 && temp==Part && ready==Part.Replace(".part",".ready"));
            Name=Path.GetFileNameWithoutExtension(ready);
            Require(Name.Length==65 && Data.Hex(Name.Substring(33),32));
            ++Publishes;
        }
        public void RemoveOwnPart(string temp) {Require(temp==Part && Publishes==0);++Removes;}
    }

    internal static class Tests {
        private static int count;
        private static void Expect(bool pass, string scenario) {
            if(!pass)throw new InvalidOperationException("test: "+scenario);
            ++count;
        }
        private static void Session(Edition host, Edition[] selected, string scenario, string code,
                                    int writes=0,int sends=0,Mode mode=Mode.Install) {
            var server=new DryHost(host,scenario);
            var cts=new CancellationTokenSource();
            var flow=new InstallFlow(server,selected,(step,text)=>{
                if(step==Step.Transfer && scenario=="cancel")cts.Cancel();
            },cts.Token,300,130);
            string actual="ok";
            try {flow.Execute(mode);}
            catch(Refusal e){actual=e.Reason;}
            catch(OperationCanceledException){actual="cancel";}
            Expect(actual==code && server.Writes==writes && server.Publishes==sends &&
                server.Removes==writes-sends && flow.HandedOff==(sends>0) && flow.Started==(writes>0),
                host.Version+" "+scenario+" "+actual);
            cts.Dispose();
        }
        private static void Unit(Edition[] all) {
            foreach(string ip in new[]{"8.8.8.8","127.1","10.0.01.3","300.0.0.1","192.168.0.255","192.168.1.4:22","localhost","10.0.0.1\nfoo",""}) {
                try{new Destination(ip,"22","demo");Expect(false,"invalid address");}
                catch(Refusal e){Expect(e.Reason=="ip","IP");}
            }
            foreach(string port in new[]{"0","65536","a","22 23","-1","1.2",""}) {
                try{new Destination("192.168.1.4",port,"demo");Expect(false,"invalid port");}
                catch(Refusal e){Expect(e.Reason=="port","port");}
            }
            foreach(string name in new[]{"","a b","user@host","../suffix","-i","q;c"}) {
                try{new Destination("192.168.1.4","22",name);Expect(false,"invalid user");}
                catch(Refusal e){Expect(e.Reason=="user","username");}
            }
            Expect(new Destination("192.168.1.4","22","root").Port==22,"defaults");
            foreach(var v in all) {
                var one=new[]{v};
                Session(v,one,"missing","no-host");
                Session(v,one,"lost-before","no-host");
                Session(v,one,"busy","busy");Session(v,one,"denied","denied");
                Session(v,one,"unsafe-id","format");Session(v,one,"zero-id","format");
                Session(v,one,"odd","format");Session(v,one,"duplicate","format");
                Session(v,one,"frozen","stale");Session(v,one,"changed","changed");
                Session(v,one,"missing-dir","incomplete");Session(v,one,"cancel","cancel");
                foreach(string bad in new[]{"bad-count","bad-hash","bad-mu","bad-profile","wrong-abi","wrong-cluster"})
                    Session(v,one,bad,"mismatch");
                foreach(var other in all)if(other!=v)Session(v,new[]{other},"cross","mismatch");
                Session(v,one,"read-only","ok",0,0,Mode.Check);
                Session(v,one,"revoked","denied",1,0);Session(v,one,"corrupt","readback",1,0);
                Session(v,one,"rejected","rejected",1,1);Session(v,one,"rollback","rollback",1,1);
                Session(v,one,"replay","receipt",1,1);Session(v,one,"wrong-result","receipt",1,1);
                Session(v,one,"wrong-copy","readback",1,1);Session(v,one,"timeout","timeout",1,1);
                Session(v,one,"unchanged","ok",1,1);Session(v,one,"install","ok",1,1);
                Session(v,all,"auto","ok",1,1);
            }
            Console.WriteLine("PASS unit "+count+" editions="+all.Length);
        }
        private static void Render(Edition[] all,string[] args) {
            Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
            using(var w=new InstallerWindow(all,float.Parse(args[1],CultureInfo.InvariantCulture))) {
                Expect(w.ip.Text=="192.168.1.4" && w.port.Text=="22" && w.user.Text=="root" &&
                    w.pass.UseSystemPasswordChar && w.pass.TextLength==0 && w.install.Enabled &&
                    w.target.Length==(all.Length==1?1:4) && w.target[0].Checked,"initial UI");
                foreach(var b in w.target.Reverse()) {
                    b.Checked=true;
                    Expect(w.target.Single(x=>x.Checked)==b,"switch target");
                }
                foreach(Control a in w.Controls) {
                    Expect(w.ClientRectangle.Contains(a.Bounds) && !String.IsNullOrEmpty(a.AccessibleName),"bounds");
                    foreach(Control b in w.Controls)if(a!=b)Expect(!a.Bounds.IntersectsWith(b.Bounds),"controls overlap");
                }
                if(args.Length>3) {
                    var flags=System.Reflection.BindingFlags.NonPublic|System.Reflection.BindingFlags.Instance;
                    var status=new Outcome {Last=Step.Host,Code="no-host",Message="未发现支持本安装协议的宿主。SSH 登录成功不等于宿主已接入。"};
                    typeof(InstallerWindow).GetField("outcome",flags).SetValue(w,status);
                    typeof(InstallerWindow).GetField("installMode",flags).SetValue(w,true);
                    typeof(InstallerWindow).GetField("current",flags).SetValue(w,status.Last);
                    typeof(InstallerWindow).GetField("summary",flags).SetValue(w,status.Description);
                    w.copy.Enabled=true;
                    string summary=w.CopySummary();
                    Expect(summary.Contains("no-host") && !summary.Contains(w.user.Text) &&
                        !summary.Contains(w.ip.Text) && !summary.Contains("SHA256:"),"limited copy summary");
                }
                // Render in client coordinates, not relative to the native title bar.
                using(var img=new Bitmap(w.ClientSize.Width,w.ClientSize.Height)) {
                    using(var g=Graphics.FromImage(img)) {
                        g.Clear(w.BackColor);
                        var flags=System.Reflection.BindingFlags.NonPublic|System.Reflection.BindingFlags.Instance;
                        using(var argsPaint=new PaintEventArgs(g,w.ClientRectangle))
                            typeof(InstallerWindow).GetMethod("OnPaint",flags).Invoke(w,new object[]{argsPaint});
                    }
                    foreach(Control child in w.Controls) {
                        _=child.Handle;
                        child.DrawToBitmap(img,child.Bounds);
                    }
                    img.Save(args[2],ImageFormat.Png);
                }
            }
            Console.WriteLine("PASS GUI "+args[1]+" bounds="+count);
        }
        private static void Loopback(Edition[] all,string[] args) {
            // No user-supplied remote address. Password and server key are ephemeral test data.
            var d=new Destination("127.0.0.1",args[1],"testclient");
            var pw=Encoding.UTF8.GetBytes(Console.ReadLine());
            int calls=0;
            var port=d.Port.ToString(CultureInfo.InvariantCulture);
            var status=Network.Run(d,pw,all,args[2]=="check"?Mode.Check:Mode.Install,(device,key)=>{
                calls++;return device=="127.0.0.1:"+port && key==args[3];
            },(step,text)=>{},CancellationToken.None,1300,950);
            Expect(pw.All(b=>b==0),"secret lifetime");
            Console.WriteLine("RESULT "+status.Code+" "+calls+" "+(status.Started?1:0)+" "+(status.HandedOff?1:0));
        }
        [STAThread]
        public static int Main(string[] args) {
            try {
                Program.CheckRuntime();
                Edition[] all=Edition.Load();
                if(args.Length==1 && args[0]=="unit")Unit(all);
                else if(args.Length>=3 && args[0]=="render")Render(all,args);
                else if(args.Length==4 && args[0]=="loopback")Loopback(all,args);
                else return 2;
                return 0;
            } catch(Exception ex) {
                Console.Error.WriteLine(ex.GetType().Name+" "+ex.Message);return 1;
            }
        }
    }
}
