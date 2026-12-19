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
#include "mc/world/level/block/actor/SignBlockActor.h"
#include "mc/world/level/block/actor/SignTextSide.h"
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

constexpr int kBedrockY    = -32; // 原版维度 min_y = -32
constexpr int kSeaLevel    = 0;   // 原版 sea_level = 0
constexpr int kMaxSurface  = 120; // 原版 final_plateau 顶部约 107，留余量
constexpr int kDirtLayers  = 3;   // 草方块下面固定 3 层泥土
constexpr int kMaxTreeAttempts = 6;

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
    Block const* podzol     = nullptr;
    Block const* mycelium   = nullptr;
    Block const* coarseDirt = nullptr;
    Block const* deadrock   = nullptr;
    Block const* gravel     = nullptr;
    Block const* sand       = nullptr;
    Block const* darkOakLog = nullptr;
    Block const* darkOakLv  = nullptr;
    Block const* tfDarkLog  = nullptr;
    Block const* tfDarkLv   = nullptr;
    Block const* timeLog    = nullptr;
    Block const* timeLv     = nullptr;
    Block const* transLog   = nullptr;
    Block const* transLv    = nullptr;
    Block const* mineLog    = nullptr;
    Block const* mineLv     = nullptr;
    Block const* sortLog    = nullptr;
    Block const* sortLv     = nullptr;
    Block const* mushroomStem = nullptr;
    Block const* mushroomRed  = nullptr;
    Block const* mushroomBrown = nullptr;
    Block const* packedIce   = nullptr;
    Block const* deadBush    = nullptr;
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
    b.podzol     = blockById("minecraft:podzol");
    b.mycelium   = blockById("minecraft:mycelium");
    b.coarseDirt = blockById("minecraft:coarse_dirt");
    b.deadrock   = blockById("twilightforest:deadrock");
    b.gravel     = blockById("minecraft:gravel");
    b.sand       = blockById("minecraft:sand");
    b.darkOakLog = blockById("minecraft:dark_oak_log");
    b.darkOakLv  = blockById("minecraft:dark_oak_leaves");
    b.tfDarkLog  = blockById("twilightforest:darkwood_log");
    b.tfDarkLv   = blockById("twilightforest:darkwood_leaves");
    b.timeLog    = blockById("twilightforest:time_log");
    b.timeLv     = blockById("twilightforest:time_leaves");
    b.transLog   = blockById("twilightforest:transformation_log");
    b.transLv    = blockById("twilightforest:transformation_leaves");
    b.mineLog    = blockById("twilightforest:mining_log");
    b.mineLv     = blockById("twilightforest:mining_leaves");
    b.sortLog    = blockById("twilightforest:sorting_log");
    b.sortLv     = blockById("twilightforest:sorting_leaves");
    b.mushroomStem  = blockById("minecraft:brown_mushroom_block");
    b.mushroomRed   = blockById("minecraft:red_mushroom_block");
    b.mushroomBrown = blockById("minecraft:brown_mushroom_block");
    if (b.mushroomBrown == nullptr) { b.mushroomBrown = b.mushroomStem; }
    b.packedIce = blockById("minecraft:packed_ice");
    b.deadBush  = blockById("minecraft:deadbush");
    if (b.deadBush == nullptr) { b.deadBush = blockById("minecraft:dead_bush"); }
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

// ---------------------------------------------------------------- 原版噪声（2D 梯度噪声，频率对齐 vanilla surface/ridge）
float perlin2(float x, float z, uint64_t seed) {
    int const ix = static_cast<int>(std::floor(x));
    int const iz = static_cast<int>(std::floor(z));
    float const fx = x - static_cast<float>(ix);
    float const fz = z - static_cast<float>(iz);
    auto grad = [&](int gx, int gz, float dx, float dz) {
        uint64_t const h  = hash64(gx, gz, seed);
        float const    g1 = (h & 1) ? 1.0f : -1.0f;
        float const    g2 = (h & 2) ? 1.0f : -1.0f;
        return (g1 * dx + g2 * dz) * 0.5f; // grad ∈ [-2,2] → 缩到 [-1,1]
    };
    float const u = fx * fx * (3.0f - 2.0f * fx);
    float const v = fz * fz * (3.0f - 2.0f * fz);
    float const a = grad(ix, iz, fx, fz) + (grad(ix + 1, iz, fx - 1.0f, fz) - grad(ix, iz, fx, fz)) * u;
    float const b = grad(ix, iz + 1, fx, fz - 1.0f) + (grad(ix + 1, iz + 1, fx - 1.0f, fz - 1.0f) - grad(ix, iz + 1, fx, fz - 1.0f)) * u;
    return a + (b - a) * v; // [-1, 1]
}

