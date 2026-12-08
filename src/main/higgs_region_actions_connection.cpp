// Optional runtime discovery only. HIGGS supplies the safe update boundary and
// input authority; no VRIK slot implementation or controller hooks are imported.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "higgs_provider.h"
#include "region_actions.h"
#include <mutex>

namespace body_slots::game {
namespace {
void OnRegionActionsFrame() noexcept { detail::TickRegionActions(); }
detail::DwellProvider DiscoverDwell(const HiggsProvider& higgs,const HIGGS_AuthorizedDispatchInterface& dispatch) {
    detail::DwellProvider provider{};
    const auto proposals=higgs.Find<HIGGS_QueryHandUseProposalsInterfaceFn>("HIGGS_QueryHandUseProposalsInterface");
    const auto uses=higgs.Find<HIGGS_QueryHandUseInterfaceFn>("HIGGS_QueryHandUseInterface");
    const auto context=higgs.Find<HIGGS_QueryInputContextInterfaceFn>("HIGGS_QueryInputContextInterface");
    if(proposals && uses && context &&
        proposals(2,sizeof(provider.proposals),&provider.proposals.proposals)==HIGGS_HAND_OK &&
        uses(1,sizeof(provider.uses),&provider.uses)==HIGGS_HAND_OK &&
        context(HIGGS_INPUT_CONTEXT_ABI_VERSION,sizeof(provider.contexts),&provider.contexts)==HIGGS_HAND_OK)
        provider.dispatch=dispatch;
    return provider;
}
}
void ConnectHiggsRegionActions(const HiggsProvider& higgs) noexcept {
    try {
        if (!higgs.HasFramePhase()) return;
        static std::mutex connectionMutex;
        static bool connected = false;
        std::lock_guard lock(connectionMutex);
        if (connected) return;
        const auto queryHands = higgs.Find<HIGGS_QueryHandInterfaceFn>("HIGGS_QueryHandInterface");
        const auto queryRouting = higgs.Find<HIGGS_QueryHandRoutingInterfaceFn>("HIGGS_QueryHandRoutingInterface");
        const auto queryDispatch = higgs.Find<HIGGS_QueryAuthorizedDispatchInterfaceFn>("HIGGS_QueryAuthorizedDispatchInterface");
        HIGGS_HandInterface hands{};
        HIGGS_HandRoutingInterface routing{};
        HIGGS_AuthorizedDispatchInterface dispatch{};
        if (!queryHands || !queryRouting || !queryDispatch ||
            queryHands(HIGGS_HAND_ABI_VERSION, sizeof(hands), &hands) != HIGGS_HAND_OK ||
            queryRouting(HIGGS_HAND_ROUTING_ABI_VERSION, sizeof(routing), &routing) != HIGGS_HAND_OK ||
            queryDispatch(HIGGS_AUTHORIZED_DISPATCH_ABI_VERSION, sizeof(dispatch), &dispatch) != HIGGS_HAND_OK) return;
        HIGGS_InputRoutesInterface routes{};
        const auto queryRoutes = higgs.Find<HIGGS_QueryInputRoutesInterfaceFn>("HIGGS_QueryInputRoutesInterface");
        const bool hasRoutes = queryRoutes && queryRoutes(1, sizeof(routes), &routes) == HIGGS_HAND_OK;
        const auto dwell=DiscoverDwell(higgs,dispatch);
        if (detail::ConnectRegionActions(hands, routing, dispatch, hasRoutes ? &routes : nullptr,&dwell) != Status::Ok) return;
        higgs.AfterVrikAndHiggs(&OnRegionActionsFrame);
        connected = true;
    } catch (...) {}
}
void ResetHiggsRegionActions() noexcept { detail::ResetRegionActions(); }
} // namespace body_slots::game
