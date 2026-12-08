#include "owned_region_sources.h"
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <array>
#include <thread>
#if defined(BODY_SLOTS_WITH_PPB_SOURCE)
#include "ppb_digest.h"
#include <cmath>
#endif

namespace body_slots::game {
#if defined(BODY_SLOTS_WITH_PLANCK_SOURCE)
void ConnectPlanckProvider() noexcept;
#endif
#if defined(BODY_SLOTS_WITH_PPB_SOURCE)
namespace {
PPBAPI::IPpbObservationInterface2* ppb{};
std::thread::id mainThread;
Status ReadDigest(const PpbRegionQuery& query, PpbRegionEvidence& output) noexcept {
    if (std::this_thread::get_id() != mainThread)
        return Status::Unavailable;
    std::array<PPBAPI::PpbTouchContact, 64> contacts{};
    PPBAPI::PpbTouchFrame frame{};
    if (!ppb->CopyTouchFrame(false, contacts.data(), static_cast<int>(contacts.size()), &frame) || !frame.epoch ||
        !frame.sequence || frame.copied > contacts.size() || frame.copied > frame.available)
        return Status::Unavailable;
    return detail::SelectPpbDigest(query, frame, contacts, output);
}
void ConnectPpb() noexcept {
    if (ppb)
        return;
    const auto* bus = SKSE::GetMessagingInterface();
    PPBAPI::PpbMessage request{};
    if (!bus || !bus->Dispatch(request.kGetObservationInterface, &request, sizeof(request), "PPB") ||
        !request.GetApiFunction)
        return;
    auto* api = static_cast<PPBAPI::IPpbObservationInterface2*>(request.GetApiFunction(2));
    if (!api || !(api->GetCapabilities() & PPBAPI::kObservationGroupedFrames))
        return;
    mainThread = std::this_thread::get_id();
    ppb = api;
    detail::SetPpbDigestReader(ReadDigest);
}
} // namespace
#endif
void ConnectRegionProviders() noexcept {
#if defined(BODY_SLOTS_WITH_PLANCK_SOURCE)
    ConnectPlanckProvider();
#endif
#if defined(BODY_SLOTS_WITH_PPB_SOURCE)
    ConnectPpb();
#endif
}
} // namespace body_slots::game
