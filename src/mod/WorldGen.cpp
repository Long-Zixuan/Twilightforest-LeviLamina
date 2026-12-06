#include "mod/WorldGen.h"

#include "mod/PortalLogic.h"

#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"

#include <cmath>
#include <cstdint>
#include <unordered_set>
#include <utility>

namespace twilightforest::worldgen {

namespace {

// ---------------------------------------------------------------- 地层高度（与 PortalLogic 保持一致）
constexpr int kBedrockY = -64;
constexpr int kStoneY1  = -63;
constexpr int kStoneY2  = -62;
constexpr int kSurfaceY = -61; // 地表方块
constexpr int kAboveY   = -60; // 地表上一层（草/雪/水面之上的东西）
constexpr int kMaxTreeAttempts = 3;

// ---------------------------------------------------------------- 伪随机
uint64_t hash64(int64_t x, int64_t z, uint64_t seed) {
    uint64_t h = static_cast<uint64_t>(x) * 0x9E3779B97F4A7C15ull
               ^ static_cast<uint64_t>(z) * 0xC2B2AE3D27D4EB4Full ^ seed;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return h;
}

float valueAt(int x, int z) { return static_cast<float>(hash64(x, z, 0x5EED1234ull) & 0xFFFFFFull) / 16777216.0f; }

constexpr float smoothStep(float t) { return t * t * (3.0f - 2.0f * t); }

float noise2(float x, float z) {
    float const fx0 = std::floor(x);
    float const fz0 = std::floor(z);
    int const   x0  = static_cast<int>(fx0);
    int const   z0  = static_cast<int>(fz0);
    float const tx  = smoothStep(x - fx0);
    float const tz  = smoothStep(z - fz0);

    float const v00 = valueAt(x0, z0);
    float const v10 = valueAt(x0 + 1, z0);
    float const v01 = valueAt(x0, z0 + 1);
    float const v11 = valueAt(x0 + 1, z0 + 1);

    float const a = v00 + (v10 - v00) * tx;
    float const b = v01 + (v11 - v01) * tx;
    return a + (b - a) * tz;
}

// 区块内使用的简易随机
struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed) : state(seed) {}

    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    }
    int range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<uint32_t>(hi - lo + 1)); }
    bool chance(int percent) { return static_cast<int>(next() % 100) < percent; }
};

// ---------------------------------------------------------------- 方块表
struct Blocks {
    Block const* bedrock   = nullptr;
    Block const* stone     = nullptr;
    Block const* dirt      = nullptr;
    Block const* grass     = nullptr;
    Block const* water     = nullptr;
    Block const* snow      = nullptr;
    Block const* air       = nullptr;
    Block const* tfLog     = nullptr;
    Block const* tfLeaves  = nullptr;
    Block const* canLog    = nullptr;
    Block const* canLeaves = nullptr;
    Block const* oakLog    = nullptr;
    Block const* oakLeaves = nullptr;
    Block const* spruceLog = nullptr;
    Block const* spruceLv  = nullptr;
    Block const* sugarCane = nullptr;
    Block const* lilyPad   = nullptr;
    Block const* grassTuft = nullptr;
    Block const* dandelion = nullptr;
    Block const* poppy     = nullptr;
    Block const* cornflower = nullptr;
    Block const* azureBluet = nullptr;
    Block const* oxeyeDaisy = nullptr;
};

Blocks loadBlocks() {
    Blocks b;
    b.bedrock    = blockById("minecraft:bedrock");
    b.stone      = blockById("minecraft:stone");
    b.dirt       = blockById("minecraft:dirt");
    b.grass      = blockById("minecraft:grass_block");
    b.water      = blockById("minecraft:water");
    b.snow       = blockById("minecraft:snow_layer");
    b.air        = blockById("minecraft:air");
    b.tfLog      = blockById("twilightforest:twilight_oak_log");
    b.tfLeaves   = blockById("twilightforest:twilight_oak_leaves");
    b.canLog     = blockById("twilightforest:canopy_log");
    b.canLeaves  = blockById("twilightforest:canopy_leaves");
    b.oakLog     = blockById("minecraft:oak_log");
    b.oakLeaves  = blockById("minecraft:oak_leaves");
    b.spruceLog  = blockById("minecraft:spruce_log");
    b.spruceLv   = blockById("minecraft:spruce_leaves");
    b.sugarCane  = blockById("minecraft:reeds");
    if (b.sugarCane == nullptr) { b.sugarCane = blockById("minecraft:sugar_cane"); }
    b.lilyPad    = blockById("minecraft:waterlily");
    if (b.lilyPad == nullptr) { b.lilyPad = blockById("minecraft:lily_pad"); }
    b.grassTuft  = blockById("minecraft:short_grass");
    if (b.grassTuft == nullptr) { b.grassTuft = blockById("minecraft:grass"); }
    b.dandelion  = blockById("minecraft:dandelion");
    b.poppy      = blockById("minecraft:poppy");
    b.cornflower = blockById("minecraft:cornflower");
    b.azureBluet = blockById("minecraft:azure_bluet");
    b.oxeyeDaisy = blockById("minecraft:oxeye_daisy");
    return b;
}

