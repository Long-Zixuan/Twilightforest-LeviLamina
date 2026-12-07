"""Extract Twilight Forest structures from a Java world save into ASCII blueprints."""
import gzip
import os
import struct
import sys
import zlib

TAG_END, TAG_BYTE, TAG_SHORT, TAG_INT, TAG_LONG = 0, 1, 2, 3, 4
TAG_FLOAT, TAG_DOUBLE, TAG_BYTE_ARRAY, TAG_STRING = 5, 6, 7, 8
TAG_LIST, TAG_COMPOUND, TAG_INT_ARRAY, TAG_LONG_ARRAY = 9, 10, 11, 12

SAVE = r"C:\Users\Long_\AppData\Roaming\.minecraft\versions\1.21.1-NeoForge_21.1.268\saves\新的世界"
REGION_DIR = os.path.join(SAVE, r"dimensions\twilightforest\twilight_forest\region")

# name: (center x, center y, center z, half xz, y from, y to, keep leaves)
TARGETS = {
    "tower": (294, 34, -5060, 32, 25, 105, False),
    "courtyard": (262, 12, -5321, 56, -20, 45, False),
}


class Reader:
    def __init__(self, data):
        self.d = data
        self.p = 0

    def take(self, n):
        b = self.d[self.p:self.p + n]
        self.p += n
        return b

    def u1(self):
        return struct.unpack(">B", self.take(1))[0]

    def i2(self):
        return struct.unpack(">h", self.take(2))[0]

    def i4(self):
        return struct.unpack(">i", self.take(4))[0]

    def i8(self):
        return struct.unpack(">q", self.take(8))[0]

    def f4(self):
        return struct.unpack(">f", self.take(4))[0]

    def f8(self):
        return struct.unpack(">d", self.take(8))[0]

    def string(self):
        n = struct.unpack(">H", self.take(2))[0]
        return self.take(n).decode("utf-8", "replace")

    def payload(self, t):
        if t == TAG_BYTE:
            return self.u1()
        if t == TAG_SHORT:
            return self.i2()
        if t == TAG_INT:
            return self.i4()
        if t == TAG_LONG:
            return self.i8()
        if t == TAG_FLOAT:
            return self.f4()
        if t == TAG_DOUBLE:
            return self.f8()
        if t == TAG_BYTE_ARRAY:
            return list(self.take(self.i4()))
        if t == TAG_STRING:
            return self.string()
        if t == TAG_LIST:
            et = self.u1()
            return [self.payload(et) for _ in range(self.i4())]
        if t == TAG_COMPOUND:
            out = {}
            while True:
                tt = self.u1()
                if tt == TAG_END:
                    return out
                name = self.string()
                out[name] = self.payload(tt)
        if t == TAG_INT_ARRAY:
            return [self.i4() for _ in range(self.i4())]
        if t == TAG_LONG_ARRAY:
            return [self.i8() for _ in range(self.i4())]
        raise ValueError("bad tag")


def read_region_file(path):
    data = open(path, "rb").read()
    loc = data[:4096]
    out = {}
    for i in range(1024):
        off = struct.unpack(">I", b"\x00" + loc[i * 4:i * 4 + 3])[0]
        if off == 0:
            continue
        start = off * 4096
        length = struct.unpack(">I", data[start:start + 4])[0]
        ctype = data[start + 4]
        raw = data[start + 5:start + 4 + length]
        try:
            if ctype == 1:
                raw = gzip.decompress(raw)
            elif ctype == 2:
                raw = zlib.decompress(raw)
            elif ctype == 3:
                pass
            else:
                continue
        except Exception:
            continue
        out[i] = raw
    return out


