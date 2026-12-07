"""Convert Twilight Forest structure NBT pieces into one ASCII blueprint.

Assembles the lich tower from the real pieces, trimming empty margins and
aligning every piece on the centre of its actual content (not on its bounding
box), which is what makes the stacked result line up.

Usage: python tools/nbt_blueprint.py
"""
import gzip
import os
import struct
import sys

TAG_END, TAG_BYTE, TAG_SHORT, TAG_INT, TAG_LONG = 0, 1, 2, 3, 4
TAG_FLOAT, TAG_DOUBLE, TAG_BYTE_ARRAY, TAG_STRING = 5, 6, 7, 8
TAG_LIST, TAG_COMPOUND, TAG_INT_ARRAY, TAG_LONG_ARRAY = 9, 10, 11, 12


class Reader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def take(self, n):
        b = self.data[self.pos:self.pos + n]
        self.pos += n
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

    def payload(self, tag):
        if tag == TAG_BYTE:
            return self.u1()
        if tag == TAG_SHORT:
            return self.i2()
        if tag == TAG_INT:
            return self.i4()
        if tag == TAG_LONG:
            return self.i8()
        if tag == TAG_FLOAT:
            return self.f4()
        if tag == TAG_DOUBLE:
            return self.f8()
        if tag == TAG_BYTE_ARRAY:
            return list(self.take(self.i4()))
        if tag == TAG_STRING:
            return self.string()
        if tag == TAG_LIST:
            et = self.u1()
            return [self.payload(et) for _ in range(self.i4())]
        if tag == TAG_COMPOUND:
            out = {}
            while True:
                t = self.u1()
                if t == TAG_END:
                    return out
                name = self.string()
                out[name] = self.payload(t)
        if tag == TAG_INT_ARRAY:
            return [self.i4() for _ in range(self.i4())]
        if tag == TAG_LONG_ARRAY:
            return [self.i8() for _ in range(self.i4())]
        raise ValueError("bad tag")


def read_nbt(path):
    with gzip.open(path, "rb") as f:
        data = f.read()
    r = Reader(data)
    if r.u1() != TAG_COMPOUND:
        raise ValueError("root not compound")
    r.string()
    return r.payload(TAG_COMPOUND)


def block_char(name):
    n = name.lower()
    if "air" in n:
        return "A"
    if "glass" in n:
        return "G"
    if "carpet" in n or "wool" in n:
        return "R"
    if "hedge" in n or "leaves" in n:
        return "H"
    if "log" in n or "wood" in n:
        return "L"
    if "planks" in n:
        return "W"
    if "fence" in n or "bars" in n:
        return "F"
    if "mossy" in n or "cracked" in n or "worn" in n:
        return "M"
    if any(k in n for k in ("castle", "stone", "nagastone", "rock", "brick",
                            "pillar", "slab", "stair", "wall", "cobble")):
        return "#"
    if "dirt" in n or "path" in n or "grass" in n:
        return "D"
    return "."


def piece_grid(path):
    root = read_nbt(path)
    sx, sy, sz = root["size"]
    names = [p.get("Name", "minecraft:air") for p in root.get("palette", [])]
    grid = [[["." for _ in range(sx)] for _ in range(sz)] for _ in range(sy)]
    for b in root.get("blocks", []):
        x, y, z = b["pos"]
        st = b.get("state", 0)
        name = names[st] if 0 <= st < len(names) else "minecraft:air"
        if 0 <= x < sx and 0 <= y < sy and 0 <= z < sz:
            grid[y][z][x] = block_char(name)
    return grid


def content_bounds(grid):
    xs, zs = [], []
    for layer in grid:
        for z, row in enumerate(layer):
            for x, ch in enumerate(row):
                if ch != ".":
                    xs.append(x)
                    zs.append(z)
    if not xs:
        return 0, 0, 0, 0
    return min(xs), max(xs), min(zs), max(zs)


def main():
    base = os.environ.get("TF_ROOT", r"D:\MC_MOD\twilightforest-1.21.1\twilightforest-1.21.1")
    d = os.path.join(base, r"src\main\resources\data\twilightforest\structure\lich_tower")

    # foyer goes on the ground: it already contains the pyramidal entrance, so the
    # separate tower_base piece would lift the pyramid off the ground.
    stack = ["tower_foyer.nbt",
             "tower_slice.nbt", "tower_slice.nbt", "tower_slice.nbt",
             "tower_slice.nbt", "tower_slice.nbt", "tower_slice.nbt",
             "tower_boss_room.nbt", "tower_boss_roof.nbt"]

    canvas = {}          # (x, y, z) -> char, absolute coordinates
    y_cursor = 0

    for fn in stack:
        path = os.path.join(d, fn)
        if not os.path.exists(path):
            print("missing", fn)
            continue
        grid = piece_grid(path)
        x0, x1, z0, z1 = content_bounds(grid)
        cx = (x0 + x1) // 2
        cz = (z0 + z1) // 2
        for y, layer in enumerate(grid):
            for z, row in enumerate(layer):
                for x, ch in enumerate(row):
                    if ch == ".":
                        continue
                    canvas[(x - cx, y + y_cursor, z - cz)] = ch
        print("%-24s grid %dx%dx%d, content x %d..%d z %d..%d"
              % (fn, len(grid[0][0]), len(grid), len(grid[0]), x0, x1, z0, z1))
        y_cursor += len(grid)

    xs = [k[0] for k in canvas]
    ys = [k[1] for k in canvas]
    zs = [k[2] for k in canvas]
    minx, maxx = min(xs), max(xs)
    miny, maxy = min(ys), max(ys)
    minz, maxz = min(zs), max(zs)
    w = maxx - minx + 1
    dpt = maxz - minz + 1

    rows = []
    for y in range(miny, maxy + 1):
        for z in range(minz, maxz + 1):
            rows.append("".join(canvas.get((x, y, z), ".") for x in range(minx, maxx + 1)))
        rows.append("==")

    header = ("#pragma once\n\n// Generated by tools/nbt_blueprint.py from the Twilight Forest NBT pieces.\n"
              "// Legend: # stone, M mossy, H hedge, L log, W planks, F fence, A air, D dirt, . skip\n\n"
              "namespace twilightforest::blueprints {\n\n"
              'inline constexpr char const* kLichTowerNbt = R"BP(\n')
    header += "\n".join(rows)
    header += '\n)BP";\n\n} // namespace twilightforest::blueprints\n'

    out = os.path.join(os.getcwd(), r"src\mod\TowerBlueprint.h")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    print("wrote", out, os.path.getsize(out), "bytes, %dx%dx%d" % (w, maxy - miny + 1, dpt))


if __name__ == "__main__":
    sys.exit(main())
