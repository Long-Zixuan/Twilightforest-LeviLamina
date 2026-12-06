#pragma once

#include "mc/world/level/BlockPos.h"

#include <cstdint>
#include <string_view>

class Block;
class BlockSource;
class Dimension;
class Level;
class Player;

namespace twilightforest {

// ---------------------------------------------------------------- 数据驱动标识符
// 传送门方块与次元都由行为包定义（见 behavior/），这里只按名字查找，不做硬编码注册。
inline constexpr std::string_view kPortalBlockId = "twilightforest:twilight_portal";
inline constexpr std::string_view kDimensionId   = "twilightforest:twilight_forest";
inline constexpr std::string_view kDiamondId     = "minecraft:diamond";

// --------------------------------- 与暮色森林 TFConfig 默认值一致的参数
inline constexpr int   kMaxPortalSize    = 64;    // TFConfig.maxPortalSize
inline constexpr int   kMinPortalSize    = 4;     // TFPortalBlock.MIN_PORTAL_SIZE
inline constexpr int   kItemScanInterval = 20;    // TFConfig.checkPortalPlacement = true 时的检查周期
inline constexpr float kItemScanRadius   = 32.0f; // 管理员模式之外的扫描半径
inline constexpr int   kPortalDelayTicks = 40;    // 站在传送门内多久后传送（2 秒）
inline constexpr int   kReenterCooldown  = 100;   // 传送落地后的保护时间，防止立刻被吸回去
inline constexpr int   kHintInterval     = 100;   // 失败提示的最小间隔（5 秒）

// ---------------------------------------------------------------- 超平坦次元的地层
// 第一层基岩、第二三层石头、第四层草方块（基岩版自定义次元只支持 void 生成器，地层由本模组铺设）
inline constexpr int kFlatBedrockY = -64;
inline constexpr int kFlatStoneY1  = -63;
inline constexpr int kFlatStoneY2  = -62;
inline constexpr int kFlatGrassY   = -61;
inline constexpr int kFlatStandY   = kFlatGrassY + 1; // 站在草地上的脚部 Y
inline constexpr int kFlatRadius   = 1;               // 以目标区块为中心铺设 ±1 个区块

// ---------------------------------------------------------------- 方块判定
Block const* blockById(std::string_view id);

bool isPortalBlock(Block const& b);
bool isPoolBlock(Block const& b); // PORTAL_POOL：水
bool isEdgeBlock(Block const& b); // PORTAL_EDGE：泥土/草方块一类
bool isDecoBlock(Block const& b); // PORTAL_DECO：花草/树叶/作物等
bool isSturdy(Block const& b);    // 近似的 isFaceSturdy(UP)

// 行为包是否已生效（方块是否已注册）
bool portalBlockAvailable();

// 次元是否已注册（行为包 dimensions/ 是否被识别）
bool dimensionAvailable(Level& level);

// ---------------------------------------------------------------- 逻辑入口
// 每个玩家每 tick 调用：掉落物建门 + 站在门里传送
void onPlayerTick(Level& level, Player& player, uint64_t tick, bool allowCreate);

// 每个 level tick 调用一次：暮色次元锁夜
void updateTwilightNight(Level& level);

} // namespace twilightforest
