// SPDX-License-Identifier: MIT
// Test-only driver: no GUI is shown; snapshots render the application's own controls.
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Globalization;
using System.Windows.Forms;

namespace Cns3.Preflight {
    internal static class CheckTests {
        [STAThread]
        private static int Main(string[] args) {
            if (args.Length!=3 && args.Length!=5) return 2;
            string folder = Path.GetFullPath(args[0]);
            string manifest = args[1]=="-" ? "" : args[1];
            string system = args[2]=="-" ? "" : args[2];
            var result = Checker.Run(folder,manifest,system);
            var summary=result.CopyText();
            if(summary.Contains(":\\") || summary.Contains(":/") ||
               summary.Contains(folder) || (manifest!="" && summary.Contains(manifest)) ||
               (system!="" && summary.Contains(system))) return 3;
            Console.WriteLine("{0} {1} {2} {3} {4} {5} {6}",
                result.Profile==null?"unknown":result.Profile.Edition, result.Archive,
                result.Manifest,result.Components, result.Matches,result.Count,result.Compatible?1:0);
            if(args.Length==5) {
                var scale=float.Parse(args[4],CultureInfo.InvariantCulture);
                if (scale<0.7f || scale>2.5f || !args[3].EndsWith(".png",StringComparison.OrdinalIgnoreCase)) return 4;
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                using(var window=new CheckWindow(folder,scale)) {
                    var client=window.ClientSize;
                    window.FormBorderStyle=FormBorderStyle.None;
                    window.ClientSize=client;
                    window.Present(result);
                    window.CreateControl();
                    if(window.Controls.Count!=6) return 5;
                    foreach(Control control in window.Controls) {
                        if(!window.ClientRectangle.Contains(control.Bounds) ||
                           String.IsNullOrWhiteSpace(control.AccessibleName))return 6;
                        foreach(Control other in window.Controls)
                            if(other!=control && other.Bounds.IntersectsWith(control.Bounds))return 7;
                    }
                    using(var buffer=new Bitmap(window.Width,window.Height))
                    using(var stream=new FileStream(args[3],FileMode.CreateNew,FileAccess.Write)) {
                        window.DrawToBitmap(buffer,new Rectangle(Point.Empty,buffer.Size));
                        // Non-visible forms omit child controls during WM_PRINT.
                        foreach(Control b in window.Controls)
                            b.DrawToBitmap(buffer,b.Bounds);
                        buffer.Save(stream,ImageFormat.Png);
                    }
                }
            }
            return 0;
        }
    }
}
