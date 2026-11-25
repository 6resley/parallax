#include "StdInclude.hpp"
#include "Thumbnails.hpp"

#include "D3D9.hpp"
#include "Renderer.hpp"
#include "UI/UIManager.hpp"
#include "Utilities/PathUtils.hpp"

namespace IWXMVM::UI::Thumbnails
{
    namespace
    {
        constexpr UINT SIZE = 256;

        struct Entry
        {
            ImTextureID texture = nullptr;
            bool missing = false;  // looked for, and there is no file
            int used = 0;          // the UI's frame it was last asked for in
        };
        // how many are kept as textures at most before those not shown lately are let go (a strip of an animation is
        // a megabyte, and the game has a 32-bit address space)
        constexpr std::size_t MAX_LOADED = 160;
        constexpr int UNUSED_FRAMES = 90;
        int sweptIn = 0;
        std::map<std::string, Entry> entries;
        // the UI's start the textures were made in (a device made again takes its textures with it)
        std::uint32_t madeIn = 0;
        // Textures replaced by a new picture, with the UI's frame they were replaced in: the frame being built may
        // already draw them (a library's tile), so they are let go in a later one. (Let go at once, the game ended in
        // the renderer as the frame was drawn.)
        std::vector<std::pair<int, ImTextureID>> retired;

        std::string Key(std::string_view kind, std::string_view id)
        {
            return std::format("{}/{}", kind, id);
        }

        // (ids are asset names: letters, digits, underscores; anything else can't be in a file's name)
        std::filesystem::path GetPath(std::string_view kind, std::string_view id)
        {
            std::string name(id);
            for (auto& c : name)
                if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-')
                    c = '_';
            return PathUtils::GetModPath() / "thumbs" / kind / (name + ".jpg");
        }

        void Forget()
        {
            for (auto& [key, entry] : entries)
                if (entry.texture)
                    Renderer::ReleaseTexture(entry.texture);
            entries.clear();
            for (auto& each : retired)
                Renderer::ReleaseTexture(each.second);
            retired.clear();
        }

        // textures of an earlier device are gone with it: not released, only forgotten
        void CheckDevice()
        {
            const auto now = UIManager::Get().GetInitializeCount();
            if (now != madeIn)
            {
                entries.clear();
                retired.clear();
                madeIn = now;
            }
            const auto frame = ImGui::GetFrameCount();
            std::erase_if(retired, [&](const auto& each) {
                if (each.first + 1 >= frame)
                    return false;
                Renderer::ReleaseTexture(each.second);
                return true;
            });
            // once a frame: with many loaded, those no library has shown for a while are let go (they load again
            // from their files when shown)
            if (sweptIn != frame)
            {
                sweptIn = frame;
                const auto loaded = static_cast<std::size_t>(
                    std::ranges::count_if(entries, [](const auto& each) { return each.second.texture != nullptr; }));
                if (loaded > MAX_LOADED)
                    for (auto& [key, entry] : entries)
                        if (entry.texture && entry.used + UNUSED_FRAMES < frame)
                        {
                            retired.emplace_back(frame, entry.texture);
                            entry.texture = nullptr;
                        }
            }
        }
    }  // namespace

    ImTextureID Get(std::string_view kind, std::string_view id)
    {
        CheckDevice();
        auto& entry = entries[Key(kind, id)];
        entry.used = ImGui::GetFrameCount();
        if (entry.texture || entry.missing)
            return entry.texture;
        std::ifstream file(GetPath(kind, id), std::ios::binary);
        if (!file)
        {
            entry.missing = true;
            return nullptr;
        }
        const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        try
        {
            ImVec2 dimensions;
            entry.texture = Renderer::CreateTextureFromMemory(reinterpret_cast<const std::uint8_t*>(data.data()),
                                                              static_cast<std::uint32_t>(data.size()), dimensions);
        }
        catch (const std::exception&)
        {
            entry.missing = true;
        }
        return entry.texture;
    }

