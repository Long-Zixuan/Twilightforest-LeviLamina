#include "mod/PortalLogic.h"

#include "mod/TwilightForest.h"
#include "mod/WorldGen.h"

#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/shared_types/legacy/LevelSoundEvent.h"
#include "mc/platform/UUID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/item/ItemActor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChangeDimensionRequest.h"
#include "mc/world/level/DimensionManager.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/registry/BlockTypeRegistry.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/level/dimension/DimensionType.h"
#include "mc/world/level/dimension/VanillaDimensions.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace twilightforest {

namespace {

// ---------------------------------------------------------------- 方块名表
// 对应 twilightforest 的 PORTAL_POOL / PORTAL_EDGE / PORTAL_DECO 标签
constexpr std::string_view kWaterIds[] = {
    "minecraft:water",
    "minecraft:flowing_water",
};

constexpr std::string_view kEdgeIds[] = {
    "minecraft:dirt",
    "minecraft:grass_block",
    "minecraft:grass",
    "minecraft:coarse_dirt",
    "minecraft:podzol",
    "minecraft:mycelium",
    "minecraft:rooted_dirt",
    "minecraft:mud",
    "minecraft:farmland",
    "minecraft:dirt_path",
    "minecraft:dirt_with_roots",
};

// #portal/decoration 里显式列出的方块（TF 还 addTags 了 FLOWERS/LEAVES/SAPLINGS/CROPS，
// 这些用下面的关键字匹配）
constexpr std::string_view kDecoExactIds[] = {
    "minecraft:short_grass",
    "minecraft:grass",
    "minecraft:tall_grass",
    "minecraft:fern",
    "minecraft:large_fern",
    "minecraft:deadbush",
    "minecraft:dead_bush",
    "minecraft:bamboo",
    "minecraft:reeds",
    "minecraft:sugar_cane",
    "minecraft:vine",
    "minecraft:glow_lichen",
    "minecraft:brown_mushroom",
    "minecraft:red_mushroom",
    "minecraft:warped_fungus",
    "minecraft:crimson_fungus",
    "minecraft:sweet_berry_bush",
    "minecraft:nether_wart",
    "minecraft:cocoa",
    "minecraft:melon_stem",
    "minecraft:pumpkin_stem",
    "minecraft:attached_melon_stem",
    "minecraft:attached_pumpkin_stem",
    "minecraft:moss_carpet",
    "minecraft:pink_petals",
    "minecraft:big_dripleaf",
    "minecraft:small_dripleaf",
    "minecraft:chorus_plant",
    "minecraft:chorus_flower",
    "minecraft:wheat",
    "minecraft:carrots",
    "minecraft:potatoes",
    "minecraft:beetroot",
    "minecraft:torchflower_crop",
    "minecraft:pitcher_crop",
    "minecraft:dandelion",
    "minecraft:poppy",
    "minecraft:blue_orchid",
    "minecraft:allium",
    "minecraft:azure_bluet",
    "minecraft:red_tulip",
    "minecraft:orange_tulip",
    "minecraft:white_tulip",
    "minecraft:pink_tulip",
    "minecraft:oxeye_daisy",
    "minecraft:cornflower",
    "minecraft:lily_of_the_valley",
    "minecraft:sunflower",
    "minecraft:lilac",
    "minecraft:rose_bush",
    "minecraft:peony",
    "minecraft:torchflower",
    "minecraft:pitcher_plant",
};

constexpr std::string_view kDecoKeywords[] = {
    "_sapling",
    "_leaves",
    "_flower",
    "_tulip",
    "_bush",
    "_crop",
    "_stem",
    "_roots",
    "_sprouts",
    "_vines",
    "_fern",
    "_grass",
};

// 生成传送门时随机撒的装饰（对应 GENERATED_PORTAL_DECO）
constexpr std::string_view kGeneratedDecoIds[] = {
    "minecraft:short_grass",
    "minecraft:fern",
    "minecraft:brown_mushroom",
    "minecraft:red_mushroom",
    "minecraft:blue_orchid",
    "minecraft:azure_bluet",
    "minecraft:lily_of_the_valley",
    "minecraft:oxeye_daisy",
    "minecraft:allium",
    "minecraft:cornflower",
    "minecraft:white_tulip",
    "minecraft:pink_tulip",
    "minecraft:dandelion",
    "minecraft:poppy",
};

bool nameIn(Block const& b, std::string_view const* begin, std::string_view const* end) {
    auto const& name = b.getTypeName();
    for (auto it = begin; it != end; ++it) {
        if (name == *it) {
            return true;
        }
    }
    return false;
}

template <size_t N>
bool nameIn(Block const& b, std::string_view const (&list)[N]) {
    return nameIn(b, std::begin(list), std::end(list));
}

// ---------------------------------------------------------------- 玩家状态
struct PlayerState {
    int     standTicks   = 0; // 站在传送门里的连续 tick 数
    int     cooldown     = 0; // 传送落地后的保护时间
    int64_t lastHintTick = -100000;

