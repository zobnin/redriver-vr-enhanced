#include "performance_gpu.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include "port_log.h"
#include <array>
#include <cstring>
#include <ctime>

namespace QuestGpuProfile {
namespace {
constexpr char tag[] = "QuestPerf";
constexpr const char* names[] = {"frame", "eye", "sky", "city", "water", "opaque", "world",
                                 "fade", "effects", "shadows", "hud"};
constexpr unsigned passCount = sizeof(names) / sizeof(names[0]);
static_assert(static_cast<unsigned>(Pass::Hud) + 1 == passCount);

struct Timer {
    PFNGLGENQUERIESEXTPROC generate{};
    PFNGLDELETEQUERIESEXTPROC destroy{};
    PFNGLBEGINQUERYEXTPROC begin{};
    PFNGLENDQUERYEXTPROC end{};
    PFNGLGETQUERYIVEXTPROC info{};
    PFNGLGETQUERYOBJECTUIVEXTPROC available{};
    PFNGLGETQUERYOBJECTUI64VEXTPROC result{};
};
struct Sample {
    Pass pass{};
    int frame{}, eye{};
    GLuint64 cpuNs{}, gpuNs{};
    bool invalid{};
};
constexpr unsigned capacity = 96;
struct Profiler {
    Timer timer;
    std::array<GLuint,capacity> ids{};
    std::array<Sample,capacity> samples{};
    EGLContext context = EGL_NO_CONTEXT;
    unsigned head{}, pending{}, frames{}, disjoint{}, dropped{}, issued{}, reported{};
    int frame{}, eye = -1;
    GLuint64 cpuStart{};
    bool attempted{}, supported{}, active{};
} profile;

template<typename T>
bool load(T& function, const char* name) {
    function = reinterpret_cast<T>(eglGetProcAddress(name));
    return function != nullptr;
}
bool initialize() {
    profile.attempted = true;
    profile.context = eglGetCurrentContext();
    if (profile.context == EGL_NO_CONTEXT) return false;
    GLint extensions = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
    bool supported = false;
    for (GLint i = 0; i < extensions && !supported; ++i) {
        const auto* extension = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
        supported = extension && !std::strcmp(extension, "GL_EXT_disjoint_timer_query");
    }
    auto& t = profile.timer;
    if (!supported || !load(t.generate,"glGenQueriesEXT") || !load(t.destroy,"glDeleteQueriesEXT") ||
        !load(t.begin,"glBeginQueryEXT") || !load(t.end,"glEndQueryEXT") || !load(t.info,"glGetQueryivEXT") ||
        !load(t.available,"glGetQueryObjectuivEXT") || !load(t.result,"glGetQueryObjectui64vEXT")) return false;
    GLint bits = 0;
    t.info(GL_TIME_ELAPSED_EXT, GL_QUERY_COUNTER_BITS_EXT, &bits);
    if (bits <= 0) return false;
    t.generate(capacity, profile.ids.data());
    return true;
}
GLuint64 clockNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return GLuint64(t.tv_sec)*1000000000ull + t.tv_nsec;
}

void drain() {
    // Only ask for a result after availability is established. Retain newer
    // queries until the oldest completes instead of stalling the render thread.
    unsigned count = 0;
    for (; count < profile.pending; ++count) {
        const unsigned i = (profile.head + count) % capacity;
        GLuint ready = 0;
        profile.timer.available(profile.ids[i], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
        if (!ready) break;
        if (!profile.samples[i].invalid)
            profile.timer.result(profile.ids[i], GL_QUERY_RESULT_EXT, &profile.samples[i].gpuNs);
    }
    // This flag covers the interval since its previous read. Check after
    // collecting ready values and invalidate outstanding work across a disjoint.
    GLint disjoint = 0;
    glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
    if (disjoint) {
        ++profile.disjoint;
        for (unsigned j = 0; j < profile.pending; ++j)
            profile.samples[(profile.head+j)%capacity].invalid = true;
    }
    for (unsigned j = 0; j < count; ++j) {
        const auto& sample = profile.samples[profile.head];
        if (sample.invalid) {
            ++profile.dropped;
        } else {
            PortLog(PortLogLevel::info, tag,"GPU frame=%d pass=%s eye=%d ns=%llu cpu_ns=%llu",
                                sample.frame,names[static_cast<unsigned>(sample.pass)],sample.eye,
                                static_cast<unsigned long long>(sample.gpuNs),
                                static_cast<unsigned long long>(sample.cpuNs));
            ++profile.reported;
        }
        profile.head = (profile.head+1)%capacity;
    }
    profile.pending -= count;
}
}

namespace detail {
int selectedPass = -1;
bool startQuery(Pass pass) {
    if (profile.active) return false;
    if (profile.pending == capacity) {
        ++profile.dropped;
        return false;
    }
    const unsigned i = (profile.head + profile.pending) % capacity;
    const bool global = pass == Pass::Frame || pass == Pass::Shadows || pass == Pass::Hud;
    profile.samples[i] = {pass,profile.frame,global ? -1 : profile.eye};
    profile.timer.begin(GL_TIME_ELAPSED_EXT,profile.ids[i]);
    profile.cpuStart = clockNs();
    profile.active = true;
    return true;
}
void endQuery() {
    if (!profile.active) return;
    const unsigned i = (profile.head + profile.pending) % capacity;
    profile.samples[i].cpuNs = clockNs()-profile.cpuStart;
    profile.timer.end(GL_TIME_ELAPSED_EXT);
    ++profile.pending;
    ++profile.issued;
    profile.active = false;
}
}

void beginFrame(int frame) {
    if (!profile.attempted) profile.supported = initialize();
    if (!profile.supported) return;
    drain();
    profile.frame = frame;
    profile.eye = -1;
    // One pass per frame, measured in both eyes if appropriate. Rotate each
    // block's starting point to avoid locking to the simulation or streaming cadence.
    const unsigned n = profile.frames++;
    detail::selectedPass = int(((n % passCount)*5 + (n/passCount)*3) % passCount);
}
void setEye(int eye) { profile.eye = eye; }

void endFrame() {
    detail::endQuery();
    detail::selectedPass = -1;
    profile.eye = -1;
}

void finish() {
    if (!profile.attempted) return;
    if (profile.supported && eglGetCurrentContext() == profile.context) {
        endFrame();
        drain();
        profile.timer.destroy(capacity,profile.ids.data());
    }
    // A final frame can still be in flight. Do not wait for it during shutdown.
    profile.dropped += profile.pending;
    PortLog(PortLogLevel::info, tag,"GPU_META supported=%d disjoint=%u dropped=%u issued=%u reported=%u",
                        int(profile.supported),profile.disjoint,profile.dropped,profile.issued,profile.reported);
    detail::selectedPass = -1;
    profile = {};
}
}
