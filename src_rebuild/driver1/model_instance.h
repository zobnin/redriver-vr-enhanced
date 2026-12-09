#pragma once

namespace Driver1 {
// An instance owns its polygons/materials but its parent can itself be an
// instance. Only the terminal model stores vertices, normals and collision.
template<class Lookup>
int geometryOwner(int index, int count, Lookup modelAt) {
    for (int left = count; left > 0 && unsigned(index) < unsigned(count); --left) {
        const auto* model = modelAt(index);
        if (!model) break;
        if (model->instance_number == -1) return index;
        index = model->instance_number;
    }
    return -1;
}
}