    // 传送请求发出后的追踪：确认是否真的换过次元
    bool          pending      = false;
    bool          pendingMoved = false;
    DimensionType pendingDest{0};
    Vec3          pendingPos{};
    int           pendingTicks = 0;
};

// 全局对象都用函数内 static 惰性构造，避免 DLL 静态初始化阶段触碰容器/随机设备
std::unordered_map<std::string, PlayerState>& playerStates() {
    static std::unordered_map<std::string, PlayerState> states;
    return states;
}

uint64_t gRandomState = 0x9E3779B97F4A7C15ull;

uint64_t nextRandom() {
    gRandomState = gRandomState * 6364136223846793005ull + 1442695040888963407ull;
    return gRandomState >> 33;
}

BlockPos toBlockPos(Vec3 const& pos) {
    return BlockPos{
        static_cast<int>(std::floor(pos.x)),
        static_cast<int>(std::floor(pos.y)),
        static_cast<int>(std::floor(pos.z))
    };
}

BlockSource& sourceOf(Dimension& dim) { return dim.getBlockSourceFromMainChunkSource(); }

void setBlock(BlockSource& src, BlockPos const& pos, Block const& block) {
    // 3 = 通知邻居 + 同步客户端
    src.setBlockAndRetainCompatibleBlockActor(pos, block, 3);
}

bool isReplaceable(Block const& b) {
    return b.isAir() || isPoolBlock(b) || isDecoBlock(b) || nameIn(b, kEdgeIds);
}

// ---------------------------------------------------------------- 失败原因
enum class Fail {
    Ok,
    NotWater,
    WaterNotOnSolid,
    BadNeighbour,
    EdgeMissingDeco,
    TooFew,
    TooMany,
    NoPortalBlock,
};

char const* failText(Fail f) {
    switch (f) {
    case Fail::NotWater:
        return "钻石要丢进水里（水池 1 格深、底下有方块）";
    case Fail::WaterNotOnSolid:
        return "水池下方必须是实心方块";
    case Fail::BadNeighbour:
        return "水池边缘只能是草方块/泥土，或继续是水";
    case Fail::EdgeMissingDeco:
        return "水池边缘的草方块上方要有花草/树叶/作物（暮色森林规则）";
    case Fail::TooFew:
        return "水太少，至少要 2x2 共 4 格水";
    case Fail::TooMany:
        return "水太多，最多 64 格";
    case Fail::NoPortalBlock:
        return "行为包没生效：找不到方块 twilightforest:twilight_portal";
    case Fail::Ok:
        return "OK";
    }
    return "?";
}

int topSolidY(BlockSource& src, int x, int z, int fromY, int minY) {
    for (int y = fromY; y >= minY; --y) {
        if (isSturdy(src.getBlock(BlockPos{x, y, z}))) {
            return y;
        }
    }
    return minY;
}

// ---------------------------------------------------------------- 闪电特效
void causeLightning(Dimension& dim, BlockPos const& pos) {
    auto& level = sourceOf(dim).getLevel();
    Vec3  at{static_cast<float>(pos.x) + 0.5f, static_cast<float>(pos.y), static_cast<float>(pos.z) + 0.5f};

    level.playSound(SharedTypes::Legacy::LevelSoundEvent::Thunder, at, 1.0f, 1.0f);
    // 暮色森林默认 destructivePortalLightning = true，即"只有视觉效果"的闪电
    level.spawnParticleEffect("minecraft:basic_flame_particle", at, &dim);
}

// ---------------------------------------------------------------- 搭传送门
// 对应 TFTeleporter.makePortalAt：草地围一圈、脚下垫土、中间 2x2 门、头顶清空、周围撒花草
BlockPos makePortalAt(BlockSource& src, BlockPos pos) {
    Block const* grass  = blockById("minecraft:grass_block");
    Block const* dirt   = blockById("minecraft:dirt");
    Block const* portal = blockById(kPortalBlockId);
    Block const* air    = blockById("minecraft:air");

    if (!grass || !dirt || !portal || !air) {
        return pos;
    }

    static constexpr int kRing[][2] = {
        {-1, -1}, {0, -1}, {1, -1}, {2, -1},
        {-1, 0},            {2, 0},
        {-1, 1},            {2, 1},
        {-1, 2},  {0, 2},  {1, 2},  {2, 2},
    };

    for (auto const& offset : kRing) {
        setBlock(src, BlockPos{pos.x + offset[0], pos.y, pos.z + offset[1]}, *grass);
    }

    for (int dx = 0; dx <= 1; ++dx) {
        for (int dz = 0; dz <= 1; ++dz) {
            BlockPos below{pos.x + dx, pos.y - 1, pos.z + dz};
            if (isReplaceable(src.getBlock(below))) {
                setBlock(src, below, *dirt);
            }
        }
    }

    for (int dx = 0; dx <= 1; ++dx) {
        for (int dz = 0; dz <= 1; ++dz) {
            setBlock(src, BlockPos{pos.x + dx, pos.y, pos.z + dz}, *portal);
        }
    }

    for (int dx = -1; dx <= 2; ++dx) {
        for (int dz = -1; dz <= 2; ++dz) {
            for (int dy = 1; dy <= 5; ++dy) {
                setBlock(src, BlockPos{pos.x + dx, pos.y + dy, pos.z + dz}, *air);
            }
        }
    }

    for (auto const& offset : kRing) {
        Block const* deco = blockById(kGeneratedDecoIds[nextRandom() % std::size(kGeneratedDecoIds)]);
        if (deco != nullptr) {
            setBlock(src, BlockPos{pos.x + offset[0], pos.y + 1, pos.z + offset[1]}, *deco);
        }
    }

    return pos;
}

// ---------------------------------------------------------------- 递归验证水塘
struct BlockPosHash {
    size_t operator()(BlockPos const& p) const noexcept {
        return std::hash<int64_t>{}(
            static_cast<int64_t>(p.x) * 73856093LL ^ static_cast<int64_t>(p.y) * 19349663LL
            ^ static_cast<int64_t>(p.z) * 83492791LL
        );
    }
};

struct BlockPosEqual {
    bool operator()(BlockPos const& a, BlockPos const& b) const noexcept {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }
};

using CheckedMap = std::unordered_map<BlockPos, bool, BlockPosHash, BlockPosEqual>;

// [VanillaCopy] of TFPortalBlock.recursivelyValidatePortal
bool validatePortal(BlockSource& src, BlockPos const& pos, CheckedMap& checked, int& size, Fail& why) {
    if (++size > kMaxPortalSize) {
        why = Fail::TooMany;
        return false;
    }

    static constexpr int kDx[4] = {0, 0, -1, 1};
    static constexpr int kDz[4] = {-1, 1, 0, 0};

    for (int i = 0; i < 4 && size <= kMaxPortalSize; ++i) {
        BlockPos const neighbour{pos.x + kDx[i], pos.y, pos.z + kDz[i]};
        if (checked.contains(neighbour)) {
            continue;
        }

        Block const& state = src.getBlock(neighbour);
        Block const& below = src.getBlock(BlockPos{neighbour.x, neighbour.y - 1, neighbour.z});
        Block const& above = src.getBlock(BlockPos{neighbour.x, neighbour.y + 1, neighbour.z});

        if (isPoolBlock(state)) {
            if (!isSturdy(below)) {
                why = Fail::WaterNotOnSolid;
                return false;
            }
            checked[neighbour] = true;
            if (!validatePortal(src, neighbour, checked, size, why)) {
                return false;
            }
        } else if (isEdgeBlock(state)) {
            if (!isDecoBlock(above)) {
                why = Fail::EdgeMissingDeco;
                return false;
            }
            checked[neighbour] = false;
        } else {
            why = Fail::BadNeighbour;
            return false;
        }
    }

    return true;
}

bool canFormPortal(Block const& state) { return isPoolBlock(state); }

// 对应 TFPortalBlock.tryToCreatePortal
Fail tryCreatePortal(Dimension& dim, BlockPos const& pos) {
    BlockSource& src = sourceOf(dim);

    if (!canFormPortal(src.getBlock(pos))) {
        return Fail::NotWater;
    }
    if (!isSturdy(src.getBlock(BlockPos{pos.x, pos.y - 1, pos.z}))) {
        return Fail::WaterNotOnSolid;
    }

    Block const* portalBlock = blockById(kPortalBlockId);

    CheckedMap checked;
    checked[pos] = true;

    int  size = 0;
    Fail why  = Fail::Ok;
    if (!validatePortal(src, pos, checked, size, why)) {
        return why;
    }
    if (size < kMinPortalSize) {
        return Fail::TooFew;
    }
    if (portalBlock == nullptr) {
        return Fail::NoPortalBlock;
    }

    causeLightning(dim, pos);

    for (auto const& [blockPos, isPool] : checked) {
        if (isPool) {
            setBlock(src, blockPos, *portalBlock);
        }
    }
    return Fail::Ok;
}

// ---------------------------------------------------------------- 掉落物建门
// 漂浮的钻石常常落在水面上方那一格，所以往下找 3 格
std::optional<BlockPos> findPoolUnderItem(BlockSource& src, BlockPos const& itemPos) {
    for (int dy = 0; dy >= -2; --dy) {
        BlockPos const pos{itemPos.x, itemPos.y + dy, itemPos.z};
        if (canFormPortal(src.getBlock(pos))) {
            return pos;
        }
    }
    return std::nullopt;
}

void tryCreateFromItems(Level& level, Player& player, PlayerState& state, uint64_t tick) {
    auto& log = TwilightForest::getInstance().getSelf().getLogger();

    std::vector<ItemActor*> candidates;

    for (Actor* actor : level.getRuntimeActorList()) {
        if (actor == nullptr || !actor->isType(ActorType::ItemEntity)) {
            continue;
        }
        auto* itemActor = static_cast<ItemActor*>(actor);
        if (itemActor->item().getTypeName() != kDiamondId) {
            continue;
        }

        Vec3 const& itemPos   = actor->getPosition();
        Vec3 const& playerPos = player.getPosition();
        float const dx        = itemPos.x - playerPos.x;
        float const dy        = itemPos.y - playerPos.y;
        float const dz        = itemPos.z - playerPos.z;
        if (dx * dx + dy * dy + dz * dz > kItemScanRadius * kItemScanRadius) {
            continue;
        }
        candidates.push_back(itemActor);
    }

    for (ItemActor* candidate : candidates) {
        auto& src  = candidate->getDimension().getBlockSourceFromMainChunkSource();
        auto  pool = findPoolUnderItem(src, toBlockPos(candidate->getPosition()));
        if (!pool.has_value()) {
            continue;
        }

        Fail const result = tryCreatePortal(candidate->getDimension(), *pool);

        if (result == Fail::Ok) {
            candidate->remove();
            player.sendMessage("§5[暮色森林] §d传送门已点亮");
            log.info("玩家 {} 在 {} 用水池 + 钻石造出了暮色传送门", player.getRealName(), pool->toString());
            return;
        }

        if (static_cast<int64_t>(tick) - state.lastHintTick >= kHintInterval) {
            state.lastHintTick = static_cast<int64_t>(tick);
            player.sendMessage(std::string{"§5[暮色森林] §c无法成门："} + failText(result));
            log.info("建门失败于 {}：{}", pool->toString(), failText(result));
        }
        return;
    }
}

// ---------------------------------------------------------------- 次元
std::optional<DimensionType> twilightDimensionType(Level& level) {
    return level.getDimensionManager().tryGetDimensionType(std::string{kDimensionId});
}

std::optional<BlockPos> findExistingPortal(BlockSource& src, int centerX, int centerZ, int yFrom, int yTo) {
    for (int y = yFrom; y >= yTo; --y) {
        for (int dx = -16; dx <= 16; ++dx) {
            for (int dz = -16; dz <= 16; ++dz) {
                if (isPortalBlock(src.getBlock(BlockPos{centerX + dx, y, centerZ + dz}))) {
                    return BlockPos{centerX + dx, y, centerZ + dz};
                }
            }
        }
    }
    return std::nullopt;
}

void teleportPlayer(Level& level, Player& player, PlayerState& state, DimensionType destType) {
    auto& log = TwilightForest::getInstance().getSelf().getLogger();

    auto destDimRef = level.getOrCreateDimension(destType);
    auto destDim    = destDimRef.lock();
    if (!destDim) {
        log.warn("目标次元不存在，传送取消");
        player.sendMessage("§5[暮色森林] §c目标次元不存在，传送取消");
        return;
    }

    BlockSource& src = sourceOf(*destDim);

    BlockPos const origin = toBlockPos(player.getPosition());
    int const      x      = origin.x;
    int const      z      = origin.z;

    auto const tfDim          = twilightDimensionType(level);
    bool const destIsTwilight = tfDim.has_value() && destType == *tfDim;

    std::optional<BlockPos> portalPos;

    if (destIsTwilight) {
        // 先把落点区块铺出来（含地形与植被），免得掉进虚空
        worldgen::ensureChunk(*destDim, x >> 4, z >> 4);
        worldgen::ensureAround(*destDim, BlockPos{x, kFlatStandY, z}, 2);

        portalPos = findExistingPortal(src, x, z, kFlatStandY + 4, kFlatBedrockY);
        if (!portalPos.has_value()) {
            portalPos = makePortalAt(src, BlockPos{x, kFlatStandY, z});
        }
    } else {
        int const surface = topSolidY(src, x, z, 320, -64);
        portalPos         = findExistingPortal(src, x, z, surface + 2, surface - 4);
        if (!portalPos.has_value()) {
            portalPos = makePortalAt(src, BlockPos{x, surface + 1, z});
        }
    }

    BlockPos const target = *portalPos;

    auto const fromDimType = player.getDimensionId();
    Vec3 const toLocation{
        static_cast<float>(target.x) + 0.5f,
        static_cast<float>(target.y),
        static_cast<float>(target.z) + 0.5f
    };

    ChangeDimensionRequest request;
    request.mFromDimensionId = fromDimType;
    request.mToDimensionId   = destType;
    request.mFromLocation    = player.getPosition();
    request.mToLocation      = toLocation;
    request.mUsePortal       = false; // 落点已算好
    request.mRespawn         = false;
    request.mState           = ChangeDimensionRequest::State::PrepareRegion;
    level.requestPlayerChangeDimension(player, std::move(request));

    level.playSound(SharedTypes::Legacy::LevelSoundEvent::Portal, toLocation, 1.0f, 1.0f);

    state.pending      = true;
    state.pendingMoved = false;
    state.pendingDest  = destType;
    state.pendingPos   = toLocation;
    state.pendingTicks = 0;

    player.sendMessage("§5[暮色森林] §d传送中…");

    log.info(
        "玩家 {} 从次元 {} 传送到次元 {} 的 {}",
        player.getRealName(),
        static_cast<int>(fromDimType),
        static_cast<int>(destType),
        target.toString()
    );
}

// 脚部 y 压在方块边界上时 floor 可能落到下一格，所以上下各扫一格
bool insidePortal(BlockSource& src, BlockPos const& feet) {
    for (int dy = -1; dy <= 1; ++dy) {
        if (isPortalBlock(src.getBlock(BlockPos{feet.x, feet.y + dy, feet.z}))) {
            return true;
        }
    }
    return false;
}

void handlePortalTravel(Level& level, Player& player, PlayerState& state, uint64_t tick) {
    auto tfDim = twilightDimensionType(level);

    BlockSource& src  = sourceOf(player.getDimension());
    BlockPos     feet = toBlockPos(player.getPosition());

    if (!insidePortal(src, feet)) {
        state.standTicks = 0;
        return;
    }

    if (state.cooldown > 0) {
        return;
    }

    if (state.standTicks == 0) {
        player.sendMessage("§5[暮色森林] §7检测到传送门，站稳 2 秒…");
    }

    if (++state.standTicks < kPortalDelayTicks) {
        return;
    }
    state.standTicks = 0;

    bool const inTwilight = tfDim.has_value() && player.getDimensionId() == *tfDim;

    if (inTwilight) {
        teleportPlayer(level, player, state, VanillaDimensions::Overworld());
    } else if (tfDim.has_value()) {
        teleportPlayer(level, player, state, *tfDim);
    } else if (static_cast<int64_t>(tick) - state.lastHintTick >= kHintInterval) {
        state.lastHintTick = static_cast<int64_t>(tick);
        TwilightForest::getInstance().getSelf().getLogger().warn(
            "找不到次元 {} —— 行为包的 dimensions/ 没有被识别",
            kDimensionId
        );
        player.sendMessage("§5[暮色森林] §c次元 twilightforest:twilight_forest 没注册上，无法传送");
        state.standTicks = 0;
        return;
    }

    state.cooldown = kReenterCooldown;
}

// 次元维护：补生成区块、把掉进虚空的人拉回来
void maintainTwilightDimension(Level& level, Player& player, DimensionType tfDim) {
    if (player.getDimensionId() != tfDim) {
        return;
    }

    auto dimRef = level.getOrCreateDimension(tfDim);
    auto dim    = dimRef.lock();
    if (!dim) {
        return;
    }

    BlockPos const feet = toBlockPos(player.getPosition());

    worldgen::ensureAround(*dim, feet, 1);

    // 诊断：地层没写进去时给出明确提示（只报一次）
    static bool warnedNoTerrain = false;
    if (!warnedNoTerrain && feet.y >= kFlatBedrockY) {
        BlockSource& src = sourceOf(*dim);
        if (src.getBlock(BlockPos{feet.x, kFlatGrassY, feet.z}).isAir()) {
            warnedNoTerrain = true;
            TwilightForest::getInstance().getSelf().getLogger().warn(
                "暮色次元的地层没有写入成功（{} {}），setBlock 可能被引擎拒绝",
                feet.x,
                feet.z
            );
            player.sendMessage("§5[暮色森林] §c地形没有生成成功，请把 LeviLamina 日志发我");
        }
    }

    if (player.getPosition().y < static_cast<float>(kFlatBedrockY + 1)) {
        player.teleportTo(Vec3{static_cast<float>(feet.x) + 0.5f, static_cast<float>(kFlatStandY), static_cast<float>(feet.z) + 0.5f}, false, 0, 0, false);
        player.sendMessage("§5[暮色森林] §7已把你拉回地面");
    }
}

} // namespace