// ---------------------------------------------------------------- 写方块
void put(BlockSource& src, int x, int y, int z, Block const* block) {
    if (block != nullptr) {
        src.setBlockAndRetainCompatibleBlockActor(BlockPos{x, y, z}, *block, 3);
    }
}

void putIfAir(BlockSource& src, int x, int y, int z, Block const* block) {
    if (block != nullptr && src.getBlock(BlockPos{x, y, z}).isAir()) {
        src.setBlockAndRetainCompatibleBlockActor(BlockPos{x, y, z}, *block, 3);
    }
}

bool isAirAt(BlockSource& src, int x, int y, int z) { return src.getBlock(BlockPos{x, y, z}).isAir(); }

// ---------------------------------------------------------------- 树木
// 暮色橡木：1x1 树干、5~8 高，顶部两层圆冠 + 一两个侧枝（TF 的 twilight oak 是这种大橡木）
void buildTwilightOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.tfLog == nullptr || b.tfLeaves == nullptr) {
        return;
    }

    int const height = rng.range(5, 8);

    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.tfLog);
    }

    int const topY = groundY + height;

    // 冠：两层 5x5（削角）+ 顶层 3x3
    for (int dy = -1; dy <= 1; ++dy) {
        int const radius = (dy == 1) ? 1 : 2;
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dz = -radius; dz <= radius; ++dz) {
                if (std::abs(dx) == radius && std::abs(dz) == radius && radius > 1) {
                    continue; // 削角
                }
                putIfAir(src, x + dx, topY + dy, z + dz, b.tfLeaves);
            }
        }
    }

    // 侧枝
    int const branches = rng.range(0, 2);
    for (int i = 0; i < branches; ++i) {
        int const bx = (rng.chance(50) ? 1 : -1);
        int const bz = (rng.chance(50) ? 1 : -1);
        int const by = groundY + rng.range(2, height - 1);

        put(src, x + bx, by, z, b.tfLog);
        putIfAir(src, x + bx, by + 1, z + bz, b.tfLeaves);
        putIfAir(src, x + bx * 2, by + 1, z, b.tfLeaves);
    }
}

// 苍穹木：2x2 树干、9~13 高，顶部一块又宽又扁的冠，底部带"板根"
void buildCanopyTree(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.canLog == nullptr || b.canLeaves == nullptr) {
        return;
    }

    int const height = rng.range(9, 13);

    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.canLog);
        put(src, x + 1, groundY + i, z, b.canLog);
        put(src, x, groundY + i, z + 1, b.canLog);
        put(src, x + 1, groundY + i, z + 1, b.canLog);
    }

    // 板根
    for (int i = 0; i < 4; ++i) {
        int const dx = (i & 1) ? 1 : -1;
        int const dz = (i & 2) ? 1 : -1;
        put(src, x + (dx > 0 ? 1 : 0) + dx, groundY + 1, z + (dz > 0 ? 1 : 0) + dz, b.canLog);
    }

    int const topY = groundY + height;
    int const radius = rng.range(3, 4);

    for (int dy = -1; dy <= 1; ++dy) {
        int const r = (dy == 1) ? radius - 2 : radius;
        if (r <= 0) {
            continue;
        }
        for (int dx = -r; dx <= r + 1; ++dx) {
            for (int dz = -r; dz <= r + 1; ++dz) {
                int const ax = dx < 0 ? -dx : (dx > 1 ? dx - 1 : 0);
                int const az = dz < 0 ? -dz : (dz > 1 ? dz - 1 : 0);
                if (ax * ax + az * az > r * r + 1) {
                    continue;
                }
                putIfAir(src, x + dx, topY + dy, z + dz, b.canLeaves);
            }
        }
    }
}

// 主世界风格的橡木（沼泽用）
void buildOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.oakLog == nullptr || b.oakLeaves == nullptr) {
        return;
    }

    int const height = rng.range(4, 6);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.oakLog);
    }

    int const topY = groundY + height;
    for (int dy = -2; dy <= 1; ++dy) {
        int const r = (dy >= 0) ? 1 : 2;
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                if (std::abs(dx) == r && std::abs(dz) == r && r == 2) {
                    continue;
                }
                putIfAir(src, x + dx, topY + dy, z + dz, b.oakLeaves);
            }
        }
    }
}

