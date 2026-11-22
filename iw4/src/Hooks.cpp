#include "StdInclude.hpp"
#include "Hooks.hpp"

#include "Mod.hpp"
#include "Components/CameraManager.hpp"
#include "Components/Playback.hpp"
#include "Utilities/HookManager.hpp"
#include "Utilities/MathUtils.hpp"

#include "Addresses.hpp"
#include "Demo.hpp"
#include "Functions.hpp"
#include "Structures.hpp"

namespace IWXMVM::IW4::Hooks
{
    namespace RawMouse
    {
        void OnMainThreadFrame();
    }

    // ---- time ------------------------------------------------------------------------------------------------------

    // The frame's milliseconds, after the game's own timescale. What it returns is what the server and the client
    // move on by, so 0 holds a demo still (pause) and core's pattern of 0s and 1s plays it slower than a millisecond a
    // frame (see Components::Playback::CalculatePlaybackDelta).
    typedef std::int32_t(__cdecl* Com_TimeScaleMsec_t)(std::int32_t msec);
    Com_TimeScaleMsec_t Com_TimeScaleMsec_Trampoline = nullptr;

    std::int32_t __cdecl Com_TimeScaleMsec_Hook(std::int32_t msec)
    {
        // the game's main thread, once a frame
        Demo::OnMainThreadFrame();
        RawMouse::OnMainThreadFrame();

        msec = Com_TimeScaleMsec_Trampoline(msec);

        // only a demo's time is the editor's: a match is left to the game
        if (!Demo::IsActive())
            return msec;

        static std::optional<bool> wasPaused;
        if (const bool paused = Components::Playback::IsPaused(); wasPaused != paused)
        {
            LOG_DEBUG("IW4 time: the demo is {}", paused ? "paused" : "playing");
            wasPaused = paused;
        }

        return Components::Playback::CalculatePlaybackDelta(msec);
    }

    // ---- view ------------------------------------------------------------------------------------------------------

    // what the last frame's view was, logged when the camera changes hands
    std::atomic<bool> viewOverridden = false;

    // Right after the game has built the frame's view. Everything that draws the frame reads the view from cg.refdef
    // after this (the effects' camera, the sound's listener, what the renderer is given), so the editor's camera is
    // written here, and the game's own view is read here for the cameras that follow the game.
    void __cdecl AfterCalcViewValues()
    {
        if (!Demo::IsActive())
        {
            viewOverridden = false;
            return;
        }

        auto& camera = Components::CameraManager::Get().GetActiveCamera();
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

        const auto position = camera->GetPosition();
        const auto rotation = camera->GetRotation();
        const auto fov = std::clamp(camera->GetFov(), 1.0f, 179.0f);

        view.org[0] = position[0];
        view.org[1] = position[1];
        view.org[2] = position[2];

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
        for (int i = 0; i < 100 && RawMouse::isTaken; ++i)
            Sleep(10);
        if (RawMouse::isTaken)
            LOG_ERROR("IW4 mouse: the game's thread didn't take its raw mouse input back in time");
    }

    // ---- install ---------------------------------------------------------------------------------------------------

    void Install()
    {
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
    }
}  // namespace IWXMVM::IW4::Hooks
