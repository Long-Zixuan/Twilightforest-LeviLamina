import sys
sys.path.insert(0, "tools")
import save_blueprint as sb
print("TARGETS:", sb.TARGETS["courtyard"])
pts, counts = sb.scan("courtyard")
print("pts:", len(pts), "distinct:", len(counts))
names = [n for n in counts if "nagastone" in n]
print("nagastone names:", names[:5])
print("char:", sb.char_for("twilightforest:etched_nagastone"))
print("top:", sorted(counts.items(), key=lambda kv: -kv[1])[:5])