// 主世界风格的云杉（雪原用）
void buildSpruce(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.spruceLog == nullptr || b.spruceLv == nullptr) {
        return;
    }

    int const height = rng.range(7, 10);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.spruceLog);
    }

    int const topY = groundY + height;
    int const layers = height - 2;

    for (int i = 0; i <= layers; ++i) {
        int const y = topY - i;
        int const r = (i * 3) / layers; // 顶部窄、底部宽
        if (r > 3) {
            continue;
        }
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                if (std::abs(dx) + std::abs(dz) > r + 1) {
                    continue;
                }
                putIfAir(src, x + dx, y, z + dz, b.spruceLv);
            }
        }
    }
    putIfAir(src, x, topY + 1, z, b.spruceLv);
}

// ---------------------------------------------------------------- 地表装饰
Block const* randomFlower(Blocks const& b, Rng& rng) {
    switch (rng.range(0, 4)) {
    case 0:
        return b.dandelion;
    case 1:
        return b.poppy;
    case 2:
        return b.cornflower;
    case 3:
        return b.azureBluet;
    default:
        return b.oxeyeDaisy;
    }
}

// ---------------------------------------------------------------- 单列地形
void generateColumn(BlockSource& src, Blocks const& b, int x, int z, Biome biome, Rng& rng) {
    put(src, x, kBedrockY, z, b.bedrock);
    put(src, x, kStoneY1, z, b.stone);
    put(src, x, kStoneY2, z, b.stone);

    if (biome == Biome::Swamp) {
        // 水洼：低频噪声挖出来的浅塘
        float const pond = noise2(static_cast<float>(x) / 23.0f + 11.0f, static_cast<float>(z) / 23.0f - 7.0f);
        if (pond > 0.63f) {
            put(src, x, kStoneY2, z, b.dirt);
            put(src, x, kSurfaceY, z, b.water);
            return;
        }
        put(src, x, kSurfaceY, z, b.grass);
        return;
    }

    if (biome == Biome::Snow) {
        put(src, x, kSurfaceY, z, b.grass);
        put(src, x, kAboveY, z, b.snow);
        return;
    }

    put(src, x, kSurfaceY, z, b.grass);
}

// 区块内撒草/花
void decorateGround(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Biome biome, Rng& rng) {
    if (biome == Biome::Snow) {
        return;
    }

    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int i = 0; i < 26; ++i) {
        int const x = baseX + rng.range(0, 15);
        int const z = baseZ + rng.range(0, 15);

        Block const& surface = src.getBlock(BlockPos{x, kSurfaceY, z});
        if (surface.getTypeName() != "minecraft:grass_block" || !isAirAt(src, x, kAboveY, z)) {
            continue;
        }

        if (biome == Biome::Swamp) {
            if (rng.chance(35) && b.sugarCane != nullptr) {
                // 甘蔗只长在水边：检查相邻是不是水
                bool waterNear = false;
                for (int d = 0; d < 4; ++d) {
                    static constexpr int kDx[4] = {0, 0, -1, 1};
                    static constexpr int kDz[4] = {-1, 1, 0, 0};
                    if (src.getBlock(BlockPos{x + kDx[d], kSurfaceY, z + kDz[d]}).getTypeName() == "minecraft:water") {
                        waterNear = true;
                        break;
                    }
                }
                if (waterNear) {
                    put(src, x, kAboveY, z, b.sugarCane);
                    put(src, x, kAboveY + 1, z, b.sugarCane);
                }
            }
            continue;
        }

        if (rng.chance(78)) {
            put(src, x, kAboveY, z, b.grassTuft);
        } else {
            put(src, x, kAboveY, z, randomFlower(b, rng));
        }
    }
}

// 水洼里的睡莲
void decorateWater(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Rng& rng) {
    if (b.lilyPad == nullptr) {
        return;
    }

    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int i = 0; i < 6; ++i) {
        int const x = baseX + rng.range(0, 15);
        int const z = baseZ + rng.range(0, 15);
        if (src.getBlock(BlockPos{x, kSurfaceY, z}).getTypeName() == "minecraft:water"
            && isAirAt(src, x, kAboveY, z)) {
            put(src, x, kAboveY, z, b.lilyPad);
        }
    }
}

