#include "mod/WorldGen.h"

#include "mod/Blueprints.h"
#include "mod/BossAI.h"
#include "mod/TwilightForest.h"
#include "mod/TowerBlueprint.h"
#include "mod/TowerBlueprintB.h"
#include "mod/SaveBlueprint_tower.h"
#include "mod/SaveBlueprint_courtyard.h"
#include "mod/PortalLogic.h"

#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"

#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/world/actor/ActorDefinitionIdentifier.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorFactory.h"
#include "mc/world/level/DimensionManager.h"
#include "mc/world/level/Level.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace twilightforest::worldgen {

namespace {

constexpr int kBedrockY    = -64;
constexpr int kSeaLevel    = -55; // 统一水平面：湖泊水面永远在这一层
constexpr int kMaxSurface  = -41; // 山丘上限
constexpr int kDirtLayers  = 3;   // 草方块下面固定 3 层泥土
constexpr int kLegacyFlatY = -61; // 旧版生成器的地表高度（用于识别并翻新老地形）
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

struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed) : state(seed) {}

    uint32_t next() {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(state >> 33);
    }
    int  range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<uint32_t>(hi - lo + 1)); }
    bool chance(int percent) { return static_cast<int>(next() % 100) < percent; }
};

// ---------------------------------------------------------------- 方块表
struct Blocks {
    Block const* bedrock    = nullptr;
    Block const* stone      = nullptr;
    Block const* dirt       = nullptr;
    Block const* grass      = nullptr;
    Block const* water      = nullptr;
    Block const* snow       = nullptr;
    Block const* ice        = nullptr;
    Block const* air        = nullptr;
    Block const* tfLog      = nullptr;
    Block const* tfLeaves   = nullptr;
    Block const* canLog     = nullptr;
    Block const* canLeaves  = nullptr;
    Block const* oakLog     = nullptr;
    Block const* oakLeaves  = nullptr;
    Block const* spruceLog  = nullptr;
    Block const* spruceLv   = nullptr;
    Block const* sugarCane  = nullptr;
    Block const* lilyPad    = nullptr;
    Block const* grassTuft  = nullptr;
    Block const* dandelion  = nullptr;
    Block const* poppy      = nullptr;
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
    b.ice        = blockById("minecraft:ice");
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

void put(BlockSource& src, int x, int y, int z, Block const* block) {
    if (block == nullptr) {
        return;
    }
    BlockPos const pos{x, y, z};
    Block const&  current = src.getBlock(pos);
    if (&current == block) {
        return; // same block state already there, skip the write
    }
    if (block->isAir() && current.isAir()) {
        return;
    }
    src.setBlockAndRetainCompatibleBlockActor(pos, *block, 3);
}
void putIfAir(BlockSource& src, int x, int y, int z, Block const* block) {
    if (block != nullptr && src.getBlock(BlockPos{x, y, z}).isAir()) {
        src.setBlockAndRetainCompatibleBlockActor(BlockPos{x, y, z}, *block, 3);
    }
}

// 前向声明：建筑时要把所在范围压平
void flattenArea(BlockSource& src, int cx, int cz, int radius, int groundY, int above, int below);
void addCourtyardDetails(BlockSource& src, Blocks const& b, int cx, int cz, int groundY);
void addTowerDetails(BlockSource& src, Blocks const& b, int cx, int cz, int groundY, int H);

// ---------------------------------------------------------------- 高度场
float heightNoise(int x, int z) {
    float const h = noise2(static_cast<float>(x) / 110.0f + 13.0f, static_cast<float>(z) / 110.0f - 7.0f);
    float const d = noise2(static_cast<float>(x) / 34.0f - 21.0f, static_cast<float>(z) / 34.0f + 5.0f);
    return h * 0.78f + d * 0.22f;
}

// 统一水平面 + 10 层厚的地层：
//   水面（有水的列）固定在 kSeaLevel
//   陆地高度 = kSeaLevel + hill，hill 由噪声给（平原 0~12、雪原 0~14、沼泽 -3~+1）
//   每一列从下往上：基岩 1 层、石头若干、泥土 3 层、草 1 层
// ---------------------------------------------------------------- 河流
// 河道宽度按"格"算：|noise-0.5| * 170 ≈ 到河心的格距。
//   0 ~ 2.5 格   ：河床（水面下 2 格）
//   2.5 ~ 3.5 格 ：浅滩（水面下 1 格）
//   3.5 ~ 18 格  ：河岸缓坡，用 smoothstep 从海平面爬到自然地形高度
// 这样水面宽度固定 ~7 格，河岸有 14 格左右的过渡，不会出现陡壁。
constexpr float kRiverHalfWater = 2.5f;
constexpr float kRiverHalfShore = 3.5f;
constexpr float kRiverHalfBank  = 18.0f;

float riverDistance(int x, int z) {
    float const n = noise2(static_cast<float>(x) / 170.0f + 41.0f, static_cast<float>(z) / 170.0f - 23.0f);
    return std::fabs(n - 0.5f) * 170.0f;
}

int surfaceYFor(int x, int z) {
    Biome const b = biomeAt(x, z);
    float const t = heightNoise(x, z);
    float const u = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);

