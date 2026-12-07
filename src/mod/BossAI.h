#pragma once

#include <cstdint>

class Level;

namespace twilightforest::bossai {

enum class Kind : uint8_t { Naga = 0, Lich = 1 };

// Bosses spawned by world generation are registered here, so the tick handler
// only has to match actor ids instead of parsing entity identifiers.
void registerBoss(uint64_t uniqueId, Kind kind);

// Drives the special moves of the registered bosses every level tick.
void tick(Level& level);

} // namespace twilightforest::bossai
