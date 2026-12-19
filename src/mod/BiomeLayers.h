#pragma once

// 暮色森林原版群系分布算法的精确移植。
// 原版使用 vanilla 1.7 的 GenLayer 系统（Area / Zoom / 各类 layer），
// 这里按其字节码逐一翻译成 C++：LCG、mixSeed、RandomContext、java.util.Random、
// 以及 random_biomes / key_biomes / companion_biomes / zoom / stabilize / border /
// seam / smooth / filtered 各层。最终按 QuartPos（4 格）采样。

#include "mod/WorldGen.h"

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace twilightforest::biomelayer {

using BiomeId = int;

// ---------------------------------------------------------------- LCG（原版 LinearCongruentialGenerator）
// 注意：Java 的 long 乘法按 2 补码环绕，C++ 有符号溢出是 UB，这里用无符号保证环绕语义一致。
inline int64_t lcg(int64_t a, int64_t b) {
    uint64_t ua = static_cast<uint64_t>(a);
    ua = ua * (ua * 6364136223846793005ULL + 1442695040888963407ULL);
    ua += static_cast<uint64_t>(b);
    return static_cast<int64_t>(ua);
}

// mixSeed（原版 LazyAreaContext.mixSeed）
inline int64_t mixSeed(int64_t seed, int64_t salt) {
    int64_t i = lcg(salt, salt);
    i = lcg(i, salt);
    i = lcg(i, salt);
    int64_t j = lcg(seed, i);
    j = lcg(j, i);
    return lcg(j, i);
}

// ---------------------------------------------------------------- RandomContext（原版）
struct RandomContext {
    int64_t seed = 0;
    int64_t rval = 0;

    void init(int x, int z) {
        int64_t i = seed;
        i = lcg(i, x);
        i = lcg(i, z);
        i = lcg(i, x);
        i = lcg(i, z);
        rval = i;
    }

    int nextInt(int limit) {
        int64_t const a = rval >> 24;
        int const    r = (int)((a % limit + limit) % limit); // floorMod
        rval = lcg(rval, seed);
        return r;
    }

    BiomeId pick2(BiomeId a, BiomeId b) { return nextInt(2) == 0 ? a : b; }

    BiomeId pick4(BiomeId a, BiomeId b, BiomeId c, BiomeId d) {
        int const i = nextInt(4);
        return i == 0 ? a : (i == 1 ? b : (i == 2 ? c : d));
    }
};

// ---------------------------------------------------------------- java.util.Random（KeyBiomes 用）
struct JavaRandom {
    uint64_t seed = 0;

    explicit JavaRandom(int64_t s) { setSeed(s); }

    void setSeed(int64_t s) { seed = (uint64_t)((s ^ 0x5DEECE66DLL) & ((1LL << 48) - 1)); }

    int next(int bits) {
        seed = (seed * 0x5DEECE66DLL + 0xBLL) & ((1LL << 48) - 1);
        return (int)(seed >> (48 - bits));
    }

    int nextInt(int bound) {
        if (bound <= 0) {
            return 0;
        }
        if ((bound & (bound - 1)) == 0) { // 2 的幂
            return (int)(((int64_t)bound * next(31)) >> 31);
        }
        int bits;
        int val;
        do {
            bits = next(31);
            val  = bits % bound;
        } while (bits - val + (bound - 1) < 0);
        return val;
    }
};

// ---------------------------------------------------------------- Area（带缓存的层）
class Area {
public:
    virtual ~Area() = default;
    virtual BiomeId get(int x, int z) = 0;
};

class MemoArea final : public Area {
    std::function<BiomeId(int, int)> mCompute;
    std::unordered_map<int64_t, BiomeId> mCache;

public:
    explicit MemoArea(std::function<BiomeId(int, int)> compute) : mCompute(std::move(compute)) {}

    BiomeId get(int x, int z) override {
        int64_t const key = (int64_t)(uint32_t)x << 32 | (uint32_t)z;
        auto         it   = mCache.find(key);
        if (it != mCache.end()) {
            return it->second;
        }
        BiomeId const b = mCompute(x, z);
        if (mCache.size() > 262144) {
            mCache.clear();
        }
        mCache[key] = b;
        return b;
    }
};

// ---------------------------------------------------------------- 各层算法

// random_biomes（基础层）
inline BiomeId randomBiomesPixel(int64_t seed, std::vector<BiomeId> const& common, std::vector<BiomeId> const& rare, int rareChance, int x, int z) {
    RandomContext rc{seed};
    rc.init(x, z);
    if (rc.nextInt(rareChance) == 0) {
        return rare[(size_t)rc.nextInt((int)rare.size())];
    }
    return common[(size_t)rc.nextInt((int)common.size())];
}

// key_biomes：用 java.util.Random（世界种子）放置关键群系
inline BiomeId keyBiomesPixel(int64_t worldSeed, std::vector<BiomeId> const& keys, Area& parent, int x, int z) {
    JavaRandom rand(worldSeed + (int64_t)(x & -4) * 25117LL + (int64_t)(z & -4) * 151121LL);
    int const   ox = rand.nextInt(2) + 1;
    int const   oz = rand.nextInt(2) + 1;
    rand.setSeed(worldSeed + (int64_t)(x / 8) * 25117LL + (int64_t)(z / 8) * 151121LL);
    int const offset = rand.nextInt(3);
    if ((x & 3) == ox && (z & 3) == oz) {
        int idx = offset + ((x & 4) == 0 ? ((z & 4) == 0 ? 0 : 1) : ((z & 4) == 0 ? 2 : 3));
        return keys[(size_t)(idx & 3)];
    }
    return parent.get(x, z);
}

// companion_biomes：关键群系旁边的伴生群系（CastleTransformer）
inline BiomeId companionBiomesPixel(
    std::vector<std::pair<BiomeId, BiomeId>> const& companions,
    Area&                                          parent,
    int                                            x,
    int                                            z
) {
    BiomeId const center = parent.get(x, z);
    BiomeId const up     = parent.get(x, z - 1);
    BiomeId const right  = parent.get(x + 1, z);
    BiomeId const down   = parent.get(x, z + 1);
    BiomeId const left   = parent.get(x - 1, z);
    for (auto const& [key, comp] : companions) {
        if (center != key && (right == key || left == key || up == key || down == key)) {
            return comp;
        }
    }
    return center;
}

// zoom（NORMAL / FUZZY）
inline BiomeId zoomPixel(int64_t seed, Area& parent, bool fuzzy, int x, int z) {
    int const px = x >> 1;
    int const pz = z >> 1;
    BiomeId const a = parent.get(px, pz);
    RandomContext rc{seed};
    rc.init((x >> 1) << 1, (z >> 1) << 1);
    int const j = x & 1;
    int const k = z & 1;
    if (j == 0 && k == 0) {
        return a;
    }
    BiomeId const l  = parent.get(px, pz + 1);
    BiomeId const i1 = rc.pick2(a, l);
    if (j == 0 && k == 1) {
        return i1;
    }
    BiomeId const j1 = parent.get(px + 1, pz);
    BiomeId const k1 = rc.pick2(a, j1);
    if (j == 1 && k == 0) {
        return k1;
    }
    BiomeId const l1 = parent.get(px + 1, pz + 1);
    if (fuzzy) {
        return rc.pick4(a, j1, l, l1);
    }
    // NORMAL：modeOrRandom
    if (j1 == l && l == l1) return j1;
    if (a == j1 && a == l) return a;
    if (a == j1 && a == l1) return a;
    if (a == l && a == l1) return a;
    if (a == j1 && l != l1) return a;
    if (a == l && j1 != l1) return a;
    if (a == l1 && j1 != l) return a;
    if (j1 == l && a != l1) return j1;
    if (j1 == l1 && a != l) return j1;
    if (l == l1 && a != j1) return l;
    return rc.pick4(a, j1, l, l1);
}

// stabilize
inline BiomeId stabilizePixel(Area& parent, int x, int z) {
    int const centerX = (x + 1) & -4;
    int const centerZ = (z + 1) & -4;
    if (x <= centerX + 1 && x >= centerX - 1 && z <= centerZ + 1 && z >= centerZ - 1) {
        return parent.get(centerX, centerZ);
    }
    return parent.get(x, z);
}

// border（IThornsTransformer：目标群系 8 邻域内有则换成边界群系）
inline BiomeId borderPixel(BiomeId target, BiomeId borderBiome, Area& parent, int x, int z) {
    BiomeId const center = parent.get(x, z);
    if (center == target) {
        return center;
    }
    // 4 正交 + 4 对角
    bool hit = parent.get(x, z - 1) == target || parent.get(x + 1, z) == target || parent.get(x, z + 1) == target
            || parent.get(x - 1, z) == target || parent.get(x + 1, z - 1) == target || parent.get(x + 1, z + 1) == target
            || parent.get(x - 1, z + 1) == target || parent.get(x - 1, z - 1) == target;
    return hit ? borderBiome : center;
}

// seam（CastleTransformer，切河）
inline BiomeId seamPixel(
    BiomeId                                          stream,
    std::vector<BiomeId> const&                      excludedNeighbors,
    std::vector<std::pair<BiomeId, BiomeId>> const&  excludedIntersections,
    Area&                                            parent,
    int                                              x,
    int                                              z
) {
    auto shouldPartition = [&](BiomeId b1, BiomeId b2) {
        if (b1 == b2) {
            return false;
        }
        for (BiomeId ex : excludedNeighbors) {
            if (b1 == ex || b2 == ex) {
                return false;
            }
        }
        for (auto const& [p1, p2] : excludedIntersections) {
            if ((b1 == p1 && b2 == p2) || (b2 == p1 && b1 == p2)) {
                return false;
            }
        }
        return true;
    };
    BiomeId const mid = parent.get(x, z);
    if (shouldPartition(mid, parent.get(x - 1, z)) || shouldPartition(mid, parent.get(x + 1, z))
        || shouldPartition(mid, parent.get(x, z - 1)) || shouldPartition(mid, parent.get(x, z + 1))) {
        return stream;
    }
    return mid;
}

// smooth（CastleTransformer）
inline BiomeId smoothPixel(int64_t seed, Area& parent, int x, int z) {
    BiomeId const center = parent.get(x, z);
    BiomeId const up     = parent.get(x, z - 1);
    BiomeId const right  = parent.get(x + 1, z);
    BiomeId const down   = parent.get(x, z + 1);
    BiomeId const left   = parent.get(x - 1, z);
    bool const    xMatch = right == left;
    bool const    zMatch = up == down;
    if (xMatch == zMatch) {
        if (xMatch) {
            RandomContext rc{seed};
            rc.init(x, z);
            return rc.nextInt(2) == 0 ? left : up;
        }
        return center;
    }
    return xMatch ? left : up;
}

// filtered（AreaTransformer2）
inline BiomeId filteredPixel(BiomeId keep, Area& fallback, Area& filtered, int x, int z) {
    BiomeId const river = filtered.get(x, z);
    if (river == keep) {
        return river;
    }
    return fallback.get(x, z);
}

} // namespace twilightforest::biomelayer