// 原版 NormalNoise：多 octave 求和（surface/ridge 的 amplitudes 全为 1，直接平均）
float normalNoise2(float x, float z, uint64_t seed, int firstOctave, int octaves) {
    float sum = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        float const freq = std::pow(2.0f, static_cast<float>(firstOctave + i));
        sum += perlin2(x * freq, z * freq, seed + static_cast<uint64_t>(i));
    }
    return sum / static_cast<float>(octaves); // [-1, 1]
}

// 原版 forested_terrain 的 noise_factor（ridge + surface 组合，频率对齐 vanilla）
float terrainNoiseFactor(int x, int z) {
    float const fx = static_cast<float>(x);
    float const fz = static_cast<float>(z);
    // surface：firstOctave -6，2 octaves（1/64, 1/32）
    float const surface1 = normalNoise2(fx, fz, 0x11111111u, -6, 2);
    // ridge：firstOctave -7，4 octaves（1/128, 1/64, 1/32, 1/16）
    float const ridge1 = normalNoise2(fx, fz, 0x22222222u, -7, 4);
    // ridge，xz_scale=4
    float const ridge4 = normalNoise2(fx * 4.0f, fz * 4.0f, 0x22222222u, -7, 4);
    float const s = std::min(1.0f, std::max(0.0f, 0.5f + 0.5f * surface1));
    float const termA = (0.5f + 0.5f * ridge1) * (1.0f - s);
    float const termB = (0.5f + 0.5f * ridge4) * s;
    return std::max(0.0f, termA + termB);
}

// ---------------------------------------------------------------- 群系地形参数
// depth：高于海平面的基础高度（格）；scale：地形起伏幅度（格）。
// 数值取自原版 biome_grid.json 的 depth/scale。
struct BiomeParams {
    float depth;
    float scale;
};

BiomeParams biomeParams(Biome b) {
    switch (b) {
    case Biome::FinalPlateau:        return {12.0f, 0.75f};
    case Biome::Thornlands:          return { 5.5f, 1.75f};
    case Biome::Highlands:           return { 3.0f, 2.25f};
    case Biome::Glacier:             return {-0.05f, 1.75f};
    case Biome::SnowyForest:         return { 0.0f, 2.45f};
    case Biome::Forest:              return {-0.7f, 4.2f};
    case Biome::FireflyForest:       return {-0.75f, 4.15f};
    case Biome::EnchantedForest:     return {-0.5f, 4.0f};
    case Biome::DenseForest:         return {-0.8f, 3.9f};
    case Biome::DenseMushroomForest: return { 0.0f, 1.75f};
    case Biome::MushroomForest:      return { 0.0f, 2.0f};
    case Biome::OakSavannah:         return {-0.05f, 2.0f};
    case Biome::SpookyForest:        return { 0.0f, 2.25f};
    case Biome::Clearing:            return { 0.05f, 1.15f};
    case Biome::DarkForest:          return { 0.1f, 1.25f};
    case Biome::DarkForestCenter:    return { 0.1f, 1.125f};
    case Biome::Swamp:               return {-0.6f, 1.7f};
    case Biome::FireSwamp:           return { 0.2f, 1.25f};
    case Biome::Lake:                return {-2.2f, 2.0f};
    case Biome::Stream:              return {-0.1f, 0.001f};
    }
    return {0.0f, 2.0f};
}

