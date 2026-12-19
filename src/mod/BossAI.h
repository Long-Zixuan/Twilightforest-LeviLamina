#pragma once

#include <cstdint>

class Level;
class Player;

namespace twilightforest::bossai {

enum class Kind : uint8_t { Naga = 0, Lich = 1 };

enum class Scepter : uint8_t { Twilight = 0, Lifedrain = 1, Zombie = 2, Fortification = 3 };

enum class Bow : uint8_t { Triple = 0, Seeker = 1, Ice = 2, Ender = 3 };

// Bosses spawned by world generation are registered here, so the tick handler
// only has to match actor ids instead of parsing entity identifiers.
void registerBoss(uint64_t uniqueId, Kind kind);

// Drives the special moves of the registered bosses every level tick.
void tick(Level& level);

// 玩家使用权杖（右键）时触发对应魔法效果。
void useScepter(Player& player, Scepter type);

// 玩家使用弓（右键）时触发对应箭矢效果。
void useBow(Player& player, Bow type);

} // namespace twilightforest::bossai
