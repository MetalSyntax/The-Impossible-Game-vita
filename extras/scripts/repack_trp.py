#!/usr/bin/env python3
"""
Rebuild extras/trophy/TIGV00001_00/TROPHY.TRP from extras/trophy/trophies.json
and extras/trophy/icons/TROPnnn.PNG (any size, resized to 240x240).
Keeps the TRP layout of the existing file (platinum icon TROP000, ICON0, TROPCONF),
rewrites TROP.SFM names/details + TROPCONF title/detail and recomputes the SHA-1.
    python3 extras/scripts/repack_trp.py
"""
import hashlib, io, json, re, struct
from html import escape
from PIL import Image

TRP = "extras/trophy/TIGV00001_00/TROPHY.TRP"
cfg = json.load(open("extras/trophy/trophies.json"))

d = open(TRP, "rb").read()
magic, ver, fsize, cnt, esz, flag = struct.unpack(">IIQIII", d[:28])
files = []
for i in range(cnt):
    e = d[0x40 + i * esz: 0x40 + (i + 1) * esz]
    n = e[:32].split(b"\0")[0].decode()
    o, sz, fl = struct.unpack(">QQI", e[32:52])
    files.append([n, d[o:o + sz], fl])

def sub_tag(xml, tag, value):
    return re.sub(r"(<%s>)[^<]*(</%s>)" % (tag, tag), lambda m: m.group(1) + escape(value, quote=False) + m.group(2), xml, count=1)

for f in files:
    if f[0] == "TROP.SFM":
        x = f[1].decode("utf8")
        for idx, t in enumerate(cfg["trophies"]):
            pat = re.compile(r'(<trophy id="%03d"[^>]*>\s*<name>)[^<]*(</name>\s*<detail>)[^<]*(</detail>)' % idx)
            x, c = pat.subn(lambda m: m.group(1) + escape(t["name"], quote=False) + m.group(2) + escape(t["detail"], quote=False) + m.group(3), x)
            assert c == 1, idx
        x = sub_tag(x, "title-name", cfg["title"])
        x = sub_tag(x, "title-detail", cfg["detail"])
        f[1] = x.encode("utf8")
    if f[0] == "ICON0.PNG":
        # trophy-set banner: LiveArea bg0.png as background (uniform "cover" scale, centre crop to 320x176,
        # never stretched) with startup.png on top at its native size, centred.
        bg = Image.open("extras/livearea/bg0.png").convert("RGBA")
        k = max(320 / bg.width, 176 / bg.height)
        bg = bg.resize((max(320, round(bg.width * k)), max(176, round(bg.height * k))), Image.Resampling.LANCZOS)
        l, t = (bg.width - 320) // 2, (bg.height - 176) // 2
        banner = bg.crop((l, t, l + 320, t + 176))
        fg = Image.open("extras/livearea/startup.png").convert("RGBA")
        if fg.width > 320 or fg.height > 176:
            k = min(320 / fg.width, 176 / fg.height)
            fg = fg.resize((round(fg.width * k), round(fg.height * k)), Image.Resampling.LANCZOS)
        banner.alpha_composite(fg, ((320 - fg.width) // 2, (176 - fg.height) // 2))
        b = io.BytesIO(); banner.save(b, "PNG"); f[1] = b.getvalue()
    m = re.fullmatch(r"TROP(\d{3})\.PNG", f[0])
    if m and int(m.group(1)) > 0:
        art = cfg["trophies"][int(m.group(1))].get("art")
        if art:
            im = Image.open(art).convert("RGBA").resize((240, 240), Image.Resampling.LANCZOS)
            b = io.BytesIO(); im.save(b, "PNG"); f[1] = b.getvalue()

off = (0x40 + cnt * esz + 63) // 64 * 64
table = b""; body = b""; cur = off
for n, data, fl in files:
    table += n.encode().ljust(32, b"\0") + struct.pack(">QQI", cur, len(data), fl) + b"\0" * (esz - 52)
    pad = (-len(data)) % 64
    body += data + b"\0" * pad
    cur += len(data) + pad
hdr = (struct.pack(">IIQIII", magic, ver, cur, cnt, esz, flag) + b"\0" * 20).ljust(0x40, b"\0")
blob = bytearray((hdr + table).ljust(off, b"\0") + body)
z = bytearray(blob); z[0x1c:0x30] = b"\0" * 20
blob[0x1c:0x30] = hashlib.sha1(z).digest()
open(TRP, "wb").write(blob)
print("TROPHY.TRP written,", len(blob), "bytes")
