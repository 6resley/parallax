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
        };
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
        }
    }  // namespace

    ImTextureID Get(std::string_view kind, std::string_view id)
    {
        CheckDevice();
        auto& entry = entries[Key(kind, id)];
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

    void Release()
    {
        Forget();
    }
}  // namespace IWXMVM::UI::Thumbnails
