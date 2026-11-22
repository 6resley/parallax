#pragma once
#include "StdInclude.hpp"
#include "Types/MouseMode.hpp"

// The module's hooks into the game: the frame's time (pause, speed and the demo's state), the view (the editor's
// cameras) and the mouse (the editor's while it is shown).

namespace IWXMVM::IW4::Hooks
{
    void Install();

    // Before the mod unloads: the game gets its mouse back as it had it
    void PrepareUnload();

    // Whether the editor has the mouse (the game then gets neither its movement nor its buttons). Any thread.
    void SetMouseMode(Types::MouseMode mode);

    // The camera changed: third person and the HUD follow it. Render thread (core's OnCameraChanged).
    void OnCameraChanged();
}  // namespace IWXMVM::IW4::Hooks
