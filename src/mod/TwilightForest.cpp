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
    // 只保留日志，不再往聊天栏发消息
    ll::event::EventBus::getInstance().emplaceListener<ll::event::player::PlayerJoinEvent>(
        [](ll::event::player::PlayerJoinEvent& event) {
            auto& log = TwilightForest::getInstance().getSelf().getLogger();

            if (!portalBlockAvailable()) {
                log.warn("{}", ll::i18n::getInstance().get("tf.log.no_portal_block", ll::i18n::getDefaultLocaleCode()));
            }
            if (auto lvl = ll::service::getLevel(); lvl && !dimensionAvailable(*lvl)) {
                log.warn("{}", ll::i18n::getInstance().get("tf.log.no_dimension", ll::i18n::getDefaultLocaleCode()));
            }
            (void)event;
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
