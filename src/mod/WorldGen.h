#pragma once

#include "mc/world/level/BlockPos.h"

class Dimension;

namespace twilightforest {
namespace worldgen {

// 三种"群系"（基岩版自定义次元只支持单一生物群系，这里用地形/植被模拟）
enum class Biome {
    Plains, // 平原：暮色橡木 + 苍穹木
    Swamp,  // 沼泽：水洼、甘蔗、睡莲、橡木
    Snow,   // 雪原：积雪、云杉
};

Biome biomeAt(int blockX, int blockZ);

// 该列的地表方块 Y（草方块所在层），由高度噪声决定，有山川起伏
int surfaceY(int blockX, int blockZ);

// 幂等：已经生成过的区块直接返回
void ensureChunk(Dimension& dim, int chunkX, int chunkZ);

// 以某个位置为中心补生成周围区块；每 tick 最多生成 budget 个，避免卡顿
void ensureAround(Dimension& dim, BlockPos const& center, int budget);

// 该区块是否已经有地层（跨存档判断，避免重复生成）
bool hasTerrain(Dimension& dim, int chunkX, int chunkZ);

} // namespace worldgen
} // namespace twilightforest
