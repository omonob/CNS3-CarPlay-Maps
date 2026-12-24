// SPDX-License-Identifier: MIT
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows.Forms;

[assembly: AssemblyTitle("CNS3 CarPlay Maps | Preflight")]
[assembly: AssemblyProduct("CNS3 CarPlay Maps")]
[assembly: AssemblyDescription("Release package and component comparison for the 320 cluster")]
[assembly: AssemblyVersion("76.0.0.0")]
[assembly: AssemblyFileVersion("76.0.0.0")]
[assembly: AssemblyInformationalVersion("R76")]

namespace Cns3.Preflight {
    internal static class Program {
        [STAThread]
        private static int Main() {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new CheckWindow(AppDomain.CurrentDomain.BaseDirectory));
            return 0;
        }
    }

    internal static class PaintKit {
        internal static readonly Color Ink = Color.FromArgb(21,41,64);
        internal static readonly Color Hint = Color.FromArgb(83,103,124);
        internal static readonly Color Blue = Color.FromArgb(22,83,201);
        internal static readonly Color Green = Color.FromArgb(5,112,88);
        internal static readonly Color Red = Color.FromArgb(175,48,42);
        internal static readonly Color Border = Color.FromArgb(215,224,233);
        internal static readonly Color Soft = Color.FromArgb(241,245,249);

        internal static GraphicsPath Rounded(RectangleF r, float radius) {
            float d=radius*2;
            var p=new GraphicsPath();
            p.AddArc(r.X,r.Y,d,d,180,90); p.AddArc(r.Right-d,r.Y,d,d,270,90);
            p.AddArc(r.Right-d,r.Bottom-d,d,d,0,90); p.AddArc(r.X,r.Bottom-d,d,d,90,90);
            p.CloseFigure();
            return p;
        }

        internal static void Box(Graphics g, Color color, float x,float y,float w,float h,
                                 float radius=10, bool edge=false) {
            using(var path=Rounded(new RectangleF(x,y,w,h),radius))
            using(var brush=new SolidBrush(color)) {
                g.FillPath(brush,path);
                if(edge) using(var pen=new Pen(Border)) g.DrawPath(pen,path);
            }
        }

        internal static void Text(Graphics g,string value,float x,float y,float w,float h,
                                  float size,Color color,bool bold=false,bool center=false,
                                  string face="Microsoft YaHei UI") {
            using(var brush=new SolidBrush(color))
            using(var font=new Font(face,size,bold?FontStyle.Bold:FontStyle.Regular,GraphicsUnit.Pixel))
            using(var format=new StringFormat()) {
                format.Alignment=center ? StringAlignment.Center : StringAlignment.Near;
                format.LineAlignment=StringAlignment.Center;
                format.Trimming=StringTrimming.EllipsisCharacter;
                format.FormatFlags=StringFormatFlags.NoWrap;
                g.DrawString(value,font,brush,new RectangleF(x,y,w,h),format);
            }
        }

        internal static void Dot(Graphics g, float x,float y,Verdict status) {
            Color color=status==Verdict.Good ? Green : status==Verdict.Bad ? Red : Hint;
            using(var brush=new SolidBrush(Color.FromArgb(21,color)))
            using(var pen=new Pen(color,1.9f){StartCap=LineCap.Round, EndCap=LineCap.Round, LineJoin=LineJoin.Round}) {
                g.FillEllipse(brush,x-12,y-12,24,24);
                if(status==Verdict.Good)
                    g.DrawLines(pen,new[]{new PointF(x-5,y),new PointF(x-1,y+4),new PointF(x+5,y-4)});
                else if(status==Verdict.Bad) {
                    g.DrawLine(pen,x-3.6f,y-3.6f,x+3.6f,y+3.6f);
                    g.DrawLine(pen,x+3.6f,y-3.6f,x-3.6f,y+3.6f);
                } else g.DrawLine(pen,x-4,y,x+4,y);
            }
        }
    }

    internal sealed class ActionButton : Button {
        private bool over;
        private readonly bool primary;
        private readonly float factor;
        internal ActionButton(string label, bool main, float scale) {
            Text=label; AccessibleName=label; primary=main; factor=scale;
            FlatStyle=FlatStyle.Flat; FlatAppearance.BorderSize=0;
            UseVisualStyleBackColor=false; BackColor=Color.Transparent;
            Cursor=Cursors.Hand; DoubleBuffered=true; TabStop=true;
        }
        protected override void OnMouseEnter(EventArgs e) { base.OnMouseEnter(e); over=true; Invalidate(); }
        protected override void OnMouseLeave(EventArgs e) { base.OnMouseLeave(e); over=false; Invalidate(); }
        protected override void OnGotFocus(EventArgs e) { base.OnGotFocus(e); Invalidate(); }
        protected override void OnLostFocus(EventArgs e) { base.OnLostFocus(e); Invalidate(); }

        protected override void OnPaint(PaintEventArgs e) {
            var g=e.Graphics;
            g.Clear(Top < 450*factor ? Color.White : PaintKit.Soft);
            g.SmoothingMode=SmoothingMode.AntiAlias;
            g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
            float w=Width/factor,h=Height/factor;
            g.ScaleTransform(factor,factor);
            Color fill=primary ? (over ? Color.FromArgb(16,65,164) : PaintKit.Blue) :
                              (over ? Color.FromArgb(239,245,255) : Color.White);
            Color ink=primary ? Color.White : PaintKit.Blue;
            if(!Enabled) {fill=PaintKit.Soft; ink=PaintKit.Hint;}
            PaintKit.Box(g,fill,1,1,w-2,h-2,7,!primary);
            PaintKit.Text(g,Text,1,0,w-2,h,14,ink,true,true);
            if(Focused && ShowFocusCues)
                using(var pen=new Pen(ink,1){DashStyle=DashStyle.Dot})
                using(var path=PaintKit.Rounded(new RectangleF(4,4,w-8,h-8),5))g.DrawPath(pen,path);
            g.ResetTransform();
        }
    }

    internal sealed class CheckWindow : Form {
        private readonly ActionButton chooseManifest,chooseSystem,clear,browse,copy,again;
        private readonly float scale;
        private string directory;
        private string mnf="",root="";
        private bool busy;
        private Report state=new Report();
        internal CheckWindow(string packageRoot, float testScale=0) {
            directory=packageRoot;
            AutoScaleMode=AutoScaleMode.None;
            Text="CNS3 CarPlay Maps  ·  R76   |   安装前检查";
            AccessibleName="CNS3 CarPlay Maps 安装前检查";
            BackColor=PaintKit.Soft; DoubleBuffered=true;
            StartPosition=FormStartPosition.CenterScreen;
            FormBorderStyle=FormBorderStyle.FixedSingle;
            MaximizeBox=false; ShowIcon=false;
            using(var g=CreateGraphics()) {
                var screen=Screen.FromControl(this).WorkingArea;
                float fit=Math.Min((screen.Height-64)/628f,(screen.Width-30)/796f);
                scale=testScale>0 ? testScale : Math.Max(0.7f,Math.Min(g.DpiX/96f,fit));
            }
            ClientSize=new Size(S(796),S(628));
            chooseManifest=Add("选择清单",625,296,108,36,false,0);
            chooseSystem=Add("选择目录",625,363,108,36,false,1);
            browse=Add("选择发布包",36,555,128,42,false,2);
            clear=Add("清空选择",174,555,110,42,false,3);
            copy=Add("复制摘要",482,555,124,42,false,4);
            again=Add("重新检查",617,555,144,42,true,5);
            chooseManifest.AccessibleDescription="选择本地原始固件包中的 Meta 文件夹下的 main.mnf";
            chooseSystem.AccessibleDescription="选择已提取且包含 usr 的系统目录。";
            copy.AccessibleDescription="只复制结论和版本号，不含本地文件名与路径。";
            AcceptButton=again;
            chooseManifest.Click+=(s,e)=>PickManifest();
            chooseSystem.Click+=(s,e)=>PickRoot();
            browse.Click+=(s,e)=>PickPackage();
            clear.Click+=(s,e)=>{mnf="";root=""; RefreshCheck();};
            copy.Click+=(s,e)=>CopyResult();
            again.Click+=(s,e)=>RefreshCheck();
            Shown+=(s,e)=>RefreshCheck();
            Present(state);
        }

        private int S(int x) {return (int)Math.Round(x*scale);}
        private ActionButton Add(string text,int x,int y,int w,int h,bool primary,int order) {
            var b=new ActionButton(text,primary,scale){Bounds=new Rectangle(S(x),S(y),S(w),S(h)),TabIndex=order};
            Controls.Add(b);
            return b;
        }
        private void PickPackage() {
            using(var dialog=new FolderBrowserDialog {
                Description="选择解压后的单版目录，里面应有 lib、profile 和 SHA256SUMS.txt",ShowNewFolderButton=false}) {
                if(dialog.ShowDialog(this)==DialogResult.OK){
                    directory=dialog.SelectedPath;
                    mnf="";root="";RefreshCheck();
                }
            }
        }
        private void PickManifest() {
            using(var dialog=new OpenFileDialog {
                Title="选择自有固件包中的 Meta / main.mnf",Filter="原包清单 (main.mnf)|main.mnf|清单文件 (*.mnf)|*.mnf",
                CheckFileExists=true,Multiselect=false,RestoreDirectory=true,DereferenceLinks=false}) {
                if(dialog.ShowDialog(this)==DialogResult.OK){mnf=dialog.FileName;RefreshCheck();}
            }
        }
        private void PickRoot() {
            using(var dialog=new FolderBrowserDialog {
                Description="选择本地已提取的系统根目录（直接包含 usr 文件夹）",ShowNewFolderButton=false}) {
                if(dialog.ShowDialog(this)==DialogResult.OK){root=dialog.SelectedPath;RefreshCheck();}
            }
        }
        private void CopyResult() {
            try {Clipboard.SetText(state.CopyText());copy.Text="已复制";}
            catch (System.Runtime.InteropServices.ExternalException) {
                MessageBox.Show(this,"剪贴板正忙，请重试。","复制摘要",MessageBoxButtons.OK,MessageBoxIcon.Information);
            }
        }
        private async void RefreshCheck() {
            if (busy) return;
            busy=true; Present(new Report());
            var m=mnf; var r=root;
            Report report;
            try { report=await Task.Run(()=>Checker.Run(directory,m,r)); }
            catch(Exception) {
                report=new Report{Archive=Verdict.Bad,PackageText="无法核对发布包"};
            }
            if(!IsDisposed && !Disposing){busy=false;Present(report);}
        }
        internal void Present(Report report) {
            state=report;
            bool ok=!busy && state.Archive==Verdict.Good;
            chooseManifest.Enabled=chooseSystem.Enabled=ok;
            browse.Enabled=again.Enabled=copy.Enabled=!busy;
            clear.Enabled=!busy && (mnf.Length!=0 || root.Length!=0 ||
                                     state.Manifest!=Verdict.Skip || state.Components!=Verdict.Skip);
            copy.Text="复制摘要";
            again.Text=busy ? "检查中…" : "重新检查";
            AccessibleDescription=report.CopyText();
            Invalidate(true);
        }
        protected override void OnPaint(PaintEventArgs e) {
            base.OnPaint(e);
            var g=e.Graphics;
            g.SmoothingMode=SmoothingMode.AntiAlias;
            g.TextRenderingHint=TextRenderingHint.ClearTypeGridFit;
            g.ScaleTransform(scale,scale);
            g.FillRectangle(Brushes.White,0,0,796,68);
            PaintKit.Box(g,PaintKit.Blue,35,15,38,38,10);
            g.FillPolygon(Brushes.White,new[]{new Point(54,21),new Point(65,45),new Point(54,40),new Point(43,45)});
            PaintKit.Text(g,"CNS3 CarPlay Maps",84,10,205,46,20,PaintKit.Ink,true,false,"Segoe UI");
            PaintKit.Box(g,Color.FromArgb(232,241,255),285,21,52,25,6);
            PaintKit.Text(g,"R76",285,20,52,26,14,PaintKit.Blue,true,true,"Segoe UI");
            PaintKit.Text(g,"安装前检查    /    仅本地读取",526,14,246,39,14,PaintKit.Hint,false,true);
            PaintKit.Box(g,PaintKit.Ink,36,88,724,91,12);
            var profile=state.Profile;
            PaintKit.Text(g,profile==null ? "—" : profile.Edition,57,96,124,69,41,Color.White,true,false,"Segoe UI");
            using(var divider=new Pen(Color.FromArgb(81,108,133)))g.DrawLine(divider,185,108,185,159);
            var tint=Color.FromArgb(196,215,235);
            PaintKit.Text(g,profile==null ? "等待识别版本" : "内部 MU "+profile.Mu+"    /    320 仪表",205,102,343,30,17,Color.White,true);
            PaintKit.Text(g,profile==null ? "请完整解压对应的单版包" : profile.Train+"   ·   "+profile.Package,205,134,350,26,14,tint);
            PaintKit.Text(g,"1010 × 376",555,102,216,30,21,Color.White,true,true,"Segoe UI");
            PaintKit.Text(g,"H.264    /    30 fps",555,132,216,27,14,tint,false,true,"Segoe UI");
            PaintKit.Box(g,Color.White,36,198,724,219,12,true);
            Row(g,245,"发布包",state.PackageText,state.Archive);
            Row(g,313,"原包清单",state.ManifestText,state.Manifest);
            Row(g,380,"系统组件",state.ComponentText,state.Components);
            using(var line=new Pen(Color.FromArgb(231,236,243))) {
                g.DrawLine(line,61,279,734,279);g.DrawLine(line,61,346,734,346);
            }
            var pill=busy ? PaintKit.Hint : state.Archive==Verdict.Good ? PaintKit.Green : PaintKit.Red;
            PaintKit.Box(g,Color.FromArgb(19,pill),631,230,96,30,15);
            PaintKit.Text(g,busy ? "检查中" : state.Archive==Verdict.Good ? "完整" : "需核对",631,230,96,30,14,pill,true,true);
            PaintKit.Box(g,Color.White,36,435,724,98,12,true);
            var accent=state.Failed ? PaintKit.Red : Color.FromArgb(157,91,9);
            PaintKit.Box(g,accent,57,455,4,58,2);
            string main=busy ? "正在检查本地文件…" : state.Failed ? "检查未通过，不能安装" :
                        state.Compatible ? "包与所选文件匹配，仍需接入宿主" : "安装前提：仍需接入宿主";
            string sub=state.Archive==Verdict.Bad ? "请用“选择发布包”打开完整解压的单版目录，并核对清单。没有写入车机。" :
                state.Failed ? "请核对发布包、原包清单与系统目录是否对应同一版本。没有写入车机。" :
                "本工具只检查文件，不连接车机，也不安装。宿主程序需提供视频流和显示接口。";
            PaintKit.Text(g,main,73,450,650,31,17,PaintKit.Ink,true);
            PaintKit.Text(g,sub,73,483,668,30,14,PaintKit.Hint);
            g.ResetTransform();
        }

        private static void Row(Graphics g,int y,string label,string description,Verdict v) {
            PaintKit.Dot(g,71,y,v);
            PaintKit.Text(g,label,94,y-18,115,36,16,PaintKit.Ink,true);
            PaintKit.Text(g,description,217,y-18,396,36,15,
                          v==Verdict.Bad?PaintKit.Red:v==Verdict.Good?PaintKit.Green:PaintKit.Hint);
        }
    }
}
