#pragma once

// Pictures for the editor's libraries (characters, props, animations): taken from the game's own frame on this PC
// and kept as files under the mod's folder (thumbs/<kind>/<name>.jpg), never shipped with the editor.
namespace IWXMVM::UI::Thumbnails
{
    // the picture of something of a kind ("characters") by its id, loaded when first asked for; none while it has
    // no picture
    ImTextureID Get(std::string_view kind, std::string_view id);
    bool Has(std::string_view kind, std::string_view id);

    // Takes one from the game's frame as it is in the back buffer now (before the editor draws over it): the square
    // in its middle, scaled down. Called while the editor's frame is built. False when it couldn't be taken.
    bool Capture(std::string_view kind, std::string_view id);

    // the pictures held as textures, let go (the device was made again; they load from their files when asked for)
    void Release();
}  // namespace IWXMVM::UI::Thumbnails
