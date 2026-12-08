#include "higgs_cooperation_adapter.h"
#include "higgs_provider.h"
#include "body_slots_higgs_adapter_api.h"
#include <mutex>

namespace body_slots::game {
namespace {
std::mutex providerMutex;
HiggsProvider boundProvider;

template<class Query, class Table>
bool CopyTable(const HiggsProvider& provider, const char* name, std::uint32_t version, Table& output) noexcept {
    const auto query = provider.Find<Query>(name);
    Table table{};
    if (!query || query(version, sizeof(table), &table) != HIGGS_HAND_OK ||
        table.structSize != sizeof(table) || table.abiVersion != version) return false;
    output = table;
    return true;
}

Status BS_CALL CopyServices(HiggsCooperationServices* output) noexcept {
    if (!output || output->structSize != sizeof(*output) || output->reserved)
        return Status::InvalidArgument;
    HiggsCooperationServices services{};
    services.structSize = sizeof(services);
    *output = services;
    try {
        HiggsProvider provider;
        { std::lock_guard lock(providerMutex); provider = boundProvider; }
        if (!provider.HasFramePhase() ||
            !CopyTable<HIGGS_QueryHandInterfaceFn>(provider, "HIGGS_QueryHandInterface", HIGGS_HAND_ABI_VERSION, services.hands) ||
            !CopyTable<HIGGS_QueryHandRoutingInterfaceFn>(provider, "HIGGS_QueryHandRoutingInterface", HIGGS_HAND_ROUTING_ABI_VERSION, services.routing) ||
            !CopyTable<HIGGS_QueryInputRoutesInterfaceFn>(provider, "HIGGS_QueryInputRoutesInterface", 1, services.routes) ||
            !CopyTable<HIGGS_QueryHeldReleaseInterfaceFn>(provider, "HIGGS_QueryHeldReleaseInterface", HIGGS_HELD_RELEASE_ABI_VERSION, services.releases) ||
            !CopyTable<HIGGS_QueryAuthorizedDispatchInterfaceFn>(provider, "HIGGS_QueryAuthorizedDispatchInterface", 2, services.dispatch) ||
            !CopyTable<HIGGS_QueryInventoryEffectsInterfaceFn>(provider, "HIGGS_QueryInventoryEffectsInterface", HIGGS_INVENTORY_EFFECTS_ABI_VERSION, services.inventoryEffects) ||
            !CopyTable<HIGGS_QueryInventoryInterfaceFn>(provider, "HIGGS_QueryInventoryInterface", HIGGS_INVENTORY_VERSION, services.inventory) ||
            !CopyTable<HIGGS_QueryTransactionsInterfaceFn>(provider, "HIGGS_QueryTransactionsInterface", HIGGS_TRANSACTIONS_VERSION, services.transactions)) return Status::Unavailable;
        CopyTable<HIGGS_QueryHapticsInterfaceFn>(provider, "HIGGS_QueryHapticsInterface", 1, services.haptics);
        *output = services;
        return Status::Ok;
    } catch (...) { return Status::InternalError; }
}
}

void BindHiggsCooperationAdapter(const HiggsProvider& provider) noexcept {
    std::lock_guard lock(providerMutex);
    boundProvider = provider;
}
}

extern "C" __declspec(dllexport) const body_slots::HiggsAdapterApi* BS_CALL
BodySlots_QueryHiggsAdapterInterface(std::uint32_t version, std::uint32_t size) noexcept {
    static const body_slots::HiggsAdapterApi table{sizeof(table), body_slots::kHiggsAdapterApiVersion,
        &body_slots::game::CopyServices};
    return version == table.version && size == sizeof(table) ? &table : nullptr;
}
