#include "mod/TwilightForest.h"

#include "mod/PortalLogic.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <cstdint>

namespace twilightforest {

namespace {
uint64_t gLevelTick = 0;
}

TwilightForest& TwilightForest::getInstance() {
    static TwilightForest instance;
    return instance;
}

bool TwilightForest::load() {
    // 这里刻意不碰任何 Bedrock 对象：模组加载时方块注册表/世界都还没准备好，
    // 在 load() 里查方块表会直接把游戏带崩。
    if (auto res = ll::i18n::getInstance().load(getSelf().getLangDir()); !res) {
        getSelf().getLogger().error("i18n load failed");
        res.error().log(getSelf().getLogger());
    }

    getSelf().getLogger().info("Twilight Forest loaded.");
    return true;
}

bool TwilightForest::enable() {
    ll::event::EventBus::getInstance().emplaceListener<ll::event::player::PlayerJoinEvent>(
        [](ll::event::player::PlayerJoinEvent& event) {
            // 进服就给一行提示：既能确认模组活着，也顺便告诉玩家规则
            event.self().sendMessage("§5[暮色森林] §7模组已加载 §8| §7把钻石丢进 §f2×2 以上§7 的水池即可开门");
            if (!portalBlockAvailable()) {
                event.self().sendMessage(
                    "§5[暮色森林] §c行为包没有生效：找不到 twilightforest:twilight_portal，"
                    "请在世界的「行为包/资源包」里启用 Twilight Forest 两个包"
                );
                TwilightForest::getInstance().getSelf().getLogger().warn(
                    "twilightforest:twilight_portal 未注册 —— 行为包未启用"
                );
            }
            if (auto lvl = ll::service::getLevel(); lvl && !dimensionAvailable(*lvl)) {
                event.self().sendMessage(
                    "§5[暮色森林] §c次元 twilightforest:twilight_forest 没注册上 —— "
                    "行为包的 dimensions/twilight_forest.json 没被识别"
                );
                TwilightForest::getInstance().getSelf().getLogger().warn(
                    "twilightforest:twilight_forest 次元未注册 —— 维度定义未被游戏识别"
                );
            }
        }
    );

    ll::event::EventBus::getInstance().emplaceListener<ll::event::world::ServerLevelTickEvent>(
        [](ll::event::world::ServerLevelTickEvent& event) {
            ++gLevelTick;

            Level&         level = event.level();
            uint64_t const tick  = gLevelTick;

            level.forEachPlayer([&level, tick](Player& player) {
                onPlayerTick(level, player, tick, true);
                return true;
            });

            // 暮色次元锁夜（玩家在次元里时把世界时间钉在夜里）
            updateTwilightNight(level);
        }
    );

    getSelf().getLogger().info("Twilight Forest enabled (level tick + join listener active).");
    return true;
}

bool TwilightForest::disable() {
    getSelf().getLogger().debug("Disabling...");
    return true;
}

} // namespace twilightforest

LL_REGISTER_MOD(twilightforest::TwilightForest, twilightforest::TwilightForest::getInstance());
