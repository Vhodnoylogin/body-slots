#pragma once
#include <Windows.h>

namespace HiggsPluginAPI { struct IHiggsInterface001; }

namespace body_slots::game {
class HiggsProvider final {
public:
    using FrameCallback = void (*)();

    // Discover after SKSE PostLoad. The provider keeps ownership of its tables.
    static HiggsProvider Discover();
    bool HasFramePhase() const noexcept { return phases_ != nullptr; }
    HiggsPluginAPI::IHiggsInterface001* PublicInterface() const noexcept { return phases_; }
    void AfterVrikAndHiggs(FrameCallback callback) const;

    template<class Query>
    Query Find(const char* name) const noexcept {
        return module_ ? reinterpret_cast<Query>(GetProcAddress(module_, name)) : nullptr;
    }

private:
    HMODULE module_{};
    HiggsPluginAPI::IHiggsInterface001* phases_{};
};
} // namespace body_slots::game
