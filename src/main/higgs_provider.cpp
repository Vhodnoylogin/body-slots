#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <SKSE/SKSE.h>
#include "higgs_provider.h"
#include "higgsinterface001.h"

namespace body_slots::game {
HiggsProvider HiggsProvider::Discover() {
    constexpr unsigned int kGetInterfaceMessage = 0xF9279A57;
    HiggsProvider provider;
    provider.module_ = GetModuleHandleW(L"higgs_vr.dll");
    if (!provider.module_) return provider;
    struct Request { void* (*getInterface)(unsigned int){}; } request;
    const auto* messaging = SKSE::GetMessagingInterface();
    if (messaging && messaging->Dispatch(kGetInterfaceMessage, &request, sizeof(request), "HIGGS") && request.getInterface)
        provider.phases_ = static_cast<HiggsPluginAPI::IHiggsInterface001*>(request.getInterface(1));
    return provider;
}

void HiggsProvider::AfterVrikAndHiggs(FrameCallback callback) const {
    if (phases_ && callback) phases_->AddPostVrikPostHiggsCallback(callback);
}
} // namespace body_slots::game
