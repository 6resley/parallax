#include "StdInclude.hpp"
#include "Hooks.hpp"

#include "Mod.hpp"
#include "Components/CameraManager.hpp"
#include "Components/KeyframeManager.hpp"
#include "Components/Playback.hpp"
#include "Components/Rewinding.hpp"
#include "Utilities/HookManager.hpp"
#include "Utilities/MathUtils.hpp"
#include "Utilities/Patches.hpp"

#include "Addresses.hpp"
#include "CrashLog.hpp"
#include "Demo.hpp"
#include "Functions.hpp"
#include "Props.hpp"
#include "SeekPicture.hpp"
#include "Structures.hpp"

#include <filesystem>
#include <fstream>

namespace IWXMVM::IW4::Hooks
{
    namespace RawMouse
    {
        void OnMainThreadFrame();
    }

    // the mod unloads: what it changed in the game for a while goes back at the next frame
    std::atomic<bool> unloading = false;
    // whether the game's frame rate limit is lifted for a seek now (SeekSpeed), for the thread that unloads the mod
    std::atomic<bool> seekSpeedLifted = false;

    // ---- time ------------------------------------------------------------------------------------------------------

    // The frame's milliseconds, after the game's own timescale. What it returns is what the server and the client
    // move on by, so 0 holds a demo still (pause) and core's pattern of 0s and 1s plays it slower than a millisecond a
    // frame (see Components::Playback::CalculatePlaybackDelta).
    typedef std::int32_t(__cdecl* Com_TimeScaleMsec_t)(std::int32_t msec);
    Com_TimeScaleMsec_t Com_TimeScaleMsec_Trampoline = nullptr;

    // While the demo seeks (a rewind, or a long skip a step a frame) every frame is a second of the demo, so the
    // frames' rate is how fast it gets there: the game's own limit (com_maxfps, 125 for the owner) is lifted for as
    // long, to the most the game counts (a millisecond a frame). Main thread only.
    namespace SeekSpeed
    {
        constexpr std::int32_t SEEK_MAX_FPS = 1000;
        std::optional<std::int32_t> playersMaxFps;

        void Update(bool seeking)
        {
            if (seeking == playersMaxFps.has_value())
                return;
            const auto com_maxfps = Functions::FindDvar("com_maxfps");
            if (!com_maxfps)
                return;
            if (seeking)
            {
                playersMaxFps = com_maxfps->current.integer;
                com_maxfps->current.integer = SEEK_MAX_FPS;
            }
            else
            {
                com_maxfps->current.integer = *playersMaxFps;
                playersMaxFps.reset();
            }
            seekSpeedLifted = playersMaxFps.has_value();
        }
    }  // namespace SeekSpeed

    // The game draws a model in less detail the further it is from where it takes the view to be, and that isn't the
    // editor's camera: the game sets that point (R_SetLodOrigin, 0x50F3C0, called from CG_DrawActiveFrame at 0x486B18)
    // before it builds the frame's view, from the player's own. With the camera away from the player, what was close
    // to the camera was drawn as from far away: the owner's placed character was 5,447 units from the point and drawn
    // in its lowest detail, its gun not at all (2026-11-24; r_forceLod high in the console changed nothing). So the
    // point is put on the editor's camera as the view is built, before anything of the frame is added to the scene.
    // Main thread only.
    namespace DetailOrigin
    {
        constexpr std::uintptr_t LOD_ORIGIN = 0x66E5F7C;  // float[3], what the levels of detail are measured from

        void Set(glm::vec3 position)
        {
            const auto origin = reinterpret_cast<float*>(LOD_ORIGIN);
            static bool told = false;
            if (!std::exchange(told, true))
                LOG_INFO("IW4 detail: models' detail is measured from the editor's camera (the game had {:.0f} {:.0f} "
                         "{:.0f}, the camera is at {:.0f} {:.0f} {:.0f})",
                         origin[0], origin[1], origin[2], position.x, position.y, position.z);
            origin[0] = position.x;
            origin[1] = position.y;
            origin[2] = position.z;
        }
    }  // namespace DetailOrigin

    // The map's fog, and the editor's in its place (the Look tab's Fog). The renderer keeps three fogs (its GfxFog, 0x38
    // bytes each): the one drawn now, the one a change fades from and the one it fades to, with whether there is fog
    // at all after them. Each frame it copies the last into the first once the fade's time is up (R_SetFrameFog,
    // 0x50BF90), then gives the first to the frame. The editor's fog is written over the one faded to, with no fade
    // time, before that; the map's is kept and written back.
    namespace Fog
    {
        struct GfxFog
        {
            std::int32_t startTime;
            std::int32_t finishTime;
            std::uint8_t color[4];  // blue, green, red, alpha
            float start;
            float density;  // ln 2 over the distance that fogs by half
            float maxOpacity;
            bool sunFogEnabled;
            std::uint8_t unused[3];
            std::uint8_t sunColor[4];
            float sunDir[3];
            float sunBeginFadeAngle;
            float sunEndFadeAngle;
            float sunFogScale;
        };
        static_assert(sizeof(GfxFog) == 0x38 && offsetof(GfxFog, start) == 0xC && offsetof(GfxFog, sunColor) == 0x1C);

        constexpr std::uintptr_t FOG_TARGET = 0x66E5F34;   // GfxFog: the fog the renderer fades to
        constexpr std::uintptr_t FOG_ENABLED = 0x66E5F6C;  // int: whether the frame has fog
        constexpr float LN2 = 0.69314718f;

        std::mutex mutex;
        std::optional<Types::Fog> wanted;
        struct Saved
        {
            GfxFog fog;
            std::int32_t enabled;
        };
        std::optional<Saved> map;       // the map's, while ours is written over it
        std::optional<GfxFog> written;  // what was written last, to tell the game's own changes from ours

