#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include "game_adapter.h"
#include "body_slots_game_api.h"
#include "runtime.h"
#include "manipulation.h"
#include "main/higgs_provider.h"
#include "main/vrik_player_source.h"
#include "main/interaction_regions.h"
#include "main/standalone_region_scope.h"
#include "main/equipment_history.h"
#if defined(BODY_SLOTS_STOCK_HIGGS)
#include "main/higgs_stock_grab.h"
#else
#include "interaction_validation.h"
#include "drag_authority.h"
#include "content_policy.h"
#include "higgshandapi.h"
#include "higgsinput.h"
#include "higgstransactions.h"
#include "main/higgs_cooperation_adapter.h"
#include "main/higgs_native_regions.h"
#endif
#include "instances.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace body_slots::game {
const Api* RegistryApi() noexcept;
#if !defined(BODY_SLOTS_STOCK_HIGGS)
void ConnectHiggsRegionActions(const HiggsProvider&) noexcept;
void ResetHiggsRegionActions() noexcept;
void ConnectRegionProviders() noexcept;
#endif
namespace {
using Clock = std::chrono::steady_clock;
std::uint64_t Now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }
#if !defined(BODY_SLOTS_STOCK_HIGGS)
struct CachedInput {
    std::uint64_t epoch{}, frame{}, observation{}, sampledAt{}, inputContext{},equipmentObservation{};
    std::array<std::uint32_t, 2> categories{};
    std::array<std::uint64_t, 2> samples{};
};
struct Candidate {
    HIGGS_HandRequestId request{}; ActionOffer offer{}; std::uint64_t createdAt{};
    HIGGS_HandSnapshot observation{}; std::uint32_t resources{};
};
#endif
struct Visual {
    std::uint64_t instance{}, revision{}, content{}, body{};
    RE::NiPointer<RE::NiNode> parent, wrapper;
    bool previewFailed{};
};
struct AnchorIdentity { std::uint64_t instance{}, generation{}; RE::NiPointer<RE::NiAVObject> node; std::uint64_t equipmentObservation{}; };
struct SpatialFrame {
    std::array<RuntimeRecord, kMaxInstances> records{};
    std::array<detail::AnchorSample, kMaxInstances> anchors{};
    RuntimeView view{sizeof(RuntimeView), kRuntimeApiVersion};
    detail::RuntimeFrame frame{};
    RuntimeTransform handWorld[2]{};
    std::uint64_t sampledAt{}, equipmentObservation{};
};
#if !defined(BODY_SLOTS_STOCK_HIGGS)
struct DragCandidate {
    HIGGS_HandRequestId request{};
    std::uint64_t editingRevision{},instance{},createdAt{};
    HIGGS_HandInput input{};
};
#endif
class Adapter final {
public:
    void Initialize(const void* skse) {
        SKSE::Init(static_cast<const SKSE::LoadInterface*>(skse));
    }
    void Connect();
#if defined(BODY_SLOTS_STOCK_HIGGS)
    void OnStockDataLoaded() {
        InitializeHiggsStockControls();
        std::lock_guard lock(mutex_);
        standaloneScope_.EnableInitialScene(detail::CurrentSaveGeneration());
    }
#endif
    void Reset() {
        std::lock_guard lock(mutex_);
        standaloneObservation_ = {};
#if defined(BODY_SLOTS_STOCK_HIGGS)
        InvalidateHiggsStockGrabFrame();
#else
        resetRequested_ = true;
        cache_ = {};
#endif
        standaloneScope_.BeforeReset(detail::CurrentSaveGeneration());
        if (standaloneConnected_) detail::InvalidateInteractionRegions();
    }
    void SetWorldPlayable(bool playable) {
        std::lock_guard lock(mutex_);
        standaloneObservation_ = {};
#if defined(BODY_SLOTS_STOCK_HIGGS)
        InvalidateHiggsStockGrabFrame();
#endif
        standaloneScope_.LoadFinished(playable, detail::CurrentSaveGeneration());
        if (standaloneConnected_) detail::InvalidateInteractionRegions();
    }
    Status CopyIntegration(GameIntegration* out) {
        if (!out || out->structSize != sizeof(*out)) return Status::InvalidArgument;
#if defined(BODY_SLOTS_STOCK_HIGGS)
        *out = {sizeof(*out), kGameApiVersion, 0, 0, 0, 0, 0, 0};
#else
        std::lock_guard lock(mutex_);
        *out = {sizeof(*out), kGameApiVersion, connected_ ? 1u : 0u, 0, recognizerLabel_, cache_.epoch, cache_.frame,
                connected_ ? bodyGeneration_.load() : 0};
#endif
        return Status::Ok;
    }
    Status CopyFrameObservation(GameFrameObservation* out) {
        if(!out||out->structSize!=sizeof(*out)||out->reserved)return Status::InvalidArgument;
        std::lock_guard lock(mutex_);
#if !defined(BODY_SLOTS_STOCK_HIGGS)
        if (connected_ && cache_.epoch && cache_.frame && cache_.sampledAt) {
            *out = {sizeof(*out), 0, cache_.epoch, cache_.frame, cache_.sampledAt, Now()};
            return Status::Ok;
        }
#endif
        if (!standaloneObservation_.epoch) return Status::Unavailable;
        *out = standaloneObservation_;
        out->copiedAtNs = Now();
        return Status::Ok;
    }
    Status CopyInputServices(std::uint64_t* out) {
        if(!out)return Status::InvalidArgument;
#if defined(BODY_SLOTS_STOCK_HIGGS)
        *out = 0;
#else
        std::lock_guard lock(mutex_);
        *out=connected_?((releaseRecognizer_?kGameHeldReleaseInput:0)|
            (inventoryEffects_.CopyForAction?kGameInventoryEffectEvidence:0)):0;
#endif
        return Status::Ok;
    }
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    Status ValidateCommit(const ContentCommit&, const ActionRequest&) noexcept;
    Status ValidateSource(const RuntimeRecord&);
#endif
private:
    static void OnStandaloneFrame() noexcept;
    void TickStandalone();
    void ClearSpatialState();
    void ClearVisuals();
    void Present(const RuntimeRecord&, RE::NiNode*);
    void PresentFrame(SpatialFrame&, RE::NiAVObject*);
    bool SampleSpatialFrame(SpatialFrame&, RE::PlayerCharacter*, RE::NiAVObject*,
                            std::uint64_t epoch, const std::array<bool, 2>& observedHands);
    RE::NiAVObject* ResolveAnchor(const RuntimeRecord&, RE::PlayerCharacter*, RE::NiAVObject*);
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    void Tick();
    void Input(const HIGGS_HandInput&);
    bool ObserveResult(const detail::PendingHandAction&,const HIGGS_ActionResult&) noexcept;
    static void OnFrame() noexcept;
    static void HIGGS_HAND_CALL OnInput(const HIGGS_HandInput*, void*) noexcept;
    static void HIGGS_HAND_CALL OnInputContext(const HIGGS_InputContextState*,const HIGGS_InputContextState* current,void* context) noexcept {
        if(!current||!context)return;
        auto& stamp=static_cast<Adapter*>(context)->inputContext_;
        auto previous=stamp.load(std::memory_order_acquire);
        while(previous<current->generation&&!stamp.compare_exchange_weak(previous,current->generation,std::memory_order_acq_rel,std::memory_order_acquire)){}
    }
    static void HIGGS_HAND_CALL OnDragSelected(const HIGGS_ActionRequest* request,void* context) noexcept {
        if(!request || !context || request->structSize!=sizeof(*request))return;
        auto& adapter=*static_cast<Adapter*>(context);
        std::lock_guard lock(adapter.mutex_);
        if(request->requestId==adapter.dragCandidate_.request && request->owner==adapter.client_ &&
           request->executor==adapter.dragExecutor_)adapter.dragAuthority_=*request;
    }
    void FinishCandidates(const HIGGS_HandSnapshot&);
    void SynchronizeActions();
    bool OfferDrag(const HIGGS_HandInput&);
    void UpdateDrag(const HIGGS_HandSnapshot&,const detail::RuntimeFrame&,const RuntimeTransform handWorld[2],const RuntimeView&);
    void CancelDrag();
    void UpdatePolicies(const HIGGS_HandSnapshot&);
    void ConnectReleaseInput();
    HIGGS_HandInterface api_{};
    HIGGS_InputRoutesInterface routes_{};
    HIGGS_ActionRequest dragAuthority_{};
    HIGGS_HandRoutingInterface routing_{};
    HIGGS_InventoryEffectsInterface inventoryEffects_{};
    HIGGS_GrantMutationInterface mutation_{};
    HIGGS_HandClient client_{};
    std::uint64_t recognizerLabel_{};
    HIGGS_HandRegistration recognizer_{};
    HIGGS_HandRegistration releaseRecognizer_{};
    HIGGS_HeldReleaseInterface releases_{};
    HIGGS_SharedHandUseProposalsInterface rounds_{};
    HIGGS_HandExecutor dragExecutor_{};
    bool connected_{}, resetRequested_{};
    std::atomic<std::uint64_t> inputContext_{};
    std::uint64_t handledInputContext_{};
    CachedInput cache_{};
    DWORD frameThread_{};
    std::vector<Candidate> candidates_;
    DragCandidate dragCandidate_{};
    HIGGS_ActionRequest activeDrag_{};
    detail::DragStart dragStart_{};