// 森林类群系（地标建筑只落在这些群系里，和原版一致）
bool isForestBiome(Biome b) {
    switch (b) {
    case Biome::Forest:
    case Biome::FireflyForest:
    case Biome::EnchantedForest:
    case Biome::DenseForest:
    case Biome::MushroomForest:
    case Biome::DenseMushroomForest:
    case Biome::OakSavannah:
    case Biome::SpookyForest:
    case Biome::Clearing:
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------- 河流 / 地形混合
// 原版 sampleTerrain：在 BLEND_RADIUS（8.75 quart）范围内，用高斯衰减混合各群系的 depth/scale。
float blendTerrain(int blockX, int blockZ, bool wantScale) {
    constexpr double kBlendRadius    = 8.75;
    constexpr int    kBlendRadiusInt = 9;
    constexpr int    kBlockOffset    = 2; // QuartPos.SIZE / 2

    int const bx = blockX - kBlockOffset;
    int const bz = blockZ - kBlockOffset;
    int const xStart = (bx - kBlendRadiusInt) >> 2;
    int const zStart = (bz - kBlendRadiusInt) >> 2;
    int const xEnd   = (bx + kBlendRadiusInt) >> 2;
    int const zEnd   = (bz + kBlendRadiusInt) >> 2;
    double const xDelta = static_cast<double>(bx - (xStart << 2)) * 0.25;
    double const zDelta = static_cast<double>(bz - (zStart << 2)) * 0.25;

    double total  = 0.0;
    double contrib = 0.0;
    for (int cx = xStart; cx <= xEnd; ++cx) {
        for (int cz = zStart; cz <= zEnd; ++cz) {
            double const dX     = xDelta - static_cast<double>(cx - xStart);
            double const dZ     = zDelta - static_cast<double>(cz - zStart);
            double const distSq = dX * dX + dZ * dZ;
            if (distSq >= kBlendRadius * kBlendRadius) {
                continue;
            }
            BiomeParams const p   = biomeParams(biomeAt(cx << 2, cz << 2));
            double const      val = wantScale ? static_cast<double>(p.scale) : static_cast<double>(p.depth);
            double falloff = kBlendRadius * kBlendRadius;
            falloff *= std::exp((distSq * 2.0 + val) * -0.4);
            total += val * falloff;
            contrib += falloff;
        }
    }
    return static_cast<float>(total / contrib);
}

int surfaceYFor(int x, int z) {
    Biome const b = biomeAt(x, z);

    // 河流：stream 群系挖低成河道
    if (b == Biome::Stream) {
        return kSeaLevel - 3;
    }

    float const depth = blendTerrain(x, z, false);
    float const scale = blendTerrain(x, z, true);
    float const nf    = terrainNoiseFactor(x, z);

    // 原版 forested_terrain 精确公式：surfaceY = -1.25 + 9*depth + 6*scale*noiseFactor
    int surface = static_cast<int>(std::lround(-1.25f + 9.0f * depth + 6.0f * scale * nf));

    if (surface < kBedrockY + 4) {
        surface = kBedrockY + 4;
    }
    if (surface > kMaxSurface) {
        surface = kMaxSurface;
    }
    return surface;
}
// ---------------------------------------------------------------- 树木（照搬原版 TreeConfigurations 的树形）
// 原版 BlobFoliagePlacer 的圆顶树冠
void buildBlobCanopy(BlockSource& src, Block const* leaves, int x, int topY, int z, int radius, int height) {
    for (int dy = 0; dy < height; ++dy) {
        int const y = topY + dy;
        int const r = (dy >= height - 1) ? radius - 1 : radius;
        if (r <= 0) {
            continue;
        }
        for (int dx = -r; dx <= r; ++dx) {
            for (int dz = -r; dz <= r; ++dz) {
                if (std::abs(dx) == r && std::abs(dz) == r && r > 1) {
                    continue;
                }
                putIfAir(src, x + dx, y, z + dz, leaves);
            }
        }
    }
}

// 原版 LeafSpheroidFoliagePlacer 的椭球树冠
void buildSpheroidCanopy(BlockSource& src, Block const* leaves, int x, int topY, int z, float rx, float ry, float bias) {
    int const irx = static_cast<int>(std::ceil(rx));
    int const iry = static_cast<int>(std::ceil(ry));
    for (int dy = -iry; dy <= iry; ++dy) {
        for (int dx = -irx; dx <= irx; ++dx) {
            for (int dz = -irx; dz <= irx; ++dz) {
                float const nx = static_cast<float>(dx) / rx;
                float const ny = static_cast<float>(dy) / ry;
                float const nz = static_cast<float>(dz) / rx;
                if (nx * nx + ny * ny + nz * nz > 1.0f) {
                    continue;
                }
                putIfAir(src, x + dx, topY + static_cast<int>(std::lround(bias)) + dy, z + dz, leaves);
            }
        }
    }
}

// 原版 BranchingTrunkPlacer 的分支树干（斜向延伸的树枝）
void buildBranches(BlockSource& src, Block const* log, int x, int groundY, int z, int height, int count, Rng& rng) {
    for (int i = 0; i < count; ++i) {
        int const bx = (rng.chance(50) ? 1 : -1);
        int const bz = (rng.chance(50) ? 1 : -1);
        int const by = groundY + rng.range(2, height - 1);
        int const len = rng.range(1, 4);
        for (int j = 1; j <= len; ++j) {
            put(src, x + bx * j, by + j, z + bz * j, log);
        }
    }
}

// 暮色橡木：StraightTrunkPlacer(4,2,0) + BlobFoliagePlacer(2,0,3)
void buildTwilightOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.tfLog == nullptr || b.tfLeaves == nullptr) {
        return;
    }
    int const height = 4 + rng.range(0, 2);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.tfLog);
    }
    buildBlobCanopy(src, b.tfLeaves, x, groundY + height - 1, z, 2, 3);
}