        GfxFog* Target()
        {
            return reinterpret_cast<GfxFog*>(FOG_TARGET);
        }

        // (the 64-bit game: the fog the game gave the last frame, before the editor's went over it)
        std::optional<GfxFog> frameFog;

        std::optional<Types::Fog> GetMap()
        {
            std::lock_guard lock(mutex);
#ifdef _WIN64
            const auto fog = frameFog.value_or(GfxFog{});
            const std::int32_t enabled = frameFog.has_value();
#else
            const auto fog = map ? map->fog : *Target();
            const auto enabled = map ? map->enabled : *reinterpret_cast<std::int32_t*>(FOG_ENABLED);
#endif
            Types::Fog result;
            if (!enabled || fog.density <= 0.0f)
            {
                result.maxOpacity = 0.0f;
                return result;
            }
            result.color = glm::vec3(fog.color[2], fog.color[1], fog.color[0]) / 255.0f;
            result.start = fog.start;
            result.halfDistance = LN2 / fog.density;
            result.maxOpacity = fog.maxOpacity;
            return result;
        }

        void Set(std::optional<Types::Fog> fog)
        {
            std::lock_guard lock(mutex);
            wanted = fog;
        }

        // The 64-bit game: the frame's own fog, as the renderer is about to set the shaders up from it. The game's
        // is kept for the Look tab, and the editor's written over it while a demo plays.
        void ApplyToFrame(std::uint8_t* source, bool demoActive)
        {
            if (!source)
                return;
            const auto frame = *reinterpret_cast<std::uint8_t**>(source + Addresses::FogSetupFrameData);
            if (!frame)
                return;
            const auto fog = reinterpret_cast<GfxFog*>(frame + Addresses::FrameDataFog);
            std::lock_guard lock(mutex);
            if (!frameFog)
                LOG_INFO("IW4 fog: the frame's fog is start {:.0f}, half at {:.0f}, at most {:.2f}, colour {} {} {}",
                         fog->start, fog->density > 0.0f ? LN2 / fog->density : 0.0f, fog->maxOpacity, fog->color[2],
                         fog->color[1], fog->color[0]);
            frameFog = *fog;
            if (!wanted || !demoActive)
                return;
            const auto byte = [](float value) {
                return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
            };
            fog->color[0] = byte(wanted->color.z);
            fog->color[1] = byte(wanted->color.y);
            fog->color[2] = byte(wanted->color.x);
            fog->color[3] = 255;
            fog->start = std::max(wanted->start, 0.0f);
            fog->density = LN2 / std::max(wanted->halfDistance, 1.0f);
            fog->maxOpacity = std::clamp(wanted->maxOpacity, 0.0f, 1.0f);
            fog->sunFogEnabled = false;
        }

        // on the game's main thread, before the frame is given to the renderer
        void Apply(bool demoActive)
        {
#ifdef _WIN64
            // (the 64-bit game's fog goes by the frame's own: ApplyToFrame)
            (void)demoActive;
            return;
#endif
            std::lock_guard lock(mutex);
            const auto target = Target();
            const auto enabled = reinterpret_cast<std::int32_t*>(FOG_ENABLED);
            if (!wanted || !demoActive)
            {
                if (map)
                {
                    // (written back only if it is still ours there: a map loading since has its own)
                    if (demoActive && written && std::memcmp(target, &*written, sizeof(GfxFog)) == 0)
                    {
                        *target = map->fog;
                        *enabled = map->enabled;
                        LOG_INFO("IW4 fog: the map's fog is back");
                    }
                    map.reset();
                    written.reset();
                }
                return;
            }
            // the map's own, as it is before ours or as the game has set it since
            if (!map || !written || std::memcmp(target, &*written, sizeof(GfxFog)) != 0)
            {
                map = Saved{*target, *enabled};
                LOG_INFO("IW4 fog: the map's fog is {} (start {:.0f}, half at {:.0f}, at most {:.2f}, colour {} {} {})",
                         map->enabled ? "on" : "off", map->fog.start,
                         map->fog.density > 0.0f ? LN2 / map->fog.density : 0.0f, map->fog.maxOpacity,
                         map->fog.color[2], map->fog.color[1], map->fog.color[0]);
            }
            GfxFog fog{};
            const auto byte = [](float value) {
                return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
            };
            fog.color[0] = byte(wanted->color.z);
            fog.color[1] = byte(wanted->color.y);
            fog.color[2] = byte(wanted->color.x);
            fog.color[3] = 255;
            fog.start = std::max(wanted->start, 0.0f);
            fog.density = LN2 / std::max(wanted->halfDistance, 1.0f);
            fog.maxOpacity = std::clamp(wanted->maxOpacity, 0.0f, 1.0f);
            fog.sunFogScale = 1.0f;
            *target = fog;
            *enabled = fog.maxOpacity > 0.0f ? 1 : 0;
            written = fog;
        }
    }  // namespace Fog

    // The 64-bit game's: the function that sets the shaders' fog up from the frame's (Addresses::FogSetup)
    typedef void(__cdecl* FogSetup_t)(std::uint8_t* source);
    FogSetup_t FogSetup_Trampoline = nullptr;

    void __cdecl FogSetup_Hook(std::uint8_t* source)
    {
        if (!unloading)
            Fog::ApplyToFrame(source, Demo::IsActive());
        FogSetup_Trampoline(source);
    }

    std::optional<Types::Fog> GetMapFog()
    {
        if (!Addresses::Ported::Fog)
            return std::nullopt;
        return Fog::GetMap();
    }

    void SetFog(std::optional<Types::Fog> fog)
    {
        Fog::Set(fog);
    }

    std::atomic<std::uint32_t> mainThreadFrames = 0;

