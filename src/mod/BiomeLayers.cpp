#include "mod/BiomeLayers.h"

#include <memory>

namespace twilightforest::biomelayer {

namespace {

// 世界种子。原版用主世界种子；这里用固定值保证布局可复现（可后续改为取存档种子）。
constexpr int64_t kWorldSeed = 0x7F4A7C159E3779B9LL;

constexpr BiomeId B(worldgen::Biome b) { return static_cast<int>(b); }

// 群系列表（原版 random_forest_biomes.json / biomes_along_streams.json）
std::vector<BiomeId> const kCommonBiomes = {
    B(worldgen::Biome::Forest),        B(worldgen::Biome::DenseForest), B(worldgen::Biome::MushroomForest),
    B(worldgen::Biome::OakSavannah),   B(worldgen::Biome::FireflyForest),
};
std::vector<BiomeId> const kRareBiomes = {
    B(worldgen::Biome::Lake),          B(worldgen::Biome::DenseMushroomForest), B(worldgen::Biome::EnchantedForest),
    B(worldgen::Biome::Clearing),      B(worldgen::Biome::SpookyForest),
};
std::vector<BiomeId> const kKeyBiomes = {
    B(worldgen::Biome::Glacier),       B(worldgen::Biome::FireSwamp),
    B(worldgen::Biome::DarkForestCenter), B(worldgen::Biome::FinalPlateau),
};
std::vector<std::pair<BiomeId, BiomeId>> const kCompanions = {
    {B(worldgen::Biome::FireSwamp), B(worldgen::Biome::Swamp)},
    {B(worldgen::Biome::Glacier), B(worldgen::Biome::SnowyForest)},
    {B(worldgen::Biome::DarkForestCenter), B(worldgen::Biome::DarkForest)},
    {B(worldgen::Biome::FinalPlateau), B(worldgen::Biome::Highlands)},
};
std::vector<BiomeId> const kExcludedNeighbors = {
    B(worldgen::Biome::Lake), B(worldgen::Biome::Thornlands), B(worldgen::Biome::Clearing),
    B(worldgen::Biome::OakSavannah),
};
std::vector<std::pair<BiomeId, BiomeId>> const kExcludedIntersections = {
    {B(worldgen::Biome::SnowyForest), B(worldgen::Biome::Glacier)},
    {B(worldgen::Biome::MushroomForest), B(worldgen::Biome::DenseMushroomForest)},
    {B(worldgen::Biome::Swamp), B(worldgen::Biome::FireSwamp)},
    {B(worldgen::Biome::DarkForest), B(worldgen::Biome::DarkForestCenter)},
    {B(worldgen::Biome::Highlands), B(worldgen::Biome::FinalPlateau)},
};

Area* gFinalLayer = nullptr;

void buildLayers() {
    if (gFinalLayer != nullptr) {
        return;
    }

    // random_forest_biomes（自底向上）
    Area* random = new MemoArea([=](int x, int z) {
        return randomBiomesPixel(mixSeed(kWorldSeed, 1), kCommonBiomes, kRareBiomes, 15, x, z);
    });

    Area* key = new MemoArea([=](int x, int z) { return keyBiomesPixel(kWorldSeed, kKeyBiomes, *random, x, z); });

    Area* companion = new MemoArea([=](int x, int z) { return companionBiomesPixel(kCompanions, *key, x, z); });

    Area* zoom1 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1000), *companion, false, x, z); });
    Area* zoom2 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1001), *zoom1, false, x, z); });

    Area* stabilize = new MemoArea([=](int x, int z) { return stabilizePixel(*zoom2, x, z); });

    Area* border = new MemoArea([=](int x, int z) {
        return borderPixel(B(worldgen::Biome::FinalPlateau), B(worldgen::Biome::Thornlands), *stabilize, x, z);
    });

    Area* zoom3 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1002), *border, false, x, z); });
    Area* zoom4 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1003), *zoom3, false, x, z); });
    Area* zoom5 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1004), *zoom4, false, x, z); });
    Area* zoom6 = new MemoArea([=](int x, int z) { return zoomPixel(mixSeed(kWorldSeed, 1005), *zoom5, false, x, z); });

    // seam → smooth → filtered
    Area* seam = new MemoArea([=](int x, int z) {
        return seamPixel(B(worldgen::Biome::Stream), kExcludedNeighbors, kExcludedIntersections, *zoom6, x, z);
    });

    Area* smooth = new MemoArea([=](int x, int z) { return smoothPixel(mixSeed(kWorldSeed, 7000), *seam, x, z); });

    Area* filtered = new MemoArea([=](int x, int z) {
        return filteredPixel(B(worldgen::Biome::Stream), *zoom6, *smooth, x, z);
    });

    gFinalLayer = filtered;
}

} // namespace

BiomeId biomeIdAt(int quartX, int quartZ) {
    buildLayers();
    return gFinalLayer->get(quartX, quartZ);
}

} // namespace twilightforest::biomelayer

// ---------------------------------------------------------------- 对外接口（worldgen::biomeAt）
namespace twilightforest::worldgen {

Biome biomeAt(int blockX, int blockZ) {
    // 原版按 QuartPos（4 格）采样群系层
    return static_cast<Biome>(biomelayer::biomeIdAt(blockX >> 2, blockZ >> 2));
}

} // namespace twilightforest::worldgen
