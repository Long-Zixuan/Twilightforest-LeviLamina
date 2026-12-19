#include "mod/BossAI.h"
#include "mod/PortalLogic.h"

#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/deps/shared_types/legacy/actor/ActorDamageCause.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorDefinitionIdentifier.h"
#include "mc/world/actor/ActorFactory.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/actor/HurtParameters.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"

#include "ll/api/service/Bedrock.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace twilightforest::bossai {
namespace {

struct BossState {
    Kind kind = Kind::Naga;

    // naga
    int  phase    = 0; // 0 approach, 1 charge, 2 daze
    int  timer    = 0;
    float dirX    = 0.0f;
    float dirZ    = 0.0f;
    int  cooldown = 0;

    // lich
    int teleportTimer = 120;
    int shootTimer    = 60;
};

std::unordered_map<uint64_t, BossState> gBosses;

Player* nearestPlayer(Level const& level, Vec3 const& pos, float maxDistance) {
    Player* best     = nullptr;
    float   bestDist = maxDistance * maxDistance;

    for (Actor* actor : level.getRuntimeActorList()) {
        if (actor == nullptr || !actor->isPlayer() || !actor->isAlive()) {
            continue;
        }
        Vec3 const& p    = actor->getPosition();
        float       dx   = p.x - pos.x;
        float       dz   = p.z - pos.z;
        float       dist = dx * dx + dz * dz;
        if (dist < bestDist) {
            bestDist = dist;
            best     = static_cast<Player*>(actor);
        }
    }
    return best;
}

void stepToward(Actor& actor, Vec3 const& target, float speed) {
    Vec3 const& pos = actor.getPosition();
    float       dx  = target.x - pos.x;
    float       dy  = target.y - pos.y;
    float       dz  = target.z - pos.z;
    float       len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len < 0.001f) {
        return;
    }
    Vec3 next{pos.x + dx / len * speed, pos.y + dy / len * speed, pos.z + dz / len * speed};
    actor.teleportTo(next, true, 0, 0, false);
}

void hurtPlayer(Player& player, float amount) {
    ActorDamageSource source{SharedTypes::Legacy::ActorDamageCause::Magic, "magic"};
    HurtParameters    params{};
    player.hurt(source, amount, params);
}

// ------------------------------------------------------------------ naga
void tickNaga(Level& level, Actor& naga, BossState& state) {
    Vec3 const& pos = naga.getPosition();

    if (state.cooldown > 0) {
        --state.cooldown;
    }

    Player* target = nearestPlayer(level, pos, 40.0f);
    if (target == nullptr) {
        state.phase = 0;
        state.timer = 0;
        return;
    }

    Vec3 const& tp = target->getPosition();
    float       dx = tp.x - pos.x;
    float       dz = tp.z - pos.z;
    float       d2 = dx * dx + dz * dz;

    switch (state.phase) {
    case 1: { // charge straight ahead
        Vec3 runTo{pos.x + state.dirX * 6.0f, pos.y, pos.z + state.dirZ * 6.0f};
        stepToward(naga, runTo, 0.9f);
        if (d2 < 9.0f && state.cooldown == 0) {
            hurtPlayer(*target, 8.0f);
            state.cooldown = 30;
        }
        if (--state.timer <= 0) {
            state.phase = 2;
            state.timer = 40;
        }
        break;
    }
    case 2: { // dazed, cannot move
        if (--state.timer <= 0) {
            state.phase    = 0;
            state.cooldown = 60;
        }
        break;
    }
    default: {
        stepToward(naga, Vec3{tp.x, tp.y, tp.z}, 0.4f);
        if (d2 < 256.0f) {
            float len = std::sqrt(d2);
            if (len > 0.01f) {
                state.dirX = dx / len;
                state.dirZ = dz / len;
            }
            state.phase = 1;
            state.timer = 25;
        }
        break;
    }
    }
}