    std::uint32_t GetMainThreadFrames()
    {
        return mainThreadFrames;
    }

    // For testing without anyone at the game: a file "iris\play-demo.txt" in the game's folder with a demo's name in it
    // has the game play that demo (its "demo" command, nothing else), once: the file is deleted as it is read.
    void CheckPlayDemoFile()
    {
        static int framesUntilCheck = 0;
        if (--framesUntilCheck > 0)
            return;
        framesUntilCheck = 250;

        char exe[MAX_PATH]{};
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        const auto file = std::filesystem::path(exe).parent_path() / "iris" / "play-demo.txt";
        std::error_code error;
        if (!std::filesystem::exists(file, error))
            return;
        std::string name;
        {
            std::ifstream stream(file);
            std::getline(stream, name);
        }
        std::filesystem::remove(file, error);
        const bool plain = !name.empty() && name.size() < 64 && std::ranges::all_of(name, [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        });
        if (!plain)
        {
            LOG_WARN("IW4 test: play-demo.txt doesn't hold a plain demo name");
            return;
        }
        LOG_INFO("IW4 test: play-demo.txt asks for demo \"{}\"", name);
        Functions::Cbuf_AddText(std::format("demo \"{}\"", name));
    }

    // the game's main thread, once a frame, before the frame's time is taken
    void OnMainThreadFrameStart()
    {
        ++mainThreadFrames;
        // (play-demo.txt is read by IW4Interface's listener alone, which takes a demo's path: this one, which wants a
        // bare name, took the file first whenever the game's frames ran at the menu and threw the path away)
        (void)CheckPlayDemoFile;
        Demo::OnMainThreadFrame();
        RawMouse::OnMainThreadFrame();
        Props::OnMainThreadFrame(Demo::IsActive());
    }

    std::int32_t TakeFrameMsec(std::int32_t msec);

    std::int32_t __cdecl Com_TimeScaleMsec_Hook(std::int32_t msec)
    {
        OnMainThreadFrameStart();
        return TakeFrameMsec(Com_TimeScaleMsec_Trampoline(msec));
    }

    // The 64-bit game's: the frame's milliseconds as the client is given them, after the game's own timescale
    // (Addresses::CL_RunOncePerClientFrame)
    typedef void(__cdecl* CL_RunOncePerClientFrame_t)(std::int32_t msec, float frametimeBase);
    CL_RunOncePerClientFrame_t CL_RunOncePerClientFrame_Trampoline = nullptr;

    void __cdecl CL_RunOncePerClientFrame_Hook(std::int32_t msec, float frametimeBase)
    {
        OnMainThreadFrameStart();
        CL_RunOncePerClientFrame_Trampoline(TakeFrameMsec(msec), frametimeBase);
    }

    // The frame's milliseconds, after the game's timescale: a demo's are the editor's
    std::int32_t TakeFrameMsec(std::int32_t msec)
    {
        SeekSpeed::Update(Demo::IsActive() && Components::Rewinding::IsRewinding() && !unloading);

        // only a demo's time is the editor's: a match is left to the game
        if (!Demo::IsActive())
            return msec;

        // (for the crash log: what the demo was being made to do in this frame)
        static bool wasRewinding = false;
        if (const bool rewinding = Components::Rewinding::IsRewinding(); rewinding != wasRewinding)
        {
            if (!rewinding)
                CrashLog::SetNote("a demo plays");
            wasRewinding = rewinding;
        }

        static std::optional<bool> wasPaused;
        if (const bool paused = Components::Playback::IsPaused(); wasPaused != paused)
        {
            LOG_DEBUG("IW4 time: the demo is {}", paused ? "paused" : "playing");
            wasPaused = paused;
        }

        return Components::Playback::CalculatePlaybackDelta(msec);
    }

    // ---- demo file -------------------------------------------------------------------------------------------------

    // The "demo" command, from the game's console, IW4x's own demo menu or the editor's Demo tab (which queues one):
    // the one place a demo starts, before any of its file is read
    typedef void(__cdecl* CL_PlayDemo_f_t)();
    CL_PlayDemo_f_t CL_PlayDemo_f_Trampoline = nullptr;

    void __cdecl CL_PlayDemo_f_Hook()
    {
        Demo::BeforeDemoCommand();
        // (a demo it doesn't find ends in the game's error, which doesn't come back here: the frame hook then sees
        // that nothing plays)
        CL_PlayDemo_f_Trampoline();
        Demo::AfterDemoCommand();
    }

    // Every read of a file. A demo's go to core, which reads the file itself and gives the game what it would have
    // read, until it is asked to go back: then it gives the game the demo from its start again
    // (Components::Rewinding). Only for a demo seen from its start, as core begins at the file's.
    typedef std::int32_t(__cdecl* FS_Read_t)(void* buffer, std::int32_t len, std::int32_t handle);
    FS_Read_t FS_Read_Trampoline = nullptr;

    std::int32_t __cdecl FS_Read_Hook(void* buffer, std::int32_t len, std::int32_t handle)
    {
        const auto connection = Structures::GetClientConnection();
        if (handle == 0 || !connection->demoplaying || handle != connection->demofile || !Demo::IsReadByCore())
            return FS_Read_Trampoline(buffer, len, handle);

        const auto result = Components::Rewinding::FS_Read(buffer, len);
        if (result == -1)
            return FS_Read_Trampoline(buffer, len, handle);
        return result;
    }

    // ---- rewinding -------------------------------------------------------------------------------------------------

    // CL_FirstSnapshot's call of Con_TimeJumped is left out while a rewind calls it, as the other games' modules do
    Patches::NopPatch<5>& GetConTimeJumpedPatch()
    {
        static Patches::NopPatch<5> patch{Addresses::CL_FirstSnapshot_ConTimeJumpedCall,
                                          Patches::PatchApplySetting::Deferred};
        return patch;
    }

