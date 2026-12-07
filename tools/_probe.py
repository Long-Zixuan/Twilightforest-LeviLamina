import sys
sys.path.insert(0, "tools")
import save_blueprint as sb

regions = sb.Regions(sb.REGION_DIR)
counts = {}
bbox = [99999, -99999, 99999, -99999, 99999, -99999]
hits = 0
for y in range(20, 60):
    for z in range(-5400, -5240):
        for x in range(200, 330):
            n = regions.get(x, y, z)
            if not n or n.endswith(":air"):
                continue
            counts[n] = counts.get(n, 0) + 1
            hits += 1
            bbox[0] = min(bbox[0], x); bbox[1] = max(bbox[1], x)
            bbox[2] = min(bbox[2], y); bbox[3] = max(bbox[3], y)
            bbox[4] = min(bbox[4], z); bbox[5] = max(bbox[5], z)
print("non-air blocks:", hits, "bbox:", bbox)
for n, c in sorted(counts.items(), key=lambda kv: -kv[1])[:15]:
    print("  %7d %s -> %s" % (c, n, sb.char_for(n)))
