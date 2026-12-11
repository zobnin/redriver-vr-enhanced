#pragma once
#include <array>

namespace Driver1 {
void clearSceneryCollision();
void cacheSceneryCollision(const std::array<const MODEL*, MAX_MODEL_SLOTS>& models, int count);
} // namespace Driver1