    // The game's own: puts the client's clock on the latest snapshot's time and the client in the game. The local
    // client goes in esi.
    void CL_FirstSnapshot()
    {
        static std::uintptr_t function = Addresses::CL_FirstSnapshot;

#ifdef _WIN64
        // (the 64-bit game's takes the local client as an ordinary argument)
        GetConTimeJumpedPatch().Apply();
        reinterpret_cast<void(__cdecl*)(std::int32_t)>(function)(0);
        GetConTimeJumpedPatch().Revert();
#else
        GetConTimeJumpedPatch().Apply();
        __asm
        {
            pushad
            xor esi, esi
            call function
            popad
        }
        GetConTimeJumpedPatch().Revert();
#endif
    }

    // What the client keeps of the demo's time, put back to before its first snapshot. The demo's file is at its
    // first snapshot again when core calls this, and CL_FirstSnapshot follows.
    void ResetClientData(std::int32_t serverTime)
    {
        if (!Addresses::Ported::Demo)
            return;
        const auto at = [](std::uintptr_t address) -> std::int32_t& { return *reinterpret_cast<std::int32_t*>(address); };

        // the snapshots kept are from later in the demo: none may be taken as the base of one read again
        for (std::size_t i = 0; i < Structures::PACKET_BACKUP; ++i)
            at(Addresses::ClientSnapshots + i * Structures::CLIENT_SNAPSHOT_SIZE + Structures::CLIENT_SNAPSHOT_VALID) = 0;

        const auto cl = Addresses::ClientActive;
        at(cl + Structures::ClientActiveOffsets::SnapServerTime) = serverTime;
        at(cl + Structures::ClientActiveOffsets::ServerTime) = 0;
        at(cl + Structures::ClientActiveOffsets::OldServerTime) = 0;
        at(cl + Structures::ClientActiveOffsets::OldFrameServerTime) = 0;
        at(cl + Structures::ClientActiveOffsets::ServerTimeDelta) = 0;
        at(cl + Structures::ClientActiveOffsets::OldSnapServerTime) = 0;

        const auto connection = Structures::GetClientConnection();
        connection->timeDemoFrames = 0;
        connection->timeDemoStart = 0;
        connection->timeDemoPrev = 0;
        connection->timeDemoBaseTime = 0;

        *Structures::GetRealtime() = 0;

        at(Addresses::ClientGlobalsStatic + Structures::ClientGlobalsStaticOffsets::ProcessedSnapshotNum) = 0;

        // The client game takes the next snapshot as its first (cg.snap null), which sets up everything in it anew
        const auto cg = Addresses::ClientGlobals;
        at(cg + Structures::ClientGlobalsOffsets::LatestSnapshotNum) = 0;
        at(cg + Structures::ClientGlobalsOffsets::LatestSnapshotTime) = 0;
        // (pointers: 8 bytes each on the 64-bit game)
        *reinterpret_cast<void**>(cg + Structures::ClientGlobalsOffsets::Snap) = nullptr;
        *reinterpret_cast<void**>(cg + Structures::ClientGlobalsOffsets::NextSnap) = nullptr;
        // (the gun in front of the view dips by how long ago the player landed: a landing still to come moved it away)
        at(cg + Structures::ClientGlobalsOffsets::LandTime) = 0;

        LOG_DEBUG("IW4 rewind: the client's clocks and snapshots are reset, back to server time {}", serverTime);
        CrashLog::SetNote("rewind: the client was reset, the demo plays from its first snapshot again");
    }

    // ---- view ------------------------------------------------------------------------------------------------------

    // what the last frame's view was, logged when the camera changes hands
    std::atomic<bool> viewOverridden = false;

    // The thread the editor's frames run on (core's OnFrame, from the hook on EndScene), against the game's main
    // thread, which builds the frames
    std::atomic<DWORD> editorThreadId = 0;

    void OnEditorFrame()
    {
        // (the picture is the device's: let go of on the thread that draws, before the mod goes)
        if (unloading)
            SeekPicture::Release();
        else
            SeekPicture::OnEditorFrame();

        // Where the game's own frame isn't hooked yet (the 64-bit game: Com_TimeScaleMsec isn't found), what that
        // hook does for the editor itself is done here: the frames are counted and the mouse changes hands
        if (!Addresses::Com_TimeScaleMsec && !Addresses::CL_RunOncePerClientFrame)
        {
            ++mainThreadFrames;
            RawMouse::OnMainThreadFrame();
        }

        const auto thread = GetCurrentThreadId();
        if (editorThreadId.exchange(thread) != thread)
        {
            const auto r_smp_backend = Functions::FindDvar("r_smp_backend");
            LOG_DEBUG("IW4 threads: the editor's frames run on thread {} (r_smp_backend {})", thread,
                      r_smp_backend ? (r_smp_backend->current.enabled ? "on" : "off") : "missing");
        }
    }

    bool EditorRunsOnThisThread()
    {
        static std::optional<bool> last;
        const bool same = editorThreadId.load() == GetCurrentThreadId();
        if (last != same)
        {
            LOG_DEBUG("IW4 threads: the game builds its frames on thread {}, {} the editor's", GetCurrentThreadId(),
                      same ? "which is" : "which is not");
            last = same;
        }
        return same;
    }

