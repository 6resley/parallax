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

    // Where a bone of an entity's model object is in the world: its axes (forward, left, up: nine floats) and its
    // place. The 32-bit game has a function for it. The 64-bit one gives the bone's matrix about the view's offset
    // (a quaternion x y z w, a place, and the weight the quaternion is scaled by), which is turned into axes as the
    // game's own code does (its LocalConvertQuatToMat). The game's main thread, inside a frame.
    inline bool GetWorldBoneMatrix(void* entity, void* dobj, std::int32_t boneIndex, float* axis, float* origin)
    {
#ifdef _WIN64
        using CG_DObjGetLocalBoneMatrix_t = const float*(__cdecl*)(void* entity, void* dobj, std::int32_t boneIndex);
        const auto mat =
            reinterpret_cast<CG_DObjGetLocalBoneMatrix_t>(Addresses::CG_DObjGetLocalBoneMatrix)(entity, dobj, boneIndex);
        if (!mat)
            return false;
        const auto offset = Structures::GetRefdef()->viewOffset;
        for (int i = 0; i < 3; ++i)
            origin[i] = offset[i] + mat[4 + i];
        const float weight = mat[7];
        const float sx = mat[0] * weight, sy = mat[1] * weight, sz = mat[2] * weight;
        const float xx = sx * mat[0], xy = sx * mat[1], xz = sx * mat[2], xw = sx * mat[3];
        const float yy = sy * mat[1], yz = sy * mat[2], yw = sy * mat[3];
        const float zz = sz * mat[2], zw = sz * mat[3];
        axis[0] = 1.0f - (yy + zz);
        axis[1] = xy + zw;
        axis[2] = xz - yw;
        axis[3] = xy - zw;
        axis[4] = 1.0f - (xx + zz);
        axis[5] = yz + xw;
        axis[6] = xz + yw;
        axis[7] = yz - xw;
        axis[8] = 1.0f - (xx + yy);
        return true;
#else
        using CG_DObjGetWorldBoneMatrix_t = bool(__cdecl*)(void* entity, void* dobj, std::int32_t boneIndex, float* axis,
                                                           float* origin);
        return reinterpret_cast<CG_DObjGetWorldBoneMatrix_t>(Addresses::CG_DObjGetWorldBoneMatrix)(entity, dobj,
                                                                                                    boneIndex, axis, origin);
#endif
    }
}  // namespace IWXMVM::IW4::Functions
