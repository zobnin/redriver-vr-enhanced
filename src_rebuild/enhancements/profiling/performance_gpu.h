#pragma once

// All calls belong to the render thread and its current GLES context.
namespace QuestGpuProfile {
enum class Pass { Frame, Eye, Sky, City, Water, Opaque, World, Fade, Effects, Shadows, Hud };

void beginFrame(int frame);
void setEye(int eye);
void endFrame();
void finish();

namespace detail {
extern int selectedPass;
bool startQuery(Pass pass);
void endQuery();
}

class Scope {
public:
    explicit Scope(Pass pass)
        : active(detail::selectedPass == static_cast<int>(pass) && detail::startQuery(pass)) {}
    ~Scope() { if (active) detail::endQuery(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    bool active;
};
}