    int hill = 0;
    switch (b) {
    case Biome::Plains:
        hill = static_cast<int>(std::lround(u * 12.0f));
        break;
    case Biome::Snow:
        hill = static_cast<int>(std::lround(u * 14.0f));
        break;
    case Biome::Swamp:
        hill = static_cast<int>(std::lround((u - 0.55f) * 6.0f));
        break;
    }

    int natural = kSeaLevel + hill;
    if (natural > kMaxSurface) {
        natural = kMaxSurface;
    }

    float const d = riverDistance(x, z);

    int y = natural;
    if (d <= kRiverHalfWater) {
        y = kSeaLevel - 2;
    } else if (d <= kRiverHalfShore) {
        y = kSeaLevel - 1;
    } else if (d < kRiverHalfBank) {
        float s = (d - kRiverHalfShore) / (kRiverHalfBank - kRiverHalfShore);
        s       = s * s * (3.0f - 2.0f * s); // smoothstep，河岸缓坡
        y       = kSeaLevel + static_cast<int>(std::lround(s * static_cast<float>(natural - kSeaLevel)));
    }

    if (y < kSeaLevel - 3) {
        y = kSeaLevel - 3;
    }
    return y;
}
// ---------------------------------------------------------------- 树木
void buildTwilightOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.tfLog == nullptr || b.tfLeaves == nullptr) {
        return;
    }

    int const height = rng.range(5, 8);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.tfLog);
    }

    int const topY = groundY + height;
    for (int dy = -1; dy <= 1; ++dy) {
        int const radius = (dy == 1) ? 1 : 2;
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dz = -radius; dz <= radius; ++dz) {
                if (std::abs(dx) == radius && std::abs(dz) == radius && radius > 1) {
                    continue;
                }
                putIfAir(src, x + dx, topY + dy, z + dz, b.tfLeaves);
            }
        }
    }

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

    for (int i = 0; i < 4; ++i) {
        int const dx = (i & 1) ? 1 : -1;
        int const dz = (i & 2) ? 1 : -1;
        put(src, x + (dx > 0 ? 1 : 0) + dx, groundY + 1, z + (dz > 0 ? 1 : 0) + dz, b.canLog);
    }

    int const topY   = groundY + height;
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

