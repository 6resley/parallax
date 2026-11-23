#pragma once
#include "StdInclude.hpp"

// The picture held while the demo is on its way to another time.
//
// An IW4 demo can only be read forwards, so going to a time means playing up to it, from the demo's start when the
// time is behind (Components::Rewinding). Shown as it happens that is seconds of the demo racing by. The owner wants
// the timeline to behave as a video editor's does: click, and the picture is the new place. So the frame on screen as
// the seek is asked for is kept and drawn under the editor until the demo is there; the editor itself stays live
// meanwhile.

namespace IWXMVM::IW4::SeekPicture
{
    // Once a frame of the editor's, inside its ImGui frame (core's OnFrame)
    void OnEditorFrame();

    // lets go of the picture (the mod unloads)
    void Release();
}  // namespace IWXMVM::IW4::SeekPicture