    // ---- sun --------------------------------------------------------------------------------------------------------
    // IW4 has none of CoD4's sun dvars (r_lightTweakSun*). The frame's lights are in the view the game hands its
    // renderer (refdef_t::primaryLights, 248 GfxLight of 0x40 bytes at +0x144; the offsets add up to the refdef's
    // size exactly), and the sun is the directional one. It lights the models and what moves; the map's own surfaces
    // have their light baked in. Whether the game fills the lights before this point of the frame isn't known yet:
    // if it fills them later, the override is overwritten and does nothing (2026-11-22, not yet run).
    namespace SunLight
    {
#ifdef _WIN64
        constexpr std::uintptr_t PRIMARY_LIGHTS = 0x148;  // (upstream's refdef_t for the 64-bit game)
#else
        constexpr std::uintptr_t PRIMARY_LIGHTS = 0x144;
#endif
        constexpr std::size_t LIGHT_COUNT = 248;
        constexpr char LIGHT_TYPE_DIRECTIONAL = 1;
        struct GfxLight
        {
            char type;
            char canUseShadowMap;
            char unused[2];
            float color[3];
            float dir[3];
            float origin[3];
            float radius;
            float cosHalfFovOuter;
            float cosHalfFovInner;
            std::int32_t exponent;
            std::uint32_t spotShadowIndex;
            void* def;
        };
#ifndef _WIN64
        static_assert(sizeof(GfxLight) == 0x40);
#endif

        std::mutex mutex;
        // the game's own sun as it was last seen, and the editor's once it differs from that
        std::optional<Types::Sun> gameSun;
        std::optional<Types::Sun> chosen;

        GfxLight* Find()
        {
            const auto lights = reinterpret_cast<GfxLight*>(
                reinterpret_cast<std::uintptr_t>(Structures::GetRefdef()) + PRIMARY_LIGHTS);
            for (std::size_t i = 0; i < LIGHT_COUNT; ++i)
                if (lights[i].type == LIGHT_TYPE_DIRECTIONAL)
                    return &lights[i];
            return nullptr;
        }

        // main thread, as the frame's view is built
        void OnView()
        {
            const auto light = Find();
            if (!light)
                return;

            std::lock_guard lock(mutex);
            const auto brightness = std::max({light->color[0], light->color[1], light->color[2]});
            if (!chosen)
            {
                Types::Sun sun{};
                sun.brightness = brightness;
                sun.color = brightness > 0.0f ? glm::vec3(light->color[0], light->color[1], light->color[2]) / brightness
                                              : glm::vec3(1.0f);
                sun.direction = glm::vec3(light->dir[0], light->dir[1], light->dir[2]);
                if (!gameSun)
                    LOG_INFO("IW4 sun: the map's sun is colour {:.2f} {:.2f} {:.2f} x {:.2f}, direction {:.2f} {:.2f} "
                             "{:.2f}",
                             sun.color.x, sun.color.y, sun.color.z, sun.brightness, sun.direction.x, sun.direction.y,
                             sun.direction.z);
                gameSun = sun;
                return;
            }

            for (int i = 0; i < 3; ++i)
            {
                light->color[i] = chosen->color[i] * chosen->brightness;
                light->dir[i] = chosen->direction[i];
            }
        }

        Types::Sun Get()
        {
            std::lock_guard lock(mutex);
            if (chosen)
                return *chosen;
            if (gameSun)
                return *gameSun;
            Types::Sun sun{};
            sun.color = glm::vec3(1.0f);
            sun.direction = glm::vec3(0.0f, 0.0f, 1.0f);
            sun.brightness = 1.0f;
            return sun;
        }

        // The editor sets what it shows every time its settings are applied, changed or not: only a sun that differs
        // from the game's own becomes the editor's
        void Set(const Types::Sun& sun)
        {
            std::lock_guard lock(mutex);
            if (!gameSun)
                return;
            const auto differs = [&](const Types::Sun& other) {
                return glm::distance(sun.color, other.color) > 0.002f ||
                       glm::distance(sun.direction, other.direction) > 0.002f ||
                       std::abs(sun.brightness - other.brightness) > 0.002f;
            };
            if (!chosen && !differs(*gameSun))
                return;
            if (!chosen)
                LOG_INFO("IW4 sun: the editor's sun takes over");
            chosen = sun;
        }

        void Reset()
        {
            std::lock_guard lock(mutex);
            gameSun.reset();
            chosen.reset();
        }
    }  // namespace SunLight

    Types::Sun GetSun()
    {
        return SunLight::Get();
    }

    void SetSun(const Types::Sun& sun)
    {
        SunLight::Set(sun);
    }

