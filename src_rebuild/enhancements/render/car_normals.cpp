#include "car_normals.h"

#include <array>
#include <cmath>
#include <numeric>

namespace CarNormals {
namespace {

Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(Vec a) { return std::sqrt(dot(a, a)); }

int previous(const Face& face, int corner) { return face.v[(corner + face.count - 1) % face.count]; }
int next(const Face& face, int corner) { return face.v[(corner + 1) % face.count]; }

int find(std::vector<int>& parent, int i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
}

} // namespace

Vec faceNormal(const Mesh& mesh, const Face& face, const Vec* vertices) {
    // Newell's method: a non-planar quad receives the normal of its mean plane.
    Vec sum{};
    for (int i = 0; i < face.count; ++i) {
        const Vec a = vertices[face.v[i]], b = vertices[next(face, i)];
        sum = sum + Vec{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    }
    return sum * mesh.winding;
}

bool build(Mesh& mesh, const Vec* vertices, float crease, int limit) {
    mesh.slotStart.clear();
    mesh.corners.clear();
    mesh.cornerSlot.assign(mesh.faces.size() * 4, 0);

    const float smooth = std::cos(crease * 3.14159265f / 180.f);
    std::vector<Vec> normals(mesh.faces.size());
    std::vector<bool> valid(mesh.faces.size());
    for (size_t f = 0; f < mesh.faces.size(); ++f) {
        const Vec n = faceNormal(mesh, mesh.faces[f], vertices);
        const float l = length(n);
        valid[f] = l > 1e-6f;
        normals[f] = valid[f] ? n * (1.f / l) : Vec{};
    }

    std::array<std::vector<int>, 256> around;
    for (size_t f = 0; f < mesh.faces.size(); ++f)
        for (int k = 0; k < mesh.faces[f].count; ++k)
            around[mesh.faces[f].v[k]].push_back(int(f * 4 + k));

    std::vector<int> parent;
    std::vector<int> slotOfRoot;
    for (int vertex = 0; vertex < 256; ++vertex) {
        const auto& corners = around[vertex];
        if (corners.empty()) continue;
        parent.resize(corners.size());
        std::iota(parent.begin(), parent.end(), 0);
        // Faces around the vertex meeting along an edge through it.
        auto adjacent = [&](int i, int j) {
            const Face& a = mesh.faces[corners[i] / 4];
            const Face& b = mesh.faces[corners[j] / 4];
            const int pa = previous(a, corners[i] % 4), na = next(a, corners[i] % 4);
            const int pb = previous(b, corners[j] % 4), nb = next(b, corners[j] % 4);
            return pa == pb || pa == nb || na == pb || na == nb;
        };
        for (size_t i = 0; i < corners.size(); ++i)
            for (size_t j = i + 1; j < corners.size(); ++j) {
                const int fi = corners[i] / 4, fj = corners[j] / 4;
                if (fi != fj && valid[fi] && valid[fj] && dot(normals[fi], normals[fj]) >= smooth && adjacent(i, j))
                    parent[find(parent, int(i))] = find(parent, int(j));
            }
        // A collapsed face takes the normal of a neighbour, without joining two groups.
        for (size_t i = 0; i < corners.size(); ++i) {
            if (valid[corners[i] / 4]) continue;
            for (size_t j = 0; j < corners.size(); ++j)
                if (valid[corners[j] / 4] && adjacent(i, j)) {
                    parent[i] = find(parent, int(j));
                    break;
                }
        }
        // Store each slot's corners contiguously, in slot order.
        slotOfRoot.assign(corners.size(), -1);
        for (size_t i = 0; i < corners.size(); ++i) {
            const int root = find(parent, int(i));
            if (slotOfRoot[root] >= 0) continue;
            slotOfRoot[root] = int(mesh.slotStart.size());
            mesh.slotStart.push_back(uint16_t(mesh.corners.size()));
            for (size_t j = i; j < corners.size(); ++j)
                if (find(parent, int(j)) == root) {
                    mesh.cornerSlot[corners[j]] = uint16_t(slotOfRoot[root]);
                    mesh.corners.push_back(uint16_t(corners[j]));
                }
        }
        if (int(mesh.slotStart.size()) > limit) {
            mesh.slotStart.clear();
            mesh.corners.clear();
            return false;
        }
    }
    mesh.slotStart.push_back(uint16_t(mesh.corners.size()));
    return true;
}

void evaluate(const Mesh& mesh, const Vec* vertices, Vec* normals) {
    std::vector<Vec> face(mesh.faces.size());
    for (size_t f = 0; f < mesh.faces.size(); ++f)
        face[f] = faceNormal(mesh, mesh.faces[f], vertices);

    for (int s = 0; s < mesh.slots(); ++s) {
        Vec weighted{}, plain{};
        for (int i = mesh.slotStart[s]; i < mesh.slotStart[s + 1]; ++i) {
            const int f = mesh.corners[i] / 4, k = mesh.corners[i] % 4;
            const Face& polygon = mesh.faces[f];
            const Vec centre = vertices[polygon.v[k]];
            const Vec a = vertices[previous(polygon, k)] - centre, b = vertices[next(polygon, k)] - centre;
            const float angle = std::atan2(length(cross(a, b)), dot(a, b));
            // face[f] is twice the area long: area times corner angle.
            weighted = weighted + face[f] * angle;
            const float l = length(face[f]);
            if (l > 0.f) plain = plain + face[f] * (1.f / l);
        }
        float l = length(weighted);
        if (l <= 1e-12f) {
            weighted = plain;
            l = length(weighted);
        }
        normals[s] = l > 1e-6f ? weighted * (1.f / l) : Vec{};
    }
}

} // namespace CarNormals
