// SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

[assembly: AssemblyTitle("CNS3 CarPlay Maps | Network installer")]
[assembly: AssemblyProduct("CNS3 CarPlay Maps")]
[assembly: AssemblyDescription("Windows client for a cooperating cluster 320 host")]
[assembly: AssemblyVersion("76.0.0.0")]
[assembly: AssemblyFileVersion("76.0.0.0")]
[assembly: AssemblyInformationalVersion("R76")]

namespace Cns3.Installer {
    internal static class Program {
        internal static void CheckRuntime() {
            string root=AppDomain.CurrentDomain.BaseDirectory;
            string[] pins=Encoding.ASCII.GetString(Data.Embedded("Maps.Runtime",8192)).TrimEnd('\n').Split('\n');
            if (pins.Length!=14) throw new InvalidDataException();
            foreach (string line in pins) {
                string[] kv=line.Split('|');
                if (kv.Length!=2 || !Data.Hex(kv[0],64) || kv[1].Contains("..")) throw new InvalidDataException();
                string path=Path.Combine(root,kv[1]);
                var file=new FileInfo(path);
                if (!file.Exists || file.Length>8*1024*1024 || (file.Attributes&FileAttributes.ReparsePoint)!=0 ||
                    Data.Hash(File.ReadAllBytes(path))!=kv[0]) throw new InvalidDataException();
                if (kv[1].StartsWith("runtime/",StringComparison.Ordinal)
                    && File.Exists(Path.Combine(root,Path.GetFileName(path)))) throw new InvalidDataException();
            }
            if ((new DirectoryInfo(Path.Combine(root,"runtime")).Attributes&FileAttributes.ReparsePoint)!=0)
                throw new InvalidDataException();
        }
        [STAThread]
        private static int Main() {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            try {
                CheckRuntime();
                using (var window=new InstallerWindow(Edition.Load())) Application.Run(window);
                return 0;
            } catch {
                MessageBox.Show("安装器或依赖文件不完整。请核对 ZIP 的 SHA-256 后完整解压，再次打开。",
                    "CNS3 CarPlay Maps",MessageBoxButtons.OK,MessageBoxIcon.Error);
                return 1;
            }
        }
    }

    internal static class Draw {
        internal static readonly Color White=Color.White, Bg=Color.FromArgb(242,246,250),
            Navy=Color.FromArgb(15,34,58), Ink=Color.FromArgb(19,41,65),
            Body=Color.FromArgb(70,95,119), Line=Color.FromArgb(208,220,231),
            Blue=Color.FromArgb(24,84,203), Good=Color.FromArgb(0,110,87),
            Mint=Color.FromArgb(120,240,202), Red=Color.FromArgb(174,51,27);
        internal static GraphicsPath PathBox(RectangleF r,float radius) {
            var p=new GraphicsPath(); float d=radius*2;
            p.AddArc(r.Left,r.Top,d,d,180,90);p.AddArc(r.Right-d,r.Top,d,d,270,90);
            p.AddArc(r.Right-d,r.Bottom-d,d,d,0,90);p.AddArc(r.Left,r.Bottom-d,d,d,90,90);
            p.CloseFigure();return p;
        }
        internal static void Box(Graphics g, Color c, float x,float y,float w,float h,float r=10,Color? edge=null) {
            using(var path=PathBox(new RectangleF(x,y,w,h),r))
            using(var brush=new SolidBrush(c)) {
                g.FillPath(brush,path);
                if(edge.HasValue) using(var pen=new Pen(edge.Value,1)) g.DrawPath(pen,path);
            }
        }
        internal static void Text(Graphics g,string msg,float x,float y,float w,float h,
            float px,Color c,bool bold=false,bool center=false,bool multi=false,string family="Microsoft YaHei UI") {
            using(var brush=new SolidBrush(c))
            using(var font=new Font(family,px,bold?FontStyle.Bold:FontStyle.Regular,GraphicsUnit.Pixel))
            using(var fmt=new StringFormat()) {
                fmt.Alignment=center?StringAlignment.Center:StringAlignment.Near;
                fmt.LineAlignment=StringAlignment.Center;fmt.Trimming=StringTrimming.EllipsisCharacter;
                if(!multi) fmt.FormatFlags=StringFormatFlags.NoWrap;
                g.DrawString(msg,font,brush,new RectangleF(x,y,w,h),fmt);
            }
        }
        internal static void Check(Graphics g,float x,float y,Color c) {
            using(var pen=new Pen(c,2.15f){StartCap=LineCap.Round,EndCap=LineCap.Round,LineJoin=LineJoin.Round})
                g.DrawLines(pen,new[]{new PointF(x-5,y),new PointF(x-1.2f,y+4),new PointF(x+5.5f,y-4)});
        }
    }