void buildSpruce(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.spruceLog == nullptr || b.spruceLv == nullptr) {
        return;
    }

    int const height = rng.range(7, 11);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.spruceLog);
    }

    int const topY   = groundY + height;
    int const layers = height - 2;

    for (int i = 0; i <= layers; ++i) {
        int const y = topY - i;
        int const r = (i * 3) / layers;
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
// 从下往上：基岩 1 层 → 石头若干 → 泥土 3 层 → 草 1 层；
// 地表低于水面（kSeaLevel）的列灌水到统一水面。
void generateColumn(BlockSource& src, Blocks const& b, int x, int z, Biome biome) {
    int const h         = surfaceYFor(x, z);
    int const dirtStart = h - kDirtLayers;

    put(src, x, kBedrockY, z, b.bedrock);

    for (int y = kBedrockY + 1; y < dirtStart; ++y) {
        put(src, x, y, z, b.stone);
    }
    for (int y = dirtStart; y < h; ++y) {
        put(src, x, y, z, b.dirt);
    }

    if (h < kSeaLevel) {
        put(src, x, h, z, b.dirt); // 水下用泥土当河床
        bool const freeze = (biome == Biome::Snow) && (b.ice != nullptr);
        for (int y = h + 1; y <= kSeaLevel; ++y) {
            if (freeze && y == kSeaLevel) {
                put(src, x, y, z, b.ice); // 雪原的水面结冰
            } else {
                put(src, x, y, z, b.water);
            }
        }
        return;
    }

    put(src, x, h, z, b.grass);
    if (biome == Biome::Snow) {
        put(src, x, h + 1, z, b.snow);
    }
}

void decorateGround(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Biome biome, Rng& rng) {
    if (biome == Biome::Snow) {
        return;
    }

    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int i = 0; i < 26; ++i) {
        int const x = baseX + rng.range(0, 15);
        int const z = baseZ + rng.range(0, 15);
        int const h = surfaceYFor(x, z);

        if (src.getBlock(BlockPos{x, h, z}).getTypeName() != "minecraft:grass_block") {
            continue;
        }
        if (!src.getBlock(BlockPos{x, h + 1, z}).isAir()) {
            continue;
        }

        if (biome == Biome::Swamp) {
            if (rng.chance(35) && b.sugarCane != nullptr) {
                bool waterNear = false;
                for (int d = 0; d < 4; ++d) {
                    static constexpr int kDx[4] = {0, 0, -1, 1};
                    static constexpr int kDz[4] = {-1, 1, 0, 0};
                    if (src.getBlock(BlockPos{x + kDx[d], kSeaLevel, z + kDz[d]}).getTypeName() == "minecraft:water") {
                        waterNear = true;
                        break;
                    }
                }
                if (waterNear) {
                    put(src, x, h + 1, z, b.sugarCane);
                    put(src, x, h + 2, z, b.sugarCane);
                }
            }
            continue;
        }

        if (rng.chance(78)) {
            put(src, x, h + 1, z, b.grassTuft);
        } else {
            put(src, x, h + 1, z, randomFlower(b, rng));
        }
    }
}

void decorateWater(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Rng& rng) {
    if (b.lilyPad == nullptr) {
        return;
    }

    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int i = 0; i < 6; ++i) {
        int const x = baseX + rng.range(0, 15);
        int const z = baseZ + rng.range(0, 15);
        if (src.getBlock(BlockPos{x, kSeaLevel, z}).getTypeName() == "minecraft:water"
            && src.getBlock(BlockPos{x, kSeaLevel + 1, z}).isAir()) {
            put(src, x, kSeaLevel + 1, z, b.lilyPad);
        }
    }
}

void decorateTrees(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Biome biome, Rng& rng) {
    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int attempt = 0; attempt < kMaxTreeAttempts; ++attempt) {
        if (!rng.chance(biome == Biome::Plains ? 70 : (biome == Biome::Snow ? 85 : 45))) {
            continue;
        }

        int const x = baseX + rng.range(2, 13);
        int const z = baseZ + rng.range(2, 13);
        int const h = surfaceYFor(x, z);

        if (src.getBlock(BlockPos{x, h, z}).getTypeName() != "minecraft:grass_block") {
            continue;
        }

        Block const& above     = src.getBlock(BlockPos{x, h + 1, z});
        bool const   snowAbove = above.getTypeName() == "minecraft:snow_layer";
        if (!above.isAir() && !snowAbove) {
            continue;
        }
        if (snowAbove) {
            put(src, x, h + 1, z, b.air);
        }

        switch (biome) {
        case Biome::Plains:
            if (rng.chance(60)) {
                buildTwilightOak(src, b, x, h, z, rng);
            } else {
                buildCanopyTree(src, b, x, h, z, rng);
            }
            break;
        case Biome::Swamp:
            buildOak(src, b, x, h, z, rng);
            break;
        case Biome::Snow:
            buildSpruce(src, b, x, h, z, rng);
            break;
        }
    }
}

std::unordered_set<uint64_t>& generatedChunks() {
    static std::unordered_set<uint64_t> chunks;
    return chunks;
}

uint64_t chunkKey(int chunkX, int chunkZ) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(chunkX)) << 32) | static_cast<uint32_t>(chunkZ);
}

