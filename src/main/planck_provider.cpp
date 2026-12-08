#include "owned_region_sources.h"
#include "body_slots_planck_anchor.h"
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <array>

namespace body_slots::game {
namespace {
struct PlanckConnection {
    const PlanckSynergyAPI* api{};
    PlanckToken client{};
};
PlanckConnection planck;
Status ReadBody(const detail::OwnedRegionSource& target, RegionAnchorSnapshot& anchor) noexcept {
    // PLANCK copies while holding its own short-lived mutex. This data is
    // consumed after the copy returns; no provider object escapes this phase.
    static thread_local std::array<PlanckBodyPhysics, 256> bodies{};
    const auto& b = target.body;
    const PlanckBodyRef body{{b.worldEpoch, b.actorGeneration, b.actorHandle, 0}, b.bodyGeneration, b.bodyIndex, 0};
    const detail::PlanckAnchorScope scope{body, target.higgsEpoch, target.saveGeneration, target.openedAtNs};
    return detail::ReadPlanckAnchor(*planck.api, planck.client, scope, RE::bhkWorld::GetWorldScaleInverse(),
                                    bodies, anchor);
}
} // namespace
void ConnectPlanckProvider() noexcept {
    if (planck.client)
        return;
    constexpr unsigned int kGetInterfaceMessage = 0x92F38745;
    const auto* bus = SKSE::GetMessagingInterface();
    struct Request {
        void* (*getApi)(unsigned int){};
    } request;
    if (!bus || !bus->Dispatch(kGetInterfaceMessage, &request, sizeof(request), "PLANCK_SKSE") || !request.getApi)
        return;
    const auto* api = static_cast<const PlanckSynergyAPI*>(request.getApi(2));
    if (!api || !detail::SupportsPlanckAnchors(*api) || !api->RegisterClient || !api->ReleaseClient)
        return;
    const PlanckClientIdentity identity{sizeof(identity), 0, "BodySlots.RegionAnchors"};
    PlanckToken client{};
    if (api->RegisterClient(&identity, &client) != PLANCK_OK || !client)
        return;
    planck = {api, client};
    detail::SetOwnedPlanckReader(ReadBody);
}
} // namespace body_slots::game
