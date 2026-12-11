#undef NDEBUG
#include <cassert>
#include <cmath>
#include <vector>
#include "car_normals.h"

using namespace CarNormals;

namespace {

float angle(Vec a, Vec b) {
    const float d = a.x*b.x + a.y*b.y + a.z*b.z;
    const float la = std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z), lb = std::sqrt(b.x*b.x + b.y*b.y + b.z*b.z);
    return std::acos(std::fmax(-1.f, std::fmin(1.f, d / (la*lb)))) * 180.f / 3.14159265f;
}

Face quad(int a, int b, int c, int d) { return {{uint8_t(a), uint8_t(b), uint8_t(c), uint8_t(d)}, 4}; }
Face triangle(int a, int b, int c) { return {{uint8_t(a), uint8_t(b), uint8_t(c), 0}, 3}; }

Vec slotNormal(const Mesh& mesh, const std::vector<Vec>& normals, int face, int corner) {
    return normals[mesh.cornerSlot[face*4 + corner]];
}

} // namespace

int main() {
    // A box keeps hard edges: every corner shades with its own face.
    {
        const Vec v[] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
        Mesh mesh;
        mesh.faces = {quad(0,3,2,1), quad(4,5,6,7), quad(0,1,5,4), quad(2,3,7,6), quad(1,2,6,5), quad(0,4,7,3)};
        assert(build(mesh, v));
        assert(mesh.slots() == 24);
        std::vector<Vec> n(mesh.slots());
        evaluate(mesh, v, n.data());
        for (int f = 0; f < 6; ++f) {
            const Vec face = faceNormal(mesh, mesh.faces[f], v);
            for (int k = 0; k < 4; ++k) assert(angle(slotNormal(mesh, n, f, k), face) < .01f);
        }
        // Outward, as the faces wind anticlockwise from outside.
        assert(slotNormal(mesh, n, 1, 0).z > .99f);
    }

    // A wide panel next to a narrow bevel: the panel stays flat, the bevel bends.
    {
        const float s = std::sin(.5f), c = std::cos(.5f); // about 29 degrees
        const Vec p[] = {{0,0,0},{10,0,0},{10,10,0},{0,10,0},{10+c,0,-s},{10+c,10,-s}};
        Mesh mesh;
        mesh.faces = {quad(0,1,2,3), quad(1,4,5,2)};
        assert(build(mesh, p));
        assert(mesh.slots() == 6);
        std::vector<Vec> n(mesh.slots());
        evaluate(mesh, p, n.data());
        const Vec panel = faceNormal(mesh, mesh.faces[0], p), bevel = faceNormal(mesh, mesh.faces[1], p);
        assert(angle(panel, bevel) > 28.f);
        // The shared edge leans less than 3 degrees away from the panel.
        assert(angle(slotNormal(mesh, n, 0, 1), panel) < 3.f);
        assert(angle(slotNormal(mesh, n, 0, 0), panel) < .01f);
        assert(angle(slotNormal(mesh, n, 1, 1), bevel) < .01f);
        // Both faces use one normal along the shared edge.
        assert(mesh.cornerSlot[0*4 + 1] == mesh.cornerSlot[1*4 + 0]);
    }

    // A twelve-sided tube is curved, not faceted.
    {
        std::vector<Vec> v;
        for (int i = 0; i < 12; ++i) {
            const float a = i * 3.14159265f / 6;
            v.push_back({std::cos(a), std::sin(a), 0});
            v.push_back({std::cos(a), std::sin(a), 4});
        }
        Mesh mesh;
        for (int i = 0; i < 12; ++i) {
            const int j = (i + 1) % 12;
            mesh.faces.push_back(quad(2*i, 2*j, 2*j+1, 2*i+1));
        }
        assert(build(mesh, v.data()));
        assert(mesh.slots() == 24);
        std::vector<Vec> n(mesh.slots());
        evaluate(mesh, v.data(), n.data());
        if (slotNormal(mesh, n, 0, 0).x < 0) mesh.winding = -1, evaluate(mesh, v.data(), n.data());
        for (int i = 0; i < 12; ++i) {
            const Vec radial = v[2*i];
            assert(angle(slotNormal(mesh, n, i, 0), {radial.x, radial.y, 0}) < .01f);
        }
    }

    // Faces meeting only at a vertex, a collapsed face and a dent.
    {
        std::vector<Vec> v = {{0,0,0},{1,0,0},{0,1,0},{-1,0,0},{0,-1,0},{1,0,0}};
        Mesh mesh;
        mesh.faces = {triangle(0,1,2), triangle(0,3,4), triangle(0,1,5)};
        assert(build(mesh, v.data()));
        // The flat triangles touch at one point and keep separate normals there.
        assert(mesh.cornerSlot[0] != mesh.cornerSlot[4]);
        // The degenerate triangle shares the normal of its neighbour across the edge 0-1.
        assert(mesh.cornerSlot[8] == mesh.cornerSlot[0]);
        std::vector<Vec> n(mesh.slots());
        v[2].z = 1; // Push a vertex: the normals follow the dented surface.
        evaluate(mesh, v.data(), n.data());
        assert(angle(slotNormal(mesh, n, 0, 0), faceNormal(mesh, mesh.faces[0], v.data())) < .01f);
    }

    // Too many normals.
    {
        const Vec v[] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
        Mesh mesh;
        mesh.faces = {quad(0,3,2,1), quad(4,5,6,7), quad(0,1,5,4), quad(2,3,7,6), quad(1,2,6,5), quad(0,4,7,3)};
        assert(!build(mesh, v, creaseDegrees, 23));
        assert(mesh.slots() == 0);
        assert(build(mesh, v, 100.f, 8));
        assert(mesh.slots() == 8);
    }
    return 0;
}
