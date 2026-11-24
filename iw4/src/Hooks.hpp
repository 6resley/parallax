#pragma once
#include "StdInclude.hpp"
#include "Types/MouseMode.hpp"
#include "Types/Sun.hpp"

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

    // The sun the frame's models are lit by: the map's, or the editor's once it sets another
    Types::Sun GetSun();
    void SetSun(const Types::Sun& sun);
    // the Look tab's Fog: the map's fog, and one drawn in its place (nothing: the map's again)
    std::optional<Types::Fog> GetMapFog();
    void SetFog(std::optional<Types::Fog> fog);

    // Once a frame of the editor's (core's OnFrame)
    void OnEditorFrame();

    // whether the caller is on the thread the editor's frames run on (the game's main thread, with r_smp_backend off)
    bool EditorRunsOnThisThread();

    // How many frames the game's main thread has run since the mod was loaded (it runs none while it loads). Any
    // thread.
    std::uint32_t GetMainThreadFrames();

    // For core's rewinding (Components::Rewinding), on the game's main thread, from inside a read of the demo's file:
    // the client's clocks and snapshots go back to before the demo's first snapshot, then the game's own
    // CL_FirstSnapshot puts the client in the demo again
    void ResetClientData(std::int32_t serverTime);
    void CL_FirstSnapshot();
}  // namespace IWXMVM::IW4::Hooks