    // Right after the game has built the frame's view. Everything that draws the frame reads the view from cg.refdef
    // after this (the effects' camera, the sound's listener, what the renderer is given), so the editor's camera is
    // written here, and the game's own view is read here for the cameras that follow the game.
    void __cdecl AfterCalcViewValues()
    {
        if (Addresses::Ported::Fog)
            Fog::Apply(Demo::IsActive());
        if (!Demo::IsActive())
        {
            viewOverridden = false;
            SunLight::Reset();
            return;
        }
        SunLight::OnView();
        auto& camera = Components::CameraManager::Get().GetActiveCamera();
        // (where the camera was put for the last frame: a frame's movement is nothing to the levels of detail)
#ifndef _WIN64
        if (camera->IsModControlledCameraMode())
            DetailOrigin::Set(camera->GetPosition());
#endif

        // (the frame's scene is empty here: the game adds its own entities after this)
        if (!Components::Rewinding::IsRewinding())
            Props::OnView();

        const auto refdef = Structures::GetRefdef();
        auto& view = refdef->view;

        if (!camera->IsModControlledCameraMode())
        {
            camera->GetPosition() = glm::vec3(view.org[0], view.org[1], view.org[2]);
            camera->GetRotation() = MathUtils::AxisToAngles(glm::make_mat3x3(&view.axis[0][0]));
            camera->GetFov() = glm::degrees(std::atan(view.tanHalfFovX) * 2.0f);

            if (viewOverridden.exchange(false))
                LOG_DEBUG("IW4 view: back to the game's own view");
            return;
        }

        // The dolly camera follows the campath in the editor's own frame (DollyCamera::Update), which comes after the
        // game has built this one: its place is then the frame before's, a frame late against the demo. So the
        // campath is taken here at this frame's own tick, when the editor's frames run on this thread too (the
        // renderer's own thread is off, r_smp_backend 0, which core sets): the keyframes are then not being edited
        // while they are read.
        if (camera->GetMode() == Components::Camera::Mode::Dolly && EditorRunsOnThisThread() &&
            !Components::Rewinding::IsRewinding())
        {
            auto& keyframeManager = Components::KeyframeManager::Get();
            const auto& property = keyframeManager.GetProperty(Types::KeyframeablePropertyType::CampathCamera);
            if (!keyframeManager.GetKeyframes(property).empty())
            {
                const auto value = keyframeManager.Interpolate(property, Components::Playback::GetTimelineTick());
                camera->GetPosition() = value.cameraData.position;
                camera->GetRotation() = value.cameraData.rotation;
                camera->GetFov() = value.cameraData.fov;
            }
        }

        const auto position = camera->GetPosition();
        const auto rotation = camera->GetRotation();
        const auto fov = std::clamp(camera->GetFov(), 1.0f, 179.0f);

        view.org[0] = position[0];
        view.org[1] = position[1];
        view.org[2] = position[2];
#ifdef _WIN64
        // (the 64-bit game's view offset, which it had on its own view's origin: see CG_AfterViewBuilt_Hook. It was
        // written there from the camera's place a moment ago, which is still this one unless the campath moved it.)
        if (Addresses::LodOrigin)
        {
            const auto taken = reinterpret_cast<const float*>(Addresses::LodOrigin);
            refdef->viewOffset[0] = taken[0];
            refdef->viewOffset[1] = taken[1];
            refdef->viewOffset[2] = taken[2];
        }
#endif

        const auto axis = MathUtils::AnglesToAxis(rotation);
        for (int row = 0; row < 3; row++)
            for (int column = 0; column < 3; column++)
                view.axis[row][column] = axis[row][column];

        // the camera's field of view is the horizontal one
        view.tanHalfFovX = std::tan(glm::radians(fov) * 0.5f);
        if (refdef->width > 0)
            view.tanHalfFovY =
                view.tanHalfFovX * (static_cast<float>(refdef->height) / static_cast<float>(refdef->width));

        const auto angles = Structures::GetRefdefViewAngles();
        angles[0] = rotation[0];
        angles[1] = rotation[1];
        angles[2] = rotation[2];

        if (!viewOverridden.exchange(true))
            LOG_DEBUG("IW4 view: the editor's camera has the view (at {:.0f} {:.0f} {:.0f}, angles {:.0f} {:.0f} "
                      "{:.0f}, fov {:.0f}, picture {}x{})",
                      position[0], position[1], position[2], rotation[0], rotation[1], rotation[2], fov, refdef->width,
                      refdef->height);
    }

    // CG_CalcViewValues takes the local client in edi and nothing on the stack, so the game's function is called as
    // it was (no register touched before it), and what follows keeps every register and flag for the caller
    std::uintptr_t CG_CalcViewValues_Trampoline = 0;
#ifdef _WIN64
    // The 64-bit game: the function CG_DrawActiveFrame gives the finished view to the renderer with
    // (Addresses::CG_AfterViewBuilt)
    typedef void(__cdecl* CG_AfterViewBuilt_t)(void* refdef, std::int32_t unknown);
    CG_AfterViewBuilt_t CG_AfterViewBuilt_Trampoline = nullptr;

    void __cdecl CG_AfterViewBuilt_Hook(void* refdef, std::int32_t unknown)
    {
        // The view's offset is where the renderer takes the frame to be drawn about: the bones of every animated
        // model are kept about it, and it is what the models' detail is measured from. The game has it on its own
        // view's origin; with the editor's camera elsewhere it goes there too, here (before the renderer takes it) and
        // again once the view is built (AfterCalcViewValues), so that every skeleton of the frame is worked out about
        // the one the frame is drawn about. Left on the game's own, the player's model came out stretched to the
        // camera; set here alone, the placed characters weren't drawn where they stood (2026-11-29).
        if (refdef == Structures::GetRefdef() && Demo::IsActive())
        {
            auto& camera = Components::CameraManager::Get().GetActiveCamera();
            if (camera->IsModControlledCameraMode())
            {
                const auto position = camera->GetPosition();
                const auto view = Structures::GetRefdef();
                view->viewOffset[0] = position.x;
                view->viewOffset[1] = position.y;
                view->viewOffset[2] = position.z;
            }
        }
        CG_AfterViewBuilt_Trampoline(refdef, unknown);
    }

    // The 64-bit game's CG_CalcViewValues, whose local client is an ordinary argument
    typedef void(__cdecl* CG_CalcViewValues_t)(std::int32_t localClientNum);
    CG_CalcViewValues_t CG_CalcViewValues64_Trampoline = nullptr;

    void __cdecl CG_CalcViewValues64_Hook(std::int32_t localClientNum)
    {
        CG_CalcViewValues64_Trampoline(localClientNum);
        AfterCalcViewValues();
    }
#else
    void __declspec(naked) CG_CalcViewValues_Hook()
    {
        __asm
        {
            call CG_CalcViewValues_Trampoline
            pushad
            pushfd
            call AfterCalcViewValues
            popfd
            popad
            ret
        }
    }
#endif