// ---------------------------------------------------------------- 地标建筑（娜迦庭院 / 巫妖塔）
struct PendingBossSpawn {
    DimensionType dimensionType{};
    int         x = 0;
    int         y = 0;
    int         z = 0;
    bool        lich = false;
    int         attempts = 0;
};

std::vector<PendingBossSpawn> gPendingBossSpawns;

void spawnBoss(Dimension& dim, BlockSource& src, int x, int y, int z, std::string_view id) {
    // During chunk generation entities added to the level are dropped, so queue
    // the spawn and let flushPendingBossSpawns() do it on a level tick.
    PendingBossSpawn request{};
    request.dimensionType = src.getDimension().getDimensionId();
    request.x           = x;
    request.y           = y;
    request.z           = z;
    request.lich        = id == "twilightforest:lich";
    gPendingBossSpawns.push_back(request);

    (void)dim;
    (void)src;
}

// 娜迦庭院：33x33 石砖地面 + 三格高树篱围墙（四面留门）+ 中心台座
int placeBlueprint(BlockSource& src, Blocks const& b, int cx, int cz, int groundY, std::string_view text) {
    Block const* stone = blockById("minecraft:stone_bricks");
    Block const* mossy = blockById("minecraft:mossy_stone_bricks");
    Block const* hedge = blockById("twilightforest:canopy_leaves");
    Block const* log   = blockById("twilightforest:twilight_oak_log");
    Block const* air   = b.air;

    std::vector<std::string> layerRows;
    int                      layerIndex = 0;
    int                      spawnLayer = -1;
    char                     prevCentre = '#';

    auto flushLayer = [&]() {
        if (layerRows.empty()) {
            return;
        }
        int const d = static_cast<int>(layerRows.size());
        int const w = static_cast<int>(layerRows[0].size());

        char const centre = layerRows[d / 2][w / 2];
        if (centre == 'A' && prevCentre != 'A' && prevCentre != '.') {
            spawnLayer = layerIndex;
        }
        prevCentre = centre;
        for (int z = 0; z < d; ++z) {
            std::string const& row = layerRows[z];
            for (int x = 0; x < w && x < static_cast<int>(row.size()); ++x) {
                char const ch = row[x];
                Block const* blk = nullptr;
                switch (ch) {
                case '#':
                    blk = stone;
                    break;
                case 'M':
                    blk = mossy;
                    break;
                case 'H':
                    blk = hedge;
                    break;
                case 'L':
                    blk = log;
                    break;
                case 'A':
                    blk = air;
                    break;
                case 'G':
                    blk = blockById("minecraft:glass");
                    break;
                case 'R':
                    blk = blockById("minecraft:red_wool");
                    break;
                case 'W':
                    blk = blockById("twilightforest:twilight_oak_planks");
                    break;
                case 'F':
                    blk = blockById("minecraft:oak_fence");
                    break;
                case 'D':
                    blk = blockById("minecraft:dirt");
                    break;
                default:
                    continue;
                }
                if (blk == nullptr) {
                    continue;
                }
                put(src, cx + x - w / 2, groundY + layerIndex, cz + z - d / 2, blk);
            }
        }
        layerRows.clear();
        ++layerIndex;
    };

    std::string line;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            if (line == "==") {
                flushLayer();
            } else if (!line.empty()) {
                layerRows.push_back(line);
            }
            line.clear();
        } else if (text[i] != '\r') {
            line.push_back(text[i]);
        }
    }
    flushLayer();
    return spawnLayer;
}

void buildNagaCourtyard(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    // exact copy of the naga courtyard from the Java save (113x13x113)
    flattenArea(src, cx, cz, 54, groundY, 6, 10);
    int const spawnY = placeBlueprint(src, b, cx, cz, groundY - 5, blueprints::kNagaCourtyardSave);
    spawnBoss(dim, src, cx, (spawnY >= 0 ? groundY - 5 + spawnY : groundY + 1), cz, "twilightforest:naga");
}
void buildLichTower(Dimension& dim, BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    // exact copy of the tower from the Java save (62x76x62), stamped as a fixed blueprint
    flattenArea(src, cx, cz, 20, groundY, 4, 8);
    int const spawnY = placeBlueprint(src, b, cx, cz, groundY - 9, blueprints::kLichTowerSave);
    spawnBoss(dim, src, cx, (spawnY >= 0 ? groundY - 9 + spawnY : groundY + 60), cz, "twilightforest:lich");
}

