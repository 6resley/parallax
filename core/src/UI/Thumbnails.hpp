#pragma once

// Pictures for the editor's libraries (characters, props, animations): taken from the game's own frame on this PC
// and kept as files under the mod's folder (thumbs/<kind>/<name>.jpg), never shipped with the editor.
namespace IWXMVM::UI::Thumbnails
{
    // the picture of something of a kind ("characters") by its id, loaded when first asked for; none while it has
    // no picture
    ImTextureID Get(std::string_view kind, std::string_view id);
    bool Has(std::string_view kind, std::string_view id);
    // whether there is a picture's file, without loading it
    bool Exists(std::string_view kind, std::string_view id);
    // where a kind's pictures are kept
    std::filesystem::path GetFolder(std::string_view kind);

    // Takes one from the game's frame as it is in the back buffer now (before the editor draws over it): the square
    // in its middle, scaled down. Called while the editor's frame is built. False when it couldn't be taken.
    bool Capture(std::string_view kind, std::string_view id);

    // A picture of several frames side by side (an animation's, showing its action): each call adds the game's frame
    // as it is now at its place in the strip, from frame 0 on; the last one (frames - 1) saves it. Shown a frame at a
    // time, by the part of the texture it is in. False when it couldn't be taken.
    // (part: how much of the frame's height the square taken is, about its middle: less leaves out the game's HUD at
    // the frame's edges while a demo plays)
    bool CaptureFrame(std::string_view kind, std::string_view id, int frame, int frames, float part = 1.0f);

    // What the game's frame looks like now, roughly: how bright each square of a grid over its middle square is (0 to
    // 255, SAMPLE_GRID squares a side, row by row from the top). For the picture jobs to tell whether what they show
    // is in sight, and lit. None when it couldn't be read.
    constexpr int SAMPLE_GRID = 16;
    using FrameSample = std::array<std::uint8_t, SAMPLE_GRID * SAMPLE_GRID>;
    std::optional<FrameSample> Sample(float part = 1.0f);

    // the pictures held as textures, let go (the device was made again; they load from their files when asked for)
    void Release();
}  // namespace IWXMVM::UI::Thumbnails