// ---------------------------------------------------------------- 公开接口
Block const* blockById(std::string_view id) {
    auto const&       registry = BlockTypeRegistry::get();
    HashedString const name{std::string{id}};
    if (registry.lookupByName(name, false) == nullptr) {
        return nullptr;
    }
    return &registry.getDefaultBlockState(name, false);
}

bool isPortalBlock(Block const& b) { return b.getTypeName() == kPortalBlockId; }

bool isPoolBlock(Block const& b) { return nameIn(b, kWaterIds); }

bool isEdgeBlock(Block const& b) { return nameIn(b, kEdgeIds); }

bool isDecoBlock(Block const& b) {
    if (b.isAir() || isPoolBlock(b) || nameIn(b, kEdgeIds)) {
        return false;
    }
    if (nameIn(b, kDecoExactIds)) {
        return true;
    }

    auto const& name = b.getTypeName();
    for (auto keyword : kDecoKeywords) {
        if (name.find(keyword) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool isSturdy(Block const& b) { return !b.isAir() && !isPoolBlock(b) && !isDecoBlock(b); }

bool portalBlockAvailable() { return blockById(kPortalBlockId) != nullptr; }

bool dimensionAvailable(Level& level) { return twilightDimensionType(level).has_value(); }

void onPlayerTick(Level& level, Player& player, uint64_t tick, bool allowCreate) {
    PlayerState& state = playerStates()[player.getUuid().asString()];

    if (state.cooldown > 0) {
        --state.cooldown;
    }

    // 追踪上一次传送是否真的生效
    if (state.pending) {
        if (player.getDimensionId() == state.pendingDest) {
            if (!state.pendingMoved) {
                player.teleportTo(state.pendingPos, false, 0, 0, false);
                state.pendingMoved = true;
            }
            state.pending  = false;
            state.cooldown = kReenterCooldown;
            player.sendMessage("§5[暮色森林] §a已到达");
        } else if (++state.pendingTicks == 20) {
            player.changeDimension(state.pendingDest); // 正式请求没生效时退回 Actor 级切换
        } else if (state.pendingTicks > 60) {
            state.pending = false;
            player.sendMessage("§5[暮色森林] §c传送失败：次元切换没有生效");
        }
    }

    if (allowCreate && tick % kItemScanInterval == 0) {
        tryCreateFromItems(level, player, state, tick);
    }

    handlePortalTravel(level, player, state, tick);

    if (auto tfDim = twilightDimensionType(level); tfDim.has_value()) {
        maintainTwilightDimension(level, player, *tfDim);
    }
}

} // namespace twilightforest
