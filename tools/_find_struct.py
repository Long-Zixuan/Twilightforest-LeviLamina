import sys, os
sys.path.insert(0, "tools")
import save_blueprint as sb

KEY = ("hedge",)
regions = sb.Regions(sb.REGION_DIR)

def count_chunk(cx, cz):
    ch = regions.chunk(cx, cz)
    if ch is None:
        return 0
    hit = 0
    for sec in ch.get("sections", []):
        states = sec.get("block_states") or {}
        palette = states.get("palette") or []
        if not palette:
            continue
        names = [p.get("Name", "").split("[")[0] for p in palette]
        data = states.get("data")
        if data is None:
            if any(k in names[0] for k in KEY):
                hit += 4096
            continue
        bits = max(4, (len(palette) - 1).bit_length())
        per = 64 // bits
        mask = (1 << bits) - 1
        good = [1 if any(k in n for k in KEY) else 0 for n in names]
        for li, word in enumerate(data):
            for i in range(per):
                v = (word >> (bits * i)) & mask
                if v < len(good):
                    hit += good[v]
    return hit

found = []
for fn in sorted(os.listdir(sb.REGION_DIR)):
    if not fn.endswith(".mca"):
        continue
    rx, rz = [int(v) for v in fn[2:-4].split(".")]
    for ccz in range(32):
        for ccx in range(32):
            cx, cz = rx * 32 + ccx, rz * 32 + ccz
            h = count_chunk(cx, cz)
            if h > 100:
                found.append((h, cx, cz))
found.sort(reverse=True)
for h, cx, cz in found[:12]:
    print("chunk %4d %4d  world %6d %6d  hits=%d" % (cx, cz, cx * 16, cz * 16, h))
print("chunks with hits:", len(found))