    void OnCameraChanged()
    {
        auto& camera = Components::CameraManager::Get().GetActiveCamera();
        const bool modControlled = camera->IsModControlledCameraMode();
        const bool thirdPerson = camera->GetMode() == Components::Camera::Mode::ThirdPerson || modControlled;

        // The player's own model is drawn, and the gun in front of the view isn't, in third person: what the editor's
        // cameras need too, as they look at the player from outside
        if (const auto cg_thirdPerson = Functions::FindDvar("cg_thirdPerson"))
            cg_thirdPerson->current.enabled = thirdPerson;
        else
            LOG_WARN("IW4 view: no cg_thirdPerson dvar");

        // the player's HUD belongs to the player's view
        if (const auto cg_draw2D = Functions::FindDvar("cg_draw2D"))
            cg_draw2D->current.enabled = !modControlled;

        LOG_DEBUG("IW4 view: camera mode {} (third person {}, HUD {})", static_cast<int>(camera->GetMode()),
                  thirdPerson, !modControlled);
    }

    // ---- mouse -----------------------------------------------------------------------------------------------------

    std::atomic<bool> editorHasMouse = false;

    // Every mouse movement reaches the game here, from the game's own reading of the cursor and from IW4x's raw
    // input alike. Returning 0 tells both that the cursor is free (a menu's), so neither puts it back in the middle
    // of the window, and the game sees no movement: the view doesn't turn and its menus' cursor stays where it was.
    typedef std::int32_t(__cdecl* CL_MouseEvent_t)(std::int32_t x, std::int32_t y, std::int32_t dx, std::int32_t dy);
    CL_MouseEvent_t CL_MouseEvent_Trampoline = nullptr;

    std::int32_t __cdecl CL_MouseEvent_Hook(std::int32_t x, std::int32_t y, std::int32_t dx, std::int32_t dy)
    {
        if (editorHasMouse)
            return 0;
        return CL_MouseEvent_Trampoline(x, y, dx, dy);
    }

    // The mouse buttons held, as bits. While the editor has the mouse the game is told once that none is held (a
    // button down as the editor took over would stay down for it), then nothing.
    typedef void(__cdecl* IN_MouseEvent_t)(std::int32_t buttons);
    IN_MouseEvent_t IN_MouseEvent_Trampoline = nullptr;
    std::atomic<bool> buttonsReleased = false;

    void __cdecl IN_MouseEvent_Hook(std::int32_t buttons)
    {
        if (editorHasMouse)
        {
            if (!buttonsReleased.exchange(true))
                IN_MouseEvent_Trampoline(0);
            return;
        }
        buttonsReleased = false;
        IN_MouseEvent_Trampoline(buttons);
    }

    void SetMouseMode(Types::MouseMode mode)
    {
        const bool capture = mode == Types::MouseMode::Capture;
        if (editorHasMouse.exchange(capture) != capture)
            LOG_DEBUG("IW4 mouse: {}", capture ? "the editor has the mouse" : "the game has the mouse");
    }

    // IW4x reads the mouse as raw input (m_rawinput, on by default) and registers for it with RIDEV_NOLEGACY, which
    // stops Windows from sending the window any ordinary mouse message: no WM_MOUSEMOVE, no WM_LBUTTONDOWN. The
    // editor's interface lives on those, so nothing in it could be clicked (2026-11-22). While the editor has the
    // mouse the registration is taken away, and given back as it was when the game gets the mouse again; IW4x, which
    // only registers when its own idea of the state changes, is none the wiser. It registers anew when the cursor
    // comes back into the window, so this is looked at every frame.
    namespace RawMouse
    {
        // main thread only
        std::optional<RAWINPUTDEVICE> taken;
        // whether it is taken now, for the thread that unloads the mod
        std::atomic<bool> isTaken = false;

        bool IsMouse(const RAWINPUTDEVICE& device)
        {
            constexpr USHORT USAGE_PAGE_GENERIC = 0x01;
            constexpr USHORT USAGE_MOUSE = 0x02;
            return device.usUsagePage == USAGE_PAGE_GENERIC && device.usUsage == USAGE_MOUSE;
        }

