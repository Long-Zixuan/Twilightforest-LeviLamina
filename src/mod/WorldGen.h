#pragma once

#include "mc/world/level/BlockPos.h"

#include "mc/deps/core/math/Vec3.h"
#include <optional>
#include <string_view>

class Level;

class Dimension;

namespace twilightforest {
namespace worldgen {

// 暮色森林群系（基岩版自定义次元只支持单一生物群系，这里用地形/植被模拟，
// 尽量对齐原版 Java 版的群系划分与同心环布局）
enum class Biome {
    Clearing,           // 空地
    DarkForest,         // 黑森林
    DarkForestCenter,   // 黑森林中心（最终城堡所在地）
    DenseForest,        // 密林
    DenseMushroomForest,// 浓密蘑菇森林
    EnchantedForest,    // 魔法森林
    FinalPlateau,       // 最终高地（最高，中心）
    FireSwamp,          // 火焰沼泽
    FireflyForest,      // 萤火虫森林
    Forest,             // 暮色森林（主森林）
    Glacier,            // 冰川
    Highlands,          // 高地
    Lake,               // 湖泊（水下）
    MushroomForest,     // 蘑菇森林
    OakSavannah,        // 橡木稀树草原
    SnowyForest,        // 雪森林
    SpookyForest,       // 幽灵森林
    Stream,             // 溪流/河流
    Swamp,              // 沼泽
    Thornlands,         // 荆棘之地（高地）
};

Biome biomeAt(int blockX, int blockZ);

// 该列的地表方块 Y（草方块所在层），由高度噪声决定，有山川起伏
int surfaceY(int blockX, int blockZ);

// 幂等：已经生成过的区块直接返回
void ensureChunk(Dimension& dim, int chunkX, int chunkZ);

// 以某个位置为中心补生成周围区块；每 tick 最多生成 budget 个，避免卡顿
void ensureAround(Dimension& dim, BlockPos const& center, int budget);

// 找最近的地标（tower = true 巫妖塔，false 娜迦庭院）
std::optional<BlockPos> findNearestStructure(int fromX, int fromZ, bool tower);

// 处理排队中的 BOSS 生成
void flushPendingBossSpawns(Level& level);

// 处理排队中的被动生物生成（森林里的野猪等）
void flushPendingPassiveSpawns(Level& level);

// 立刻生成一个 BOSS（调试命令用）
bool spawnBossNow(Level& level, Dimension& dimension, Vec3 const& pos, bool lich);

} // namespace worldgen
} // namespace twilightforest
