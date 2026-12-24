# SPDX-License-Identifier: MIT
"""Synthetic input, independent transport checks and FFmpeg frame comparison."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess


def require(ok, message):
    if not ok:
        raise ValueError(message)


def codec(name, *args, data=None):
    exe = shutil.which(name) or shutil.which(name + ".exe")
    require(exe, "missing host " + name)
    p = subprocess.run([exe, "-v", "error", *args], input=data,
                       capture_output=True, timeout=75)
    require(not p.returncode and not p.stderr.strip(),
            name + ": " + p.stderr.decode(errors="replace")[-1000:])
    return p.stdout


def pattern(count, w, h):
    """YUV420 test: explicit corner marks, moving lane, frame counter, 320."""
    digits = ("abcdef", "bc", "abged", "abgcd", "fgbc", "afgcd", "afgecd",
              "abc", "abcdefg", "abfgcd")
    canvas = bytearray([26]) * (w*h)
    chroma = bytes([130])*(w*h//4) + bytes([119])*(w*h//4)

    def box(x, y, width, height, value):
        require(x >= 0 and y >= 0 and x+width <= w and y+height <= h, "pattern bounds")
        row = bytes([value])*width
        for j in range(y, y+height):
            pos = w*j+x
            canvas[pos:pos+width] = row

    def number(x, y, s, value, color):
        for d in "%03d" % value:
            for name, dx, dy, a, b in (("a",1,0,4,1),("b",5,1,1,4),("c",5,6,1,4),
                                       ("d",1,10,4,1),("e",0,6,1,4),("f",0,1,1,4),
                                       ("g",1,5,4,1)):
                if name in digits[int(d)]:
                    box(x+dx*s, y+dy*s, a*s, b*s, color)
            x += 8*s

    for x in (0,w-32):
        for y in (0,h-32):
            box(x,y,32,32,210)
            box(x+(x==0)*5,y+(y==0)*5,27,27,26)
    for x in range(340,955,60):
        box(x,45,2,286,46)
    for y in range(46,340,47):
        box(320,y,642,2,46)
    number(58,42,6,320,154)
    box(289,40,2,h-80,88)
    box(354,271,284,17,155)
    box(621,108,17,163,155)
    box(621,91,306,17,155)
    for i in range(25):
        box(927+i,72+i,1,55-2*i,205)
    base = bytes(canvas)
    frames = bytearray()
    for i in range(count):
        canvas[:] = base
        number(55,172,9,i,223)
        box(55,302,210,5,67)
        box(55,302,210*(i+1)//count,5,225)
        t = i*717//count
        x = 364+min(t,265)+max(0,t-445)
        y = 279-max(0,min(t-265,180))
        box(x-17,y-17,35,35,26)
        box(x-12,y-12,25,25,235)
        frames.extend(canvas)
        frames.extend(chroma)
    return bytes(frames)


def make(path, count, width, height):
    path.write_bytes(codec("ffmpeg", "-f", "rawvideo", "-pixel_format", "yuv420p",
        "-video_size", f"{width}x{height}", "-framerate", "30", "-i", "pipe:0",
        "-an", "-c:v", "libx264", "-threads", "1", "-profile:v", "baseline",
        "-level:v", "3.1", "-bf", "0", "-preset", "veryfast", "-crf", "17",
        "-x264-params", "aud=1:repeat-headers=1:keyint=30:scenecut=0",
        "-f", "h264", "pipe:1", data=pattern(count, width, height)))


def pack_input(path, out, count):
    data = path.read_bytes()
    offsets = list(re.finditer(b"\0\0\0\1|\0\0\1", data))
    units = [data[m.end():offsets[i+1].start() if i+1 < len(offsets) else len(data)]
             for i, m in enumerate(offsets)]
    sps, pps = (next(u for u in units if u[0] & 31 == k) for k in (7,8))
    config = (b"\1"+sps[1:4]+b"\xff\xe1"+struct.pack(">H", len(sps))+sps+
              b"\1"+struct.pack(">H", len(pps))+pps)
    frames, frame = [], []
    for u in units:
        kind = u[0] & 31
        if kind == 9 and frame:
            frames.append(frame)
            frame = []
        if kind == 7:
            require(u == sps, "varying SPS in input")
        elif kind == 8:
            require(u == pps, "varying PPS in input")
        elif kind != 9:
            frame.append(u)
    if frame:
        frames.append(frame)
    require(len(frames) == count, "unexpected input frame count")
    with out.open("wb") as fp:
        fp.write(struct.pack("<III", count, len(config), 0) + config)
        for frame in frames:
            raw = b"".join(struct.pack(">I",len(u))+u for u in frame)
            require(0 < len(raw) <= 256*1024, "frame larger than ring slot")
            fp.write(struct.pack("<II", len(raw), int(any(u[0]&31==5 for u in frame)))+raw)


def frame_hashes(path, count):
    # Hash decoded pixels, not FFmpeg's container, rate guesses, or PTS metadata.
    stream = json.loads(codec("ffprobe", "-select_streams", "v:0", "-show_entries",
        "stream=codec_name,width,height,has_b_frames", "-of", "json", path))["streams"]
    require(len(stream) == 1 and stream[0]["width"] == 1010 and stream[0]["height"] == 376
            and stream[0]["codec_name"] == "h264" and not stream[0]["has_b_frames"],
            "decoded geometry/codec mismatch")
    raw = codec("ffmpeg", "-xerror", "-i", path, "-map", "0:v:0", "-an",
                "-vsync", "0", "-pix_fmt", "yuv420p", "-f", "framehash",
                "-hash", "sha256", "pipe:1")
    hashes = [line.split(",")[-1].strip() for line in raw.decode().splitlines()
              if line and not line.startswith("#")]
    require(len(hashes) == count and all(re.fullmatch("[a-f0-9]{64}", h) for h in hashes),
            f"{path}: decoded {len(hashes)}/{count}")
    return hashes


def crc(data):
    x = 0xffffffff
    for value in data:
        x ^= value << 24
        for _ in range(8):
            x = ((x << 1) ^ (0x04c11db7 if x & 0x80000000 else 0)) & 0xffffffff
    return x


def transport(path, result):
    data = path.read_bytes()
    require(len(data) == result["queued"] * 1128 and result["queued"] == result["returned"],
            "queue size mismatch")
    last, pts, pcr = {}, [], []
    pat = pmt = key = 0
    discontinuities = []
    timed = bool(result["polls"])
    require(result["polls"] == (89 if timed else 0) and
            result["map_present"] == int(not timed), "heartbeat / baseline")
    for pos in range(0, len(data), 188):
        p = data[pos:pos+188]
        pid = ((p[1]&31)<<8) | p[2]
        start, afc, cc = p[1]&64, (p[3]>>4)&3, p[3]&15
        require(p[0] == 0x47 and not p[1]&0x80 and not p[3]&0xc0 and afc and
                pid in (0,16,17,4096,8191), "TS header/layout error")
        if afc & 1:
            require(cc == (last.get(pid,-1)+1)%16, "TS continuity")
            last[pid] = cc
        offset = 4
        if afc & 2:
            offset += 1+p[4]
            require(offset <= 188, "bad adaptation field")
        if pid == 4096:
            require(afc == 2 and cc == 0 and p[5] & 16 and p[4] == 183, "PCR layout")
            stamp = (int.from_bytes(p[6:10],"big")<<1) | (p[10]>>7)
            require(stamp == 45000+(pos//188)*705//64, "PCR clock drift")
            require(not pcr or 0 < stamp-pcr[-1] <= 3600, "PCR cadence")
            pcr.append(stamp)
        if pid in (0,16):
            require(start and p[offset] == 0, "PSI pointer")
            s = p[offset+1:]
            n = 3 + ((s[1]&15)<<8) + s[2]
            require(n <= len(s) and crc(s[:n])==0, "bad PSI or CRC")
            if pid == 0:
                require(s[0] == 0 and (int.from_bytes(s[10:12],"big") & 8191)==16, "PAT")
                pat += 1
            else:
                require(s[0] == 2 and s[12] == 27 and
                        (int.from_bytes(s[8:10],"big") & 8191)==4096 and
                        (int.from_bytes(s[13:15],"big") & 8191)==17, "PMT")
                pmt += 1
        if pid == 17 and start:
            require(afc == 3 and p[4] >= 1, "missing adaptation")
            if p[5] & 128:
                require(p[5]&64, "predicted frame marked as recovery")
                discontinuities.append(len(pts)+1)
            key += int(bool(p[5] & 64))
            require(p[offset:offset+9]==b"\0\0\1\xe0\0\0\x80\x80\5", "PES header")
            t = p[offset+9:offset+14]
            require(t[0]&0xf1==0x21 and t[2]&1 and t[4]&1, "PTS marker")
            stamp = (((t[0]>>1)&7)<<30) | (t[1]<<22) | ((t[2]>>1)<<15) | (t[3]<<7) | (t[4]>>1)
            # With a running supervisor, the 31st source picture resumes at
            # t=1s rounded up to a transport group, not t=13/30s. Without
            # polls the batch case deliberately joins the two clips.
            expected = 54000 + 3000*len(pts)
            if timed and len(pts) >= 13:
                restart = ((90000*64 + 4229)//4230)*4230//64
                expected = 54000 + restart + 3000*(len(pts)-13)
            require(stamp == expected and pcr and stamp > pcr[-1], "PTS clock")
            pts.append(stamp)
    require(len(pts)==result["frames"] and key == result["keyframes"] and
            pat == pmt == len(pcr) and pat > 0, "incomplete TS")
    require(discontinuities == ([14] if result["source_gap"] else []), "bad recovery point")
    return dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest(), psi_crc=pat+pmt,
                discontinuities=discontinuities,
                pcr=len(pcr), pts=len(pts), pts_step=3000, group_bytes=1128,
                resume_pts=pts[13] if result["source_gap"] else None)