        void Take()
        {
            UINT count = 0;
            GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE));
            if (count == 0)
                return;
            std::vector<RAWINPUTDEVICE> devices(count);
            if (GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE)) == static_cast<UINT>(-1))
                return;
            devices.resize(count);

            for (const auto& device : devices)
            {
                if (!IsMouse(device))
                    continue;

                auto removal = device;
                removal.dwFlags = RIDEV_REMOVE;
                removal.hwndTarget = nullptr;
                if (RegisterRawInputDevices(&removal, 1, sizeof(removal)))
                {
                    if (!taken)
                        LOG_DEBUG("IW4 mouse: took the game's raw mouse input away (flags {:X}, window {:X})",
                                  device.dwFlags, reinterpret_cast<std::uintptr_t>(device.hwndTarget));
                    taken = device;
                    isTaken = true;
                }
                else
                {
                    static bool told = false;
                    if (!std::exchange(told, true))
                        LOG_ERROR("IW4 mouse: couldn't take the game's raw mouse input away (error {}): the editor "
                                  "won't get the mouse",
                                  GetLastError());
                }
            }
        }

        void GiveBack()
        {
            if (!taken)
                return;
            auto device = *taken;
            taken.reset();
            isTaken = false;
            if (RegisterRawInputDevices(&device, 1, sizeof(device)))
                LOG_DEBUG("IW4 mouse: gave the game its raw mouse input back");
            else
                LOG_ERROR("IW4 mouse: couldn't give the game its raw mouse input back (error {})", GetLastError());
        }

        // main thread, once a frame
        void OnMainThreadFrame()
        {
            if (editorHasMouse)
                Take();
            else
                GiveBack();
        }
    }  // namespace RawMouse

    // The hooks go right after this, and with them the frame hook that gives the game its raw mouse input back: the
    // game's main thread is given a second to do so first. Any thread but the game's main one.
    void PrepareUnload()
    {
        editorHasMouse = false;
        unloading = true;
        Props::RequestUnload();
        Fog::Set(std::nullopt);  // (the map's fog is written back by the next frame)
        for (int i = 0; i < 100 && (RawMouse::isTaken || seekSpeedLifted || !Props::IsReleased()); ++i)
            Sleep(10);
        if (RawMouse::isTaken)
            LOG_ERROR("IW4 mouse: the game's thread didn't take its raw mouse input back in time");
    }

    // ---- install ---------------------------------------------------------------------------------------------------

    void Install()
    {
#ifdef _WIN64
        // The 64-bit game, so far: the mouse, the demo (its time, its file) and the view. The scene comes as its
        // addresses are found (Addresses::Ported).
        (void)Com_TimeScaleMsec_Hook;
        (void)CG_CalcViewValues_Trampoline;
        HookManager::CreateHook(Addresses::CG_AfterViewBuilt, reinterpret_cast<std::uintptr_t>(CG_AfterViewBuilt_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CG_AfterViewBuilt_Trampoline));
        HookManager::CreateHook(Addresses::CG_CalcViewValues, reinterpret_cast<std::uintptr_t>(CG_CalcViewValues64_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CG_CalcViewValues64_Trampoline));
        LOG_INFO("IW4 hooks (64-bit game): view (CG_CalcViewValues at {:X}, the models' detail at {:X})",
                 Addresses::CG_CalcViewValues, Addresses::CG_AfterViewBuilt);
        HookManager::CreateHook(Addresses::FogSetup, reinterpret_cast<std::uintptr_t>(FogSetup_Hook),
                                reinterpret_cast<std::uintptr_t*>(&FogSetup_Trampoline));
        LOG_INFO("IW4 hooks (64-bit game): fog (the frame's, at {:X})", Addresses::FogSetup);
        HookManager::CreateHook(Addresses::CL_RunOncePerClientFrame,
                                reinterpret_cast<std::uintptr_t>(CL_RunOncePerClientFrame_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CL_RunOncePerClientFrame_Trampoline));
        LOG_INFO("IW4 hooks (64-bit game): time (CL_RunOncePerClientFrame at {:X})",
                 Addresses::CL_RunOncePerClientFrame);
        HookManager::CreateHook(Addresses::CL_MouseEvent, reinterpret_cast<std::uintptr_t>(CL_MouseEvent_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CL_MouseEvent_Trampoline));
        HookManager::CreateHook(Addresses::IN_MouseEvent, reinterpret_cast<std::uintptr_t>(IN_MouseEvent_Hook),
                                reinterpret_cast<std::uintptr_t*>(&IN_MouseEvent_Trampoline));
        LOG_INFO("IW4 hooks (64-bit game): mouse (CL_MouseEvent at {:X}, IN_MouseEvent at {:X})",
                 Addresses::CL_MouseEvent, Addresses::IN_MouseEvent);
        HookManager::CreateHook(Addresses::CL_PlayDemo_f, reinterpret_cast<std::uintptr_t>(CL_PlayDemo_f_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CL_PlayDemo_f_Trampoline));
        HookManager::CreateHook(Addresses::FS_Read, reinterpret_cast<std::uintptr_t>(FS_Read_Hook),
                                reinterpret_cast<std::uintptr_t*>(&FS_Read_Trampoline));
        LOG_INFO("IW4 hooks (64-bit game): demo file (CL_PlayDemo_f at {:X}, FS_Read at {:X}); the scene isn't "
                 "hooked yet",
                 Addresses::CL_PlayDemo_f, Addresses::FS_Read);
        return;
#else
        HookManager::CreateHook(Addresses::Com_TimeScaleMsec, reinterpret_cast<std::uintptr_t>(Com_TimeScaleMsec_Hook),
                                reinterpret_cast<std::uintptr_t*>(&Com_TimeScaleMsec_Trampoline));
        LOG_INFO("IW4 hooks: time (Com_TimeScaleMsec at {:X})", Addresses::Com_TimeScaleMsec);

        HookManager::CreateHook(Addresses::CG_CalcViewValues, reinterpret_cast<std::uintptr_t>(CG_CalcViewValues_Hook),
                                &CG_CalcViewValues_Trampoline);
        LOG_INFO("IW4 hooks: view (CG_CalcViewValues at {:X})", Addresses::CG_CalcViewValues);

        HookManager::CreateHook(Addresses::CL_MouseEvent, reinterpret_cast<std::uintptr_t>(CL_MouseEvent_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CL_MouseEvent_Trampoline));
        HookManager::CreateHook(Addresses::IN_MouseEvent, reinterpret_cast<std::uintptr_t>(IN_MouseEvent_Hook),
                                reinterpret_cast<std::uintptr_t*>(&IN_MouseEvent_Trampoline));
        LOG_INFO("IW4 hooks: mouse (CL_MouseEvent at {:X}, IN_MouseEvent at {:X})", Addresses::CL_MouseEvent,
                 Addresses::IN_MouseEvent);

        HookManager::CreateHook(Addresses::CL_PlayDemo_f, reinterpret_cast<std::uintptr_t>(CL_PlayDemo_f_Hook),
                                reinterpret_cast<std::uintptr_t*>(&CL_PlayDemo_f_Trampoline));
        HookManager::CreateHook(Addresses::FS_Read, reinterpret_cast<std::uintptr_t>(FS_Read_Hook),
                                reinterpret_cast<std::uintptr_t*>(&FS_Read_Trampoline));
        LOG_INFO("IW4 hooks: demo file (CL_PlayDemo_f at {:X}, FS_Read at {:X})", Addresses::CL_PlayDemo_f,
                 Addresses::FS_Read);

        Props::Initialize();
#endif
    }
}  // namespace IWXMVM::IW4::Hooks