// ------------------------------------------------------------------ lich
void tickLich(Level& level, Actor& lich, BossState& state) {
    Vec3 const& pos = lich.getPosition();

    Player* target = nearestPlayer(level, pos, 32.0f);
    if (target == nullptr) {
        return;
    }

    Vec3 const& tp = target->getPosition();
    float       dx = tp.x - pos.x;
    float       dz = tp.z - pos.z;
    float       d2 = dx * dx + dz * dz;

    // blink away when the player closes in, or every 6 seconds
    if (--state.teleportTimer <= 0 || d2 < 36.0f) {
        state.teleportTimer = 120;
        float const angle   = static_cast<float>(state.teleportTimer * 7) * 0.1f;
        Vec3        dest{tp.x + std::cos(angle) * 9.0f, tp.y + 1.0f, tp.z + std::sin(angle) * 9.0f};
        lich.teleportTo(dest, true, 0, 0, true);
        level.spawnParticleEffect("minecraft:basic_flame_particle", dest, &lich.getDimension());
    }

    // magic bolt
    if (--state.shootTimer <= 0) {
        state.shootTimer = 80;
        level.spawnParticleEffect("minecraft:basic_flame_particle", Vec3{tp.x, tp.y + 1.0f, tp.z}, &lich.getDimension());
        hurtPlayer(*target, 6.0f);
    }
}

} // namespace

void registerBoss(uint64_t uniqueId, Kind kind) {
    BossState state{};
    state.kind = kind;
    gBosses[uniqueId] = state;
}

void tick(Level& level) {
    if (gBosses.empty()) {
        return;
    }

    for (Actor* actor : level.getRuntimeActorList()) {
        if (actor == nullptr) {
            continue;
        }
        auto it = gBosses.find(actor->getOrCreateUniqueID().rawID);
        if (it == gBosses.end()) {
            continue;
        }
        if (!actor->isAlive()) {
            gBosses.erase(it);
            continue;
        }
        if (it->second.kind == Kind::Naga) {
            tickNaga(level, *actor, it->second);
        } else {
            tickLich(level, *actor, it->second);
        }
    }
}

void useScepter(Player& player, Scepter type) {
    Level* level = ll::service::getLevel();
    if (level == nullptr) {
        return;
    }

    Vec3 const eye = player.getEyePos();

    // 僵尸权杖：在身边召唤一只僵尸
    if (type == Scepter::Zombie) {
        Vec3 const spawnPos{eye.x, player.getPosition().y, eye.z};
        ActorDefinitionIdentifier const ident{"minecraft:zombie"};
        auto entity = level->getActorFactory().createSpawnedActor(ident, nullptr, spawnPos, Vec2{0.0f, 0.0f});
        if (entity) {
            auto& src = player.getDimension().getBlockSourceFromMainChunkSource();
            level->addEntity(src, std::move(entity));
        }
        return;
    }

    // 堡垒权杖：在身前生成一道 3x3 石砖墙
    if (type == Scepter::Fortification) {
        Block const* brick = twilightforest::blockById("minecraft:stone_bricks");
        if (brick == nullptr) {
            brick = twilightforest::blockById("minecraft:stone");
        }
        if (brick == nullptr) {
            return;
        }

        Vec3 view = player.getViewVector();
        Vec3 forward{view.x, 0.0f, view.z};
        float const flen = std::sqrt(forward.x * forward.x + forward.z * forward.z);
        if (flen < 0.001f) {
            forward = {0.0f, 0.0f, 1.0f};
        } else {
            forward.x /= flen;
            forward.z /= flen;
        }
        Vec3 const right{-forward.z, 0.0f, forward.x};

        Vec3 const& pos = player.getPosition();
        int const   cx  = static_cast<int>(std::floor(pos.x + forward.x * 3.0f));
        int const   cz  = static_cast<int>(std::floor(pos.z + forward.z * 3.0f));
        int const   cy  = static_cast<int>(std::floor(pos.y));

        auto& src = player.getDimension().getBlockSourceFromMainChunkSource();
        for (int dy = 0; dy <= 2; ++dy) {
            for (int dw = -1; dw <= 1; ++dw) {
                int const wx = cx + static_cast<int>(std::lround(right.x * static_cast<float>(dw)));
                int const wz = cz + static_cast<int>(std::lround(right.z * static_cast<float>(dw)));
                BlockPos const p{wx, cy + dy, wz};
                if (src.getBlock(p).isAir()) {
                    src.setBlockAndRetainCompatibleBlockActor(p, *brick, 3);
                }
            }
        }
        return;
    }

    // 找正前方约 57° 锥形内最近的目标
    Vec3       view = player.getViewVector();
    float const len = std::sqrt(view.x * view.x + view.y * view.y + view.z * view.z);
    if (len < 0.001f) {
        return;
    }
    view.x /= len;
    view.y /= len;
    view.z /= len;

    Actor* target   = nullptr;
    float  bestDist = 16.0f * 16.0f;

    for (Actor* actor : level->getRuntimeActorList()) {
        if (actor == nullptr || actor->isPlayer() || !actor->isAlive()) {
            continue;
        }
        Vec3 const& p  = actor->getPosition();
        float       dx = p.x - eye.x;
        float       dy = p.y - eye.y;
        float       dz = p.z - eye.z;
        float const d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > bestDist) {
            continue;
        }
        float const d = std::sqrt(d2);
        if (d < 0.001f) {
            continue;
        }
        float const dot = (dx * view.x + dy * view.y + dz * view.z) / d;
        if (dot < 0.55f) {
            continue;
        }
        bestDist = d2;
        target   = actor;
    }

    if (target == nullptr) {
        return;
    }

    ActorDamageSource source{SharedTypes::Legacy::ActorDamageCause::Magic, "magic"};
    HurtParameters    params{};
    target->hurt(source, 8.0f, params);

    // 汲命权杖：伤害目标的同时治疗自己
    if (type == Scepter::Lifedrain) {
        player.heal(6);
    }

    level->spawnParticleEffect("minecraft:basic_flame_particle", eye, &player.getDimension());
}