    internal sealed class FlatAction:Button {
        private readonly bool primary;
        private readonly float factor;
        private bool over;
        internal FlatAction(string title,bool main,float scale) {
            Text=title;AccessibleName=title;primary=main;factor=scale;
            FlatStyle=FlatStyle.Flat;FlatAppearance.BorderSize=0;UseVisualStyleBackColor=false;
            Cursor=Cursors.Hand;DoubleBuffered=true;TabStop=true;
        }
        protected override void OnMouseEnter(EventArgs e){base.OnMouseEnter(e);over=true;Invalidate();}
        protected override void OnMouseLeave(EventArgs e){base.OnMouseLeave(e);over=false;Invalidate();}
        protected override void OnGotFocus(EventArgs e){base.OnGotFocus(e);Invalidate();}
        protected override void OnLostFocus(EventArgs e){base.OnLostFocus(e);Invalidate();}
        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;g.Clear(Draw.Bg);
            g.ScaleTransform(factor,factor);g.SmoothingMode=SmoothingMode.AntiAlias;
            g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
            float w=Width/factor,h=Height/factor;
            Color stroke=primary?Draw.Blue:Draw.Line;
            Color bg=primary?(over?Color.FromArgb(13,65,165):Draw.Blue):(over?Color.FromArgb(232,241,255):Draw.White);
            Color fg=primary?Draw.White:Draw.Ink;
            if(!Enabled){bg=Color.FromArgb(225,232,240);fg=Draw.Body;stroke=Draw.Line;}
            Draw.Box(g,bg,1,1,w-2,h-2,8,stroke);
            Draw.Text(g,Text,1,0,w-2,h,15,fg,true,true);
            if(Focused && ShowFocusCues)
                using(var pen=new Pen(fg,1){DashStyle=DashStyle.Dot})
                using(var p=Draw.PathBox(new RectangleF(4,4,w-8,h-8),5))g.DrawPath(pen,p);
            g.ResetTransform();
        }
    }

    internal sealed class VersionChoice:RadioButton {
        internal readonly Edition Profile;
        private readonly float scale;
        internal VersionChoice(Edition edition,bool single,float size) {
            Profile=edition; scale=size; AutoSize=false; Appearance=Appearance.Button;
            Text=edition==null?"自动匹配":single?edition.Label+"   ·   单版本":edition.Version;
            AccessibleName="目标固件 "+Text;
            DoubleBuffered=true; FlatStyle=FlatStyle.Flat; FlatAppearance.BorderSize=0;
            Cursor=single?Cursors.Default:Cursors.Hand;
            SetStyle(ControlStyles.UserPaint|ControlStyles.AllPaintingInWmPaint,true);
        }
        protected override void OnPaint(PaintEventArgs ev) {
            var g=ev.Graphics;
            g.Clear(Draw.White);g.ScaleTransform(scale,scale);
            g.SmoothingMode=SmoothingMode.AntiAlias;g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
            float w=Width/scale, h=Height/scale;
            var ink=Checked&&Enabled?Draw.Blue:Draw.Body;
            Draw.Box(g,Checked?Color.FromArgb(231,240,255):Draw.White,1,1,w-2,h-2,6,
                (Checked&&Enabled || Focused)?Draw.Blue:Draw.Line);
            Draw.Text(g,Text,1,0,w-2,h,14,ink,Checked,true);
            if(Focused && ShowFocusCues)
                using(var pen=new Pen(ink){DashStyle=DashStyle.Dot}) g.DrawRectangle(pen,4,4,w-8,h-8);
            g.ResetTransform();
        }
    }

    internal sealed class InstallerWindow:Form {
        private readonly Edition[] editions;
        internal readonly TextBox ip, port, user, pass;
        internal readonly VersionChoice[] target;
        internal readonly FlatAction check,install,copy;
        private readonly CheckBox reveal;
        private readonly Dictionary<string,string> pins=new Dictionary<string,string>();
        private readonly float scale;
        private readonly RectangleF[] inputs={new RectangleF(48,165,248,40),new RectangleF(308,165,108,40),
            new RectangleF(48,244,168,40),new RectangleF(228,244,188,40)};
        private readonly string[] labels={"内置桥接库", "SSH / SFTP 连接", "宿主授权与版本", "传输与回读", "安装回执与复核"};
        private CancellationTokenSource cancel;
        private Step current=Step.Package;
        private bool busy,installMode;
        private Outcome outcome;
        private string summary="填写连接信息后点击「一键安装」。只有宿主明确接受当前版本，才会发送桥接库。";
        private readonly object sync=new object();

        internal InstallerWindow(Edition[] packages,float testScale=0) {
            editions=packages;
            AutoScaleMode=AutoScaleMode.None; DoubleBuffered=true;
            Text="CNS3 CarPlay Maps  |  网络安装"; AccessibleName="CNS3 CarPlay Maps 网络安装器";
            BackColor=Draw.Bg; Font=new Font("Microsoft YaHei UI",10);
            StartPosition=FormStartPosition.CenterScreen;
            FormBorderStyle=FormBorderStyle.FixedSingle;MaximizeBox=false;
            using(var g=CreateGraphics())scale=testScale>0?testScale:Math.Max(1f,g.DpiX/96f);
            if(testScale<=0) {
                var area=Screen.FromHandle(Handle).WorkingArea;
                scale=Math.Min(scale,Math.Max(.8f,Math.Min((area.Width-30)/800f,(area.Height-65)/578f)));
            }
            ClientSize=new Size(S(800),S(578));
            ip=Field(0,"车机 IPv4 地址","192.168.1.4",15);
            port=Field(1,"SSH 端口","22",5);
            user=Field(2,"SSH 用户名","root",63);
            pass=Field(3,"SSH 密码","",1024);
            pass.UseSystemPasswordChar=true;
            reveal=new CheckBox {Text="显示",AccessibleName="显示或隐藏密码",AutoSize=false,BackColor=Draw.White,
                ForeColor=Draw.Body,Font=new Font("Microsoft YaHei UI",12*scale,GraphicsUnit.Pixel),
                Bounds=R(349,215,66,24),TabIndex=4,Cursor=Cursors.Hand};
            reveal.CheckedChanged+=(s,e)=>pass.UseSystemPasswordChar=!reveal.Checked;
            Controls.Add(reveal);
            var entries=packages.Length>1 ? new Edition[]{null}.Concat(packages).ToArray():packages;
            target=new VersionChoice[entries.Length];
            for(int i=0;i<entries.Length;i++){
                var b=new VersionChoice(entries[i],entries.Length==1,scale){TabIndex=5+i,Checked=i==0};
                b.Bounds=entries.Length==1?R(48,325,368,38):i==0?R(48,325,108,38):R(164+86*(i-1),325,80,38);
                b.CheckedChanged+=(s,e)=>Changed();
                target[i]=b;
                Controls.Add(b);
            }
            copy=new FlatAction("复制结果",false,scale){Bounds=R(342,508,112,46),TabIndex=9,Enabled=false};
            check=new FlatAction("检查连接",false,scale){Bounds=R(464,508,136,46),TabIndex=10};
            install=new FlatAction("一键安装",true,scale){Bounds=R(610,508,166,46),TabIndex=11};
            Controls.Add(copy);Controls.Add(check);Controls.Add(install);
            copy.Click+=(s,e)=>{
                if(busy || outcome==null)return;
                try {
                    Clipboard.SetText(CopySummary());
                    copy.Text="已复制";
                } catch {MessageBox.Show(this,"剪贴板暂时被占用，请稍后再试。","复制结果");}
            };
            check.Click+=(s,e)=>{if(busy){cancel.Cancel();check.Enabled=false; Message("正在停止。已提交的请求不会自动撤回。");}
                                  else Run(Mode.Check);};
            install.Click+=(s,e)=>Run(Mode.Install);
            FormClosing+=(s,e)=>{if(busy){e.Cancel=true;cancel.Cancel();Message("正在结束本次连接，请稍候。");}};
            Shown+=(s,e)=>pass.Focus();
        }
        private int S(float x) {return (int)Math.Round(scale*x);}
        private Rectangle R(float x,float y,float w,float h) {return new Rectangle(S(x),S(y),S(w),S(h));}
        private TextBox Field(int i,string label,string text,int max) {
            var rect=inputs[i];
            var t=new TextBox {AccessibleName=label,BackColor=Draw.White,ForeColor=Draw.Ink,TabIndex=i,
                BorderStyle=BorderStyle.None,MaxLength=max,Font=new Font("Segoe UI",17*scale,GraphicsUnit.Pixel),
                Text=text,ShortcutsEnabled=true};
            t.SetBounds(S(rect.X+11),S(rect.Y)+(S(rect.Height)-t.PreferredHeight)/2,S(rect.Width-22),t.PreferredHeight);
            t.TextChanged+=(s,e)=>Changed();
            t.GotFocus+=(s,e)=>Invalidate();t.LostFocus+=(s,e)=>Invalidate();
            Controls.Add(t);
            return t;
        }
        private void Changed() {
            Invalidate();
            if(busy || outcome==null)return;
            copy.Enabled=false;copy.Text="复制结果";
            outcome=null; current=Step.Package;
            Message("输入已更改，下一次操作将重新核对 SSH 主机与宿主授权。");
        }
        internal string CopySummary() {
            if(busy || outcome==null)return "";
            var chosen=target.Single(t=>t.Checked);
            // Library-created summaries only; no address, user, fingerprint, ticket or server text.
            return "CNS3 CarPlay Maps · R76 · 320\r\n"+
                (installMode?"一键安装":"检查连接")+" / "+chosen.Text+"\r\n"+
                labels[(int)outcome.Last]+" / "+outcome.Code+"\r\n"+outcome.Description;
        }
        private void Message(string s) {
            summary=s; AccessibleDescription=s;Invalidate();
        }
        private void SetWorking(bool active) {
            busy=active;
            foreach(var t in new Control[]{ip,port,user,pass,install,reveal})t.Enabled=!active;
            foreach(var b in target)b.Enabled=!active;
            copy.Enabled=!active && outcome!=null;copy.Text="复制结果";
            check.Text=active?"停止等待":"检查连接";check.AccessibleName=check.Text;check.Enabled=true;
            Invalidate();
        }
        private bool Approve(string device,string fingerprint) {
            lock(sync) {
                string known;
                if(pins.TryGetValue(device,out known))return known==fingerprint;
                if(IsDisposed||!IsHandleCreated||cancel.IsCancellationRequested)return false;
                bool accepted=(bool)Invoke(new Func<bool>(()=>MessageBox.Show(this,
                    "请用可信记录核对该设备的 SSH 主机指纹。无法确认时选“否”。\n\n"+
                    device+"\n"+fingerprint+"\n\n确认一致，并在本次窗口内信任？",
                    "首次连接 · 验证主机",MessageBoxButtons.YesNo,MessageBoxIcon.Question,
                    MessageBoxDefaultButton.Button2)==DialogResult.Yes));
                if(accepted)pins[device]=fingerprint;
                return accepted;
            }
        }
        private async void Run(Mode mode) {
            if(busy)return;
            outcome=null;current=Step.Connect; installMode=mode==Mode.Install;
            Destination destination;
            try {
                destination=new Destination(ip.Text,port.Text,user.Text);
                if(pass.TextLength==0)throw new Refusal("password","请输入 SSH 密码，工具不会保存密码。");
                Program.CheckRuntime();
            } catch(Refusal ex){
                current=Step.Package;Message(ex.Message);return;
            } catch {
                outcome=new Outcome {Last=Step.Package,Message="本地运行文件不完整，请重新解压。"};
                current=Step.Package;Message(outcome.Description);return;
            }
            var picked=target.Where(x=>x.Checked).ToArray();
            if(picked.Length!=1) {current=Step.Package;Message("请选择一个目标固件。");return;}
            var selected=picked[0].Profile;
            var choices=selected==null ? editions : new[]{selected};
            var secret=Encoding.UTF8.GetBytes(pass.Text);
            reveal.Checked=false;
            cancel=new CancellationTokenSource();
            SetWorking(true);
            pass.Clear();
            Message("正在建立 SSH 会话…");
            try {
                var marker=cancel;
                Action<Step,string> progress=(stage,text)=>BeginInvoke(new Action(()=>{
                    if(marker==cancel && busy){current=stage;Message(text);}
                }));
                outcome=await Task.Run(()=>Network.Run(destination,secret,choices,mode,Approve,progress,marker.Token));
            } catch {
                outcome=new Outcome {Last=current,Started=current>=Step.Transfer,HandedOff=current==Step.Receipt,
                    Message="本次操作未能完成。"};
            } finally {
                Array.Clear(secret,0,secret.Length);cancel.Dispose();cancel=null;
                SetWorking(false);
            }
            current=outcome.Last; Message(outcome.Description);
        }
        protected override void OnPaint(PaintEventArgs ev) {
            base.OnPaint(ev);
            if(check==null)return;
            var g=ev.Graphics;
            g.ScaleTransform(scale,scale);g.SmoothingMode=SmoothingMode.AntiAlias;
            g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
            using(var b=new SolidBrush(Draw.Navy)) g.FillRectangle(b,0,0,800,82);
            Draw.Box(g,Color.FromArgb(35,62,89),24,17,48,48,13);
            using(var brush=new SolidBrush(Draw.Mint))
                g.FillPolygon(brush,new[]{new PointF(47.5f,26),new PointF(61,56),new PointF(47.5f,49),new PointF(34,56)});
            Draw.Text(g,"CNS3 CarPlay Maps",86,11,414,37,24,Draw.White,true);
            Draw.Text(g,"320 仪表   /   网络安装   ·   SSH + SFTP",87,45,430,24,13,Color.FromArgb(186,210,234));
            Draw.Box(g,Color.FromArgb(30,61,83),679,25,95,32,15);
            Draw.Text(g,"R76",679,25,95,32,15,Draw.Mint,true,true);
            Draw.Box(g,Draw.White,24,101,416,309,12,Draw.Line);
            Draw.Box(g,Draw.White,456,101,320,309,12,Draw.Line);
            Draw.Text(g,"连接设备",46,108,216,28,17,Draw.Ink,true);
            Draw.Text(g,"车机 IP 地址",46,138,244,24,13,Draw.Body);
            Draw.Text(g,"SSH 端口",306,138,112,24,13,Draw.Body);
            Draw.Text(g,"账户名",46,215,164,24,13,Draw.Body);
            Draw.Text(g,"密码",226,215,110,24,13,Draw.Body);
            var fields=new[]{ip,port,user,pass};
            for(int i=0;i<fields.Length;i++) {
                var r=inputs[i];
                Draw.Box(g,Draw.White,r.X,r.Y,r.Width,r.Height,6,fields[i].Focused?Draw.Blue:Draw.Line);
            }
            Draw.Text(g,"目标固件",46,295,355,25,13,Draw.Body);
            var choice=target.FirstOrDefault(b=>b.Checked);
            string hint=choice==null || choice.Profile==null ? "按宿主确认的版本匹配，0436 对应内部 MU 0463。" :
                "内部 MU "+choice.Profile.Mu+"   ·   仅接受相同版本的宿主确认。";
            Draw.Text(g,hint,46,366,376,29,13,Draw.Body);
            Draw.Text(g,"安装进度",476,108,178,28,17,Draw.Ink,true);
            string badge=outcome!=null ? (outcome.Ok ? (installMode?"已确认":"检查通过"):"已停止")
                        :busy?"进行中":"未连接";
            Color accent=outcome!=null?(outcome.Ok?Draw.Good:Draw.Red):busy?Draw.Blue:Draw.Body;
            Draw.Box(g,Color.FromArgb(18,accent),676,112,80,24,10);
            Draw.Text(g,badge,676,112,80,24,12,accent,true,true);
            for(int i=0;i<5;i++) {
                int cy=166+i*50;
                bool at=i==(int)current;
                bool passed=i<(int)current || (at && (outcome==null?!busy&&i==0:outcome.Ok));
                bool stop=at && outcome!=null && !outcome.Ok;
                Color c=passed?Draw.Good:stop?Draw.Red:at&&busy?Draw.Blue:Draw.Body;
                if(i<4)using(var pen=new Pen(Draw.Line,1.3f))g.DrawLine(pen,491,cy+14,491,cy+36);
                using(var brush=new SolidBrush(Color.FromArgb(21,c)))g.FillEllipse(brush,478,cy-13,26,26);
                if(passed)Draw.Check(g,491,cy,c);
                else Draw.Text(g,stop?"!":(i+1).ToString(),478,cy-13,26,26,13,c,true,true);
                Draw.Text(g,labels[i],516,cy-16,177,32,14,at&&busy?Draw.Blue:Draw.Ink,at);
                string state=passed?"通过":stop?"停止":at&&busy?"正在核对":(outcome!=null||(!installMode&&busy&&i>2))?"未执行":"待处理";
                Draw.Text(g,state,690,cy-16,68,32,12,c,false,true);
            }
            Draw.Box(g,Color.FromArgb(15,accent),24,425,752,65,9,Color.FromArgb(55,accent));
            Draw.Text(g,summary,40,430,720,55,14,accent,false,false,true);
            Draw.Text(g,"仅接受宿主授权，不修改原厂程序。",23,505,310,28,13,Draw.Ink,true);
            Draw.Text(g,"密码不保存。安装回执不代表仪表已出图。",23,530,310,24,12,Draw.Body);
            g.ResetTransform();
        }
    }
}
