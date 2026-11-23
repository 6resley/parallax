#pragma once
#include "StdInclude.hpp"
#include "Addresses.hpp"
#include "Structures.hpp"

// The game's functions the module calls. Only after Binary::Check has said the executable is the supported one.

namespace IWXMVM::IW4::Functions
{
    inline Structures::dvar_t* FindDvar(const std::string_view name)
    {
        using Dvar_FindVar_t = Structures::dvar_t*(__cdecl*)(const char* name);
        const std::string terminated(name);
        return reinterpret_cast<Dvar_FindVar_t>(Addresses::Dvar_FindVar)(terminated.c_str());
    }

    // The mod the game runs (its fs_game dvar): "mods/<name>", empty for none
    inline Structures::dvar_t* GetFsGameDvar()
    {
        return *reinterpret_cast<Structures::dvar_t**>(Addresses::FsGameDvarPointer);
    }

    inline std::string GetLoadedFsGame()
    {
        const auto fs_game = GetFsGameDvar();
        return fs_game && fs_game->current.string ? fs_game->current.string : "";
    }

    // The game's main thread only
    inline void SetDvarString(Structures::dvar_t* dvar, const std::string& value)
    {
        using Dvar_SetString_t = void(__cdecl*)(const Structures::dvar_t* dvar, const char* value);
        reinterpret_cast<Dvar_SetString_t>(Addresses::Dvar_SetString)(dvar, value.c_str());
    }

    // Adds a command to the game's command buffer, which its main thread runs on its next frame. Any thread: the game
    // takes the buffer's lock itself.
    inline void Cbuf_AddText(std::string command)
    {
        using Cbuf_AddText_t = void(__cdecl*)(int localClientNum, const char* text);
        LOG_DEBUG("Executing command \"{}\"", command);
        command += '\n';
        reinterpret_cast<Cbuf_AddText_t>(Addresses::Cbuf_AddText)(0, command.c_str());
    }
}  // namespace IWXMVM::IW4::Functions