    std::uint64_t dragHandGeneration_{};
    RE::NiAVObject* lastBody_{};
    RE::TESObjectCELL* lastCell_{};
    // Raw pointers are comparison cookies only; retained references keep old nodes
    // alive until the next main-phase cleanup, preventing same-address ABA.
    RE::NiPointer<RE::NiAVObject> retainedBody_;
#endif
    std::mutex mutex_;
    bool standaloneConnected_{};
    GameFrameObservation standaloneObservation_{};
    detail::StandaloneRegionScope standaloneScope_;
    RE::NiPointer<RE::NiAVObject> standaloneBody_;
    RE::NiPointer<RE::bhkWorld> standaloneWorld_;
    std::uint64_t standaloneEpoch_{};
    EquipmentHistory equipmentHistory_;
    std::vector<Visual> visuals_;
    std::vector<AnchorIdentity> anchors_;
    std::uint64_t reader_{}, frame_{}, nextAnchor_{1};
    std::atomic<std::uint64_t> bodyGeneration_{1};
};
Adapter& State() { static Adapter state; return state; }
#if !defined(BODY_SLOTS_STOCK_HIGGS)
Status ValidateContentCommit(const ContentCommit& commit, const ActionRequest& request) noexcept {
    return State().ValidateCommit(commit, request);
}
Status ValidateDeferredSource(const RuntimeRecord& record) noexcept {
    try{return State().ValidateSource(record);}catch(...){return Status::InternalError;}
}
bool ObserveHandResult(const detail::PendingHandAction& action,const HIGGS_ActionResult& result,
    bool inventoryUnchangedConfirmed=false,bool inventoryEvidence=false,bool inventoryRestored=false) noexcept {
    if(result.structSize!=sizeof(result)||result.requestId!=action.grant.requestId||
       result.epoch!=action.grant.epoch||result.inputId!=action.grant.inputSequence||
       result.executor!=action.executor||(result.receiptFlags&~7u))return false;
    const bool inventoryCommitted=inventoryEvidence||(result.receiptFlags&HIGGS_RECEIPT_INVENTORY_COMMITTED)!=0;
    const bool irreversible=inventoryCommitted||(result.receiptFlags&HIGGS_RECEIPT_PHYSICAL_CONFIRMED)!=0;
    const bool compensated=(result.receiptFlags&HIGGS_RECEIPT_COMPENSATED)!=0;
    // Stage cancellation alone cannot erase an already observed side effect.
    if(irreversible||result.stage==HIGGS_ACTION_COMMITTED||result.stage==HIGGS_ACTION_COMPLETED)
        detail::ApplyHandResult(action.grant.requestId,action.grant.epoch,CommitStage::Committed,false,false,inventoryCommitted);
    if(result.stage==HIGGS_ACTION_COMPLETED)
        detail::ApplyHandResult(action.grant.requestId,action.grant.epoch,CommitStage::Completed,compensated,false,inventoryCommitted,false,inventoryRestored);
    else if(result.stage==HIGGS_ACTION_CANCELLED)
        detail::ApplyHandResult(action.grant.requestId,action.grant.epoch,CommitStage::Cancelled,compensated,false,inventoryCommitted,inventoryUnchangedConfirmed,inventoryRestored);
    else if(result.stage==HIGGS_ACTION_REJECTED)
        detail::ApplyHandResult(action.grant.requestId,action.grant.epoch,CommitStage::Failed,compensated,false,inventoryCommitted,inventoryUnchangedConfirmed,inventoryRestored);
    return true;
}
#endif
RuntimeTransform CopyTransform(const RE::NiTransform& t) {
    RuntimeTransform out{};
    out.position[0] = t.translate.x; out.position[1] = t.translate.y; out.position[2] = t.translate.z;
    std::copy(&t.rotate.entry[0][0], &t.rotate.entry[0][0] + 9, out.rotation);
    out.scale = t.scale;
    return out;
}
#if !defined(BODY_SLOTS_STOCK_HIGGS)
std::uint32_t Category(std::uint32_t refId, std::uint32_t equippedId) {
    auto* form = RE::TESForm::LookupByID(refId ? refId : equippedId);
    if (auto* ref = form ? form->As<RE::TESObjectREFR>() : nullptr) form = ref->GetBaseObject();
    if (!form) return Other;
    if (auto* alchemy = form->As<RE::AlchemyItem>()) return alchemy->IsFood() ? Food : Potion;
    if (form->Is(RE::FormType::Weapon)) return Weapon;
    if (auto* armor = form->As<RE::TESObjectARMO>()) return armor->IsShield() ? Shield : Other;
    if (form->Is(RE::FormType::Light)) return Torch;
    return Other;
}
#endif
RE::NiAVObject* FindPath(RE::NiAVObject* root, const char* path) {
    if (!root || !path || !path[0]) return nullptr;
    // A simple name is scoped beneath the selected body/equipment root. Slash
    // paths walk immediate children so another worn item cannot satisfy a binding.
    if (!std::strchr(path, '/')) return root->GetObjectByName(RE::BSFixedString(path));
    const char* begin = path;
    RE::NiAVObject* current = root;
    for (unsigned depth = 0; depth < 32; ++depth) {
        const char* end = std::strchr(begin, '/');
        const std::string component(begin, end ? end : begin + std::strlen(begin));
        if (component.empty()) return nullptr;
        auto* node = current->AsNode(); if (!node) return nullptr;
        RE::NiAVObject* found = nullptr;
        for (auto& child : node->GetChildren()) if (child && child->name == component.c_str()) {
            if (found) return nullptr;
            found = child.get();
        }
        if (!found) return nullptr;
        current = found;
        if (!end) return current;
        begin = end + 1;
    }
    return nullptr;
}
RE::NiAVObject* Adapter::ResolveAnchor(const RuntimeRecord& record, RE::PlayerCharacter* player, RE::NiAVObject* root) {
    const auto& binding = record.binding;
    if (binding.requiredEquipmentFormId && !player->GetWornArmor(binding.requiredEquipmentFormId,true)) return nullptr;
    if (binding.kind == static_cast<std::uint32_t>(RuntimeBindingKind::BodyNode))
        return FindPath(root, binding.node[0] ? binding.node : record.configured.instance.effective.anchor);
    if (binding.kind != static_cast<std::uint32_t>(RuntimeBindingKind::EquipmentNode) || !binding.requiredEquipmentFormId) return nullptr;
    const auto& biped = player->GetBiped(false); if (!biped) return nullptr;
    RE::NiAVObject* found = nullptr;
    for (const auto& part : biped->objects) {
        if (!part.item || part.item->GetFormID() != binding.requiredEquipmentFormId || !part.partClone) continue;
        auto* anchor = FindPath(part.partClone.get(), binding.node);
        if (anchor) { if (found && found != anchor) return nullptr; found = anchor; }
    }
    return found;
}
void Adapter::Connect() {
    {
        std::lock_guard lock(mutex_);
        if (standaloneConnected_) return;
#if !defined(BODY_SLOTS_STOCK_HIGGS)
        if (connected_) return;
#endif
    }
    const auto higgs = HiggsProvider::Discover();
    // Spatial collaboration is independent of the VRIK-backed slot adapter.
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    ConnectHiggsRegions(higgs);
    ConnectRegionProviders();
    ConnectHiggsRegionActions(higgs);
#endif
    if (!higgs.HasFramePhase()) return;
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    const auto query = higgs.Find<HIGGS_QueryHandInterfaceFn>("HIGGS_QueryHandInterface");
    HIGGS_HandInterface api{};
    if (!query || query(HIGGS_HAND_ABI_VERSION,sizeof(api),&api)!=HIGGS_HAND_OK) {
#endif
        // Use 001 for a phase callback only. No input or held-item ownership.
        std::uint64_t reader{};
        if (vrik::Installed() && RegistryApi()->RegisterObserver(&reader) != Status::Ok)
            reader = 0;
        try {
#if defined(BODY_SLOTS_STOCK_HIGGS)
            if (!higgs.Find<void*>("HIGGS_QueryHandInterface") &&
                !higgs.Find<void*>("HIGGS_QueryHandRoutingInterface"))
                BindHiggsStockGrab(*higgs.PublicInterface(), equipmentHistory_);
#endif
            higgs.AfterVrikAndHiggs(&OnStandaloneFrame);
        } catch (...) {
            if (reader) RegistryApi()->ReleaseClient(reader);
            throw;
        }
        std::lock_guard lock(mutex_);
        reader_ = reader;
        standaloneConnected_ = true;
        return;
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    }
    if (!vrik::Installed())return;
    const auto queryRoutes=higgs.Find<HIGGS_QueryInputRoutesInterfaceFn>("HIGGS_QueryInputRoutesInterface");
    HIGGS_InputRoutesInterface routes{};
    constexpr auto routeCapabilities = HIGGS_ROUTE_TERMINALS | HIGGS_ROUTE_ORDERED_CANDIDATES;
    if(!queryRoutes || queryRoutes(1,sizeof(routes),&routes)!=HIGGS_HAND_OK ||
       (routes.capabilities & routeCapabilities) != routeCapabilities || !routes.SubmitOrderedCandidate ||
       !routes.CheckSelectedAction || !routes.CopySequence || !routes.CopyClientLabel)return;
    constexpr auto needed = HIGGS_HAND_CAP_SNAPSHOT | HIGGS_HAND_CAP_INPUT_BROKER | HIGGS_HAND_CAP_OWNED_GRANTS | HIGGS_HAND_CAP_EXECUTOR_RECEIPTS;
    if ((api.capabilities & needed) != needed) return;
    const auto queryRouting = higgs.Find<HIGGS_QueryHandRoutingInterfaceFn>("HIGGS_QueryHandRoutingInterface");
    HIGGS_HandRoutingInterface routing{};
    if (!queryRouting || queryRouting(HIGGS_HAND_ROUTING_ABI_VERSION, sizeof(routing), &routing) != HIGGS_HAND_OK) return;
    HIGGS_InventoryEffectsInterface inventoryEffects{};
    const auto queryEffects=higgs.Find<HIGGS_QueryInventoryEffectsInterfaceFn>("HIGGS_QueryInventoryEffectsInterface");
    if(!queryEffects || queryEffects(HIGGS_INVENTORY_EFFECTS_ABI_VERSION,sizeof(inventoryEffects),&inventoryEffects)!=HIGGS_HAND_OK ||
       inventoryEffects.structSize!=sizeof(inventoryEffects) || inventoryEffects.abiVersion!=HIGGS_INVENTORY_EFFECTS_ABI_VERSION ||
       !(inventoryEffects.capabilities&1) || !inventoryEffects.CopyForAction) inventoryEffects={};
    HIGGS_GrantMutationInterface mutation{};
    const auto queryMutation=higgs.Find<HIGGS_QueryGrantMutationInterfaceFn>("HIGGS_QueryGrantMutationInterface");
    if(queryMutation&&queryMutation(HIGGS_GRANT_MUTATION_ABI_VERSION,sizeof(mutation),&mutation)!=HIGGS_HAND_OK)mutation={};
    HIGGS_HandClientInfo info{}; info.structSize = sizeof(info); std::strcpy(info.name, "BodySlots");
    // Neutral default. HIGGS owns the user's effective provider priority.
    HIGGS_HandClient client{}; HIGGS_HandRegistration recognizer{};HIGGS_HandExecutor dragExecutor{};
    if (api.RegisterClient(&info, &client) != HIGGS_HAND_OK) return;
    std::uint64_t label{};
    if(routes.CopyClientLabel(client,&label)!=HIGGS_HAND_OK || !label || label==client){api.UnregisterClient(client);return;}
    if (api.SubscribeRecognizer(client, &OnInput, this, &recognizer) != HIGGS_HAND_OK) { api.UnregisterClient(client); return; }
    if(api.RegisterExecutor(client,&OnDragSelected,this,&dragExecutor)!=HIGGS_HAND_OK){api.UnregisterClient(client);return;}
    // Optional additive service. The callback only stamps a generation: it never
    // calls runtime, inventory or HIGGS during an external transition callback.
    const auto queryContext=higgs.Find<HIGGS_QueryInputContextInterfaceFn>("HIGGS_QueryInputContextInterface");
    HIGGS_InputContextInterface context{};
    if(queryContext&&queryContext(1,sizeof(context),&context)==HIGGS_HAND_OK){
        HIGGS_InputContextState initial{};initial.structSize=sizeof(initial);
        HIGGS_HandRegistration subscription{};
        if(!context.CopyContext||!context.Subscribe||context.Subscribe(client,&OnInputContext,this,&subscription)!=HIGGS_HAND_OK||
           context.CopyContext(client,&initial)!=HIGGS_HAND_OK){api.UnregisterClient(client);return;}
        // Subscribe before copying; monotonic publication cannot overwrite a newer callback.
        OnInputContext(nullptr,&initial,this);
    }
    std::uint64_t reader{};
    if (RegistryApi()->RegisterObserver(&reader) != Status::Ok) {
        if (reader) RegistryApi()->ReleaseClient(reader);
        api.UnregisterClient(client); return;
    }
    // Optional semantic pre-drop input uses HIGGS's existing shared admission
    // and the same provider routing. It is distinct from the hardware Up.
    const auto queryRelease=higgs.Find<HIGGS_QueryHeldReleaseInterfaceFn>("HIGGS_QueryHeldReleaseInterface");
    const auto queryRounds=higgs.Find<HIGGS_QueryHandUseProposalsInterfaceFn>("HIGGS_QueryHandUseProposalsInterface");
    HIGGS_HeldReleaseInterface releases{};
    HIGGS_SharedHandUseProposalsInterface rounds{};
    if(!queryRelease||queryRelease(HIGGS_HELD_RELEASE_ABI_VERSION,sizeof(releases),&releases)!=HIGGS_HAND_OK||
       releases.structSize!=sizeof(releases)||releases.abiVersion!=HIGGS_HELD_RELEASE_ABI_VERSION||
       !(releases.capabilities&1)||!releases.SubscribeRecognizer||!queryRounds||
       queryRounds(2,sizeof(rounds),&rounds.proposals)!=HIGGS_HAND_OK||rounds.proposals.structSize!=sizeof(rounds)||
       rounds.proposals.abiVersion!=2||!(rounds.proposals.capabilities&HIGGS_HAND_USE_PROPOSALS_CAP_SHARED_WINDOWS)||
       !rounds.EnableSharedRounds){releases={};rounds={};}
    BindHiggsCooperationAdapter(higgs);
    higgs.AfterVrikAndHiggs(&OnFrame);
    std::lock_guard lock(mutex_);
    api_ = api; routes_=routes; routing_ = routing; inventoryEffects_=inventoryEffects; mutation_=mutation; client_ = client; recognizerLabel_=label; recognizer_ = recognizer;releases_=releases;rounds_=rounds;dragExecutor_=dragExecutor; reader_ = reader;
    detail::SetContentCommitValidator(&ValidateContentCommit);
    detail::SetDeferredSourceValidator(&ValidateDeferredSource);
    connected_=true;
#endif
}
void Adapter::OnStandaloneFrame() noexcept {
    auto& adapter = State();
    try {
        adapter.TickStandalone();
    } catch (...) {
        {
            std::lock_guard lock(adapter.mutex_);
            adapter.standaloneScope_.Observe({});
            if (adapter.standaloneScope_.AwaitingInitialScene()) adapter.standaloneScope_.ObserveInitialScene({});
            adapter.standaloneObservation_ = {};
#if defined(BODY_SLOTS_STOCK_HIGGS)
            InvalidateHiggsStockGrabFrame();
#endif
        }
        detail::InvalidateRuntime();
        try { adapter.ClearSpatialState(); } catch (...) {}
    }
    detail::NotifyFrameListeners();
}
#if !defined(BODY_SLOTS_STOCK_HIGGS)
void Adapter::ConnectReleaseInput(){
    {std::lock_guard lock(mutex_);if(releaseRecognizer_||!releases_.SubscribeRecognizer||!rounds_.EnableSharedRounds)return;}
    // Enabling a shared client requires released controls. A held startup grip
    // postpones the optional service instead of permanently disabling it.
    if(rounds_.EnableSharedRounds(client_)!=HIGGS_HAND_OK)return;
    HIGGS_HandRegistration registration{};
    if(releases_.SubscribeRecognizer(client_,&OnInput,this,&registration)==HIGGS_HAND_OK){
        std::lock_guard lock(mutex_);releaseRecognizer_=registration;
    }
}
#endif
#if defined(BODY_SLOTS_STOCK_HIGGS)
bool InitialGameplayScene(const vrik::Scene& scene) {
    auto* ui = RE::UI::GetSingleton();
    if (!ui || !scene.player || scene.player->GetFormID() != 0x14 || !scene.root || !scene.root->AsNode() ||
        !scene.cell || ui->GameIsPaused()) return false;
    const auto* editorId = scene.cell->GetFormEditorID();
    if (!editorId || !*editorId || !_stricmp(editorId, "VRPlayroom") || !_stricmp(editorId, "VRPlayroom01"))
        return false;
    for (const auto* name : {"Main Menu", "Loading Menu", "RaceSex Menu", "CalibrationOptionMenu",
                             "MessageBoxMenu", "Fader Menu", "Console"})
        if (ui->IsMenuOpen(name)) return false;
    return true;
}
#endif

