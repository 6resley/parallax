#pragma once
#include "StdInclude.hpp"

// The first slice of the Actors tab for MW2: props. The models the game has loaded are listed for the tab's browser,
// and the ones placed in the scene are drawn where their keys have them, as the game's own models: a model object
// (DObj) of one model and no animation on a client handle no entity uses, added to the frame's scene. No characters and
// no animations yet.
//
// Nothing of the game is hooked for this, and nothing of it is called until a demo plays; no model object is made
// until a prop is placed or hovered in the browser.
namespace IWXMVM::IW4::Props
{
    void Initialize();

    // The game's main thread, as the frame's view is built in a demo (after the scene is cleared for the frame, before
    // the game adds its own entities to it)
    void OnView();
    // The game's main thread, every frame: lets go of what was built once the mod unloads or no demo plays
    void OnMainThreadFrame(bool demoActive);

    // A content pack of core's (one of IW4x's team zones, by its zone's name) is to be loaded. Any thread.
    void RequestPack(const std::string& name);

    // The mod unloads: the game's main thread frees the model objects at its next frame. Any thread.
    void RequestUnload();
    bool IsReleased();
}  // namespace IWXMVM::IW4::Props
