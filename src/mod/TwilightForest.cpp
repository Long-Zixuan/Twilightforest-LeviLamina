#include "mod/TwilightForest.h"

#include "mod/PortalLogic.h"
#include "mod/BossAI.h"
#include "mod/WorldGen.h"

#include "fmt/format.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/player/PlayerUseItemEvent.h"
#include "ll/api/event/server/ServerStartedEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace twilightforest {

namespace {
uint64_t gLevelTick = 0;

// 隔离测试开关：false = 不生成 BOSS、也不跑 BOSS AI。
// 用来判断崩溃到底来自建筑生成还是 BOSS 逻辑。
constexpr bool kBossContentEnabled = true;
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

namespace {
void registerLocateCommand() {
    // /tffind —— 定位最近的巫妖塔 / 娜迦庭院（结构位置是确定性的，不需要区块已生成）
    {
        auto& cmd = ll::command::CommandRegistrar::getServerInstance().getOrCreateCommand(
            "tffind",
            "Locate the nearest Twilight Forest landmark",
            CommandPermissionLevel::GameDirectors
        );


        // /tfspawn —— 在玩家面前直接生成两个 BOSS（调试用，确认实体能不能创建）
        auto& spawnCmd = ll::command::CommandRegistrar::getServerInstance().getOrCreateCommand(
            "tfspawn",
            "Spawn the Twilight Forest bosses in front of you (debug)",
            CommandPermissionLevel::GameDirectors
        );
        spawnCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
            auto* entity = origin.getEntity();
            if (entity == nullptr) {
                output.success("no entity");
                return;
            }
            Level&     level = *ll::service::getLevel();
            Dimension& dim   = entity->getDimension();
            Vec3 const pos   = entity->getPosition();

            bool const naga = worldgen::spawnBossNow(level, dim, Vec3{pos.x + 3.0f, pos.y, pos.z}, false);
            bool const lich = worldgen::spawnBossNow(level, dim, Vec3{pos.x - 3.0f, pos.y, pos.z}, true);
            output.success(std::string{"naga="} + (naga ? "ok" : "fail") + " lich=" + (lich ? "ok" : "fail"));
        });
        cmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
            BlockPos const from = origin.getBlockPosition();

            auto const i18n = [](char const* key) {
                return std::string{ll::i18n::getInstance().get(key, ll::i18n::getDefaultLocaleCode())};
            };

            // manual placeholder substitution: fmt::format with a runtime string did
            // not substitute here, so keep it simple and dependency free
            auto fill = [](std::string tmpl, std::vector<std::string> const& vals) {
                for (size_t i = 0; i < vals.size(); ++i) {
                    std::string const ph = "{" + std::to_string(i) + "}";
                    size_t            pos;
                    while ((pos = tmpl.find(ph)) != std::string::npos) {
                        tmpl.replace(pos, ph.size(), vals[i]);
                    }
                }
                return tmpl;
            };

            // No template placeholders at all: build the line directly so nothing can
            // be left unsubstituted, whatever the i18n / output layer does.
            auto report = [&](bool tower, char const* missingKey) {
                auto const  found = worldgen::findNearestStructure(from.x, from.z, tower);
                std::string kind  = i18n(tower ? "tf.command.lich" : "tf.command.naga");

                if (!found) {
                    output.success(fill(i18n(missingKey), {kind}));
                    return;
                }

                int const dx   = found->x - from.x;
                int const dz   = found->z - from.z;
                int const dist = static_cast<int>(std::sqrt(static_cast<double>(dx * dx + dz * dz)));

                output.success(
                    kind + "  X=" + std::to_string(found->x) + "  Y=" + std::to_string(found->y) + "  Z="
                    + std::to_string(found->z) + "  (distance " + std::to_string(dist) + ")"
                );
            };

            report(false, "tf.command.not_found");
            report(true, "tf.command.not_found");
        });
    }
}
} // namespace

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

    // 权杖/弓：右键使用触发对应效果
    ll::event::EventBus::getInstance().emplaceListener<ll::event::player::PlayerUseItemEvent>(
        [](ll::event::player::PlayerUseItemEvent& event) {
            std::string const name = event.item().getTypeName();

            bossai::Scepter scepter;
            bool            isScepter = true;
            if (name == "twilightforest:twilight_scepter") {
                scepter = bossai::Scepter::Twilight;
            } else if (name == "twilightforest:lifedrain_scepter") {
                scepter = bossai::Scepter::Lifedrain;
            } else if (name == "twilightforest:zombie_scepter") {
                scepter = bossai::Scepter::Zombie;
            } else if (name == "twilightforest:fortification_scepter") {
                scepter = bossai::Scepter::Fortification;
            } else {
                isScepter = false;
            }
            if (isScepter) {
                bossai::useScepter(event.self(), scepter);
                return;
            }

            bossai::Bow bow;
            if (name == "twilightforest:triple_bow") {
                bow = bossai::Bow::Triple;
            } else if (name == "twilightforest:seeker_bow") {
                bow = bossai::Bow::Seeker;
            } else if (name == "twilightforest:ice_bow") {
                bow = bossai::Bow::Ice;
            } else if (name == "twilightforest:ender_bow") {
                bow = bossai::Bow::Ender;
            } else {
                return;
            }
            bossai::useBow(event.self(), bow);
        }
    );

    ll::event::EventBus::getInstance().emplaceListener<ll::event::server::ServerStartedEvent>(
        [](ll::event::server::ServerStartedEvent&) {
            // 命令注册表只有在服务器起来之后才可用，放在这里注册可避免开服前崩溃
            registerLocateCommand();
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

            if (kBossContentEnabled) {
                // 排队的 BOSS 生成（区块生成阶段不能直接 addEntity）
                worldgen::flushPendingBossSpawns(level);

                // 排队的被动生物生成（森林里的野猪等）
                worldgen::flushPendingPassiveSpawns(level);

                // 娜迦 / 巫妖的特殊行为
                bossai::tick(level);
            }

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
