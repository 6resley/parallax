#include "StdInclude.hpp"
#include "Props.hpp"

// The 64-bit game (IW4x r5444) has none of the scene yet: Props.cpp (props, actors, effects) is built for the 32-bit
// game's addresses and structures alone, and is left out of the 64-bit build until they are found there
// (Addresses::Ported::Scene). This stands in for it, doing nothing.

#ifdef _WIN64
namespace IWXMVM::IW4::Props
{
    void Initialize()
    {
    }

    void OnView()
    {
    }

    void OnMainThreadFrame(bool)
    {
    }

    void RequestPack(const std::string& name)
    {
        LOG_WARN("IW4 packs: \"{}\" isn't loaded: the scene isn't there for the 64-bit game yet", name);
    }

    void RequestUnload()
    {
    }

    bool IsReleased()
    {
        return true;
    }
}  // namespace IWXMVM::IW4::Props
#endif
