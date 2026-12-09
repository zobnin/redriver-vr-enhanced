#pragma once

// Implemented once per display backend. All callbacks run on the SDL graphics thread.
bool StartPresentation();
void StopPresentation();
void RumbleController(int side, float amplitude, int durationMs);
// Prompts refer to the bindings of the active presenter.
struct GameControlHints { const char *result, *rideMenu, *gallery; };
const GameControlHints& GetGameControlHints();
struct GameMovie {
    virtual void update(bool focused, bool skip) = 0;
    virtual void draw(int width, int height) = 0;
};
bool PresentGameFrame(bool frontend = false, GameMovie* movie = nullptr);
bool DrawingGameTarget();
bool DrawingGameHud();
bool PresentationOwnsSwap();
void SetGameProjection(int perspectiveUniform, int orthoUniform, int width, int height);
bool SetGameHudScissor(int x, int y, int width, int height);