void Adapter::TickStandalone() {
    RE::PlayerCharacter* player{};
    RE::NiAVObject* body{};
    RE::TESObjectCELL* cell{};
    RE::bhkWorld* world{};
    std::uint64_t epoch{}, save{};
    bool retainInitialScene{};
    {
        std::lock_guard lock(mutex_);
        if (!standaloneConnected_) return;
        standaloneObservation_ = {};
        const auto readScene = [&]() -> detail::StandaloneRegionScope::Scene {
            const auto scene = vrik::ReadPlayerScene();
            player = scene.player;
            body = scene.root;
            cell = scene.cell;
            world = cell && cell->IsAttached() ? cell->GetbhkWorld() : nullptr;
            save = detail::CurrentSaveGeneration();
            return {save, body, world, cell ? cell->GetFormID() : 0};
        };
#if defined(BODY_SLOTS_STOCK_HIGGS)
        if (standaloneScope_.AwaitingInitialScene()) {
            try {
                const auto candidate = readScene();
                retainInitialScene = candidate.Complete() && InitialGameplayScene({player, body, cell});
                epoch = standaloneScope_.ObserveInitialScene(retainInitialScene ? candidate : detail::StandaloneRegionScope::Scene{});
            } catch (...) {
                standaloneScope_.ObserveInitialScene({});
            }
        } else
#endif
        {
            epoch = standaloneScope_.ObserveFrame(readScene);
        }
    }
    if (standaloneEpoch_ != epoch) {
        if (reader_) {
            detail::InvalidateRuntime();
            ClearSpatialState();
        }
        standaloneEpoch_ = epoch;
    }
    // A missing/failed observation drops these references only on the main thread.
    standaloneBody_.reset(epoch || retainInitialScene ? body : nullptr);
    standaloneWorld_.reset(epoch || retainInitialScene ? world : nullptr);
    detail::SetInteractionRegionsScope(epoch, epoch ? save : 0);
    if (!epoch || !reader_) {
#if defined(BODY_SLOTS_STOCK_HIGGS)
        InvalidateHiggsStockGrabFrame();
#endif
        return;
    }
    equipmentHistory_.Connect();
    auto spatial = std::make_unique<SpatialFrame>();
    // These are VRIK scene-node observations. 001 provides no tracking sample
    // or authority for acting on a hand.
    if (SampleSpatialFrame(*spatial, player, body, epoch, {true, true})) {
#if defined(BODY_SLOTS_STOCK_HIGGS)
        const auto controls = ReadHiggsStockControls();
        const auto& hands = spatial->frame.hands;
        const auto valid = (hands[0].valid ? Left : 0u) | (hands[1].valid ? Right : 0u);
#endif
        PresentFrame(*spatial, body);
        std::lock_guard lock(mutex_);
        if (standaloneScope_.Playable() && save == detail::CurrentSaveGeneration()) {
            standaloneObservation_ = {sizeof(GameFrameObservation), 0, epoch, spatial->frame.frame, spatial->sampledAt, 0};
#if defined(BODY_SLOTS_STOCK_HIGGS)
            if (Now() - spatial->sampledAt <= 100'000'000)
                PublishHiggsStockGrabFrame(epoch, spatial->frame.frame, spatial->handWorld, valid, controls,
                                          spatial->equipmentObservation);
            else
                InvalidateHiggsStockGrabFrame();
#endif
        }
    } else {
        detail::InvalidateRuntime();
        ClearSpatialState();
#if defined(BODY_SLOTS_STOCK_HIGGS)
        InvalidateHiggsStockGrabFrame();
#endif
    }
}
#if !defined(BODY_SLOTS_STOCK_HIGGS)
Status Adapter::ValidateSource(const RuntimeRecord& record) {
    std::uint64_t equipmentObservation{};
    {std::lock_guard lock(mutex_);
        if(!connected_||!frameThread_||frameThread_!=GetCurrentThreadId()||resetRequested_||
           cache_.epoch!=record.epoch||cache_.frame!=record.frame)return Status::Unavailable;
        equipmentObservation=cache_.equipmentObservation;
    }
    const auto [player, root, cell] = vrik::ReadPlayerScene();
    if(!root||!cell||!cell->IsAttached()||root!=lastBody_||cell!=lastCell_||
       record.bodyGeneration!=bodyGeneration_.load())return Status::Conflict;
    const auto identity=std::find_if(anchors_.begin(),anchors_.end(),[&](const auto& row){
        return row.instance==record.configured.instance.instanceHandle;
    });
    if(identity==anchors_.end()||identity->generation!=record.anchorGeneration)return Status::Conflict;
    auto* anchor=ResolveAnchor(record,player,root);
    if(!anchor||identity->node.get()!=anchor)return Status::Conflict;
    if(record.binding.requiredEquipmentFormId){
        const auto changed=equipmentHistory_.Since(record.binding.requiredEquipmentFormId,equipmentObservation);
        if(changed==EquipmentHistory::Change::Changed)return Status::Conflict;
        if(changed==EquipmentHistory::Change::Unknown)return Status::Unavailable;
    }
    return Status::Ok;
}
bool Adapter::ObserveResult(const detail::PendingHandAction& action,const HIGGS_ActionResult& result) noexcept {
    bool unchanged=false,committed=false,restored=false;
    if(inventoryEffects_.CopyForAction && (result.stage==HIGGS_ACTION_CANCELLED || result.stage==HIGGS_ACTION_REJECTED ||
       (result.receiptFlags&HIGGS_RECEIPT_COMPENSATED))){
        HIGGS_ActionInventoryEffect effect{};effect.structSize=sizeof(effect);
        if(inventoryEffects_.CopyForAction(client_,result.requestId,&effect)==HIGGS_HAND_OK &&
           effect.structSize==sizeof(effect) && !effect.reserved && !(effect.flags&~15u) &&
           effect.parentRequestId==result.requestId && effect.epoch==result.epoch){
            committed=(effect.flags&HIGGS_INVENTORY_EFFECT_COMMITTED)!=0;
            unchanged=(effect.flags&HIGGS_INVENTORY_EFFECT_CLOSED) &&
                !(effect.flags&(HIGGS_INVENTORY_EFFECT_COMMITTED|HIGGS_INVENTORY_EFFECT_UNCERTAIN));
            restored=(effect.flags&(HIGGS_INVENTORY_EFFECT_CLOSED|HIGGS_INVENTORY_EFFECT_COMMITTED|HIGGS_INVENTORY_EFFECT_RESTORED))==
                (HIGGS_INVENTORY_EFFECT_CLOSED|HIGGS_INVENTORY_EFFECT_COMMITTED|HIGGS_INVENTORY_EFFECT_RESTORED) &&
                !(effect.flags&HIGGS_INVENTORY_EFFECT_UNCERTAIN);
        }
    }
    return ObserveHandResult(action,result,unchanged,committed,restored);
}
Status Adapter::ValidateCommit(const ContentCommit& commit, const ActionRequest& request) noexcept {
    HIGGS_ActionResult result{}; result.structSize = sizeof(result);
    if (!client_ || api_.CopyActionResult(client_, request.grant.requestId, &result) != HIGGS_HAND_OK) return Status::Unavailable;
    if (result.epoch != commit.epoch || !ObserveResult({request.grant,request.offer.higgsExecutor},result))
        return Status::Conflict;
    const auto stage = static_cast<CommitStage>(commit.stage);
    if (stage == CommitStage::Committed)
        return result.stage == HIGGS_ACTION_COMMITTED || result.stage == HIGGS_ACTION_COMPLETED ? Status::Ok : Status::Conflict;
    if (stage == CommitStage::Completed) return result.stage == HIGGS_ACTION_COMPLETED ? Status::Ok : Status::Conflict;
    if (stage == CommitStage::Failed) return result.stage == HIGGS_ACTION_REJECTED ? Status::Ok : Status::Conflict;
    if (stage == CommitStage::Cancelled) return result.stage == HIGGS_ACTION_CANCELLED ? Status::Ok : Status::Conflict;
    HIGGS_HandSnapshot snapshot{}; snapshot.structSize = sizeof(snapshot);
    if (result.stage != HIGGS_ACTION_ACCEPTED || api_.CopySnapshot(client_, &snapshot) != HIGGS_HAND_OK || snapshot.epoch != commit.epoch)
        return Status::Conflict;
    std::uint64_t correlation{};
    return routes_.CheckSelectedAction(client_,result.requestId,commit.epoch,request.grant.physicalHand,&correlation)==HIGGS_HAND_OK &&
        correlation==commit.higgsGrantId ? Status::Ok : Status::Conflict;
}
void Adapter::SynchronizeActions() {
    std::array<detail::PendingHandAction, kMaxPendingActions> progress{}; std::uint32_t count{};
    if (detail::CopyPendingHandActions(progress.data(), progress.size(), &count) != Status::Ok) return;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& action = progress[i];
        HIGGS_ActionResult result{}; result.structSize = sizeof(result);
        const auto status = api_.CopyActionResult(client_, action.grant.requestId, &result);
        // Missing/evicted HIGGS history is uncertainty, never a noncommit receipt.
        if(status==HIGGS_HAND_OK)ObserveResult(action,result);
    }
}
void Adapter::OnFrame() noexcept {
    try { State().Tick(); }
    catch (...) { State().Reset(); detail::InvalidateRuntime(); }
    detail::NotifyFrameListeners();
}
void HIGGS_HAND_CALL Adapter::OnInput(const HIGGS_HandInput* input, void* context) noexcept {
    if (!input || !context) return;
    try { static_cast<Adapter*>(context)->Input(*input); } catch (...) {}
}
void Adapter::Input(const HIGGS_HandInput& input) {
    if (input.structSize != sizeof(input) || input.physicalHand < 1 || input.physicalHand > 2) return;
    CachedInput cached{};
    { std::lock_guard lock(mutex_); if (!connected_) return; cached = cache_; }
    if(cached.inputContext!=inputContext_.load(std::memory_order_acquire))return;
    const auto now = Now(); const auto handIndex = input.physicalHand - 1;
    if (!cached.frame || cached.epoch != input.epoch || cached.observation != input.snapshot.observationId ||
        now < cached.sampledAt || now - cached.sampledAt > 100000000) return;
    const auto& hand = input.snapshot.hands[handIndex];
    if(input.edge!=HIGGS_INPUT_HELD_RELEASE&&OfferDrag(input))return;
    RuntimeInput observation{}; observation.structSize = sizeof(observation);
    observation.physicalHand = input.physicalHand; observation.button = input.button; observation.edge = input.edge;
    observation.contentCategory = cached.categories[handIndex];
    observation.available = detail::MayOfferSlotAction(hand);
    observation.epoch = cached.epoch; observation.frame = cached.frame; observation.inputSequence = input.inputId;
    observation.poseSample = cached.samples[handIndex]; observation.itemIdentity = hand.heldRefId ? hand.heldRefId : hand.equippedFormId;
    observation.handStateRevision = input.snapshot.observationId;
    observation.handOccupancy = hand.occupancy; observation.handObservationMask = hand.observationMask;
    observation.heldRefId = hand.heldRefId; observation.equippedFormId = hand.equippedFormId;
    auto offers = std::make_unique<std::array<ActionOffer, kMaxActionOffers>>(); std::uint32_t count{};
    if (detail::CollectOffers(observation, offers->data(), offers->size(), &count) != Status::Ok) return;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto& offer = (*offers)[i]; if (!offer.higgsClient || !offer.higgsExecutor) continue;
        HIGGS_ActionCandidate candidate{}; candidate.structSize = sizeof(candidate);
        candidate.physicalHands = offer.proposal.requiredResources ? offer.proposal.requiredResources : input.physicalHand;
        candidate.inputId = input.inputId; candidate.epoch = input.epoch; candidate.handGeneration = input.handGeneration;
        candidate.executor = offer.higgsExecutor;
        candidate.contextId = offer.offerId; candidate.contextGeneration = offer.policyRevision;
        if(!detail::BehaviorExecutionPolicy(offer,candidate.grantDurationMs,candidate.actionId))continue;
        if (routing_.CanRoute(client_, candidate.executor, candidate.physicalHands) != HIGGS_HAND_OK) continue;
        HIGGS_HandRequestId request{};
        std::lock_guard lock(mutex_);
        if (candidates_.size() < kMaxActionOffers && routes_.SubmitOrderedCandidate(client_, &candidate,
                detail::SlotTargetKey(offer.context.slot.configured.instance.key), &request) == HIGGS_HAND_OK)
            candidates_.push_back({request, offer, now, input.snapshot, candidate.physicalHands});
    }
}
bool Adapter::OfferDrag(const HIGGS_HandInput& input){
    SlotEditingSnapshot editing{};if(!detail::ReadEditingMode(editing)||!(editing.mode.physicalHands&input.physicalHand)||input.button!=editing.mode.button||input.edge!=HIGGS_INPUT_DOWN)return false;
    if(!mutation_.WithAuthorizedAction)return true;
    const auto& hand=input.snapshot.hands[input.physicalHand-1];
    if(!detail::MayOfferSlotAction(hand)||hand.occupancy!=HIGGS_OCCUPANCY_EMPTY)return false;
    auto rows=std::make_unique<std::array<RuntimeRecord,kMaxInstances>>();RuntimeView view{sizeof(RuntimeView),kRuntimeApiVersion};
    if(detail::GetRuntimeApi().CopyRuntime(reader_,rows->data(),kMaxInstances,&view)!=Status::Ok)return false;
    const auto* target = detail::SelectDragTarget(std::span<const RuntimeRecord>(rows->data(), view.count), input.physicalHand);
    if(!target)return false;
    HIGGS_ActionCandidate candidate{};candidate.structSize=sizeof(candidate);candidate.physicalHands=input.physicalHand;candidate.inputId=input.inputId;candidate.epoch=input.epoch;candidate.handGeneration=input.handGeneration;candidate.executor=dragExecutor_;candidate.actionId=UINT64_C(0x425344524147);candidate.contextId=target->configured.instance.instanceHandle;candidate.contextGeneration=editing.revision;candidate.grantDurationMs=60000;
    std::lock_guard lock(mutex_);if(dragCandidate_.request||activeDrag_.requestId)return true;
    HIGGS_HandRequestId request{};
    if(routes_.SubmitOrderedCandidate(client_, &candidate, detail::SlotTargetKey(target->configured.instance.key), &request)==HIGGS_HAND_OK){dragCandidate_={request,editing.revision,candidate.contextId,Now(),input};dragAuthority_={};}
    return true;
}
void Adapter::CancelDrag(){
    HIGGS_ActionRequest active{};DragCandidate pending{};
    {std::lock_guard lock(mutex_);active=activeDrag_;activeDrag_={};pending=dragCandidate_;dragCandidate_={};dragAuthority_={};}
    detail::InvalidateDrag();if(active.requestId){routing_.CancelRecognizedAction(client_,active.requestId,active.epoch,4);api_.ReleaseGrant(client_,active.grant);}if(pending.request)routing_.CancelRecognizedAction(client_,pending.request,pending.input.epoch,4);
}
void Adapter::UpdateDrag(const HIGGS_HandSnapshot& snapshot,const detail::RuntimeFrame& frame,const RuntimeTransform hands[2],const RuntimeView& view){
    DragCandidate candidate{};HIGGS_ActionRequest active{},authority{};
    {std::lock_guard lock(mutex_);candidate=dragCandidate_;active=activeDrag_;authority=dragAuthority_;}
    auto records=std::make_unique<std::array<RuntimeRecord,kMaxInstances>>();RuntimeView current{sizeof(RuntimeView),kRuntimeApiVersion};
    if(detail::GetRuntimeApi().CopyRuntime(reader_,records->data(),kMaxInstances,&current)!=Status::Ok){CancelDrag();return;}
    if(candidate.request){
        HIGGS_InputDecision decision{};decision.structSize=sizeof(decision);HIGGS_ActionResult result{};result.structSize=sizeof(result);
        const auto decided=api_.CopyInputDecision(client_,candidate.input.inputId,&decision);
        const auto admission = detail::ClassifySlotAdmission(decided, decision, candidate.input.epoch,
            candidate.input.inputId, candidate.request, recognizerLabel_, candidate.createdAt, Now());
        if(admission==detail::SlotAdmission::Waiting)return;
        if(admission==detail::SlotAdmission::Discard){CancelDrag();return;}
        // The selected executor notification can still be arriving on another
        // thread. Retain the bounded candidate until its private authority arrives.
        if(authority.requestId!=candidate.request || authority.inputId!=candidate.input.inputId)return;
        if(api_.CopyActionResult(client_,candidate.request,&result)!=HIGGS_HAND_OK||result.stage!=HIGGS_ACTION_ACCEPTED||result.executor!=dragExecutor_||!detail::GrantMatchesObservations(candidate.input.snapshot,snapshot,candidate.input.physicalHand,decision.owner,decision.grant)){CancelDrag();return;}
        const RuntimeRecord* row=nullptr;const detail::AnchorSample* anchor=nullptr;
        for(std::uint32_t i=0;i<current.count;++i)if((*records)[i].configured.instance.instanceHandle==candidate.instance)row=&(*records)[i];
        for(std::uint32_t i=0;i<frame.anchorCount;++i)if(frame.anchors[i].instanceHandle==candidate.instance)anchor=&frame.anchors[i];
        if(!row||!anchor||!anchor->valid||!frame.hands[candidate.input.physicalHand-1].valid){CancelDrag();return;}
        detail::DragStart start{candidate.request,snapshot.epoch,frame.frame,candidate.editingRevision,current.saveGeneration,current.viewRevision,frame.bodyGeneration,anchor->anchorGeneration,candidate.input.physicalHand,0,*row,hands[candidate.input.physicalHand-1],anchor->world};
        if(detail::BeginAuthorizedDrag(start)!=Status::Ok){CancelDrag();return;}
        active=authority;
        {std::lock_guard lock(mutex_);dragStart_=start;dragHandGeneration_=candidate.input.handGeneration;activeDrag_=active;dragCandidate_={};}
    }
    if(!active.requestId)return;
    const auto handIndex=active.physicalHands-1;const auto& hand=snapshot.hands[handIndex];SlotEditingSnapshot editing{};SlotDragSnapshot drag{sizeof(SlotDragSnapshot)};detail::GetManipulationApi().CopyDrag(reader_,&drag);
    std::uint64_t correlation{};
    if(routes_.CheckSelectedAction(client_,active.requestId,active.epoch,active.physicalHands,&correlation)!=HIGGS_HAND_OK){CancelDrag();return;}
    if(!detail::ReadEditingMode(editing)||editing.revision!=dragStart_.editingRevision||drag.stage!=static_cast<std::uint32_t>(SlotDragStage::Preview)||snapshot.epoch!=active.epoch||frame.bodyGeneration!=dragStart_.bodyGeneration||current.saveGeneration!=dragStart_.saveGeneration||current.viewRevision!=dragStart_.viewRevision||hand.grant!=correlation||hand.generation!=dragHandGeneration_||hand.availability!=HIGGS_AVAILABILITY_RESERVED||hand.unavailableReasons||(hand.observationMask&detail::kKnownHandObservation)!=detail::kKnownHandObservation||(hand.observationMask&HIGGS_OBS_SECONDARY_SUPPORT)||!frame.hands[handIndex].valid||hand.occupancy!=HIGGS_OCCUPANCY_EMPTY){CancelDrag();return;}
    const detail::AnchorSample* anchor=nullptr;for(std::uint32_t i=0;i<frame.anchorCount;++i)if(frame.anchors[i].instanceHandle==dragStart_.slot.configured.instance.instanceHandle)anchor=&frame.anchors[i];
    if(!anchor||!anchor->valid||anchor->anchorGeneration!=dragStart_.anchorGeneration||detail::AdvanceAuthorizedDrag(active.requestId,frame.frame,hands[handIndex],anchor->world)!=Status::Ok){CancelDrag();return;}
    HIGGS_InputSequence sequence{};sequence.structSize=sizeof(sequence);
    if(routes_.CopySequence(client_,active.inputId,&sequence)!=HIGGS_HAND_OK || sequence.epoch!=active.epoch ||
       sequence.pressInputId!=active.inputId || sequence.requestId!=active.requestId || sequence.executor!=active.executor ||
       sequence.correlation!=correlation || sequence.phase==HIGGS_SEQUENCE_CANCELLED){CancelDrag();return;}
    if(sequence.phase==HIGGS_SEQUENCE_RELEASED && sequence.terminalInputId){
        const auto outcome=detail::CommitDragWithAuthority(mutation_,api_,client_,active,dragHandGeneration_);
        const auto committed=outcome.authority==HIGGS_HAND_OK?outcome.customization:Status::Unavailable;
        if(outcome.authority!=HIGGS_HAND_OK)routing_.CancelRecognizedAction(client_,active.requestId,active.epoch,static_cast<std::uint32_t>(committed));
        {std::lock_guard lock(mutex_);activeDrag_={};}if(committed!=Status::Ok)detail::InvalidateDrag();
    }
    (void)view;
}
void Adapter::FinishCandidates(const HIGGS_HandSnapshot& snapshot) {
    std::vector<Candidate> pending;
    { std::lock_guard lock(mutex_); pending.swap(candidates_); }
    for (const auto& candidate : pending) {
        const auto& offer = candidate.offer;
        HIGGS_InputDecision decision{}; decision.structSize = sizeof(decision);
        const auto status = api_.CopyInputDecision(client_, offer.context.input.inputSequence, &decision);
        const auto admission = detail::ClassifySlotAdmission(status, decision, offer.context.input.epoch,
            offer.context.input.inputSequence, candidate.request, offer.higgsClient, candidate.createdAt, Now());
        if (admission == detail::SlotAdmission::Waiting) {
            std::lock_guard lock(mutex_);
            if (candidates_.size() < kMaxActionOffers) { candidates_.push_back(candidate); continue; }
        }
        if (admission != detail::SlotAdmission::Selected) {
            routing_.CancelRecognizedAction(client_, candidate.request, offer.context.input.epoch, 1);
            continue;
        }
        HIGGS_ActionResult result{}; result.structSize = sizeof(result);
        if (api_.CopyActionResult(client_, candidate.request, &result) != HIGGS_HAND_OK || result.stage != HIGGS_ACTION_ACCEPTED || result.executor!=offer.higgsExecutor) continue;
        std::uint64_t checked{};
        if(routes_.CheckSelectedAction(client_,candidate.request,decision.epoch,candidate.resources,&checked)!=HIGGS_HAND_OK || checked!=decision.grant)continue;
        if (!detail::GrantMatchesObservations(candidate.observation, snapshot, candidate.resources, decision.owner, decision.grant)) {
            routing_.CancelRecognizedAction(client_, candidate.request, decision.epoch, 1); continue;
        }
        if(!detail::RevalidateOfferContent(offer,snapshot.observationId)){routing_.CancelRecognizedAction(client_,candidate.request,decision.epoch,5);continue;}
        ActionGrant grant{}; grant.epoch = decision.epoch; grant.requestId = decision.requestId; grant.grantId = decision.grant;
        grant.contextId = offer.offerId; grant.contextGeneration = offer.policyRevision;
        grant.inputSequence = decision.inputId; grant.physicalHand = offer.context.input.physicalHand;
        std::uint64_t request{};
        if (detail::DispatchSelected(offer, grant, &request) != Status::Ok)
            routing_.CancelRecognizedAction(client_, candidate.request, decision.epoch, 2);
        // Inventory/physics outcomes are reported by the assigned provider under
        // its own HIGGS client, then mirrored through ReportContentCommit.
    }
}
void Adapter::UpdatePolicies(const HIGGS_HandSnapshot& snapshot){
    auto policies=std::make_unique<std::array<ContentPolicyRecord,kMaxInstances>>();InstanceView view{sizeof(InstanceView),1};
    if(detail::GetContentPolicyApi().CopyPolicies(reader_,policies->data(),kMaxInstances,&view)!=Status::Ok)return;
    auto runtime=std::make_unique<std::array<RuntimeRecord,kMaxInstances>>();RuntimeView current{sizeof(RuntimeView),kRuntimeApiVersion};
    if(detail::GetRuntimeApi().CopyRuntime(reader_,runtime->data(),kMaxInstances,&current)!=Status::Ok||view.saveGeneration!=current.saveGeneration||view.viewRevision!=current.viewRevision)return;
    std::array<detail::ContentPolicySample,kMaxInstances*4> samples{};std::uint32_t count=0;
    for(std::uint32_t i=0;i<current.count;++i){const auto handle=(*runtime)[i].configured.instance.instanceHandle;const SlotContentPolicy* policy=nullptr;for(std::uint32_t j=0;j<view.count;++j)if((*policies)[j].instanceHandle==handle)policy=&(*policies)[j].policy;
        for(unsigned handIndex=0;handIndex<2;++handIndex)for(unsigned source=1;source<=2;++source){const auto& hand=snapshot.hands[handIndex];detail::ContentPolicySample sample{};sample.instanceHandle=handle;sample.epoch=snapshot.epoch;sample.handObservationId=snapshot.observationId;sample.physicalHand=handIndex+1;sample.source=source;
            const auto known=source==1?HIGGS_OBS_HELD_KNOWN:HIGGS_OBS_EQUIPMENT_KNOWN;const auto id=source==1?hand.heldRefId:hand.equippedFormId;auto* form=RE::TESForm::LookupByID(id);if(auto* reference=form?form->As<RE::TESObjectREFR>():nullptr)form=reference->GetBaseObject();
            if((hand.observationMask&known)==known&&!id){sample.known=1;sample.allowed=1;}
            else if((hand.observationMask&known)==known&&form){
                sample.baseFormId=form->GetFormID();sample.category=Category(source==1?hand.heldRefId:0,source==2?hand.equippedFormId:0);
                detail::ContentPolicyResolver resolver{};resolver.context=form;
                resolver.IsBaseForm=[](void* data,std::uint32_t expected){return static_cast<RE::TESForm*>(data)->GetFormID()==expected;};
                resolver.HasKeyword=[](void* data,std::uint32_t keyword){auto* key=RE::TESForm::LookupByID<RE::BGSKeyword>(keyword);auto* keywords=static_cast<RE::TESForm*>(data)->As<RE::BGSKeywordForm>();return key&&keywords&&keywords->HasKeyword(key);};
                resolver.IsInFormList=[](void* data,std::uint32_t list){auto* value=RE::TESForm::LookupByID<RE::BGSListForm>(list);return value&&value->HasForm(static_cast<RE::TESForm*>(data));};
                resolver.DependencyAvailable=[](void*,std::uint32_t formId,std::uint32_t kind){auto* value=RE::TESForm::LookupByID(formId);return value&&(kind==1||(kind==2&&value->Is(RE::FormType::Keyword))||(kind==3&&value->Is(RE::FormType::FormList)));};
                bool available=true;sample.allowed=!policy||detail::EvaluateContentPolicy(*policy,resolver,available)?1u:0u;sample.known=available?1u:0u;
            }
            samples[count++]=sample;
        }
    }
    detail::PublishContentPolicySamples(samples.data(),count,view.saveGeneration,view.viewRevision);
}
#endif
void Adapter::ClearSpatialState() {
    ClearVisuals();
    anchors_.clear();
    ++bodyGeneration_;
}
bool DetachPresentation(RE::NiAVObject& wrapper) {
    wrapper.SetAppCulled(true);
    if (wrapper.parent) wrapper.parent->DetachChild(&wrapper);
    return !wrapper.parent;
}
void Adapter::ClearVisuals() {
    for (auto& visual : visuals_) if (visual.wrapper) DetachPresentation(*visual.wrapper);
    visuals_.clear();
}
bool AttachPresentationModel(RE::NiNode& wrapper, const char* path) {
    RE::NiPointer<RE::NiNode> source;
    RE::BSModelDB::DBTraits::ArgsType args{};
    if (RE::BSModelDB::Demand(path, source, args) != RE::BSResource::ErrorCode::kNone || !source)
        return false;

    RE::NiPointer<RE::NiObject> clone;
    source->CreateDeepCopy(clone);
    auto* node = clone ? clone->AsNode() : nullptr;
    if (!node || node == source.get()) return false;

    // Presentation must not instantiate a second physics body.
    std::vector<RE::NiAVObject*> nodes{node};
    for (std::size_t i = 0; i < nodes.size() && i < 4096; ++i) {
        nodes[i]->collisionObject.reset();
        if (auto* branch = nodes[i]->AsNode()) {
            for (auto& child : branch->GetChildren()) if (child) nodes.push_back(child.get());
        }
    }
    if (nodes.size() > 4096) return false;
    wrapper.AttachChild(node, true);
    return node->parent == &wrapper;
}

