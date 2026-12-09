#pragma once

#include "lev_format.h"
#include "../cities.h"
#include <array>

// TEXTUREINFO identifies surfaces even on streamed, unnamed models.
struct D1TerrainMaterials {
    enum { sand = 1, barrier = 2 };
    std::array<std::array<unsigned char, 256>, 128> texture{};

    unsigned model(const char *data, int size) const {
        if (size < int(sizeof(MODEL)))
            return 0;
        const auto &mesh = *reinterpret_cast<const MODEL *>(data);
        unsigned flags = 0;
        int pos = mesh.poly_block;
        for (int i = 0; i < mesh.num_polys && pos >= 0 && pos <= size - 3; ++i) {
            const auto *face = reinterpret_cast<const unsigned char *>(data + pos);
            const int type = face[0] & 31, length = kPolySizes[type];
            if (!length || length > size - pos)
                break;
            if (IsTexturedPoly(type) && face[1] < texture.size())
                flags |= texture[face[1]][face[2]];
            pos += length;
        }
        return flags;
    }
};

// Mark the authored horizontal footprint of fixed roadside dividers. Leave street
// furniture and the low, walkable sides of pavement tiles on their normal physics.
inline void MarkRoadBarriers(std::vector<char> &data, unsigned materials) {
    if (!(materials & D1TerrainMaterials::barrier) || data.size() < sizeof(MODEL))
        return;
    auto &m = *reinterpret_cast<const MODEL *>(data.data());
    if ((m.flags2 & (0x800 | 0x8000)) || m.collision_block <= 0 || size_t(m.collision_block) > data.size() - 4)
        return;
    // Bridge dividers can have a large local Y offset. Measure the height of
    // the mesh itself, so a matching texture on a building cannot mark it.
    if (m.instance_number >= 0 || m.vertices < 0 || m.num_vertices <= 0 ||
        size_t(m.vertices) + size_t(m.num_vertices) * sizeof(LEV_SVECTOR) > data.size())
        return;
    const auto *v = reinterpret_cast<const LEV_SVECTOR *>(data.data() + m.vertices);
    int top = v[0].vy, bottom = top;
    for (int i = 1; i < m.num_vertices; ++i) {
        top = std::min(top, int(v[i].vy));
        bottom = std::max(bottom, int(v[i].vy));
    }
    if (bottom - top < 70 || bottom - top > 360)
        return;
    const int count = *reinterpret_cast<const int *>(data.data() + m.collision_block);
    if (count <= 0 || size_t(count) > (data.size() - m.collision_block - 4) / sizeof(COLLISION_PACKET))
        return;
    auto *boxes = reinterpret_cast<COLLISION_PACKET *>(data.data() + m.collision_block + 4);
    for (int i = 0; i < count; ++i) {
        auto &box = boxes[i];
        if (box.type == 0 && std::max(box.xsize, box.zsize) >= 800 && std::min(box.xsize, box.zsize) <= 800 &&
            box.ysize >= 180)
            box.flags |= Driver1::roadBarrierFlag;
    }
}
