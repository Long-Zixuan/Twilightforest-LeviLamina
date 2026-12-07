#pragma once

#include "mc/world/level/BlockPos.h"

#include "mc/deps/core/math/Vec3.h"
#include <optional>

class Level;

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

// 找最近的地标（tower = true 巫妖塔，false 娜迦庭院）
std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower);

// 处理排队中的 BOSS 生成
void flushPendingBossSpawns(Level& level);

// 立刻生成一个 BOSS（调试命令用）
bool spawnBossNow(Level& level, Dimension& dimension, Vec3 const& pos, bool lich);

} // namespace worldgen
} // namespace twilightforest
