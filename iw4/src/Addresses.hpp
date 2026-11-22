#pragma once
#include "StdInclude.hpp"

// Addresses in iw4x.exe, the one executable every IW4x player runs (Modern Warfare 2 multiplayer 1.2.159 unpacked,
// 32-bit, image base 0x400000, never relocated). They are fixed, as they are in the IW4x client itself, which is
// where they come from: https://github.com/iw4x/iw4x-client (GPL-3.0), src/Game. Each was read from the owner's
// running game on 2026-11-22 and held what the comment says.
//
// A different executable is refused before any of them is used (see Binary.hpp).

namespace IWXMVM::IW4::Addresses
{
    // ---- what the executable is told apart by ----------------------------------------------------------------------

    constexpr std::uintptr_t ImageBase = 0x400000;
    // the executable's entry point, which iw4x.dll hooks (DllMain.cpp)
    constexpr std::uintptr_t EntryPoint = 0x6BAC0F;
    // "iw4mp_ceg.exe", which iw4x.dll checks too (BASEGAME_NAME)
    constexpr std::uintptr_t BinaryName = 0x6F9358;

    // ---- renderer and window ---------------------------------------------------------------------------------------

    // IDirect3DDevice9* dx.device (Game::dx_ptr)
    constexpr std::uintptr_t D3D9DevicePointer = 0x66DEF88;
    // The game's own window procedure. IW4x puts its handler in the window class (the pointer at 0x64D298), which
    // passes what it doesn't handle itself on to this one (Components::Window::MessageHandler).
    constexpr std::uintptr_t MainWndProc = 0x4731F0;
    // Where the game's code holds the window procedure it registers its window class with (an instruction's
    // operand). IW4x writes its own handler's address here (Utils::Hook::Set(0x64D298, Window::MessageHandler)),
    // which answers the mouse buttons and raw input itself and never passes those on to MainWndProc.
    constexpr std::uintptr_t WndProcPointer = 0x64D298;
    // WinVars_t g_wv, with the game's window at +8
    constexpr std::uintptr_t WinVars = 0x64A3AC8;

    // ---- functions -------------------------------------------------------------------------------------------------

    // void Cbuf_AddText(int localClientNum, const char* text), cdecl; takes the command buffer's lock itself
    constexpr std::uintptr_t Cbuf_AddText = 0x404B20;
    // dvar_t* Dvar_FindVar(const char* name), cdecl
    constexpr std::uintptr_t Dvar_FindVar = 0x4D5390;

    // ---- functions the module hooks --------------------------------------------------------------------------------
    // Not in the IW4x client's source: found in the executable on 2026-11-22 from what they read and write.

    // Builds the frame's view (cg.refdef) from the player's. The local client number comes in edi and nothing on the
    // stack; its one caller is CG_DrawActiveFrame, at 0x486D26.
    constexpr std::uintptr_t CG_CalcViewValues = 0x59A1E0;
    // int Com_TimeScaleMsec(int msec), cdecl: the frame's time after the timescale, which the server's and the client's
    // frames then take. Its one caller is Com_Frame_Try_Block_Function, at 0x47DF84.
    constexpr std::uintptr_t Com_TimeScaleMsec = 0x60B380;
    // int CL_MouseEvent(int x, int y, int dx, int dy), cdecl (Game::CL_MouseEvent in the IW4x client): every mouse
    // movement, raw input's or not; returns whether the game wants the cursor kept in the middle of its window
    constexpr std::uintptr_t CL_MouseEvent = 0x4D7C50;
    // void IN_MouseEvent(int buttons), cdecl (Game::IN_MouseEvent): the mouse buttons held now, as bits
    constexpr std::uintptr_t IN_MouseEvent = 0x4C84D0;

    // ---- client state ----------------------------------------------------------------------------------------------

    // clientUIActive_t clientUIActives[1]
    constexpr std::uintptr_t ClientUIActives = 0xB2BB88;
    // clientConnection_t clientConnections[1]
    constexpr std::uintptr_t ClientConnections = 0xA1E878;
    // clientActive_t clients[1]
    constexpr std::uintptr_t ClientActive = 0xB2C698;
    // clientStatic_t cls
    constexpr std::uintptr_t ClientStatic = 0xA7FE90;
    // cg_s cgArray[1]
    constexpr std::uintptr_t ClientGlobals = 0x7F0F78;
}  // namespace IWXMVM::IW4::Addresses