constexpr int kCellChunks = 16;
bool structureIsTower(int cellX, int cellZ) { return (hash64(cellX, cellZ, 0x51ull) & 1ull) == 1ull; }

// 128-block cell index (floor division), shared by generation and /tffind
int cellIndexOf(int blockCoord) { return blockCoord >= 0 ? blockCoord / 256 : -((-blockCoord + 255) / 256); }

// 把建筑范围压平：上方挖空、下方填土，避免山地把建筑埋掉
void flattenArea(BlockSource& src, int cx, int cz, int radius, int groundY, int above, int below) {
    Block const* dirt = blockById("minecraft:dirt");
    Block const* air  = blockById("minecraft:air");
    if (!dirt || !air) {
        return;
    }

    for (int dx = -radius; dx <= radius; ++dx) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dy = 1; dy <= above; ++dy) {
                put(src, cx + dx, groundY + dy, cz + dz, air);
            }
            for (int dy = 1; dy <= below; ++dy) {
                put(src, cx + dx, groundY - dy, cz + dz, dirt);
            }
        }
    }
}

void addCourtyardDetails(BlockSource& src, Blocks const& b, int cx, int cz, int groundY) {
    Block const* brick = blockById("minecraft:stone_bricks");
    Block const* mossy = blockById("minecraft:mossy_stone_bricks");
    Block const* hedge = blockById("twilightforest:canopy_leaves");
    if (!brick || !mossy || !hedge) {
        return;
    }

    constexpr int R = 16;

    // four corner towers
    int const corners[4][2] = {{-R, -R}, {R, -R}, {-R, R}, {R, R}};
    for (auto const& c : corners) {
        for (int dx = -2; dx <= 2; ++dx) {
            for (int dz = -2; dz <= 2; ++dz) {
                bool const edge = (std::abs(dx) == 2 || std::abs(dz) == 2);
                if (!edge) {
                    continue;
                }
                for (int dy = 1; dy <= 6; ++dy) {
                    put(src, cx + c[0] + dx, groundY + dy, cz + c[1] + dz, (dy == 6 ? mossy : brick));
                }
            }
        }
    }

    // cross paths
    for (int i = -R + 1; i <= R - 1; ++i) {
        put(src, cx + i, groundY, cz, mossy);
        put(src, cx, groundY, cz + i, mossy);
    }

    // four inner pillars
    int const px[4] = {-8, 8, -8, 8};
    int const pz[4] = {-8, -8, 8, 8};
    for (int i = 0; i < 4; ++i) {
        for (int dy = 1; dy <= 4; ++dy) {
            put(src, cx + px[i], groundY + dy, cz + pz[i], brick);
        }
    }
}

void addTowerDetails(BlockSource& src, Blocks const& b, int cx, int cz, int groundY, int H) {
    Block const* brick = blockById("minecraft:stone_bricks");
    Block const* hedge = blockById("twilightforest:canopy_leaves");
    Block const* air   = b.air;
    if (!brick || !hedge || !air) {
        return;
    }

    constexpr int R = 6;

    // windows on every floor, on all four sides
    for (int dy = 3; dy <= H; dy += 5) {
        for (int d = -1; d <= 1; ++d) {
            put(src, cx + d, groundY + dy, cz - R, air);
            put(src, cx + d, groundY + dy, cz + R, air);
            put(src, cx - R, groundY + dy, cz + d, air);
            put(src, cx + R, groundY + dy, cz + d, air);
        }
    }

    // pyramid roof
    for (int layer = 1; layer <= 3; ++layer) {
        int const r = R - layer;
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                put(src, cx + dx, groundY + H + 1 + layer, cz + dz, brick);
            }
        }
    }

    // hedge yard fence with a gate on the south side
    constexpr int Y = 10;
    for (int dx = -Y; dx <= Y; ++dx) {
        for (int dz = -Y; dz <= Y; ++dz) {
            bool const edge = (std::abs(dx) == Y || std::abs(dz) == Y);
            if (!edge) {
                continue;
            }
            if (dz == Y && std::abs(dx) <= 1) {
                continue;
            }
            for (int dy = 1; dy <= 2; ++dy) {
                put(src, cx + dx, groundY + dy, cz + dz, hedge);
            }
        }
    }
}

