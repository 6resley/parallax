#pragma once

namespace IWXMVM::Components
{
    namespace Rewinding
    {
        bool CheckSkipForward();
        bool IsRewinding();
        void RewindBy(std::int32_t ticks);

        // For a game that takes a long skip forward a step a frame (GameInterface::GetDemoSkipStep): the demo goes on
        // by ticks from where it is, a step each frame, as the skip after a rewind does. One already under way gets
        // the new place to reach. False when the game takes skips whole, or the step would do it in one.
        bool SkipForwardBy(std::int32_t ticks);

        int FS_Seek(int offset, int origin);
        int FS_Read(void* buffer, int len);

        // Closes the demo file read for rewinding, which stays open after the game has left the demo until the next
        // one loads (and keeps the file from being replaced); on the thread that reads demos, once none plays
        void CloseDemoFile();

        void Initialize();
    } // namespace Rewinding
}  // namespace IWXMVM::Components