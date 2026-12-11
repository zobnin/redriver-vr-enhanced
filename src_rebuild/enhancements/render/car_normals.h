#pragma once

#include <cstdint>
#include <vector>

// Shading normals for the low-polygon car bodies.
//
// The disc models give each vertex one normal averaged over every face around it,
// so a flat door is shaded as if it bulged towards the roof and the sills, and
// the gradient follows the triangulation. Here the corners around a vertex share
// a normal only across edges flatter than a crease angle, and each face counts
// with its area and the angle of its corner: a wide flat panel keeps its own
// direction, a narrow bevel takes up the curvature, and sharp body lines stay sharp.
namespace CarNormals {

struct Vec {
    float x, y, z;
};

// A painted polygon of the body: a triangle or a quad, with mesh vertex indices.
struct Face {
    uint8_t v[4]{};
    uint8_t count{};
};

constexpr int maxSlots = 512;
// Highlights roll over bumper, boot and bonnet edges; square corners and folds stay hard.
constexpr float creaseDegrees = 80.f;

struct Mesh {
    std::vector<Face> faces;
    // Corners (face * 4 + corner) sharing one normal: slot s owns corners[slotStart[s] .. slotStart[s+1]).
    std::vector<uint16_t> slotStart, corners;
    // The slot of each corner, indexed by face * 4 + corner.
    std::vector<uint16_t> cornerSlot;
    // -1 when the faces wind clockwise as seen from outside.
    float winding = 1.f;

    int slots() const { return slotStart.empty() ? 0 : int(slotStart.size()) - 1; }
};

// Groups the corners of mesh.faces. Fails, leaving no slots, when they need more than limit normals.
bool build(Mesh& mesh, const Vec* vertices, float crease = creaseDegrees, int limit = maxSlots);

// One unit normal per slot for the given, possibly dented, vertices. A slot whose
// faces have all collapsed receives a zero vector.
void evaluate(const Mesh& mesh, const Vec* vertices, Vec* normals);

// Area-weighted normal of a face (twice its area long), following mesh.winding.
Vec faceNormal(const Mesh& mesh, const Face& face, const Vec* vertices);

} // namespace CarNormals
