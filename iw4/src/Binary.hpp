#pragma once
#include "StdInclude.hpp"
#include "Addresses.hpp"
#include "Structures.hpp"

// Whether the process is the iw4x.exe the fixed addresses are for, and whether the game is somewhere the mod may run.
// Nothing here logs: it is used before the logger is there too.

namespace IWXMVM::IW4::Binary
{
    // Empty when the executable is the supported one, else what is different about it. Reads nothing outside the
    // executable's own image, and nothing at the fixed addresses before the image is known to be where they expect it.
    inline std::string Check()
    {
        const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA(nullptr));
        if (base != Addresses::ImageBase)
            return std::format("the game's executable is loaded at {:X}, not at {:X}", base, Addresses::ImageBase);

#ifdef _WIN64
        // The 64-bit game (IW4x r5444): told apart by its header alone. Its functions' first bytes aren't compared,
        // as IW4x's own hooks on them differ from build to build of IW4x; the link time says which executable the
        // addresses are for.
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
            return "the game's executable isn't 64-bit";

        const auto entryPoint = base + nt->OptionalHeader.AddressOfEntryPoint;
        if (entryPoint != Addresses::EntryPoint)
            return std::format("the executable's entry point is {:X}, not {:X}", entryPoint, Addresses::EntryPoint);

        if (nt->FileHeader.TimeDateStamp != Addresses::LinkTimestamp)
            return std::format("the executable was linked at {:08X}, not {:08X}: another build of the game",
                               nt->FileHeader.TimeDateStamp, Addresses::LinkTimestamp);

        static constexpr char NAME[] = "iw4mp_steam.exe";
        if (std::memcmp(reinterpret_cast<const void*>(Addresses::BinaryName), NAME, sizeof(NAME)) != 0)
            return "the executable doesn't name itself iw4mp_steam.exe";
#else
        const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386)
            return "the game's executable isn't 32-bit";

        const auto entryPoint = base + nt->OptionalHeader.AddressOfEntryPoint;
        if (entryPoint != Addresses::EntryPoint)
            return std::format("the executable's entry point is {:X}, not {:X}", entryPoint, Addresses::EntryPoint);

        if (nt->OptionalHeader.SizeOfImage < 0x1B00000)
            return std::format("the executable's image is only {:X} bytes", nt->OptionalHeader.SizeOfImage);

        static constexpr char NAME[] = "iw4mp_ceg.exe";
        if (std::memcmp(reinterpret_cast<const void*>(Addresses::BinaryName), NAME, sizeof(NAME)) != 0)
            return "the executable doesn't name itself iw4mp_ceg.exe";

        // the first bytes of the functions the module calls or hooks, as they are in the supported executable with
        // IW4x loaded
        struct Prologue
        {
            const char* name;
            std::uintptr_t address;
            std::array<std::uint8_t, 5> bytes;
        };
        static constexpr Prologue PROLOGUES[] = {
            {"Cbuf_AddText", Addresses::Cbuf_AddText, {0x6A, 0x21, 0xE8, 0xD9, 0x76}},
            {"Dvar_FindVar", Addresses::Dvar_FindVar, {0x57, 0x8B, 0x7C, 0x24, 0x08}},
            {"Dvar_SetString", Addresses::Dvar_SetString, {0x8B, 0x44, 0x24, 0x08, 0x56}},
            {"MainWndProc", Addresses::MainWndProc, {0x83, 0xEC, 0x38, 0x55, 0x56}},
            {"CG_CalcViewValues", Addresses::CG_CalcViewValues, {0xD9, 0xEE, 0x83, 0xEC, 0x14}},
            {"Com_TimeScaleMsec", Addresses::Com_TimeScaleMsec, {0x51, 0x8B, 0x54, 0x24, 0x08}},
            {"CL_MouseEvent", Addresses::CL_MouseEvent, {0xF6, 0x05, 0x38, 0xC5, 0xB2}},
            {"IN_MouseEvent", Addresses::IN_MouseEvent, {0x80, 0x3D, 0x4D, 0xD6, 0x49}},
            {"Com_GetClientDObj", Addresses::Com_GetClientDObj, {0x8B, 0x44, 0x24, 0x04, 0x0F}},
            {"DObjGetBoneIndex", Addresses::DObjGetBoneIndex, {0x51, 0x8B, 0x44, 0x24, 0x10}},
            {"SL_FindString", Addresses::SL_FindString, {0x8B, 0x54, 0x24, 0x04, 0x8B}},
            {"CG_DObjGetWorldBoneMatrix", Addresses::CG_DObjGetWorldBoneMatrix, {0x8B, 0x44, 0x24, 0x04, 0x83}},
            {"CL_PlayDemo_f", Addresses::CL_PlayDemo_f, {0xA1, 0xD0, 0xC5, 0xAA, 0x01}},
            {"FS_Read", Addresses::FS_Read, {0x51, 0x8B, 0x44, 0x24, 0x10}},
            {"CL_FirstSnapshot", Addresses::CL_FirstSnapshot, {0x83, 0xEC, 0x0C, 0xF6, 0x05}},
            {"CL_FirstSnapshot's call of Con_TimeJumped", Addresses::CL_FirstSnapshot_ConTimeJumpedCall,
             {0xE8, 0xAB, 0xAA, 0xEA, 0xFF}},
        };
        for (const auto& prologue : PROLOGUES)
        {
            if (std::memcmp(reinterpret_cast<const void*>(prologue.address), prologue.bytes.data(),
                            prologue.bytes.size()) != 0)
            {
                const auto found = reinterpret_cast<const std::uint8_t*>(prologue.address);
                return std::format("{} at {:X} starts with {:02X} {:02X} {:02X} {:02X} {:02X}, which isn't the "
                                   "supported game's (another build of IW4x, or something else has hooked it)",
                                   prologue.name, prologue.address, found[0], found[1], found[2], found[3], found[4]);
            }
        }

#endif

        return {};
    }

    // What the game is doing, as far as the offline rule goes
    struct Session
    {
        Structures::connstate_t connectionState;
        bool demoPlaying;
        bool hostingServer;   // sv_running: a private match or a local server of this process
        bool loopbackServer;  // connected to this process's own server

        // Connected, or connecting, to someone else's server. The mod is for private matches the player hosts, demos
        // and the menu only.
        bool IsOnRemoteServer() const
        {
            return connectionState >= Structures::CA_CONNECTING && !demoPlaying && !hostingServer && !loopbackServer;
        }
    };

    // Only once Check has returned empty
    inline Session GetSession()
    {
        using Dvar_FindVar_t = Structures::dvar_t*(__cdecl*)(const char* name);
        const auto sv_running = reinterpret_cast<Dvar_FindVar_t>(Addresses::Dvar_FindVar)("sv_running");
        const auto connection = Structures::GetClientConnection();

        Session session{};
        session.connectionState = Structures::GetClientUIActive()->connectionState;
        session.demoPlaying = connection->demoplaying != 0;
        session.hostingServer = sv_running && sv_running->current.enabled;
        session.loopbackServer = connection->serverAddress.type == Structures::NA_LOOPBACK;
        return session;
    }
}  // namespace IWXMVM::IW4::Binary