// 苍穹木：BranchingTrunkPlacer(20,5,5,12) + LeafSpheroid(4.12, 1.5, -0.2)
void buildCanopyTree(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.canLog == nullptr || b.canLeaves == nullptr) {
        return;
    }
    int const height = 20 + rng.range(0, 5) + rng.range(0, 5);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.canLog);
    }
    buildBranches(src, b.canLog, x, groundY, z, height, 3, rng);
    buildSpheroidCanopy(src, b.canLeaves, x, groundY + height, z, 4.12f, 1.5f, -0.2f);
}

// 普通橡木（近似原版橡木 BlobFoliagePlacer）
void buildOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.oakLog == nullptr || b.oakLeaves == nullptr) {
        return;
    }
    int const height = 4 + rng.range(0, 2);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.oakLog);
    }
    buildBlobCanopy(src, b.oakLeaves, x, groundY + height - 1, z, 2, 3);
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

// 黑森林木：BranchingTrunkPlacer(9,1,1,6) + LeafSpheroid(4.5, 2.25, 0.45)
void buildDarkOak(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    Block const* log = (b.tfDarkLog != nullptr) ? b.tfDarkLog : b.darkOakLog;
    Block const* lv  = (b.tfDarkLv != nullptr) ? b.tfDarkLv : b.darkOakLv;
    if (log == nullptr || lv == nullptr) {
        return;
    }
    int const height = 9 + rng.range(0, 1) + rng.range(0, 1);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, log);
    }
    buildBranches(src, log, x, groundY, z, height, 4, rng);
    buildSpheroidCanopy(src, lv, x, groundY + height, z, 4.5f, 2.25f, 0.45f);
}

// 原版 CanopyMushroomFeature 的大型蘑菇：高茎 9-13 + 顶部大平帽 + 3-5 根斜枝（枝头带小帽）
void buildMushroom(BlockSource& src, Blocks const& b, int x, int groundY, int z, Rng& rng) {
    if (b.mushroomStem == nullptr) {
        return;
    }
    Block const* cap = rng.chance(50) ? b.mushroomRed : b.mushroomBrown;
    if (cap == nullptr) {
        cap = b.mushroomStem;
    }

    int const height = 9 + rng.range(0, 4);
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, b.mushroomStem);
    }

    int const topY = groundY + height;

    // 顶部平帽：半径 2（四角切掉），再往上收成 3x3
    for (int dx = -2; dx <= 2; ++dx) {
        for (int dz = -2; dz <= 2; ++dz) {
            if (std::abs(dx) == 2 && std::abs(dz) == 2) {
                continue;
            }
            putIfAir(src, x + dx, topY, z + dz, cap);
        }
    }
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dz = -1; dz <= 1; ++dz) {
            putIfAir(src, x + dx, topY + 1, z + dz, cap);
        }
    }

    // 斜枝，从高处斜向伸出，枝头带小帽
    int const branches = rng.range(3, 5);
    for (int bi = 0; bi < branches; ++bi) {
        int const bx = (rng.chance(50) ? 1 : -1);
        int const bz = (rng.chance(50) ? 1 : -1);
        int const by = height - 6 + bi;
        int const len = rng.range(3, 5);
        int       cx = x;
        int       cz = z;
        for (int j = 1; j <= len; ++j) {
            cx += bx;
            cz += bz;
            putIfAir(src, cx, groundY + by + j, cz, b.mushroomStem);
        }
        int const endY = groundY + by + len;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dz = -1; dz <= 1; ++dz) {
                putIfAir(src, cx + dx, endY, cz + dz, cap);
            }
        }
    }
}

