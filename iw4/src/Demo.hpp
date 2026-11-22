#pragma once
#include "StdInclude.hpp"
#include "Types/DemoInfo.hpp"

// The demo the game plays: when it starts and ends, where its file is, how long it is and how far in the game is.
//
// IW4 has the classic demo player (the "demo" command, a .dm_13 file read message by message), so there is no
// theater to ask. The game's main thread is watched once a frame instead (Demo::OnMainThreadFrame, from the time
// hook), which raises core's demo events as the state changes.

namespace IWXMVM::IW4::Demo
{
    // main thread, once a frame
    void OnMainThreadFrame();

    // Whether a demo plays and the client is in it (its first snapshot has come). Any thread.
    bool IsActive();

    // Any thread. Empty, with no ticks, while no demo is active.
    Types::DemoInfo GetInfo();

    // The folders the "demo" command finds demos in now: <game>\userraw\demos, the loaded mod's and <game>\main's
    std::vector<std::filesystem::path> GetDemoFolders();
}  // namespace IWXMVM::IW4::Demo