    bool Has(std::string_view kind, std::string_view id)
    {
        return Get(kind, id) != nullptr;
    }

    bool Exists(std::string_view kind, std::string_view id)
    {
        std::error_code error;
        return std::filesystem::exists(GetPath(kind, id), error);
    }

    std::filesystem::path GetFolder(std::string_view kind)
    {
        return PathUtils::GetModPath() / "thumbs" / kind;
    }

    namespace
    {
        // the strip being put together (CaptureFrame), and what it is of
        IDirect3DSurface9* strip = nullptr;
        std::string stripKey;
        int stripFrames = 0;

        void DropStrip()
        {
            if (strip)
                strip->Release();
            strip = nullptr;
            stripKey.clear();
        }
    }  // namespace

    bool CaptureFrame(std::string_view kind, std::string_view id, int frame, int frames, float part)
    {
        if (Renderer::GetApi() != Types::GraphicsApi::D3D9 || frame < 0 || frame >= frames)
            return false;
        auto* device = D3D9::GetDevice();
        if (!device)
            return false;
        IDirect3DSurface9* backBuffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
            return false;
        D3DSURFACE_DESC description{};
        backBuffer->GetDesc(&description);
        const auto side = static_cast<LONG>(static_cast<float>(std::min(description.Width, description.Height)) *
                                            std::clamp(part, 0.1f, 1.0f));
        const auto left = (static_cast<LONG>(description.Width) - side) / 2;
        const auto top = (static_cast<LONG>(description.Height) - side) / 2;
        const RECT source{left, top, left + side, top + side};

        const auto key = Key(kind, id);
        if (frame == 0 || stripKey != key || stripFrames != frames)
        {
            DropStrip();
            if (frame == 0 && SUCCEEDED(device->CreateRenderTarget(SIZE * frames, SIZE, description.Format,
                                                                   D3DMULTISAMPLE_NONE, 0, FALSE, &strip, nullptr)))
            {
                stripKey = key;
                stripFrames = frames;
            }
        }
        bool done = false;
        if (strip)
        {
            const auto at = static_cast<LONG>(SIZE) * frame;
            const RECT target{at, 0, at + static_cast<LONG>(SIZE), static_cast<LONG>(SIZE)};
            done = SUCCEEDED(device->StretchRect(backBuffer, &source, strip, &target, D3DTEXF_LINEAR));
            if (done && frame + 1 == frames)
            {
                const auto path = GetPath(kind, id);
                std::error_code error;
                std::filesystem::create_directories(path.parent_path(), error);
                done = SUCCEEDED(D3DXSaveSurfaceToFileW(path.wstring().c_str(), D3DXIFF_JPG, strip, nullptr, nullptr));
                if (done)
                {
                    CheckDevice();
                    auto& entry = entries[key];
                    if (entry.texture)
                        retired.emplace_back(ImGui::GetFrameCount(), entry.texture);
                    entry = {};
                }
            }
            if (!done || frame + 1 == frames)
                DropStrip();
        }
        backBuffer->Release();
        return done;
    }

    bool Capture(std::string_view kind, std::string_view id)
    {
        if (Renderer::GetApi() != Types::GraphicsApi::D3D9)
            return false;
        auto* device = D3D9::GetDevice();
        if (!device)
            return false;
        IDirect3DSurface9* backBuffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
            return false;
        D3DSURFACE_DESC description{};
        backBuffer->GetDesc(&description);
        // the square in the frame's middle, as tall as the frame
        const auto side = static_cast<LONG>(std::min(description.Width, description.Height));
        const auto left = (static_cast<LONG>(description.Width) - side) / 2;
        const auto top = (static_cast<LONG>(description.Height) - side) / 2;
        const RECT source{left, top, left + side, top + side};

        bool taken = false;
        IDirect3DSurface9* scaled = nullptr;
        if (SUCCEEDED(device->CreateRenderTarget(SIZE, SIZE, description.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &scaled,
                                                 nullptr)))
        {
            if (SUCCEEDED(device->StretchRect(backBuffer, &source, scaled, nullptr, D3DTEXF_LINEAR)))
            {
                const auto path = GetPath(kind, id);
                std::error_code error;
                std::filesystem::create_directories(path.parent_path(), error);
                taken = SUCCEEDED(D3DXSaveSurfaceToFileW(path.wstring().c_str(), D3DXIFF_JPG, scaled, nullptr, nullptr));
            }
            scaled->Release();
        }
        backBuffer->Release();

        if (taken)
        {
            // (the one shown until now, if any, is read again from its file)
            CheckDevice();
            auto& entry = entries[Key(kind, id)];
            if (entry.texture)
                retired.emplace_back(ImGui::GetFrameCount(), entry.texture);
            entry = {};
        }
        return taken;
    }