// 魔法木：StraightTrunkPlacer(3,0,0) + LeafSpheroid(1.5, 2.25, 0.5)（sorting 树形）
void buildMagicTree(BlockSource& src, Block const* log, Block const* leaves, int x, int groundY, int z, Rng& rng) {
    if (log == nullptr || leaves == nullptr) {
        return;
    }
    int const height = 3;
    for (int i = 1; i <= height; ++i) {
        put(src, x, groundY + i, z, log);
    }
    buildSpheroidCanopy(src, leaves, x, groundY + height, z, 1.5f, 2.25f, 0.5f);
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
// 从下往上：基岩 1 层 → 石头若干 → 泥土 3 层 → 表层 1 层；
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

    bool const icy = (biome == Biome::Glacier) || (biome == Biome::SnowyForest);

    if (h < kSeaLevel) {
        put(src, x, h, z, b.dirt); // 水下用泥土当河床
        for (int y = h + 1; y <= kSeaLevel; ++y) {
            if (icy && y == kSeaLevel) {
                put(src, x, y, z, b.ice); // 雪原/冰川的水面结冰
            } else {
                put(src, x, y, z, b.water);
            }
        }
        return;
    }

    // 表层方块：对齐原版 surface_rule（不再用方块近似草地颜色）
    Block const* surface = b.grass;
    switch (biome) {
    case Biome::Highlands:
        surface = (valueAt(x, z) > 0.77f && b.coarseDirt != nullptr) ? b.coarseDirt : b.dirt;
        break;
    case Biome::Thornlands:
    case Biome::FinalPlateau:
        surface = (b.deadrock != nullptr) ? b.deadrock : b.stone;
        break;
    case Biome::Glacier:
        surface = (b.gravel != nullptr) ? b.gravel : b.stone;
        break;
    case Biome::Lake:
    case Biome::Stream:
        surface = (b.sand != nullptr) ? b.sand : b.dirt;
        break;
    case Biome::Swamp:
    case Biome::FireSwamp:
    case Biome::SnowyForest:
        surface = b.dirt;
        break;
    default:
        surface = b.grass;
        break;
    }
    put(src, x, h, z, surface);

    if (icy) {
        put(src, x, h + 1, z, b.snow);
    } else if ((biome == Biome::Thornlands || biome == Biome::SpookyForest) && valueAt(x, z) > 0.8f && b.deadBush != nullptr) {
        put(src, x, h + 1, z, b.deadBush);
    }
}

