#pragma once

#include "light_gpu.h"
#include "driver_seat.h"
#include "C/mission.h"
#include <GLES3/gl3.h>

// Both world renderers share a depth buffer, with the far plane at 500 metres in either game.
struct SceneDepth { float slope, offset; };
inline SceneDepth sceneDepth(float worldUnitsPerUnit) {
    const float offset = DriverSeat::subject ? 12.f : 64.f;
    return {1.f + offset / (500.f * CityUnitsPerMetre(GameLevel)), offset / worldUnitsPerUnit};
}

// PGXP reports position relative to the emulated display and the GTE focal
// length. Both presenters undo that normalization before applying their lens.
inline void setSceneProjection(int perspective, int ortho, int width, int height,
                               const QuestLightView& view) {
    const float sx = 2.f * width / (160.f * (view.right - view.left));
    const float sy = 2.f * height / (160.f * (view.up - view.down));
    const float ox = -(view.right + view.left) / (view.right - view.left);
    const float oy = -(view.up + view.down) / (view.up - view.down);
    const auto depth = sceneDepth(128.f);
    const float p[] = {sx,0,0,0, 0,sy,0,0, ox,oy,depth.slope,1, 0,0,-depth.offset,0};
    const float o[] = {sx,0,0,0, 0,-sy,0,0, 0,0,1,0, ox,oy,0,1};
    glUniformMatrix4fv(perspective, 1, GL_FALSE, p);
    glUniformMatrix4fv(ortho, 1, GL_FALSE, o);
}

inline void setPanelProjection(int ortho) {
    const float panel[] = {2,0,0,0, 0,-2,0,0, 0,0,0,0, 0,0,0,1};
    glUniformMatrix4fv(ortho, 1, GL_FALSE, panel);
}