    std::optional<FrameSample> Sample(float part)
    {
        if (Renderer::GetApi() != Types::GraphicsApi::D3D9)
            return std::nullopt;
        auto* device = D3D9::GetDevice();
        if (!device)
            return std::nullopt;
        IDirect3DSurface9* backBuffer = nullptr;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)))
            return std::nullopt;
        D3DSURFACE_DESC description{};
        backBuffer->GetDesc(&description);
        std::optional<FrameSample> sample;
        // (four bytes a pixel, blue first: what the game's frame is)
        if (description.Format == D3DFMT_X8R8G8B8 || description.Format == D3DFMT_A8R8G8B8)
        {
            const auto side = static_cast<LONG>(static_cast<float>(std::min(description.Width, description.Height)) *
                                                std::clamp(part, 0.1f, 1.0f));
            const auto left = (static_cast<LONG>(description.Width) - side) / 2;
            const auto top = (static_cast<LONG>(description.Height) - side) / 2;
            const RECT source{left, top, left + side, top + side};
            // scaled down on the graphics card, read back small, and averaged a square of the grid at a time
            constexpr UINT SMALL = 64, CELL = SMALL / SAMPLE_GRID;
            IDirect3DSurface9* scaled = nullptr;
            IDirect3DSurface9* read = nullptr;
            if (SUCCEEDED(device->CreateRenderTarget(SMALL, SMALL, description.Format, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                     &scaled, nullptr)) &&
                SUCCEEDED(device->CreateOffscreenPlainSurface(SMALL, SMALL, description.Format, D3DPOOL_SYSTEMMEM, &read,
                                                              nullptr)) &&
                SUCCEEDED(device->StretchRect(backBuffer, &source, scaled, nullptr, D3DTEXF_LINEAR)) &&
                SUCCEEDED(device->GetRenderTargetData(scaled, read)))
            {
                D3DLOCKED_RECT locked{};
                if (SUCCEEDED(read->LockRect(&locked, nullptr, D3DLOCK_READONLY)))
                {
                    sample.emplace();
                    for (UINT row = 0; row < SAMPLE_GRID; ++row)
                        for (UINT column = 0; column < SAMPLE_GRID; ++column)
                        {
                            std::uint32_t sum = 0;
                            for (UINT y = 0; y < CELL; ++y)
                            {
                                const auto* line = static_cast<const std::uint8_t*>(locked.pBits) +
                                                   static_cast<std::size_t>(locked.Pitch) * (row * CELL + y);
                                for (UINT x = 0; x < CELL; ++x)
                                {
                                    const auto* pixel = line + (column * CELL + x) * 4;
                                    sum += (pixel[2] * 77u + pixel[1] * 151u + pixel[0] * 28u) >> 8;
                                }
                            }
                            (*sample)[row * SAMPLE_GRID + column] = static_cast<std::uint8_t>(sum / (CELL * CELL));
                        }
                    read->UnlockRect();
                }
            }
            if (read)
                read->Release();
            if (scaled)
                scaled->Release();
        }
        backBuffer->Release();
        return sample;
    }

    void Release()
    {
        DropStrip();
        Forget();
    }
}  // namespace IWXMVM::UI::Thumbnails