void decorateGround(BlockSource& src, Blocks const& b, int chunkX, int chunkZ, Biome biome, Rng& rng) {
    if (biome == Biome::Glacier || biome == Biome::SnowyForest || biome == Biome::FinalPlateau) {
        return;
    }

    int const baseX = chunkX * 16;
    int const baseZ = chunkZ * 16;

    for (int i = 0; i < 26; ++i) {
        int const x = baseX + rng.range(0, 15);
        int const z = baseZ + rng.range(0, 15);
        int const h = surfaceYFor(x, z);

        auto const& surfName = src.getBlock(BlockPos{x, h, z}).getTypeName();
        bool const  growable = surfName == "minecraft:grass_block" || surfName == "minecraft:podzol"
                            || surfName == "minecraft:mycelium" || surfName == "minecraft:dirt";
        if (!growable) {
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

        if (biome == Biome::FireSwamp) {
            // 原版 fire_jet + smoker：火焰喷射口（用篝火近似）
            Block const* campfire = blockById("minecraft:campfire");
            if (rng.chance(20) && campfire != nullptr) {
                put(src, x, h + 1, z, campfire);
            } else if (rng.chance(30)) {
                Block const* brown = blockById("minecraft:brown_mushroom");
                if (brown != nullptr) {
                    put(src, x, h + 1, z, brown);
                }
            }
            continue;
        }

        if (biome == Biome::FireflyForest) {
            // 原版 firefly / lamppost：发光点
            Block const* glow = blockById("minecraft:glowstone");
            if (rng.chance(22) && glow != nullptr) {
                put(src, x, h + 1, z, glow);
            } else {
                put(src, x, h + 1, z, b.grassTuft);
            }
            continue;
        }

        if (biome == Biome::EnchantedForest) {
            // 原版 dense_ferns / fiddlehead：蕨类
            Block const* fern = blockById("minecraft:fern");
            if (rng.chance(70) && fern != nullptr) {
                put(src, x, h + 1, z, fern);
            } else {
                put(src, x, h + 1, z, b.grassTuft);
            }
            continue;
        }

        if (biome == Biome::MushroomForest || biome == Biome::DenseMushroomForest) {
            put(src, x, h + 1, z, rng.chance(50) ? blockById("minecraft:red_mushroom") : blockById("minecraft:brown_mushroom"));
            continue;
        }

        if (biome == Biome::DarkForest || biome == Biome::DarkForestCenter || biome == Biome::SpookyForest) {
            // 原版有 dark_dead_bushes / dark_mushglooms / 蘑菇
            if (rng.chance(40) && b.deadBush != nullptr) {
                put(src, x, h + 1, z, b.deadBush);
            } else {
                put(src, x, h + 1, z, rng.chance(50) ? blockById("minecraft:red_mushroom") : b.grassTuft);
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

    // 每群系的种树概率
    int chance = 45;
    switch (biome) {
    case Biome::DenseForest:            chance = 95; break;
    case Biome::Forest:
    case Biome::FireflyForest:
    case Biome::EnchantedForest:        chance = 70; break;
    case Biome::DarkForest:
    case Biome::DarkForestCenter:       chance = 95; break;
    case Biome::MushroomForest:
    case Biome::DenseMushroomForest:    chance = 50; break;
    case Biome::OakSavannah:            chance = 30; break;
    case Biome::SpookyForest:           chance = 55; break;
    case Biome::SnowyForest:
    case Biome::Glacier:                chance = 80; break;
    case Biome::Highlands:              chance = 55; break;
    case Biome::Swamp:
    case Biome::FireSwamp:              chance = 45; break;
    case Biome::Clearing:               chance = 5;  break;
    case Biome::FinalPlateau:
    case Biome::Thornlands:             chance = 0;  break;
    default:                            chance = 45; break;
    }

    for (int attempt = 0; attempt < kMaxTreeAttempts; ++attempt) {
        if (!rng.chance(chance)) {
            continue;
        }

        int const x = baseX + rng.range(2, 13);
        int const z = baseZ + rng.range(2, 13);
        int const h = surfaceYFor(x, z);

        auto const& surfName = src.getBlock(BlockPos{x, h, z}).getTypeName();
        if (surfName != "minecraft:grass_block" && surfName != "minecraft:podzol" && surfName != "minecraft:mycelium"
            && surfName != "minecraft:coarse_dirt") {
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
        case Biome::EnchantedForest:
            buildMagicTree(src, b.transLog, b.transLv, x, h, z, rng);
            break;
        case Biome::FireflyForest:
            buildMagicTree(src, b.sortLog, b.sortLv, x, h, z, rng);
            break;
        case Biome::Forest:
        case Biome::DenseForest:
            if (rng.chance(60)) {
                buildTwilightOak(src, b, x, h, z, rng);
            } else {
                buildCanopyTree(src, b, x, h, z, rng);
            }
            break;
        case Biome::DarkForest:
        case Biome::DarkForestCenter:
            buildDarkOak(src, b, x, h, z, rng);
            break;
        case Biome::MushroomForest:
        case Biome::DenseMushroomForest:
            buildMushroom(src, b, x, h, z, rng);
            break;
        case Biome::SnowyForest:
        case Biome::Glacier:
        case Biome::Highlands:
            buildSpruce(src, b, x, h, z, rng);
            break;
        case Biome::OakSavannah:
        case Biome::SpookyForest:
        case Biome::Swamp:
        case Biome::FireSwamp:
            buildOak(src, b, x, h, z, rng);
            break;
        default:
            if (rng.chance(50)) {
                buildTwilightOak(src, b, x, h, z, rng);
            } else {
                buildOak(src, b, x, h, z, rng);
            }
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

// 在应生成 BOSS 建筑的地方放一块告示牌（建筑名称 + 暂未实现）
void placeBossSign(BlockSource& src, int x, int groundY, int z, std::string_view line1, std::string_view line2) {
    Block const* signBlock = blockById("minecraft:oak_sign");
    if (signBlock == nullptr) {
        signBlock = blockById("minecraft:standing_sign");
    }
    if (signBlock == nullptr) {
        return;
    }
    BlockPos const pos{x, groundY + 1, z};
    src.setBlockAndRetainCompatibleBlockActor(pos, *signBlock, 3);
    BlockActor* be = src.getBlockEntity(pos);
    if (be == nullptr) {
        return;
    }
    auto* sign = reinterpret_cast<SignBlockActor*>(be);
    sign->setMessageForServerScripingOnly(SignTextSide::Front, std::string{line1} + "\n" + std::string{line2}, "");
}

void maybeBuildStructure(Dimension& dim, BlockSource& src, Blocks const& b, int chunkX, int chunkZ) {
    if (((chunkX % kCellChunks) + kCellChunks) % kCellChunks != kCellChunks / 2
        || ((chunkZ % kCellChunks) + kCellChunks) % kCellChunks != kCellChunks / 2) {
        return;
    }

    int const x = chunkX * 16 + 8;
    int const z = chunkZ * 16 + 8;

    int const groundY = surfaceYFor(x, z);
    int const cellX = cellIndexOf(x);
    int const cellZ = cellIndexOf(z);
    Biome const biome = biomeAt(x, z);

    // 中心或周围一圈任意一处是森林就算数（避免正好压在群系边界上）
    bool forest = isForestBiome(biome);
    for (int dx = -16; dx <= 16 && !forest; dx += 16) {
        for (int dz = -16; dz <= 16 && !forest; dz += 16) {
            forest = isForestBiome(biomeAt(x + dx, z + dz));
        }
    }

    if (forest) {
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
        return;
    }

    // 其余 4 个 BOSS 建筑：在对应群系的 cell 中心放告示牌
    std::string_view name;
    switch (biome) {
    case Biome::Swamp: name = "米诺菇迷宫"; break;
    case Biome::FireSwamp: name = "九头蛇巢穴"; break;
    case Biome::Glacier: name = "极光宫殿"; break;
    case Biome::DarkForest:
    case Biome::DarkForestCenter: name = "高塔"; break;
    default: return;
    }
    placeBossSign(src, x, groundY, z, name, "暂未实现");
}

// ---------------------------------------------------------------- 其余 BOSS 建筑（待实现）
// 以下 BOSS 的专属结构暂未移植，原版对应位置留待后续实现：
//   - minoshroom（米诺菇）    ：Labyrinth（米诺菇迷宫）     —— 待实现
//   - snow_queen（冰雪女王）  ：Aurora Palace（极光宫殿）   —— 待实现
//   - ur_ghast（乌恶魂）      ：Dark Tower（高塔）          —— 待实现
//   - hydra（九头蛇）         ：Hydra Lair（九头蛇巢穴）    —— 待实现

} // namespace

// ---------------------------------------------------------------- 公开接口
int surfaceY(int blockX, int blockZ) { return surfaceYFor(blockX, blockZ); }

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

    // 已经生成过的区块（有基岩）→ 生成器和修饰器都不做任何更改
    if (!src.getBlock(BlockPos{chunkX * 16 + 8, kBedrockY, chunkZ * 16 + 8}).isAir()) {
        done.insert(key);
        return;
    }

    Blocks const b = loadBlocks();

    // 铺设地形
    for (int lx = 0; lx < 16; ++lx) {
        for (int lz = 0; lz < 16; ++lz) {
            int const x = chunkX * 16 + lx;
            int const z = chunkZ * 16 + lz;
            generateColumn(src, b, x, z, biomeAt(x, z));
        }
    }

    Rng decorRng(hash64(chunkX, chunkZ, 0x1234ABCDull));

    Biome const centerBiome = biomeAt(chunkX * 16 + 8, chunkZ * 16 + 8);
    decorateTrees(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateGround(src, b, chunkX, chunkZ, centerBiome, decorRng);
    decorateWater(src, b, chunkX, chunkZ, decorRng);

    // landmark structures (naga courtyard / lich tower), forest biome only
    maybeBuildStructure(dim, src, b, chunkX, chunkZ);

    done.insert(key);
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

                bool forest = isForestBiome(biomeAt(x, z));
                for (int ox = -16; ox <= 16 && !forest; ox += 16) {
                    for (int oz = -16; oz <= 16 && !forest; oz += 16) {
                        forest = isForestBiome(biomeAt(x + ox, z + oz));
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
