#pragma once
#include "StdInclude.hpp"

// The game's crashes, written down. Nobody who works on the module can see the owner's game, and IW4x's own crash
// reporter sends its dump away, so a crash left nothing to go by (2026-11-22). While the mod is loaded, a fault in the
// game's process is written to IW4iris-crash.log in the game's folder: what it was, where (the module and the offset
// in it), the registers, and the return addresses found on the stack. The game then goes on to crash as it would have.

namespace IWXMVM::IW4::CrashLog
{
    void Install();
    void Remove();

    // What the mod was doing, for the crash's record ("rewinding", "skipping forward 608309"): a short note kept in
    // a fixed buffer, set from any thread
    void SetNote(const char* note);
}  // namespace IWXMVM::IW4::CrashLog
