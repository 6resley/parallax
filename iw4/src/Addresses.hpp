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
#ifndef _WIN64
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
    // void Dvar_SetString(const dvar_t* dvar, const char* value), cdecl (Game::Dvar_SetString)
    constexpr std::uintptr_t Dvar_SetString = 0x4A9580;
    // dvar_t* fs_gameDirVar (Game::fs_gameDirVar): the mod the game runs, "mods/<name>", empty for none. IW4x's Mods
    // menu sets it with Dvar_SetString and restarts the renderer (vid_restart), which reloads the game's files.
    constexpr std::uintptr_t FsGameDvarPointer = 0x63D0CC0;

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
    // (the 64-bit game's stand-ins for CG_CalcViewValues and Com_TimeScaleMsec: not hooked on this one)
    constexpr std::uintptr_t CG_AfterViewBuilt = 0;
    constexpr std::uintptr_t LodOrigin = 0;
    // (the 64-bit game's fog goes by the frame's own: not hooked on this one)
    constexpr std::uintptr_t FogSetup = 0;
    constexpr std::uintptr_t FogSetupFrameData = 0;
    constexpr std::uintptr_t FrameDataFog = 0;
    constexpr std::uintptr_t CL_RunOncePerClientFrame = 0;
    constexpr std::uintptr_t CL_MouseEvent = 0x4D7C50;
    // void IN_MouseEvent(int buttons), cdecl (Game::IN_MouseEvent): the mouse buttons held now, as bits
    constexpr std::uintptr_t IN_MouseEvent = 0x4C84D0;

    // ---- demo playback and rewinding -------------------------------------------------------------------------------

    // void CL_PlayDemo_f(), cdecl: the "demo" command. It opens the file, names the demo (clc.demoName) and says one
    // plays (clc.demoplaying); the file is read later, a message at a time, from the client's frames.
    constexpr std::uintptr_t CL_PlayDemo_f = 0x5A86D0;
    // int FS_Read(void* buffer, int len, int handle), cdecl (Game::FS_Read). A demo is read through clc.demoread
    // (0x5A8660), which puts clc.demofile in place of its last argument and jumps here.
    constexpr std::uintptr_t FS_Read = 0x4A04C0;
    // CL_FirstSnapshot: the local client in esi, nothing on the stack. Puts the client's clock on the latest
    // snapshot's and the client in the game (CA_ACTIVE).
    constexpr std::uintptr_t CL_FirstSnapshot = 0x5A1CD0;
    // its call of Con_TimeJumped(localClientNum, serverTime), which moves the times of the messages on screen
    constexpr std::uintptr_t CL_FirstSnapshot_ConTimeJumpedCall = 0x5A1D30;

    // gameState_t cls.gameState: the config strings (4,139 offsets, then 131,072 bytes of strings and their count),
    // from CL_GetConfigString (0x44ADB0)
    constexpr std::uintptr_t GameState = 0xAC077C;
    constexpr std::uint32_t GameStateSize = 4139 * 4 + 131072 + 4;
    // clSnapshot_t cl.snapshots[32], 0x314C bytes each with valid at +0x311C, from CL_GetSnapshot (0x46B7C0)
    constexpr std::uintptr_t ClientSnapshots = 0xB34E74;
    // CompassActor s_compassActors[26], 0x3C bytes each (Game::s_compassActors)
    constexpr std::uintptr_t CompassActors = 0x7D7FA8;
    constexpr std::uint32_t CompassActorsSize = 26 * 0x3C;
    // cgs_t cgsArray[1] (Game::cgsArray)
    constexpr std::uintptr_t ClientGlobalsStatic = 0x7ED3B8;

    // ---- bones -----------------------------------------------------------------------------------------------------

    // DObj* Com_GetClientDObj(int handle, int localClientNum), cdecl (Game::Com_GetClientDObj): an entity's model
    constexpr std::uintptr_t Com_GetClientDObj = 0x41FF50;
    // int DObjGetBoneIndex(const DObj*, unsigned int name, unsigned char* index), cdecl (Game::DObjGetBoneIndex)
    constexpr std::uintptr_t DObjGetBoneIndex = 0x504F20;
    // unsigned int SL_FindString(const char* name), cdecl (Game::SL_FindString): a name's script string, 0 for none
    constexpr std::uintptr_t SL_FindString = 0x434EE0;
    // const char* SL_ConvertToString(unsigned short), cdecl (Game::SL_ConvertToString)
    constexpr std::uintptr_t SL_ConvertToString = 0x4EC1D0;
    // (the 64-bit game's stand-in for CG_DObjGetWorldBoneMatrix: not there on this one)
    constexpr std::uintptr_t CG_DObjGetLocalBoneMatrix = 0;
    // bool CG_DObjGetWorldBoneMatrix(centity_s*, DObj*, int boneIndex, float* axis, float* origin), cdecl. Not in
    // the IW4x source: found by the byte pattern IWXMVM has for MW3's (one match), and its arguments read from its
    // code.
    constexpr std::uintptr_t CG_DObjGetWorldBoneMatrix = 0x43FE70;
    // cgEntity_s cg_entitiesArray[2048], 0x204 bytes each (Game::cg_entitiesArray)
    constexpr std::uintptr_t Entities = 0x8F3CA8;

    // ---- props (Props.cpp) -----------------------------------------------------------------------------------------
    // Read from the executable's code on 2026-11-23 and compared with the running game's memory (same bytes). Not run
    // by the module in the owner's game yet.

    // DObj* Com_ClientDObjCreate(DObjModel_s* models, unsigned short numModels, XAnimTree_s* tree, int handle,
    // int localClientNum), cdecl: a model object on a client handle (an entity's number). Found from the "No free
    // DObjs" error it shares with the server's (0x449720); its callers push five arguments.
    constexpr std::uintptr_t Com_ClientDObjCreate = 0x430780;
    // void Com_SafeClientDObjFree(int handle, int localClientNum), cdecl; nothing for a handle without one. Found by
    // the byte pattern T6Iris has for Black Ops' (two matches: this, on the client's map, and the server's 0x4D0AF0).
    constexpr std::uintptr_t Com_SafeClientDObjFree = 0x43FFF0;
    // short clientObjMap[]: the model object of each client handle, 0 for none
    constexpr std::uintptr_t ClientObjMap = 0x1B288B0;
    // int: how many of the game's 2,048 model objects are free
    constexpr std::uintptr_t FreeDObjCount = 0x1B288A8;
    // void R_AddDObjToScene(const DObj* obj, const cpose_t* pose, unsigned int entnum, unsigned int renderFxFlags,
    // const float* lightingOrigin, float materialTime), cdecl: adds a model object to the frame's scene. One of one
    // model and no animation goes in as a rigid scene model. Found from the renderer's "too many existing models"
    // warning (R_WarnOncePerFrame, 0x524660, warning 1); the game's entities call it with flags 0 and time 0
    // (0x586152). The scene is cleared for the frame by 0x50EDD0, which CG_DrawActiveFrame calls at 0x486976, before
    // CG_CalcViewValues.
    constexpr std::uintptr_t R_AddDObjToScene = 0x50B700;
    // void R_LinkDObjEntity(int localClientNum, unsigned int entnum, const float* origin, float radius), cdecl: puts
    // an entity in the map's visibility cells around a point; the renderer draws no entity's model that isn't in a
    // cell it sees (a prop only added to the scene was never drawn, 2026-11-23). The game calls it for its own
    // entities as they move (0x489DF9), with the model object's radius (the float at DObj+0x7C) and a little more.
    constexpr std::uintptr_t R_LinkDObjEntity = 0x50F7F0;
    // void R_UnlinkEntity(int localClientNum, unsigned int entnum), cdecl: takes it out of the cells again, as the
    // game does for an entity that left the snapshot (0x45094E)
    constexpr std::uintptr_t R_UnlinkEntity = 0x50F860;
    // ---- animations (the characters' self-test in Props.cpp) -------------------------------------------------------
    // Read from the executable's code on 2026-11-23. The animations of a tree (XAnim_s) are, in this build, a count
    // and then 8-byte entries (as a live one of the game's read: the gun's in front of the view, 0x26 entries, the
    // first a blend of the 0x25 after it): {u16 numAnims, u16 parent, {XAnimParts* parts | u16 flags, u16 children}}.

    // XAnimTree_s* XAnimCreateTree(XAnim_s* anims, void* (*Alloc)(int size)), cdecl: 8 bytes from Alloc
    constexpr std::uintptr_t XAnimCreateTree = 0x4A3B80;
    // void XAnimFreeTree(XAnimTree_s* tree, void (*Free)(void*, int size)), cdecl; Free may be null
    constexpr std::uintptr_t XAnimFreeTree = 0x42BAE0;
    // void XAnimSetCompleteGoalWeight(DObj* obj, unsigned int index, float goalWeight, float goalTime, float rate,
    // unsigned int notifyName, unsigned int notifyType, int restart), cdecl, as the gun in front of the view is set
    // up (0x59C1F5)
    constexpr std::uintptr_t XAnimSetCompleteGoalWeight = 0x444B90;
    // void XAnimSetTime(XAnimTree_s* tree, unsigned int index, float time), cdecl: 0 to 1 through the animation
    constexpr std::uintptr_t XAnimSetTime = 0x4DC640;

    // void CG_PlayBoltedEffect(int localClientNum, const FxEffectDef* fx, int dobjHandle, unsigned int boneName),
    // cdecl (Game::CG_PlayBoltedEffect): plays an effect that stays on a bone of a client handle's model object
    constexpr std::uintptr_t CG_PlayBoltedEffect = 0x430E10;
    // void FX_PlayOrientedEffect(int localClientNum, const FxEffectDef* fx, int msecBegin, const float* origin,
    // const float (*axis)[3]), cdecl: plays an effect at a point of the world (found beside FX_PlayBoltedEffect
    // 0x4C6820, which CG_PlayBoltedEffect calls with the time below)
    constexpr std::uintptr_t FX_PlayOrientedEffect = 0x4C3340;
    // GfxWorld*: the map the renderer draws (Game::SortWorldSurfaces takes it from here); its GfxWorldDpvsStatic is at
    // 0x1C8 in it (read from the running game: the static model and surface counts and ranges)
    constexpr std::uintptr_t GfxWorldPtr = 0x66DEE94;
    // void CG_SpawnTracer(int localClientNum, const float* start, const float* end, centity_t* shooter, int weaponIndex),
    // cdecl (the function with the "no tracer" warning's string; three callers push five arguments): draws the
    // weapon's tracer along a line, where it is long enough for one
    constexpr std::uintptr_t CG_SpawnTracer = 0x431BA0;
    // WeaponDef* BG_GetWeaponDef(int index), cdecl: the match's weapons by index. (Its table isn't read directly:
    // IW4x patches this function to read a larger table of its own.)
    constexpr std::uintptr_t BG_GetWeaponDef = 0x440EB0;
    // int: the client game's time, as CG_PlayBoltedEffect gives it to the effects
    constexpr std::uintptr_t CgTime = 0x85B6D0;

    // snd_alias_t* Com_PickSoundAlias(const char* name), cdecl: one of a sound alias's variants, null for none (a jump
    // to 0x4ABAD0; the client's own sounds by name go through it, 0x486931)
    constexpr std::uintptr_t Com_PickSoundAlias = 0x4397D0;
    // int SND_PlaySoundAlias(const snd_alias_t* alias, int entnum, const float* origin, int timeshift, int system),
    // cdecl: plays it at a point in the world; the game's own calls pass 0 and 1 last, and 0x7FF for no entity
    // (0x594932)
    constexpr std::uintptr_t SND_PlaySoundAlias = 0x4E5E90;

    // int scene.sceneDObjCount and scene.sceneModelCount: what the frame's scene holds so far
    constexpr std::uintptr_t SceneDObjCount = 0x69A6698;
    constexpr std::uintptr_t SceneModelCount = 0x69B6870;
    // void CG_LocationalTrace(trace_t* results, const float* start, const float* end, int passEntityNum,
    // int contentMask), cdecl (Game::CG_LocationalTrace)
    constexpr std::uintptr_t CG_LocationalTrace = 0x48B1D0;
    // void DB_EnumXAssets(XAssetType type, void (*)(XAssetHeader, void*), void* userdata, bool overrides), cdecl
    // (Game::DB_EnumXAssets): every loaded asset of a type; takes the database's lock itself
    constexpr std::uintptr_t DB_EnumXAssets = 0x4B76D0;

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
#else
    // ==== the 64-bit game =========================================================================================
    // IW4x r5444 (2026-11-29) runs a 64-bit executable (iw4x.exe: the game's iw4mp_steam.exe build linked 2026-08-13,
    // image base 0x140000000, not relocated). The addresses are the IW4x client's own for it, by the same names as
    // the 32-bit ones above: https://github.com/iw4x/iw4x-client at tag r5444, src/Game. One that is 0 has no name
    // there and isn't found in the executable yet: what needs it is off (see Ported below).

    constexpr std::uintptr_t ImageBase = 0x140000000;
    // (DllMain.cpp hooks it: Utils::Hook(0x1402FC0A4, Main::EntryPoint))
    constexpr std::uintptr_t EntryPoint = 0x1402FC0A4;
    // "iw4mp_steam.exe" (BASEGAME_NAME on x64, which DllMain.cpp checks at this address)
    constexpr std::uintptr_t BinaryName = 0x140377ED8;
    // the executable's link time (its PE header's TimeDateStamp), read from the owner's iw4x.exe on 2026-11-29
    constexpr std::uint32_t LinkTimestamp = 0x6A7DB11D;

    constexpr std::uintptr_t D3D9DevicePointer = 0x148CC4A70;  // dx_ptr
    // (Components::Window: MessageHandler passes on to Call(0x1402A90A0), "MainWndProc")
    constexpr std::uintptr_t MainWndProc = 0x1402A90A0;
    // The window's procedure isn't read from the code here: IW4x displaces the instruction that loads it
    // (Utils::Hook::Displace(0x1402A4383, ...)), so the window is asked for the one it has (IW4Interface::GetWndProc)
    constexpr std::uintptr_t WndProcPointer = 0;
    constexpr std::uintptr_t WinVars = 0x14678C000;  // g_wv

    constexpr std::uintptr_t Cbuf_AddText = 0x1401E6A10;
    constexpr std::uintptr_t Dvar_FindVar = 0x140283520;
    constexpr std::uintptr_t Dvar_SetString = 0x140285F30;
    constexpr std::uintptr_t FsGameDvarPointer = 0x146642A08;  // fs_gameDirVar
    // const dvar_t** sv_running (Game/Dvars.cpp)
    constexpr std::uintptr_t SvRunningDvarPointer = 0x141BD7910;

    // void CG_CalcViewValues(int localClientNum): builds the frame's view (cg.refdef, 0x1404DEFC0). Found on
    // 2026-11-29 as the one function that writes the view's rectangle there; its one caller is CG_DrawActiveFrame
    // (the function IW4x's Debug hooks a call in at 0x1400B82A4, which goes on in pieces), at 0x1400B8B00, which gives
    // the view to the effects (0x14015D8F0, with &cg.refdef) a few calls later. The local client is an ordinary
    // argument here, so it is hooked as any function is. (Two places earlier in the frame that looked right weren't:
    // 0x1400BF540 and 0x140024670 both run before the view is built, and the third person camera's place came out
    // over the editor's.)
    constexpr std::uintptr_t CG_CalcViewValues = 0x1400BD820;
    // void(refdef_t* refdef, int): copies refdef.viewOffset to the three floats the models' detail is measured from
    // (LodOrigin below), before the view is built; its one caller is CG_DrawActiveFrame, at 0x1400B8369. The view's
    // offset itself is left alone: the bones of every animated model are kept about it (see
    // Functions::GetWorldBoneMatrix), and with the editor's camera written into it the placed characters weren't
    // drawn where they stood (2026-11-29).
    constexpr std::uintptr_t CG_AfterViewBuilt = 0x140024670;
    constexpr std::uintptr_t LodOrigin = 0x148C871C8;
    // The renderer's fogs themselves (the three the 32-bit game's module writes) aren't found in the 64-bit game. What
    // is: void(GfxCmdBufSourceState* source), the one function that reads the r_fog dvar (0x148CC4888). It takes the
    // frame's fog from the frame's data (the pointer at source + 0x5B8; a GfxFog at 0x419EC in it, its colour at
    // 0x419F4, its start, density and most opacity after) and sets the shaders' fog up from it; with r_fog off it
    // sets none. Its one caller is at 0x140021164. The editor's fog is written into the frame's before it runs. Read
    // from the executable on 2026-11-29.
    constexpr std::uintptr_t FogSetup = 0x1400624B0;
    constexpr std::uintptr_t FogSetupFrameData = 0x5B8;
    constexpr std::uintptr_t FrameDataFog = 0x419EC;
    // The 64-bit game has no Com_TimeScaleMsec of its own: it is worked into Com_Frame_Try_Block_Function
    // (0x1401F3E80, where com_timescale 0x141BD7908 and the timescale 0x141BD7978 are read). What that function then
    // gives the client the frame's milliseconds with is hooked in its place:
    constexpr std::uintptr_t Com_TimeScaleMsec = 0;
    // void CL_RunOncePerClientFrame(int msec, float frametimeBase): adds msec to cls.realtime (0x140C5AD3C) and keeps
    // it as cls.frametime (0x140C5AD34). Its one caller is Com_Frame_Try_Block_Function, at 0x1401F43BB, once a
    // frame on the game's main thread, with the frame's milliseconds after the timescale. Read from the executable
    // on 2026-11-29.
    constexpr std::uintptr_t CL_RunOncePerClientFrame = 0x1400FD390;
    constexpr std::uintptr_t CL_MouseEvent = 0x1400F7030;
    constexpr std::uintptr_t IN_MouseEvent = 0x1402A12F0;

    // (the function IW4x's Theatre hooks two calls in, at 0x1400FC9F1 and 0x1400FCA36: it starts here, where the
    // ".dm_%d" and "demos/%s" strings are used)
    constexpr std::uintptr_t CL_PlayDemo_f = 0x1400FC960;
    constexpr std::uintptr_t FS_Read = 0x1402761D0;
    // void CL_FirstSnapshot(int localClientNum): the function with the call of Con_TimeJumped (0x1400EDE60) that
    // IW4x's Console hooks at 0x1400F475D; it sets the connection state to 9 and the client's clocks
    constexpr std::uintptr_t CL_FirstSnapshot = 0x1400F46F0;
    constexpr std::uintptr_t CL_FirstSnapshot_ConTimeJumpedCall = 0x1400F475D;

    // cls.cl_gameState (clientStatic_t + 0x40D40, gameState_t of 0x243D0 bytes: upstream's Structs.hpp)
    constexpr std::uintptr_t GameState = 0x140C5AC20 + 0x40D40;
    constexpr std::uint32_t GameStateSize = 0x243D0;
    // cl.snapshots (clientActive_t + 0x87DC)
    constexpr std::uintptr_t ClientSnapshots = 0x1406CCCC0 + 0x87DC;
    constexpr std::uintptr_t CompassActors = 0x140467D90;  // s_compassActors
    constexpr std::uint32_t CompassActorsSize = 26 * 0x3C;
    constexpr std::uintptr_t ClientGlobalsStatic = 0x140585390;  // cgsArray

    constexpr std::uintptr_t Com_GetClientDObj = 0x1401FB900;
    constexpr std::uintptr_t DObjGetBoneIndex = 0x1402AA690;  // (CG_GetBoneIndex upstream, by the 32-bit address)
    constexpr std::uintptr_t SL_FindString = 0x14021FE40;
    constexpr std::uintptr_t SL_ConvertToString = 0x14021FB90;
    // The 64-bit game has no CG_DObjGetWorldBoneMatrix of the 32-bit one's shape. What CG_DObjGetWorldTagPos
    // (0x1400D4090, upstream's) calls after DObjGetBoneIndex is: const DObjAnimMat* (centity_s*, DObj*, int boneIndex),
    // the bone's matrix (a quaternion, a place, a weight) about refdef.viewOffset, which that function adds to the
    // place. The world matrix is made from it here (Functions::GetWorldBoneMatrix).
    constexpr std::uintptr_t CG_DObjGetWorldBoneMatrix = 0;
    constexpr std::uintptr_t CG_DObjGetLocalBoneMatrix = 0x1400D3C60;
    constexpr std::uintptr_t Entities = 0x14059C9A0;  // cg_entitiesArray

    // Read from the executable on 2026-11-29. Com_ClientDObjCreate is the first of the three functions with the "No
    // free DObjs" error, the one beside Com_GetClientDObj; it writes the model object's number into the map below
    // (a short a handle, 0x141C36C70) and the objects are 0xB0 bytes each from 0x141BDE470. Com_SafeClientDObjFree
    // clears that short and counts the free ones up (0x141BDE454, 0x7FF when all are free).
    constexpr std::uintptr_t Com_ClientDObjCreate = 0x1401FB860;
    constexpr std::uintptr_t Com_SafeClientDObjFree = 0x1401FBAC0;
    constexpr std::uintptr_t ClientObjMap = 0x141C36C70;
    constexpr std::uintptr_t FreeDObjCount = 0x141BDE454;
    // The one function that counts scene.sceneDObjCount up (upstream's scene, 0x148C26480, + 0x6BAD4); six arguments
    // as the 32-bit game's
    constexpr std::uintptr_t R_AddDObjToScene = 0x14001F270;
    // void R_LinkDObjEntity(int localClientNum, unsigned int entnum, const float* origin, float radius), as the
    // 32-bit game's; its one caller is the entities' code, at 0x1400D2D5D. (Not 0x140025370 beside it, which takes
    // a brush model in place of the point and is R_LinkBModelEntity: with that one a placed character was never
    // marked as in view and so never drawn, 2026-11-29.) R_UnlinkEntity takes the client and the number (called
    // from the snapshot's code, 0x1400E9E6A). Both are beside upstream's R_UnlinkDynEnt (0x140025540).
    constexpr std::uintptr_t R_LinkDObjEntity = 0x140025160;
    constexpr std::uintptr_t R_UnlinkEntity = 0x1400253F0;
    // As the gun in front of the view is set up (0x1400C854A on): the tree is cleared, three animations get their
    // weights (obj, index, 1.0, 0.0, rate, 0, 1, 0) and one its time (tree, index, 1.0). The tree is 0x10 bytes from
    // the caller's Alloc, the animations' pointer first.
    constexpr std::uintptr_t XAnimCreateTree = 0x1402B0040;
    constexpr std::uintptr_t XAnimFreeTree = 0x1402B0790;
    constexpr std::uintptr_t XAnimSetCompleteGoalWeight = 0x1402B2590;
    constexpr std::uintptr_t XAnimSetTime = 0x1402B2AB0;

    constexpr std::uintptr_t CG_PlayBoltedEffect = 0x1400AF2A0;
    constexpr std::uintptr_t FX_PlayOrientedEffect = 0x140158630;
    constexpr std::uintptr_t GfxWorldPtr = 0x148CCA620;  // (gameWorld upstream, by the 32-bit address: not checked)
    // void CG_SpawnTracer(int localClientNum, const float* start, const float* end, centity_s* shooter, int
    // weaponIndex), as the 32-bit game's. Found on 2026-11-29 from the tracer_explosiveOverride dvar (0x1406BAF78),
    // which a later piece of it reads: it asks BG_GetWeaponDef for the weapon, takes the tracer at 0x788 of it (the
    // default one at 0x140469238 for none) and compares the shooter's number (centity + 0xE8) with the player's.
    constexpr std::uintptr_t CG_SpawnTracer = 0x14024DB50;
    constexpr std::uintptr_t BG_GetWeaponDef = 0x14009C880;
    constexpr std::uintptr_t CgTime = 0x140474820 + 0x6A780;  // cg.time
    // Read from the executable on 2026-11-29. Com_PickSoundAlias finds the sound by its name (DB_FindXAssetHeader
    // with the sounds' type, 11) and goes on to pick one of its variants; the client game calls it through a jump at
    // 0x1400F4EB0. SND_PlaySoundAlias is what that code gives the result to, with the same five arguments as the
    // 32-bit game's (the alias, 0x7FF for no entity, a point, 0, 1: at 0x1400B6825, the shellshock's end sound).
    constexpr std::uintptr_t Com_PickSoundAlias = 0x14027ED30;
    constexpr std::uintptr_t SND_PlaySoundAlias = 0x1402454D0;
    constexpr std::uintptr_t SceneDObjCount = 0x148C26480 + 0x6BAD4;   // scene.sceneDObjCount
    constexpr std::uintptr_t SceneModelCount = 0x148C26480 + 0x7ED6C;  // scene.sceneModelCount
    constexpr std::uintptr_t CG_LocationalTrace = 0x1400CA0A0;
    constexpr std::uintptr_t DB_EnumXAssets = 0x14012D240;

    constexpr std::uintptr_t ClientUIActives = 0x1406CC030;
    constexpr std::uintptr_t ClientConnections = 0x140BF9620;
    constexpr std::uintptr_t ClientActive = 0x1406CCCC0;  // clients
    constexpr std::uintptr_t ClientStatic = 0x140C5AC20;  // cls
    constexpr std::uintptr_t ClientGlobals = 0x140474820;  // cgArray
#endif

    // What of the module works on this build. The 32-bit game has all of it; on the 64-bit one a part is on once
    // every address and offset it needs is found and it has run in the owner's game.
    namespace Ported
    {
#ifdef _WIN64
        constexpr bool Demo = true;     // the demo's clock, pause and speed, rewinding
        constexpr bool View = true;     // the editor's cameras and the sun
        constexpr bool Fog = true;      // the frame's fog (FogSetup below)
        constexpr bool Scene = true;    // props, actors, effects, bones (Props.cpp)
        constexpr bool WorldPass = true;   // leaving the map out of a pass
#else
        constexpr bool Demo = true;
        constexpr bool View = true;
        constexpr bool Fog = true;
        constexpr bool Scene = true;
        constexpr bool WorldPass = true;
#endif
    }  // namespace Ported
}  // namespace IWXMVM::IW4::Addresses