void useBow(Player& player, Bow type) {
    Level* level = ll::service::getLevel();
    if (level == nullptr) {
        return;
    }

    Vec3 const eye = player.getEyePos();

    // 末影弓：向前瞬移约 8 格
    if (type == Bow::Ender) {
        Vec3       view = player.getViewVector();
        float const hlen = std::sqrt(view.x * view.x + view.z * view.z);
        if (hlen < 0.001f) {
            return;
        }
        Vec3 const& pos = player.getPosition();
        Vec3        dest{pos.x + view.x / hlen * 8.0f, pos.y, pos.z + view.z / hlen * 8.0f};
        player.teleportTo(dest, true, 0, 0, false);
        level->spawnParticleEffect("minecraft:basic_flame_particle", eye, &player.getDimension());
        return;
    }

    // 收集正前方锥形内的目标，按距离排序
    Vec3       view = player.getViewVector();
    float const len = std::sqrt(view.x * view.x + view.y * view.y + view.z * view.z);
    if (len < 0.001f) {
        return;
    }
    view.x /= len;
    view.y /= len;
    view.z /= len;

    float const maxDist  = (type == Bow::Seeker) ? 24.0f : 18.0f;
    int const   maxCount = (type == Bow::Triple) ? 3 : 1;

    std::vector<std::pair<float, Actor*>> candidates;
    for (Actor* actor : level->getRuntimeActorList()) {
        if (actor == nullptr || actor->isPlayer() || !actor->isAlive()) {
            continue;
        }
        Vec3 const& p  = actor->getPosition();
        float       dx = p.x - eye.x;
        float       dy = p.y - eye.y;
        float       dz = p.z - eye.z;
        float const d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > maxDist * maxDist) {
            continue;
        }
        float const d = std::sqrt(d2);
        if (d < 0.001f) {
            continue;
        }
        float const dot = (dx * view.x + dy * view.y + dz * view.z) / d;
        if (dot < 0.6f) {
            continue;
        }
        candidates.emplace_back(d2, actor);
    }

    if (candidates.empty()) {
        return;
    }

    std::sort(candidates.begin(), candidates.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
    int const hitCount = std::min(static_cast<int>(candidates.size()), maxCount);

    ActorDamageSource source{SharedTypes::Legacy::ActorDamageCause::Magic, "arrow"};
    HurtParameters    params{};
    for (int i = 0; i < hitCount; ++i) {
        candidates[i].second->hurt(source, (type == Bow::Triple) ? 4.0f : 6.0f, params);
    }

    level->spawnParticleEffect("minecraft:basic_flame_particle", eye, &player.getDimension());
}

} // namespace twilightforest::bossai
