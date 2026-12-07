import sys
sys.path.insert(0, "tools")
import save_blueprint as sb

regions = sb.Regions(sb.REGION_DIR)
counts = {}
for y in range(-60, 200):
    for z in range(-5370, -5272):
        for x in range(214, 312):
            n = regions.get(x, y, z)
            if not n or n.endswith(":air"):
                continue
            counts[n] = counts.get(n, 0) + 1
print("distinct blocks:", len(counts))
for n, c in sorted(counts.items(), key=lambda kv: -kv[1])[:15]:
    print("  %7d %s" % (c, n))
