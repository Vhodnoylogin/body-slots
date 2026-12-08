#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <RE/Skyrim.h>
#include <Windows.h>

#include "higgs_stock_grab.h"
#include "body_slots_runtime_api.h"
#include "equipment_history.h"
#include "higgsinterface001.h"
#include "openvr_1_0_12.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string_view>

namespace body_slots::game {
namespace {
using Interface = HiggsPluginAPI::IHiggsInterface001;
using Clock = std::chrono::steady_clock;
namespace vr = vr_1_0_12;
constexpr auto kMaxFrameAge = std::chrono::milliseconds(100);
// This released build writes one pending external pointer per physical hand.
constexpr unsigned kSinglePendingPointerBuild = 1'101'000; // HIGGS 1.10.10
constexpr std::array kControllerRoles{vr::TrackedControllerRole_LeftHand, vr::TrackedControllerRole_RightHand};

bool Playable() {
    auto* ui = RE::UI::GetSingleton();
    return ui && !ui->GameIsPaused() && !ui->IsMenuOpen(RE::InventoryMenu::MENU_NAME) && !ui->IsMenuOpen("Main Menu") &&
        !ui->IsMenuOpen("Loading Menu") && !ui->IsMenuOpen("Fader Menu") && !ui->IsMenuOpen("RaceSex Menu");
}

vr::IVRSystem* OpenVRSystem() noexcept {
    using GetInterface = void* (*)(const char*, vr::EVRInitError*);
    const auto module = GetModuleHandleW(L"openvr_api.dll");
    const auto get = module ? reinterpret_cast<GetInterface>(GetProcAddress(module, "VR_GetGenericInterface")) : nullptr;
    if (!get) return nullptr;
    vr::EVRInitError error = vr::VRInitError_None;
    auto* system = static_cast<vr::IVRSystem*>(get(vr::IVRSystem_Version, &error));
    return error == vr::VRInitError_None ? system : nullptr;
}

std::uint32_t Device(vr::IVRSystem& system, vr::ETrackedControllerRole role) {
    const auto index = system.GetTrackedDeviceIndexForControllerRole(role);
    return index < vr::k_unMaxTrackedDeviceCount && system.IsTrackedDeviceConnected(index) ? index + 1 : 0;
}

struct ControllerProfile {
    std::array<char, 200> path{};
    std::uint32_t device{};
    bool operator==(const ControllerProfile&) const = default;
};

ControllerProfile Profile(vr::IVRSystem& system, std::uint32_t device) {
    if (!device) return {};
    ControllerProfile profile{};
    vr::ETrackedPropertyError error = vr::TrackedProp_Success;
    const auto length = system.GetStringTrackedDeviceProperty(device - 1, vr::Prop_InputProfilePath_String,
        profile.path.data(), static_cast<std::uint32_t>(profile.path.size()), &error);
    if (error != vr::TrackedProp_Success || length < 2 || length > profile.path.size() || profile.path[length - 1]) return {};
    profile.device = device;
    return profile;
}

enum class GripMode { Unavailable, Auto, Press, Touch };

GripMode ReadGripMode(Interface& api) {
    double value{};
    if (!api.GetSettingDouble("GripInputMethod", value)) return GripMode::Unavailable;
    if (value == 0) return GripMode::Auto;
    if (value == 1) return GripMode::Press;
    if (value == 2) return GripMode::Touch;
    return GripMode::Unavailable;
}

StockTrigger ReadTrigger(Interface& api) {
    double value{};
    if (!api.GetSettingDouble("EnableTrigger", value)) return StockTrigger::Unavailable;
    if (value == 0) return StockTrigger::Disabled;
    if (value == 1) return StockTrigger::Enabled;
    return StockTrigger::Unavailable;
}

class StockControls {
public:
    void Initialize(Interface& api) {
        if (initialized_) return;
        initialized_ = true;
        mode_ = ReadGripMode(api);
        auto* system = mode_ == GripMode::Auto ? OpenVRSystem() : nullptr;
        if (system)
            for (std::size_t i = 0; i < autoProfiles_.size(); ++i)
                autoProfiles_[i] = Profile(*system, Device(*system, kControllerRoles[i]));
    }