void maybeBuildStructure(Dimension& dim, BlockSource& src, Blocks const& b, int chunkX, int chunkZ) {
    if (((chunkX % kCellChunks) + kCellChunks) % kCellChunks != kCellChunks / 2
        || ((chunkZ % kCellChunks) + kCellChunks) % kCellChunks != kCellChunks / 2) {
        return;
    }

    int const x = chunkX * 16 + 8;
    int const z = chunkZ * 16 + 8;

    // 中心或周围一圈任意一处是森林就算数（避免正好压在群系边界上）
    bool forest = biomeAt(x, z) == Biome::Plains;
    for (int dx = -16; dx <= 16 && !forest; dx += 16) {
        for (int dz = -16; dz <= 16 && !forest; dz += 16) {
            forest = biomeAt(x + dx, z + dz) == Biome::Plains;
        }
    }
    if (!forest) {
        return;
    }

    int const groundY = surfaceYFor(x, z);
    int const cellX = cellIndexOf(x);
    int const cellZ = cellIndexOf(z);

    bool const tower = structureIsTower(cellX, cellZ);
    TwilightForest::getInstance().getSelf().getLogger().info(
        "landmark cell {} {} -> {} at {} {} y {}",
        cellX,
        cellZ,
        tower ? "lich tower" : "naga courtyard",
        x,
        z,
        groundY
    );
    if (tower) {
        buildLichTower(dim, src, b, x, z, groundY);
    } else {
        buildNagaCourtyard(dim, src, b, x, z, groundY);
    }
}

} // namespace

// ---------------------------------------------------------------- 公开接口
Biome biomeAt(int blockX, int blockZ) {
    // 单频大格 + 一点细节：格宽 ~230 格，保证每个群系都是成片的大区域
    float const base   = noise2(static_cast<float>(blockX) / 230.0f + 7.0f, static_cast<float>(blockZ) / 230.0f - 3.0f);
    float const detail = noise2(static_cast<float>(blockX) / 57.0f - 19.0f, static_cast<float>(blockZ) / 57.0f + 11.0f);
    float const n      = base * 0.88f + detail * 0.12f;

    if (n < 0.30f) {
        return Biome::Swamp;
    }
    if (n > 0.66f) {
        return Biome::Snow;
    }
    return Biome::Plains;
}

int surfaceY(int blockX, int blockZ) { return surfaceYFor(blockX, blockZ); }

bool hasTerrain(Dimension& dim, int chunkX, int chunkZ) {
    auto& src = dim.getBlockSourceFromMainChunkSource();
    return !src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir();
}

void ensureChunk(Dimension& dim, int chunkX, int chunkZ) {
    auto&          done = generatedChunks();
    uint64_t const key  = chunkKey(chunkX, chunkZ);
    if (done.contains(key)) {
        return;
    }

    auto& src = dim.getBlockSourceFromMainChunkSource();

    if (src.getChunkAt(BlockPos{chunkX * 16, kBedrockY, chunkZ * 16}) == nullptr) {
        return;
    }

    // 只要已经有基岩就认为这块地生成过：绝不清空、绝不覆盖，
    // 保证玩家在暮色次元里的建筑不会被“地形升级”拆掉。
    bool const already = !src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir();

    Blocks const b = loadBlocks();

    if (!already) {
        for (int lx = 0; lx < 16; ++lx) {
            for (int lz = 0; lz < 16; ++lz) {
                int const x = chunkX * 16 + lx;
                int const z = chunkZ * 16 + lz;
                generateColumn(src, b, x, z, biomeAt(x, z));
            }
        }
    }

    Rng decorRng(hash64(chunkX, chunkZ, 0x1234ABCDull));

    Biome const centerBiome = biomeAt(chunkX * 16 + 8, chunkZ * 16 + 8);
    decorateTrees(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateGround(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateWater(src, b, chunkX, chunkZ, decorRng);

    // landmark structures (naga courtyard / lich tower), forest biome only
    maybeBuildStructure(dim, src, b, chunkX, chunkZ);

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
                if (generatedChunks().contains(chunkKey(cx + dx, cz + dz))) {
                    continue;
                }
                ensureChunk(dim, cx + dx, cz + dz);
                ++generated;
            }
        }
    }
}

