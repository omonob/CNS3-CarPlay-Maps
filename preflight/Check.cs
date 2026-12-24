// SPDX-License-Identifier: MIT
// Local file comparison only. No remote commands, device calls, or dynamic loading.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace Cns3.Preflight {
    internal sealed class Target {
        internal string Edition, Mu, Train, Package, Manifest, Table, Library, Inventory;
        internal static readonly Target[] All = ReadTargets();

        private static Target[] ReadTargets() {
            using (var data = typeof(Target).Assembly.GetManifestResourceStream("CNS3.Profiles")) {
                if (data == null) throw new InvalidDataException();
                using (var sr = new StreamReader(data, Encoding.ASCII)) {
                    string[] lines = sr.ReadToEnd().TrimEnd('\n').Split('\n');
                    if (lines.Length != 3) throw new InvalidDataException();
                    var keys = new[] {"0436", "0916", "0919"};
                    return lines.Select((line, i) => {
                        string[] f = line.Split('|');
                        if (f.Length != 8 || f[0] != keys[i] || f[1] != (i == 0 ? "0463" : keys[i]) ||
                            f.Skip(4).Any(x => !Regex.IsMatch(x, "^[a-f0-9]{64}$")))
                            throw new InvalidDataException();
                        return new Target {Edition=f[0], Mu=f[1], Train=f[2], Package=f[3],
                            Manifest=f[4], Table=f[5], Library=f[6], Inventory=f[7]};
                    }).ToArray();
                }
            }
        }
    }

    internal enum Verdict { Skip, Good, Bad }

    internal sealed class Report {
        internal Target Profile;
        internal Verdict Archive, Manifest, Components;
        internal string PackageText = "等待核对发布包";
        internal string ManifestText = "可选 · 请选择原包中的 main.mnf";
        internal string ComponentText = "可选 · 请选择含 usr 的提取目录";
        internal int Matches, Count;
        internal bool Compatible {
            get { return Archive == Verdict.Good && Manifest == Verdict.Good && Components == Verdict.Good; }
        }
        internal bool Failed {
            get { return Archive == Verdict.Bad || Manifest == Verdict.Bad || Components == Verdict.Bad; }
        }
        internal string Summary {
            get { return Failed ? "检查未通过" : Compatible ? "包与所选文件匹配" :
                     Archive == Verdict.Good ? "发布包完整" : "准备检查"; }
        }
        internal string CopyText() {
            // Never include the user's paths, machine identity or raw exceptions.
            return "CNS3 CarPlay Maps · R76 · 320" + Environment.NewLine +
                "版本：" + (Profile == null ? "未识别" : Profile.Edition + " / MU " + Profile.Mu) + Environment.NewLine +
                "发布包：" + PackageText + Environment.NewLine +
                "原包清单：" + ManifestText + Environment.NewLine +
                "系统组件：" + ComponentText + Environment.NewLine +
                "安装前提：尚需接入宿主；未连接车机，未安装。";
        }
    }

    internal static class Checker {
        internal const string Exe = "CNS3-Preflight.exe";
        internal const string Sums = "SHA256SUMS.txt";
        private static readonly string[] Parts = {
            "usr/bin/tsd.sal.app", "usr/bin/tsd.system.displaymanager.mib3",
            "usr/lib/libtsd.system.displaymanager.so", "usr/lib/libext.apple.carplay.airplay.so",
            "usr/lib/libext.apple.carplay.coreutils.so", "usr/lib/libext.apple.carplay.support.so",
            "usr/lib/libext.apple.carplay.screenstream.so", "usr/lib/libext.apple.carplay.audiostream.so",
            "usr/lib/libext.apple.carplay.audioconverter.so"
        };

        private static string Local(string path, bool folder) {
            if (String.IsNullOrWhiteSpace(path) || !Regex.IsMatch(path, @"^[A-Za-z]:[\\/]") ||
                path.IndexOf(':', 2) >= 0) throw new InvalidDataException();
            string full = Path.GetFullPath(path);
            DriveType type = new DriveInfo(Path.GetPathRoot(full)).DriveType;
            if (type != DriveType.Fixed && type != DriveType.Removable && type != DriveType.Ram)
                throw new InvalidDataException();
            string prefix = Path.GetPathRoot(full);
            string[] parts = full.Substring(prefix.Length).Split(new[] {'\\','/'}, StringSplitOptions.RemoveEmptyEntries);
            for (int i=0; i<parts.Length; i++) {
                prefix = Path.Combine(prefix, parts[i]);
                var a = File.GetAttributes(prefix);
                if ((a & (FileAttributes.ReparsePoint | FileAttributes.Device)) != 0 ||
                    ((a & FileAttributes.Directory) != 0) != (i < parts.Length-1 || folder))
                    throw new InvalidDataException();
            }
            if (parts.Length == 0 && !folder) throw new InvalidDataException();
            return full;
        }

        private static FileStream Open(string path, long limit) {
            var stream = new FileStream(Local(path, false), FileMode.Open, FileAccess.Read, FileShare.Read);
            if (stream.Length < 1 || stream.Length > limit) {
                stream.Dispose();
                throw new InvalidDataException();
            }
            return stream;
        }

        private static string Hex(byte[] b) {
            return BitConverter.ToString(b).Replace("-", "").ToLowerInvariant();
        }
        private static string Digest(string path, int max = 8 * 1024 * 1024) {
            using (var file = Open(path, max))
            using (var sha = SHA256.Create()) return Hex(sha.ComputeHash(file));
        }
        private static string TextHash(string text) {
            using (var sha = SHA256.Create()) return Hex(sha.ComputeHash(Encoding.ASCII.GetBytes(text)));
        }
        private static string[] Entries(string path, int count) {
            using (var f = Open(path, 16384))
            using (var reader = new StreamReader(f, new UTF8Encoding(false, true), false)) {
                string text = reader.ReadToEnd();
                if (!text.EndsWith("\n", StringComparison.Ordinal) || text.IndexOf('\r') >= 0)
                    throw new InvalidDataException();
                var lines = text.Substring(0, text.Length-1).Split('\n');
                if (lines.Length != count || lines.Any(s => !Regex.IsMatch(s,
                       @"\A[a-f0-9]{64}  [A-Za-z0-9_.-]+(?:/[A-Za-z0-9_.-]+)*\z")))
                    throw new InvalidDataException();
                return lines;
            }
        }

        private static Target Package(string root, Report result, out string[] table) {
            string dir = Local(root, true);
            var lines = Entries(Path.Combine(dir, Sums), 14);
            var names = lines.Select(line => line.Substring(66)).ToArray();
            if (names.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=names.Length ||
                !names.SequenceEqual(names.OrderBy(n=>n,StringComparer.Ordinal)) ||
                !names.Contains(Exe) || names.Any(n => n.Split('/').Any(p => p==".." || p==".")))
                throw new InvalidDataException();
            // The build embeds a digest of each approved file list minus the executable.
            // Do not follow any names from an unrecognized file list.
            var fixedList = String.Concat(lines.Where(line=>line.Substring(66)!=Exe).Select(line=>line+"\n"));
            string pin = TextHash(fixedList);
            var target = Target.All.SingleOrDefault(t=>t.Inventory==pin);
            if (target == null) throw new InvalidDataException();
            result.Profile = target;
            foreach (var line in lines) {
                var rel = line.Substring(66);
                if (Digest(Path.Combine(dir, rel))!=line.Substring(0,64)) throw new InvalidDataException();
            }
            var lib = Path.Combine(dir, "lib", "libcns3-maps-"+target.Edition+".so");
            string componentFile = Path.Combine(dir, "profile", target.Edition+".sha256");
            if (Digest(lib)!=target.Library || Digest(componentFile)!=target.Table) throw new InvalidDataException();
            table = Entries(componentFile, Parts.Length);
            if (!table.Select(t=>t.Substring(66)).SequenceEqual(Parts)) throw new InvalidDataException();
            result.Count = lines.Length;
            return target;
        }

        internal static Report Run(string root, string manifest, string systemRoot) {
            var result = new Report();
            string[] table;
            Target target;
            try {
                target = Package(root,result,out table);
                result.Archive = Verdict.Good;
                result.PackageText = result.Count+" / "+result.Count+" 项 SHA-256 一致";
            } catch (Exception) {
                result.Archive = Verdict.Bad;
                result.PackageText = "文件缺失或不符，请重新完整解压";
                result.ManifestText = "等待发布包通过检查";
                result.ComponentText = "等待发布包通过检查";
                return result;
            }
            if (!String.IsNullOrWhiteSpace(manifest)) {
                try {
                    string hash = Digest(manifest, 1024*1024);
                    Target actual = Target.All.SingleOrDefault(t=>t.Manifest==hash);
                    result.Manifest = actual == target ? Verdict.Good : Verdict.Bad;
                    result.ManifestText = actual == target ? "MU "+target.Mu+"  ·  "+target.Package+"  ·  匹配" :
                        actual == null ? "不是本次支持的原包清单" : "清单属于 "+actual.Edition+"，与当前包不符";
                } catch (Exception) {
                    result.Manifest = Verdict.Bad;
                    result.ManifestText = "无法读取所选清单，请使用本地原件";
                }
            }
            if (!String.IsNullOrWhiteSpace(systemRoot)) {
                int missing=0;
                var observed = new StringBuilder();
                for (int i=0; i<Parts.Length; i++) {
                    try {
                        string p = Path.Combine(systemRoot, Parts[i]);
                        var measured = Digest(p, 64 * 1024 * 1024);
                        if (measured == table[i].Substring(0,64)) result.Matches++;
                        observed.Append(measured).Append("  ").Append(Parts[i]).Append('\n');
                    } catch (Exception) { missing++; }
                }
                result.Components = result.Matches == Parts.Length ? Verdict.Good : Verdict.Bad;
                result.ComponentText = result.Matches+" / "+Parts.Length+" 项匹配";
                if (missing != 0) result.ComponentText += " · "+missing+" 项不可读";
                else if (result.Components == Verdict.Bad) {
                    var other=Target.All.SingleOrDefault(t=>t.Table==TextHash(observed.ToString()));
                    result.ComponentText += other==null ? " · 内容不符" : " · 所选目录属于 "+other.Edition;
                }
            }
            return result;
        }
    }
}