    StockGrabInput Read(Interface& api, StockTrigger trigger) const {
        StockGrabInput result{{}, trigger};
        double enabled{};
        // The native hand picks its grip method at DataLoaded. Never turn a
        // setting change or a disabled grip into a physical release.
        if (mode_ == GripMode::Unavailable || ReadGripMode(api) != mode_ ||
            !api.GetSettingDouble("EnableGrip", enabled) || enabled != 1) return result;
        auto* system = OpenVRSystem();
        if (!system) return result;
        for (std::size_t i = 0; i < result.hands.size(); ++i) {
            const auto device = Device(*system, kControllerRoles[i]);
            if (!device) continue;
            auto useTouch = mode_ == GripMode::Touch;
            if (mode_ == GripMode::Auto) {
                const auto& initial = autoProfiles_[i];
                if (!initial.device || initial != Profile(*system, device)) continue;
                useTouch = std::string_view(initial.path.data()).find("indexcontroller") != std::string_view::npos;
            }
            vr::VRControllerState_t state{};
            if (!system->GetControllerState(device - 1, &state, sizeof(state))) continue;
            const auto gripBits = useTouch ? state.ulButtonTouched : state.ulButtonPressed;
            result.hands[i] = {device, (gripBits & vr::ButtonMaskFromId(vr::k_EButton_Grip)) ? 1u : 0u,
                (state.ulButtonPressed & vr::ButtonMaskFromId(vr::k_EButton_SteamVR_Trigger)) ? 1u : 0u};
        }
        return result;
    }

private:
    std::array<ControllerProfile, 2> autoProfiles_{};
    GripMode mode_{GripMode::Unavailable};
    bool initialized_{};
};

bool HasIdentity(const StockGrabIdentity& object) {
    return object.referenceHandle && object.referenceFormId && object.baseFormId;
}

StockGrabIdentity Identify(RE::TESObjectREFR* object) {
    if (!object) return {};
    auto* base = object->GetBaseObject();
    if (!base) return {};
    return {object->GetHandle().native_handle(), object->GetFormID(), base->GetFormID()};
}

void ObserveHiggsHand(StockGrabHand& hand, Interface& api, bool left) {
    auto* object = reinterpret_cast<RE::TESObjectREFR*>(api.GetGrabbedObject(left));
    hand.held = Identify(object);
    hand.holding = api.IsHoldingObject(left) ? 1u : 0u;
    hand.canGrab = api.CanGrabObject(left) ? 1u : 0u;
}

struct GrabTarget {
    RE::NiPointer<RE::TESObjectREFR> reference;
    RE::NiAVObject* body{};
    RE::TESObjectCELL* cell{};
};

Status ReadTarget(Interface& api, const StockGrabIdentity& identity, GrabTarget& target) {
    const auto object = RE::TESObjectREFR::LookupByHandle(identity.referenceHandle);
    if (!object || Identify(object.get()) != identity) return Status::NotFound;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    auto* body = player ? player->Get3D(false) : nullptr;
    if (!body || !cell || !cell->IsAttached() || object->GetParentCell() != cell || object->IsDisabled() ||
        object->IsDeleted() || !object->Get3D()) return Status::Unavailable;
    auto* nativeObject = reinterpret_cast<::TESObjectREFR*>(object.get());
    if (api.GetGrabbedObject(false) == nativeObject || api.GetGrabbedObject(true) == nativeObject)
        return Status::Conflict;
    target = {object, body, cell};
    return Status::Ok;
}

class StockGrabAdapter final {
public:
    void Bind(Interface& api, const EquipmentHistory&);
    void InitializeControls();
    StockGrabInput ReadControls();
    void BeginFrame();
    void Record(StockGrabEventKind kind, bool left, ::TESObjectREFR* object);
    void Publish(std::uint64_t epoch, std::uint64_t frame, const RuntimeTransform* handWorld,
                 std::uint32_t validMask, const StockGrabInput& controls, std::uint64_t equipmentObservation);
    void Invalidate();
    Status Copy(StockGrabFrame& output, bool configured);
    Status Request(const StockGrabRequest& request, bool configured, std::uint32_t equipment = 0);
    Status CopyDispatch(const StockGrabRequest& request, StockGrabDispatch& result);
    Status ValidateEquipment(std::uint64_t epoch, std::uint64_t frame, std::uint32_t form);

private:
    struct QueuedGrab {
        StockGrabIdentity object{};
        std::uint32_t device{};
        const RE::NiAVObject* body{};
        const RE::TESObjectCELL* cell{};
        std::uint32_t equipment{};
        std::uint64_t equipmentObservation{};
        StockTrigger expectedTrigger{StockTrigger::Unavailable}; // Unavailable denotes the raw request route.
    };

