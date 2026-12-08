#pragma once
#include "body_slots_api.h"
#include "higgsinput.h"
#include "higgsphysics.h"
#include "higgstransactions.h"

namespace body_slots {
// Optional direct forwarding of negotiated HIGGS cooperation tables. A copy
// owns no client, registration, request or grant. Provider functions retain
// their original ownership, thread, validity and process-lifetime rules.
struct HiggsCooperationServices {
    std::uint32_t structSize, reserved;
    HIGGS_HandInterface hands;
    HIGGS_HandRoutingInterface routing;
    HIGGS_InputRoutesInterface routes;
    HIGGS_HeldReleaseInterface releases;
    HIGGS_AuthorizedDispatchInterface dispatch;
    HIGGS_InventoryEffectsInterface inventoryEffects;
    HIGGS_InventoryInterface inventory;
    HIGGS_TransactionsInterface transactions;
    HIGGS_HapticsInterface haptics; // Optional. Zero table when unavailable.
};
struct HiggsAdapterApi {
    std::uint32_t structSize, version;
    // Copy only when all required native cooperation services are ready. Retry
    // Unavailable at a Framework frame boundary. Never a stock substitute.
    Status (BS_CALL *CopyServices)(HiggsCooperationServices*);
};
constexpr std::uint32_t kHiggsAdapterApiVersion = 1;
using QueryHiggsAdapterInterface = const HiggsAdapterApi* (BS_CALL *)(std::uint32_t, std::uint32_t);
static_assert(sizeof(HiggsAdapterApi) == 16, "HiggsAdapterApi ABI changed (x64)");
static_assert(std::is_trivially_copyable_v<HiggsCooperationServices>);
}
// Export (cooperation build only): BodySlots_QueryHiggsAdapterInterface.