class Regions:
    def __init__(self, folder):
        self.folder = folder
        self.files = {}
        self.blocks = {}

    def chunk(self, cx, cz):
        key = (cx >> 5, cz >> 5)
        if key not in self.files:
            path = os.path.join(self.folder, "r.%d.%d.mca" % key)
            self.files[key] = read_region_file(path) if os.path.exists(path) else {}
        raw = self.files[key].get((cx & 31) + (cz & 31) * 32)
        if raw is None:
            return None
        r = Reader(raw)
        if r.u1() != TAG_COMPOUND:
            return None
        r.string()
        return r.payload(TAG_COMPOUND)

    def blocks_of(self, cx, cz):
        key = (cx, cz)
        if key in self.blocks:
            return self.blocks[key]
        blocks = {}
        ch = self.chunk(cx, cz)
        if ch is not None:
            for sec in ch.get("sections", []):
                sy = sec.get("Y")
                states = sec.get("block_states") or {}
                palette = states.get("palette") or []
                if not palette:
                    continue
                names = [p.get("Name", "minecraft:air").split("[")[0] for p in palette]
                data = states.get("data")
                if data is None:
                    for ly in range(16):
                        for lz in range(16):
                            for lx in range(16):
                                blocks[(sy, lx, ly, lz)] = names[0]
                    continue
                bits = max(4, (len(palette) - 1).bit_length())
                per = 64 // bits
                mask = (1 << bits) - 1
                for ly in range(16):
                    for lz in range(16):
                        for lx in range(16):
                            idx = (ly * 16 + lz) * 16 + lx
                            li = idx // per
                            if li >= len(data):
                                continue
                            val = (data[li] >> (bits * (idx % per))) & mask
                            if val < len(names):
                                blocks[(sy, lx, ly, lz)] = names[val]
        self.blocks[key] = blocks
        return blocks

    def get(self, x, y, z):
        b = self.blocks_of(x >> 4, z >> 4)
        return b.get((y >> 4, x & 15, y & 15, z & 15))


def char_for(name):
    n = name.lower()
    short = n.split(":")[-1]
    if short == "air":
        return "A"
    if "glass" in n:
        return "G"
    if "carpet" in n or "wool" in n:
        return "R"
    if "hedge" in n or "leaves" in n:
        return "H"
    if "planks" in n:
        return "W"
    if "log" in n or "wood" in n:
        return "L"
    if "fence" in n or "bars" in n or "banister" in n:
        return "F"
    if "mossy" in n or "cracked" in n or "infested" in n:
        return "M"
    if "stairs" in n or "slab" in n or "wall" in n:
        return "#"
    if any(k in n for k in ("stone", "brick", "nagastone", "castle", "pillar",
                            "cobble", "andesite", "bookshelf", "trophy", "spiral")):
        return "#"
    if "dirt" in n or "grass" in n or "path" in n:
        return "D"
    return None


NATURAL = ("grass", "dirt", "gravel", "sand", "water", "lava", "mushroom", "firefly")


def scan(target):
    cx, cy, cz, half, y0, y1, keep_leaves = TARGETS[target]
    regions = Regions(REGION_DIR)
    pts = []
    counts = {}
    for y in range(y0, y1):
        for z in range(cz - half, cz + half + 1):
            for x in range(cx - half, cx + half + 1):
                name = regions.get(x, y, z)
                if not name:
                    continue
                counts[name] = counts.get(name, 0) + 1
                if any(k in name for k in NATURAL):
                    continue
                ch = char_for(name)
                if not ch or ch in ("A", "D"):
                    continue
                if not keep_leaves and ("leaves" in name or "log" in name or "wood" in name):
                    continue
                pts.append((x, y, z, ch))
    return pts, counts


def bbox(pts):
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    zs = [p[2] for p in pts]
    return min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)


def emit(target):
    pts, counts = scan(target)
    if not pts:
        print("no blocks for", target)
        return
    x0, x1, y0, y1, z0, z1 = bbox(pts)
    grid = {(x - x0, y - y0, z - z0): ch for x, y, z, ch in pts}
    w, h, d = x1 - x0 + 1, y1 - y0 + 1, z1 - z0 + 1
    rows = []
    for y in range(h):
        for z in range(d):
            rows.append("".join(grid.get((x, y, z), ".") for x in range(w)))
        rows.append("==")
    name = "kLichTowerSave" if target == "tower" else "kNagaCourtyardSave"
    header = ("#pragma once\n\n// Extracted from the Java save by tools/save_blueprint.py\n"
              "// Legend: # stone, M mossy, H leaves, L log, W planks, F fence, G glass, R carpet, A air, D dirt\n\n"
              "namespace twilightforest::blueprints {\n\n"
              'inline constexpr char const* %s = R"BP(\n' % name)
    header += "\n".join(rows)
    header += '\n)BP";\n\n} // namespace twilightforest::blueprints\n'
    path = os.path.join(os.getcwd(), r"src\mod\SaveBlueprint_%s.h" % target)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    print("wrote %s  %dx%dx%d  %d bytes  (%d blocks)" % (path, w, h, d, os.path.getsize(path), len(pts)))
    for n, c in sorted(counts.items(), key=lambda kv: -kv[1])[:8]:
        print("   %6d %s -> %s" % (c, n, char_for(n)))


if __name__ == "__main__":
    emit(sys.argv[1] if len(sys.argv) > 1 else "tower")