    struct Dispatch {
        StockGrabIdentity object{};
        StockGrabDispatch result{};
    };
    using Dispatches = std::array<Dispatch, 2>;

    Dispatches SubmitGrabs(StockTrigger trigger);
    void ClearFrame();
    bool Fresh() const;
    Status CheckEquipment(std::uint32_t form, std::uint64_t captured) const;

    std::mutex mutex_;
    Interface* api_{};
    const EquipmentHistory* equipmentHistory_{};
    StockControls controls_;
    bool bindingAttempted_{}, singlePendingPointer_{};
    DWORD frameThread_{};
    Clock::time_point publishedAt_{};
    StockGrabFrame published_{};
    StockGrabFrame pending_{};
    std::array<QueuedGrab, 2> requested_{};
    std::array<StockGrabIdentity, 2> submitted_{};
    Dispatches pendingDispatches_{}, publishedDispatches_{};
    StockTrigger priorTrigger_{StockTrigger::Unavailable}, preTrigger_{StockTrigger::Unavailable},
        postTrigger_{StockTrigger::Unavailable}, configuredTrigger_{StockTrigger::Unavailable};
    std::uint64_t publishedEquipmentObservation_{};
};

StockGrabAdapter& State() {
    static StockGrabAdapter state;
    return state;
}

void OnBefore() noexcept {
    try { State().BeginFrame(); } catch (...) { InvalidateHiggsStockGrabFrame(); }
}

void OnDrop(bool left, ::TESObjectREFR* object) noexcept {
    try { State().Record(StockGrabEventKind::Dropped, left, object); } catch (...) { InvalidateHiggsStockGrabFrame(); }
}

void OnGrab(bool left, ::TESObjectREFR* object) noexcept {
    try { State().Record(StockGrabEventKind::Grabbed, left, object); } catch (...) { InvalidateHiggsStockGrabFrame(); }
}

void StockGrabAdapter::Bind(Interface& api, const EquipmentHistory& equipmentHistory) {
    std::lock_guard lock(mutex_);
    if (bindingAttempted_) return;
    // API001 has no unsubscribe. If registration fails halfway, existing
    // callbacks remain inert and a retry must not register duplicates.
    bindingAttempted_ = true;
    api.AddPreVrikPreHiggsCallback(OnBefore);
    api.AddDroppedCallback(OnDrop);
    api.AddGrabbedCallback(OnGrab);
    api_ = &api;
    singlePendingPointer_ = api.GetBuildNumber() == kSinglePendingPointerBuild;
    equipmentHistory_ = &equipmentHistory;
}

void StockGrabAdapter::InitializeControls() {
    std::lock_guard lock(mutex_);
    if (api_) controls_.Initialize(*api_);
}

StockGrabInput StockGrabAdapter::ReadControls() {
    std::lock_guard lock(mutex_);
    return api_ && Playable() ? controls_.Read(*api_, ReadTrigger(*api_)) : StockGrabInput{};
}

void StockGrabAdapter::BeginFrame() {
    std::lock_guard lock(mutex_);
    const bool complete = api_ && frameThread_ == GetCurrentThreadId() && Fresh() && Playable();
    StockGrabFrame next{};
    Dispatches dispatches{};
    const auto before = complete ? ReadTrigger(*api_) : StockTrigger::Unavailable;
    const auto prior = postTrigger_;
    if (complete) {
        next.epoch = published_.epoch;
        next.frame = published_.frame;
        next.eventsComplete = 1;
        std::copy_n(published_.hands, 2, next.before);
        ObserveHiggsHand(next.before[0], *api_, true);
        ObserveHiggsHand(next.before[1], *api_, false);
        dispatches = SubmitGrabs(before);
    }
    ClearFrame();
    pending_ = next;
    pendingDispatches_ = dispatches;
    priorTrigger_ = prior;
    preTrigger_ = before;
}

StockGrabAdapter::Dispatches StockGrabAdapter::SubmitGrabs(StockTrigger trigger) {
    Dispatches results{};
    if (!requested_[0].device && !requested_[1].device) return results;
    const auto controls = controls_.Read(*api_, trigger);
    for (std::size_t i = 0; i < requested_.size(); ++i) {
        const auto& pending = requested_[i];
        const auto& control = controls.hands[i];
        const bool left = i == 0;
        if (!pending.device) continue;
        results[i] = {pending.object, StockGrabDispatch::NotSubmitted};
        const auto expected = pending.expectedTrigger;
        if (expected != StockTrigger::Unavailable && expected != trigger) continue;
        const bool triggerDown = control.triggerDown && expected != StockTrigger::Disabled;
        if (control.device != pending.device || !control.gripDown || triggerDown ||
            !api_->CanGrabObject(left) || CheckEquipment(pending.equipment, pending.equipmentObservation) != Status::Ok ||
            std::find(submitted_.begin(), submitted_.end(), pending.object) != submitted_.end()) continue;
        GrabTarget target{};
        if (ReadTarget(*api_, pending.object, target) != Status::Ok || target.body != pending.body ||
            target.cell != pending.cell) continue;
        api_->GrabObject(reinterpret_cast<::TESObjectREFR*>(target.reference.get()), left);
        // Move the reservation only after the native request pointer is replaced.
        submitted_[i] = pending.object;
        results[i].result = StockGrabDispatch::Submitted;
    }
    return results;
}

void StockGrabAdapter::Record(StockGrabEventKind kind, bool left, ::TESObjectREFR* object) {
    std::lock_guard lock(mutex_);
    if (!pending_.eventsComplete) return;
    if (frameThread_ != GetCurrentThreadId() || pending_.eventCount == kMaxStockGrabEvents) {
        pending_.eventsComplete = 0;
        return;
    }
    const auto identity = Identify(reinterpret_cast<RE::TESObjectREFR*>(object));
    if (!HasIdentity(identity)) {
        pending_.eventsComplete = 0;
        return;
    }
    pending_.events[pending_.eventCount++] = {kind, left ? Left : Right, identity};
}

void StockGrabAdapter::Publish(std::uint64_t epoch, std::uint64_t frame, const RuntimeTransform* handWorld,
                               std::uint32_t validMask, const StockGrabInput& controls, std::uint64_t equipmentObservation) {
    std::lock_guard lock(mutex_);
    const auto thread = GetCurrentThreadId();
    if (!api_ || !epoch || !frame || (frameThread_ && frameThread_ != thread) || !Playable()) {
        ClearFrame();
        return;
    }
    if (published_.epoch == epoch && published_.frame == frame) return;
    const bool consecutive = pending_.epoch == epoch && pending_.frame == frame - 1;
    auto next = consecutive && pending_.eventsComplete ? pending_ : StockGrabFrame{};
    const auto dispatches = consecutive ? pendingDispatches_ : Dispatches{};
    const auto configured = next.eventsComplete && priorTrigger_ == preTrigger_ && preTrigger_ == controls.trigger
        ? controls.trigger : StockTrigger::Unavailable;
    ClearFrame();
    next.structSize = sizeof(next);
    next.version = kStockGrabApiVersion;
    next.epoch = epoch;
    next.frame = frame;
    for (unsigned i = 0; i < 2; ++i) {
        auto& hand = next.hands[i];
        ObserveHiggsHand(hand, *api_, i == 0);
        if (controls.hands[i].device) {
            hand.device = controls.hands[i].device;
            hand.gripDown = controls.hands[i].gripDown;
            hand.triggerDown = controls.hands[i].triggerDown;
        }
        // CanGrabObject alone can be true while an unprocessed request still
        // exists. An event for this exact submission or loss of the world
        // identity provides a concrete point to retire the reservation.
        auto& submitted = submitted_[i];
        if (HasIdentity(submitted)) {
            const auto side = i ? Right : Left;
            const auto* events = next.events;
            const bool observed = (hand.holding && hand.held == submitted) ||
                std::any_of(events, events + next.eventCount, [side, &submitted](const auto& event) {
                    return event.physicalHand == side && event.object == submitted;
                });
            if (observed) submitted = {};
            else {
                const auto reference = RE::TESObjectREFR::LookupByHandle(submitted.referenceHandle);
                const auto* base = reference ? reference->GetBaseObject() : nullptr;
                if (!base || reference->GetFormID() != submitted.referenceFormId || base->GetFormID() != submitted.baseFormId)
                    submitted = {};
            }
        }
        if (handWorld && (validMask & (1u << i))) {
            const auto& position = handWorld[i].position;
            if (std::all_of(std::begin(position), std::end(position), [](float value) { return std::isfinite(value); })) {
                hand.poseValid = 1;
                std::copy_n(position, 3, hand.position);
            }
        }
    }
    frameThread_ = thread;
    published_ = next;
    publishedDispatches_ = dispatches;
    postTrigger_ = controls.trigger;
    configuredTrigger_ = configured;
    publishedEquipmentObservation_ = equipmentObservation;
    publishedAt_ = Clock::now();
}

void StockGrabAdapter::ClearFrame() {
    published_ = {};
    pending_ = {};
    requested_ = {};
    pendingDispatches_ = {};
    publishedDispatches_ = {};
    priorTrigger_ = preTrigger_ = postTrigger_ = configuredTrigger_ = StockTrigger::Unavailable;
    publishedEquipmentObservation_ = 0;
}

void StockGrabAdapter::Invalidate() {
    std::lock_guard lock(mutex_);
    ClearFrame();
}

bool StockGrabAdapter::Fresh() const {
    return published_.frame && Clock::now() - publishedAt_ <= kMaxFrameAge;
}

Status StockGrabAdapter::CheckEquipment(std::uint32_t form, std::uint64_t captured) const {
    if (!form) return Status::Ok;
    if (!equipmentHistory_) return Status::Unavailable;
    const auto history = equipmentHistory_->Since(form, captured);
    if (history == EquipmentHistory::Change::Unknown) return Status::Unavailable;
    auto* player = RE::PlayerCharacter::GetSingleton();
    return history == EquipmentHistory::Change::Unchanged && player && player->GetWornArmor(form, true)
        ? Status::Ok : Status::Conflict;
}

Status StockGrabAdapter::ValidateEquipment(std::uint64_t epoch, std::uint64_t frame, std::uint32_t form) {
    std::lock_guard lock(mutex_);
    if (GetCurrentThreadId() != frameThread_ || !Fresh() || !Playable()) return Status::Unavailable;
    if (epoch != published_.epoch || frame != published_.frame) return Status::Conflict;
    return CheckEquipment(form, publishedEquipmentObservation_);
}

Status StockGrabAdapter::Copy(StockGrabFrame& output, bool configured) {
    std::lock_guard lock(mutex_);
    if (!Fresh() || (configured && configuredTrigger_ == StockTrigger::Unavailable)) return Status::Unavailable;
    output = published_;
    if (configured && configuredTrigger_ == StockTrigger::Disabled) {
        for (auto& hand : output.before) hand.triggerDown = 0;
        for (auto& hand : output.hands) hand.triggerDown = 0;
    }
    return Status::Ok;
}

Status StockGrabAdapter::Request(const StockGrabRequest& request, bool configured, std::uint32_t equipment) {
    std::lock_guard lock(mutex_);
    if (GetCurrentThreadId() != frameThread_ || !Fresh() || !Playable()) return Status::Unavailable;
    if (request.epoch != published_.epoch || request.frame != published_.frame) return Status::Conflict;
    const auto handIndex = request.physicalHand - 1;
    const bool left = request.physicalHand == Left;
    if (requested_[handIndex].device || (!singlePendingPointer_ && HasIdentity(submitted_[handIndex])) ||
        requested_[1 - handIndex].object == request.object ||
        std::find(submitted_.begin(), submitted_.end(), request.object) != submitted_.end())
        return Status::Conflict;
    const auto& hand = published_.hands[handIndex];
    const auto expected = configured ? configuredTrigger_ : StockTrigger::Unavailable;
    const bool triggerDown = hand.triggerDown && expected != StockTrigger::Disabled;
    if ((configured && expected == StockTrigger::Unavailable) || !hand.device || !hand.gripDown || triggerDown ||
        !hand.canGrab || !api_->CanGrabObject(left))
        return Status::Unavailable;
    const auto worn = CheckEquipment(equipment, publishedEquipmentObservation_);
    if (worn != Status::Ok) return worn;
    GrabTarget target{};
    const auto status = ReadTarget(*api_, request.object, target);
    if (status != Status::Ok) return status;
    requested_[handIndex] = {request.object, hand.device, target.body, target.cell, equipment,
                            publishedEquipmentObservation_, expected};
    return Status::Ok;
}

Status StockGrabAdapter::CopyDispatch(const StockGrabRequest& request, StockGrabDispatch& result) {
    std::lock_guard lock(mutex_);
    if (GetCurrentThreadId() != frameThread_ || !Fresh() || !Playable()) return Status::Unavailable;
    if (request.epoch != published_.epoch || request.frame != published_.frame - 1) return Status::Conflict;
    const auto& dispatched = publishedDispatches_[request.physicalHand - 1];
    if (dispatched.object != request.object) return Status::NotFound;
    result = dispatched.result;
    return Status::Ok;
}

template<bool Configured = false>
Status BS_CALL CopyFrame(StockGrabFrame* output) noexcept {
    if (!output || output->structSize != sizeof(*output) || output->version != kStockGrabApiVersion)
        return Status::InvalidArgument;
    try { return State().Copy(*output, Configured); } catch (...) { return Status::InternalError; }
}

bool ValidRequest(const StockGrabRequest* request) noexcept {
    return request && request->structSize == sizeof(*request) && !request->reserved &&
        (request->physicalHand == Left || request->physicalHand == Right) &&
        HasIdentity(request->object) && request->epoch && request->frame;
}

Status BS_CALL RequestGrab(const StockGrabRequest* request) noexcept {
    if (!ValidRequest(request)) return Status::InvalidArgument;
    try { return State().Request(*request, false); } catch (...) { return Status::InternalError; }
}

Status BS_CALL RequestConfiguredGrab(const StockGrabRequest* request, std::uint32_t equipment) noexcept {
    if (!ValidRequest(request)) return Status::InvalidArgument;
    try { return State().Request(*request, true, equipment); } catch (...) { return Status::InternalError; }
}

Status BS_CALL ValidateEquipment(std::uint64_t epoch, std::uint64_t frame, std::uint32_t form) noexcept {
    if (!epoch || !frame || !form) return Status::InvalidArgument;
    try { return State().ValidateEquipment(epoch, frame, form); } catch (...) { return Status::InternalError; }
}

Status BS_CALL CopyDispatch(const StockGrabRequest* request, StockGrabDispatch* result) noexcept {
    if (!ValidRequest(request) || !result) return Status::InvalidArgument;
    try { return State().CopyDispatch(*request, *result); } catch (...) { return Status::InternalError; }
}
} // namespace

void BindHiggsStockGrab(HiggsPluginAPI::IHiggsInterface001& api, const EquipmentHistory& equipmentHistory) {
    State().Bind(api, equipmentHistory);
}

void InitializeHiggsStockControls() noexcept {
    try { State().InitializeControls(); } catch (...) {}
}

StockGrabInput ReadHiggsStockControls() noexcept {
    try { return State().ReadControls(); } catch (...) { return {}; }
}

void PublishHiggsStockGrabFrame(std::uint64_t epoch, std::uint64_t frame, const RuntimeTransform* handWorld,
                               std::uint32_t validMask, const StockGrabInput& controls, std::uint64_t equipmentObservation) {
    State().Publish(epoch, frame, handWorld, validMask, controls, equipmentObservation);
}

void InvalidateHiggsStockGrabFrame() noexcept {
    try { State().Invalidate(); } catch (...) {}
}

const StockGrabApi* QueryStockGrabApi(std::uint32_t version, std::uint32_t size) noexcept {
    static const StockGrabApi api{sizeof(StockGrabApi), kStockGrabApiVersion, CopyFrame<>, RequestGrab};
    static const StockGrabApi2 api2{{sizeof(StockGrabApi2), kStockGrabDispatchApiVersion, CopyFrame<>, RequestGrab}, CopyDispatch};
    static const StockGrabApi3 api3{{{sizeof(StockGrabApi3), kStockGrabConfiguredApiVersion, CopyFrame<>, RequestGrab}, CopyDispatch},
        CopyFrame<true>, RequestConfiguredGrab, ValidateEquipment};
    if (version == kStockGrabConfiguredApiVersion && size == sizeof(api3)) return &api3.base.base;
    if (version == kStockGrabDispatchApiVersion && size == sizeof(api2)) return &api2.base;
    return version == api.version && size == api.structSize ? &api : nullptr;
}
} // namespace body_slots::game