// 找一个最近的地标（tower=true 巫妖塔，false 娜迦庭院），给定位指令用
// 处理排队中的 BOSS 生成（由 level tick 调用，此时区块已加载、实体可正常加入）
bool spawnBossNow(Level& level, Dimension& dimension, Vec3 const& pos, bool lich) {
    BlockSource& src = dimension.getBlockSourceFromMainChunkSource();

    ActorDefinitionIdentifier const ident{std::string{lich ? "twilightforest:lich" : "twilightforest:naga"}};
    auto entity = level.getActorFactory().createSpawnedActor(ident, nullptr, pos, Vec2{0.0f, 0.0f});
    if (!entity) {
        TwilightForest::getInstance().getSelf().getLogger().warn(
            "boss spawn failed: createSpawnedActor returned null ({})",
            lich ? "lich" : "naga"
        );
        return false;
    }

    if (Actor* spawned = level.addEntity(src, std::move(entity)); spawned != nullptr) {
        bossai::registerBoss(spawned->getOrCreateUniqueID().rawID, lich ? bossai::Kind::Lich : bossai::Kind::Naga);
        TwilightForest::getInstance().getSelf().getLogger().info(
            "boss spawned: {} at {:.1f} {:.1f} {:.1f}",
            lich ? "lich" : "naga",
            pos.x,
            pos.y,
            pos.z
        );
        return true;
    }

    TwilightForest::getInstance().getSelf().getLogger().warn("boss spawn failed: addEntity returned null");
    return false;
}

void flushPendingBossSpawns(Level& level) {
    if (gPendingBossSpawns.empty()) {
        return;
    }

    std::vector<PendingBossSpawn> pending;
    pending.swap(gPendingBossSpawns);

    for (auto request : pending) {
        auto dimension = level.getOrCreateDimension(request.dimensionType).lock();
        if (!dimension) {
            continue;
        }

        // Only touch the structure once a player is close enough that its chunks
        // are loaded. Reading blocks of unloaded chunks is what crashed here.
        bool near = false;
        for (Actor* actor : level.getRuntimeActorList()) {
            if (actor == nullptr || !actor->isPlayer()) {
                continue;
            }
            if (actor->getDimension().getDimensionId() != request.dimensionType) {
                continue;
            }
            Vec3 const& p  = actor->getPosition();
            float       dx = p.x - static_cast<float>(request.x);
            float       dz = p.z - static_cast<float>(request.z);
            if (dx * dx + dz * dz < 96.0f * 96.0f) {
                near = true;
                break;
            }
        }

        if (!near) {
            gPendingBossSpawns.push_back(request);
            continue;
        }

        Vec3 const where{
            static_cast<float>(request.x) + 0.5f,
            static_cast<float>(request.y),
            static_cast<float>(request.z) + 0.5f
        };
        spawnBossNow(level, *dimension, where, request.lich);
    }
}
std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower) {
    constexpr int cellSize = kCellChunks * 16;

    int const baseCellX = cellIndexOf(fromX);
    int const baseCellZ = cellIndexOf(fromZ);

    for (int r = 0; r <= 32; ++r) {
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                int const cheb = std::max(std::abs(dx), std::abs(dz));
                if (cheb != r) {
                    continue;
                }

                int const cellX = baseCellX + dx;
                int const cellZ = baseCellZ + dz;
                if (structureIsTower(cellX, cellZ) != tower) {
                    continue;
                }

                // 和 maybeBuildStructure 保持一致：中心区块是 cell*8+4，坐标 = chunk*16+8
                int const x = cellX * 256 + 136;
                int const z = cellZ * 256 + 136;

                bool forest = biomeAt(x, z) == Biome::Plains;
                for (int ox = -16; ox <= 16 && !forest; ox += 16) {
                    for (int oz = -16; oz <= 16 && !forest; oz += 16) {
                        forest = biomeAt(x + ox, z + oz) == Biome::Plains;
                    }
                }
                if (!forest) {
                    continue;
                }

                return BlockPos{x, surfaceYFor(x, z) + 1, z};
            }
        }
    }
    return std::nullopt;
}

} // namespace twilightforest::worldgen
