import sys
sys.path.insert(0, "tools")
import save_blueprint as sb
regions = sb.Regions(sb.REGION_DIR)
buckets = {}
for y in range(-60, 200, 10):
    c = 0
    for z in range(-5370, -5272):
        for x in range(214, 312):
            n = regions.get(x, y, z)
            if n and "nagastone" in n:
                c += 1
    if c: buckets[y] = c
print("nagastone by y:", buckets)