// 树：平原 60% 暮色橡木 / 40% 苍穹木；沼泽橡木；雪原云杉
void decorateTrees(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Biome biome, Rng& rng) {
    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int attempt = 0; attempt < kMaxTreeAttempts; ++attempt) {
        if (!rng.chance(biome == Biome::Plains ? 70 : 45)) {
            continue;
        }

        int const x = baseX + rng.range(2, 13);
        int const z = baseZ + rng.range(2, 13);

        if (src.getBlock(BlockPos{x, kSurfaceY, z}).getTypeName() != "minecraft:grass_block") {
            continue;
        }
        if (!isAirAt(src, x, kAboveY, z)) {
            continue;
        }

        switch (biome) {
        case Biome::Plains:
            if (rng.chance(60)) {
                buildTwilightOak(src, b, x, kSurfaceY, z, rng);
            } else {
                buildCanopyTree(src, b, x, kSurfaceY, z, rng);
            }
            break;
        case Biome::Swamp:
            buildOak(src, b, x, kSurfaceY, z, rng);
            break;
        case Biome::Snow:
            buildSpruce(src, b, x, kSurfaceY, z, rng);
            break;
        }
    }
}

// ---------------------------------------------------------------- 已生成区块簿记
std::unordered_set<uint64_t>& generatedChunks() {
    static std::unordered_set<uint64_t> chunks;
    return chunks;
}

uint64_t chunkKey(int chunkX, int chunkZ) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(chunkX)) << 32) | static_cast<uint32_t>(chunkZ);
}

} // namespace

// ---------------------------------------------------------------- 公开接口
Biome biomeAt(int blockX, int blockZ) {
    float const n = noise2(static_cast<float>(blockX) / 140.0f, static_cast<float>(blockZ) / 140.0f) * 0.7f
                  + noise2(static_cast<float>(blockX) / 52.0f + 31.0f, static_cast<float>(blockZ) / 52.0f + 17.0f) * 0.3f;

    if (n < 0.38f) {
        return Biome::Swamp;
    }
    if (n > 0.64f) {
        return Biome::Snow;
    }
    return Biome::Plains;
}

bool hasTerrain(Dimension& dim, int chunkX, int chunkZ) {
    auto& src = dim.getBlockSourceFromMainChunkSource();
    return !src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir();
}

void ensureChunk(Dimension& dim, int chunkX, int chunkZ) {
    auto& done = generatedChunks();
    uint64_t const key = chunkKey(chunkX, chunkZ);
    if (done.contains(key)) {
        return;
    }

    auto& src = dim.getBlockSourceFromMainChunkSource();

    // 先把区块拉起来，否则 setBlock 会静默失败
    if (src.getChunkAt(BlockPos{chunkX * 16, kBedrockY, chunkZ * 16}) == nullptr) {
        return;
    }

    // 跨存档防重复：已经有基岩就只做装饰补全（不再铺地层）
    bool const already = !src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir();

    Blocks const b = loadBlocks();
    Rng          rng(hash64(chunkX, chunkZ, 0xA5A5A5A5ull));

    for (int lx = 0; lx < 16; ++lx) {
        for (int lz = 0; lz < 16; ++lz) {
            int const x = chunkX * 16 + lx;
            int const z = chunkZ * 16 + lz;
            Biome const biome = biomeAt(x, z);

            if (!already) {
                generateColumn(src, b, x, z, biome, rng);
            }
        }
    }

    // 装饰用的是区块级随机，跟列随机分开，保证重复执行也不会错位
    Rng decorRng(hash64(chunkX, chunkZ, 0x1234ABCDull));

    Biome const centerBiome = biomeAt(chunkX * 16 + 8, chunkZ * 16 + 8);
    // 先种树，再铺地面装饰（装饰会检查上方是不是空气，顺序反了树会被草挡住）
    decorateTrees(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateGround(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateWater(src, b, chunkX, chunkZ, decorRng);

    // 只有真的写进去了才算完成，否则下一个 tick 继续重试
    if (!src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir()) {
        done.insert(key);
    }
}

void ensureAround(Dimension& dim, BlockPos const& center, int budget) {
    int const cx = center.x >> 4;
    int const cz = center.z >> 4;

    int generated = 0;
    for (int radius = 0; radius <= 2 && generated < budget; ++radius) {
        for (int dx = -radius; dx <= radius && generated < budget; ++dx) {
            for (int dz = -radius; dz <= radius && generated < budget; ++dz) {
                if (radius > 0 && std::abs(dx) != radius && std::abs(dz) != radius) {
                    continue;
                }
                uint64_t const key = chunkKey(cx + dx, cz + dz);
                if (generatedChunks().contains(key)) {
                    continue;
                }
                ensureChunk(dim, cx + dx, cz + dz);
                ++generated;
            }
        }
    }
}

} // namespace twilightforest::worldgen