bool PlacePresentation(RE::NiNode& wrapper, RE::NiNode& parent, const RuntimeRecord& record) {
    const auto parentTransform = parent.world;
    if (!std::isfinite(parentTransform.scale) || parentTransform.scale <= 0) return false;
    auto placement = record.world;
    detail::ApplyDragPreview(record.configured.instance.instanceHandle, placement);
    RE::NiTransform world{};
    std::copy(placement.rotation, placement.rotation + 9, &world.rotate.entry[0][0]);
    world.translate = {placement.position[0], placement.position[1], placement.position[2]};
    world.scale = placement.scale;
    const auto local = parentTransform.Invert() * world;
    const auto values = CopyTransform(local);
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!finite(values.scale) || values.scale <= 0 ||
        !std::all_of(std::begin(values.position), std::end(values.position), finite) ||
        !std::all_of(std::begin(values.rotation), std::end(values.rotation), finite)) return false;
    if (wrapper.parent != &parent && !DetachPresentation(wrapper)) return false;
    wrapper.local = local;
    if (!wrapper.parent) parent.AttachChild(&wrapper, true);
    if (wrapper.parent != &parent) return false;
    RE::NiUpdateData update{};
    wrapper.Update(update);
    return true;
}

void Adapter::Present(const RuntimeRecord& record, RE::NiNode* parent) {
    if (!parent) return;
    const auto report = [&](PresentationState state) {
        if (record.visual.contentVersion == record.contentVersion &&
            record.presentationState != static_cast<std::uint32_t>(state))
            detail::ReportPresentation(record.configured.instance.instanceHandle, record.visualRevision, record.contentVersion, state);
    };
    auto found = std::find_if(visuals_.begin(), visuals_.end(), [&](const auto& v) { return v.instance == record.configured.instance.instanceHandle; });
    if (found != visuals_.end() && (found->revision != record.visualRevision || found->body != bodyGeneration_ || found->content != record.contentVersion)) {
        if (found->wrapper && !DetachPresentation(*found->wrapper)) {
            report(PresentationState::Failed);
            return;
        }
        visuals_.erase(found); found = visuals_.end();
    }
    if (record.availability != static_cast<std::uint32_t>(RuntimeAvailability::Available)) {
        if (found != visuals_.end() && found->wrapper) found->wrapper->SetAppCulled(true);
        return;
    }
    if (found == visuals_.end()) {
        const bool holder = !(record.visual.flags & 1) && record.visual.holderModel[0];
        const bool preview = detail::MayDisplayPreview(record);
        if (!holder && !preview) {
            return;
        }
        Visual visual{}; visual.instance = record.configured.instance.instanceHandle; visual.revision = record.visualRevision;
        visual.content = record.contentVersion; visual.body = bodyGeneration_; visual.parent.reset(parent); visual.wrapper.reset(RE::NiNode::Create(2));
        if (!visual.wrapper) return;
        if (holder && !AttachPresentationModel(*visual.wrapper, record.visual.holderModel)) {
            visual.wrapper.reset();
        } else if (preview && !AttachPresentationModel(*visual.wrapper, record.visual.previewModel)) {
            // Keep the holder visible, but do not claim the requested content is on display.
            visual.previewFailed = true;
            if (!holder) visual.wrapper.reset();
        }
        // The cached visual, including any load failure, expires when its revisions or body change.
        visuals_.push_back(std::move(visual)); found = visuals_.end() - 1;
    }
    const bool placed = found->wrapper && PlacePresentation(*found->wrapper, *parent, record);
    if (found->wrapper) found->wrapper->SetAppCulled(!placed);
    report(!placed || found->previewFailed ? PresentationState::Failed : PresentationState::Ready);
}
bool Adapter::SampleSpatialFrame(SpatialFrame& spatial, RE::PlayerCharacter* player, RE::NiAVObject* root,
                                 std::uint64_t epoch, const std::array<bool, 2>& observedHands) {
    auto& [records, anchors, view, frame, handWorld, sampledAt, equipmentObservation] = spatial;
    const auto& runtime = detail::GetRuntimeApi();
    if (runtime.CopyRuntime(reader_, records.data(), records.size(), &view) != Status::Ok) return false;
    sampledAt = Now();
    equipmentObservation = equipmentHistory_.Capture();
    frame.epoch = epoch;
    frame.frame = ++frame_;
    frame.bodyGeneration = bodyGeneration_;
    frame.timeSeconds = static_cast<double>(sampledAt) / 1e9;
    std::erase_if(anchors_, [&](const auto& identity) {
        return std::none_of(records.begin(), records.begin() + view.count, [&](const auto& record) {
            return record.configured.instance.instanceHandle == identity.instance;
        });
    });
    for (unsigned i = 0; i < observedHands.size(); ++i) {
        auto& probe = frame.hands[i];
        probe.physicalHand = i + 1;
        probe.sampleId = frame.frame * 2 + i;
        if (!observedHands[i]) continue;
        auto* hand = vrik::ReadHandNode(*root, i == 0);
        if (!hand) continue;
        handWorld[i] = CopyTransform(hand->world);
        probe.valid = 1;
        std::copy_n(handWorld[i].position, 3, probe.world);
    }
    for (std::uint32_t i = 0; i < view.count; ++i) {
        auto& sample = anchors[i];
        const auto& record = records[i];
        sample.instanceHandle = record.configured.instance.instanceHandle;
        auto* anchor = ResolveAnchor(record, player, root);
        auto identity = std::find_if(anchors_.begin(), anchors_.end(), [&](const auto& a) {
            return a.instance == sample.instanceHandle;
        });
        if (identity == anchors_.end()) {
            anchors_.push_back({sample.instanceHandle, ++nextAnchor_, {}});
            identity = anchors_.end() - 1;
            identity->node.reset(anchor);
        } else {
            const auto gear = record.binding.requiredEquipmentFormId;
            const bool gearChanged = gear &&
                equipmentHistory_.Since(gear, identity->equipmentObservation) != EquipmentHistory::Change::Unchanged;
            if (identity->node.get() != anchor || gearChanged) {
                identity->node.reset(anchor);
                identity->generation = ++nextAnchor_;
            }
        }
        identity->equipmentObservation = equipmentObservation;
        sample.anchorGeneration = identity->generation;
        if (anchor) {
            sample.valid = 1;
            sample.world = CopyTransform(anchor->world);
        }
    }
    frame.anchors = anchors.data();
    frame.anchorCount = view.count;
    return detail::UpdateRuntime(frame) == Status::Ok;
}
void Adapter::PresentFrame(SpatialFrame& spatial, RE::NiAVObject* root) {
    RuntimeView view{sizeof(RuntimeView), kRuntimeApiVersion};
    auto& records = spatial.records;
    if (detail::GetRuntimeApi().CopyRuntime(reader_, records.data(), records.size(), &view) != Status::Ok) return;
    auto* parent = root->AsNode();
    for (std::uint32_t i = 0; i < view.count; ++i) Present(records[i], parent);
    std::erase_if(visuals_, [&](const auto& visual) {
        const bool exists = std::any_of(records.begin(), records.begin() + view.count, [&](const auto& record) {
            return record.configured.instance.instanceHandle == visual.instance;
        });
        if (!exists && visual.wrapper) DetachPresentation(*visual.wrapper);
        return !exists;
    });
}
#if !defined(BODY_SLOTS_STOCK_HIGGS)
void Adapter::Tick() {
    bool reset{};
    { std::lock_guard lock(mutex_); if (!connected_) return; reset = resetRequested_; resetRequested_ = false; }
    ConnectReleaseInput();
    equipmentHistory_.Connect();
    const auto inputContext=inputContext_.load(std::memory_order_acquire);
    if(inputContext!=handledInputContext_){
        // UI open+close between main frames still invalidates old offers/drag.
        // Already dispatched content operations retain their actual receipt path.
        CancelDrag();std::vector<Candidate> cancelled;
        {std::lock_guard lock(mutex_);cache_={};cancelled.swap(candidates_);}
        for(const auto& c:cancelled)routing_.CancelRecognizedAction(client_,c.request,c.offer.context.input.epoch,6);
        handledInputContext_=inputContext;
    }
    if (reset) {
        CancelDrag();
        ClearSpatialState(); retainedBody_.reset(); lastBody_ = nullptr; lastCell_ = nullptr;
        std::vector<Candidate> cancelled;
        { std::lock_guard lock(mutex_); cancelled.swap(candidates_); }
        for (const auto& c : cancelled) routing_.CancelRecognizedAction(client_, c.request, c.offer.context.input.epoch, 3);
    }
    HIGGS_HandSnapshot snapshot{}; snapshot.structSize = sizeof(snapshot);
    const auto [player, root, cell] = vrik::ReadPlayerScene();
    if (api_.CopySnapshot(client_, &snapshot) != HIGGS_HAND_OK || !snapshot.worldReady || !root || !cell || !cell->IsAttached()) {
        CancelDrag();detail::InvalidateRuntime(); ClearVisuals();
        std::lock_guard lock(mutex_); cache_ = {}; return;
    }
    if (root != lastBody_ || cell != lastCell_) {
        CancelDrag();
        SynchronizeActions();
        detail::InvalidateRuntime(); ClearSpatialState(); retainedBody_.reset(root); lastBody_ = root; lastCell_ = cell;
    }
    // Preserve the fact that the assigned executor already committed, before a
    // configuration/zone update invalidates uncommitted spatial offers.
    SynchronizeActions();
    auto spatial = std::make_unique<SpatialFrame>();
    const auto tracking = [&](unsigned i) {
        return (snapshot.hands[i].observationMask & HIGGS_OBS_TRACKING_VALID) != 0;
    };
    if (!SampleSpatialFrame(*spatial, player, root, snapshot.epoch, {tracking(0), tracking(1)})) return;
    const auto& frame = spatial->frame;
    UpdatePolicies(snapshot);
    UpdateDrag(snapshot, frame, spatial->handWorld, spatial->view);
    FinishCandidates(snapshot);
    SynchronizeActions();
    PresentFrame(*spatial, root);
    CachedInput cached{}; cached.epoch = snapshot.epoch; cached.frame = frame.frame; cached.observation = snapshot.observationId; cached.sampledAt = spatial->sampledAt;cached.inputContext=inputContext;cached.equipmentObservation=spatial->equipmentObservation;
    for (unsigned i = 0; i < 2; ++i) {
        cached.samples[i] = frame.hands[i].sampleId;
        const auto& hand = snapshot.hands[i];
        cached.categories[i] = hand.occupancy == HIGGS_OCCUPANCY_EMPTY &&
            (hand.observationMask & (HIGGS_OBS_HELD_KNOWN | HIGGS_OBS_EQUIPMENT_KNOWN)) == (HIGGS_OBS_HELD_KNOWN | HIGGS_OBS_EQUIPMENT_KNOWN)
            ? 0 : Category(hand.heldRefId, hand.equippedFormId);
    }
    std::lock_guard lock(mutex_); frameThread_=GetCurrentThreadId();cache_ = cached;
}
#endif
Status BS_CALL CopyIntegration(GameIntegration* output) noexcept {
    try { return State().CopyIntegration(output); } catch (...) { return Status::InternalError; }
}
Status BS_CALL CopyFrameObservation(GameFrameObservation* output) noexcept {
    try { return State().CopyFrameObservation(output); } catch (...) { return Status::InternalError; }
}
Status BS_CALL CopyInputServices(std::uint64_t* output) noexcept {
    try{return State().CopyInputServices(output);}catch(...){return Status::InternalError;}
}
}
void Initialize(const void* skse) noexcept { try { State().Initialize(skse); } catch (...) {} }
void Connect() noexcept { try { State().Connect(); } catch (...) {} }
#if defined(BODY_SLOTS_STOCK_HIGGS)
void OnStockDataLoaded() noexcept { try { State().OnStockDataLoaded(); } catch (...) {} }
#endif
void SetWorldPlayable(bool playable) noexcept { State().SetWorldPlayable(playable); }
void Reset() noexcept {
    State().Reset();
#if !defined(BODY_SLOTS_STOCK_HIGGS)
    ResetHiggsRegions();
    ResetHiggsRegionActions();
#endif
}
}
extern "C" const body_slots::Api* BS_CALL BodySlots_QueryInterface(std::uint32_t, std::uint32_t) noexcept;
namespace body_slots::game {
const Api* RegistryApi() noexcept { return BodySlots_QueryInterface(kApiVersion, sizeof(Api)); }
}
extern "C" __declspec(dllexport) const body_slots::GameApi* BS_CALL BodySlots_QueryGameInterface(std::uint32_t version, std::uint32_t size) noexcept {
    static const body_slots::GameApi table{sizeof(table), body_slots::kGameApiVersion, &body_slots::game::CopyIntegration};
    static const body_slots::GameApi2 table2{{sizeof(table2),2,&body_slots::game::CopyIntegration},&body_slots::game::CopyInputServices};
    static const body_slots::GameApi3 table3{{sizeof(table3),3,&body_slots::game::CopyIntegration},&body_slots::game::CopyInputServices,&body_slots::game::CopyFrameObservation};
    static const body_slots::GameApi4 table4{{sizeof(table4),4,&body_slots::game::CopyIntegration},
        &body_slots::game::CopyInputServices,&body_slots::game::CopyFrameObservation,
        &body_slots::detail::RegisterFrameListener,&body_slots::detail::UnregisterFrameListener};
    if(version==4&&size==sizeof(table4))return &table4.base;
    if(version==3&&size==sizeof(table3))return &table3.base;
    if(version==2&&size==sizeof(table2))return &table2.base;
    return version == table.version && size == sizeof(table) ? &table : nullptr;
}
#if defined(BODY_SLOTS_STOCK_HIGGS)
extern "C" __declspec(dllexport) const body_slots::StockGrabApi* BS_CALL BodySlots_QueryStockGrabInterface(
    std::uint32_t version, std::uint32_t size) noexcept {
    return body_slots::game::QueryStockGrabApi(version, size);
}
#endif
