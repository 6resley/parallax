#pragma once
#include "StdInclude.hpp"
#include "Types/DemoInfo.hpp"

// The demo the game plays: when it starts and ends, where its file is, how long it is and how far in the game is.
//
// IW4 has the classic demo player (the "demo" command, a .dm_13 file read message by message), so there is no
// theater to ask. The demo command is hooked for a demo's start (Hooks), and the game's main thread is watched once
// a frame for its first snapshot and its end (Demo::OnMainThreadFrame, from the time hook). Core's demo events are
// raised as the state changes.

namespace IWXMVM::IW4::Demo
{
    // main thread: around the game's "demo" command
    void BeforeDemoCommand();
    void AfterDemoCommand();

    // main thread, once a frame
    void OnMainThreadFrame();

    // Whether a demo plays and the client is in it (its first snapshot has come). Any thread.
    // Has the game play a demo, by what its "demo" command takes (a name, or "IWXTMP/name"). While another demo
    // plays the game is taken out of that one first and the command given a moment later: a demo started straight
    // out of another kept the grey look a match begins with for its whole length (seen 2026-11-26 and 2026-11-29;
    // started from the menu, or after a disconnect, it has its colours). Any thread.
    void Start(const std::string& demo);

    bool IsActive();

    // Whether the demo that plays was seen from its start and its file is known, so that core reads the file in the
    // game's place, which is what lets it go back in the demo (Components::Rewinding). Any thread.
    bool IsReadByCore();

    // Any thread. The name, file and length from the demo command on; the tick once the client is in the demo.
    // Empty, with no ticks, while none plays.
    Types::DemoInfo GetInfo();

    // The folders the "demo" command finds demos in now: <game>\userraw\demos, the loaded mod's and <game>\main's
    std::vector<std::filesystem::path> GetDemoFolders();

    // The mod a demo was recorded with, as its fs_game ("mods/<name>"), empty for none: IW4x records a demo into
    // the demos folder of the mod the game runs (<game>\mods\<name>\demos), and into userraw\demos without one, so
    // the demo's folder tells. Any thread.
    std::string GetFsGameOf(const std::filesystem::path& demoPath);
}  // namespace IWXMVM::IW4::Demo
