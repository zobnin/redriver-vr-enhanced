#include "driver2.h"
#include "scenery_collision.h"
#include "driver1/model_instance.h"
#include "C/mission.h"
#include "C/models.h"
#include <cstring>
#include <vector>

namespace {
// A streamed instance owns its flags, but can borrow the packets of a parent
// that is unloaded before the next physics tick.
std::vector<std::vector<char>> collisionModels;
int collisionCity = -1;
} // namespace

void Driver1::restoreSingleCollisionBox(MODEL& model, int size) {
    // Earlier imports set the count to zero but left the single clamped box in
    // its original slot. Restore it before the model is used.
    if (model.collision_block < int(sizeof(MODEL)) || size < model.collision_block ||
        size - model.collision_block < int(sizeof(int) + sizeof(COLLISION_PACKET))) return;
    auto* count = reinterpret_cast<int*>(reinterpret_cast<char*>(&model) + model.collision_block);
    const auto* box = reinterpret_cast<const COLLISION_PACKET*>(count + 1);
    if (*count == 0 && box->type == COLLISION_BOX && box->xsize > 0 && box->ysize > 0 && box->zsize > 0)
        *count = 1;
}

void Driver1::clearSceneryCollision() {
    collisionCity = -1;
    collisionModels.clear();
}

void Driver1::cacheSceneryCollision(const std::array<const MODEL*, MAX_MODEL_SLOTS>& models, int modelCount) {
    clearSceneryCollision();
    if (unsigned(modelCount) > models.size()) return;
    collisionCity = GameLevel;
    collisionModels.resize(modelCount);
    for (int i = 0; i < modelCount; ++i) {
        const MODEL* model = models[i];
        if (!model || model == &dummyModel) continue;
        const int root = geometryOwner(i, modelCount,
            [&](int id) { return models[id] == &dummyModel ? nullptr : models[id]; });
        if (root < 0 || models[root]->collision_block <= 0) continue;
        const MODEL* owner = models[root];
        const char* packets = reinterpret_cast<const char*>(owner) + owner->collision_block;
        int count;
        memcpy(&count, packets, sizeof(count));
        if (count <= 0) continue;
        auto& copy = collisionModels[i];
        const size_t bytes = sizeof(count) + size_t(count) * sizeof(COLLISION_PACKET);
        copy.resize(sizeof(MODEL) + bytes);
        MODEL header = *model;
        header.instance_number = -1;
        header.collision_block = sizeof(MODEL);
        memcpy(copy.data(), &header, sizeof(header));
        memcpy(copy.data() + sizeof(header), packets, bytes);
    }
}

MODEL* SceneryCollisionModel(int type) {
    if (unsigned(type) >= MAX_MODEL_SLOTS) return &dummyModel;
    MODEL* live = modelpointers[type];
    if (collisionCity != GameLevel || unsigned(type) >= collisionModels.size() || collisionModels[type].empty())
        return live;
    if (live && live != &dummyModel && live->collision_block > 0) {
        if (live->instance_number < 0) return live;
        if (unsigned(live->instance_number) < MAX_MODEL_SLOTS) {
            const MODEL* parent = modelpointers[live->instance_number];
            if (parent && parent->collision_block > 0) return live;
        }
    }
    return reinterpret_cast<MODEL*>(collisionModels[type].data());
}
