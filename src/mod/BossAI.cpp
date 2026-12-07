#include "mod/BossAI.h"

#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/shared_types/legacy/actor/ActorDamageCause.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/ActorHurtResult.h"
#include "mc/world/actor/HurtParameters.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <cmath>
#include <string>
#include <unordered_map>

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

} // namespace twilightforest::bossai
