#include "StdInclude.hpp"
#include "SeekPicture.hpp"

#include "D3D9.hpp"
#include "Components/Rewinding.hpp"

#include "Demo.hpp"

namespace IWXMVM::IW4::SeekPicture
{
    namespace
    {
        // the editor's thread only
        IDirect3DTexture9* picture = nullptr;
        bool wasSeeking = false;
        std::uint64_t seekStarted = 0;
        std::uint32_t seekFrames = 0;

        template <typename T> void SafeRelease(T*& object)
        {
            if (object)
                object->Release();
            object = nullptr;
        }

        // The back buffer as it is now (the game's frame, before the editor is drawn over it), in a texture the
        // device keeps through a reset (D3DPOOL_MANAGED). It lives only while a seek is under way.
        IDirect3DTexture9* TakePicture()
        {
            const auto device = D3D9::GetDevice();
            if (!device)
                return nullptr;

            IDirect3DSurface9* backBuffer = nullptr;
            IDirect3DSurface9* target = nullptr;
            IDirect3DSurface9* memory = nullptr;
            IDirect3DTexture9* texture = nullptr;
            const char* failed = nullptr;
            D3DSURFACE_DESC description{};

            do
            {
                if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) ||
                    FAILED(backBuffer->GetDesc(&description)))
                {
                    failed = "getting the back buffer";
                    break;
                }
                if (description.Format != D3DFMT_X8R8G8B8 && description.Format != D3DFMT_A8R8G8B8)
                {
                    failed = "the back buffer's format (not 32-bit RGB)";
                    break;
                }
                // (the back buffer may be multisampled: copied to a plain target first, which can be read back)
                if (FAILED(device->CreateRenderTarget(description.Width, description.Height, description.Format,
                                                      D3DMULTISAMPLE_NONE, 0, FALSE, &target, nullptr)) ||
                    FAILED(device->StretchRect(backBuffer, nullptr, target, nullptr, D3DTEXF_NONE)))
                {
                    failed = "copying the back buffer";
                    break;
                }
                if (FAILED(device->CreateOffscreenPlainSurface(description.Width, description.Height,
                                                               description.Format, D3DPOOL_SYSTEMMEM, &memory,
                                                               nullptr)) ||
                    FAILED(device->GetRenderTargetData(target, memory)))
                {
                    failed = "reading the copy back";
                    break;
                }
                if (FAILED(device->CreateTexture(description.Width, description.Height, 1, 0, D3DFMT_X8R8G8B8,
                                                 D3DPOOL_MANAGED, &texture, nullptr)))
                {
                    failed = "creating the texture";
                    break;
                }

                D3DLOCKED_RECT from{};
                D3DLOCKED_RECT to{};
                if (FAILED(memory->LockRect(&from, nullptr, D3DLOCK_READONLY)))
                {
                    failed = "locking the copy";
                    break;
                }
                if (FAILED(texture->LockRect(0, &to, nullptr, 0)))
                {
                    memory->UnlockRect();
                    failed = "locking the texture";
                    break;
                }
                const auto rowBytes = static_cast<std::size_t>(description.Width) * 4;
                for (UINT row = 0; row < description.Height; ++row)
                {
                    std::memcpy(static_cast<std::uint8_t*>(to.pBits) + static_cast<std::size_t>(row) * to.Pitch,
                                static_cast<const std::uint8_t*>(from.pBits) + static_cast<std::size_t>(row) * from.Pitch,
                                rowBytes);
                }
                texture->UnlockRect(0);
                memory->UnlockRect();
            } while (false);

            SafeRelease(memory);
            SafeRelease(target);
            SafeRelease(backBuffer);

            if (failed)
            {
                SafeRelease(texture);
                static bool told = false;
                if (!std::exchange(told, true))
                    LOG_WARN("IW4 seek: the picture can't be held while the demo seeks ({} failed): the demo will be "
                             "seen racing to its place instead",
                             failed);
                return nullptr;
            }

            static bool told = false;
            if (!std::exchange(told, true))
                LOG_INFO("IW4 seek: holding the picture while the demo seeks ({}x{}, format {})", description.Width,
                         description.Height, static_cast<int>(description.Format));
            return texture;
        }
    }  // namespace

    void Release()
    {
        SafeRelease(picture);
        wasSeeking = false;
    }

    void OnEditorFrame()
    {
        // (a rewind asked for and not carried out yet counts: this is the frame it was asked in, whose picture is
        // still the place the demo was at)
        const bool seeking = Demo::IsActive() && Components::Rewinding::IsRewinding();
        if (!seeking)
        {
            if (wasSeeking)
            {
                LOG_DEBUG("IW4 seek: there after {} ms and {} frames{}", GetTickCount64() - seekStarted, seekFrames,
                          picture ? "" : " (no picture held)");
                Release();
            }
            return;
        }

        if (!wasSeeking)
        {
            wasSeeking = true;
            seekStarted = GetTickCount64();
            seekFrames = 0;
            SafeRelease(picture);
            picture = TakePicture();
            // (this frame's own picture is what was taken: nothing to cover yet)
            return;
        }

        ++seekFrames;
        if (!picture)
            return;

        // under every window of the editor and over the game's frame; the texture has no alpha, so it covers it
        ImGui::GetBackgroundDrawList()->AddImage(reinterpret_cast<ImTextureID>(picture), ImVec2(0.0f, 0.0f),
                                                ImGui::GetIO().DisplaySize);
    }
}  // namespace IWXMVM::IW4::SeekPicture
