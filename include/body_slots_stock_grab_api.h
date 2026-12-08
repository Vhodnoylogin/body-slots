#pragma once

#include "body_slots_api.h"

namespace body_slots {
constexpr std::uint32_t kStockGrabApiVersion = 1;
constexpr std::uint32_t kStockGrabDispatchApiVersion = 2;
constexpr std::uint32_t kStockGrabConfiguredApiVersion = 3;
constexpr std::uint32_t kMaxStockGrabEvents = 16;

enum class StockGrabEventKind : std::uint32_t { Dropped = 1, Grabbed = 2 };

struct StockGrabIdentity {
    std::uint32_t referenceHandle, referenceFormId, baseFormId;
    friend bool operator==(const StockGrabIdentity&, const StockGrabIdentity&) = default;
};

struct StockGrabHand {
    StockGrabIdentity held;
    std::uint32_t holding, canGrab;
    std::uint32_t device; // 0 unavailable, physical OpenVR tracked device index + 1
    std::uint32_t gripDown, triggerDown; // Configured physical grip observation and raw trigger press; no arbitration
    std::uint32_t poseValid;
    float position[3]; // VRIK virtual-hand node in world units, valid separately from the controller
};

struct StockGrabEvent {
    StockGrabEventKind kind;
    std::uint32_t physicalHand;
    StockGrabIdentity object;
};

struct StockGrabFrame {
    std::uint32_t structSize, version, eventCount, eventsComplete;
    std::uint64_t epoch, frame; // Framework spatial scope and frame, not HIGGS input IDs
    // Left, Right. Before is usable with eventsComplete. Its button/pose sample
    // is from the preceding published frame; its HIGGS hand facts are pre-update.
    StockGrabHand before[2], hands[2];
    StockGrabEvent events[kMaxStockGrabEvents]; // Main-update callback order, never button edges
};

struct StockGrabRequest {
    std::uint32_t structSize, physicalHand;
    StockGrabIdentity object;
    std::uint32_t reserved;
    std::uint64_t epoch, frame;
};

struct StockGrabApi {
    std::uint32_t structSize, version;
    // The latest fresh post-HIGGS frame only. Overflow or missing pre-phase
    // clears eventsComplete and any event records, even if hand facts are present.
    Status (BS_CALL *CopyFrame)(StockGrabFrame*);
    // Game thread, current published frame, gripped physical controller, exact
    // world reference. Ok queues a request to be revalidated before the next
    // HIGGS update. Verify a subsequent Grabbed event and held identity
    // separately. No hand lease, input ownership or item mutation.
    Status (BS_CALL *RequestGrab)(const StockGrabRequest*);
};

enum class StockGrabDispatch : std::uint32_t { NotSubmitted = 1, Submitted = 2 };

struct StockGrabApi2 {
    StockGrabApi base;
    // Lookup of the exact admitted request in the immediately following published frame.
    // Submitted means API001 GrabObject was called, independently of whether it succeeded.
    // Missing evidence must not be used to retry a possibly submitted request.
    Status (BS_CALL *CopyDispatch)(const StockGrabRequest*, StockGrabDispatch*);
};

struct StockGrabApi3 {
    StockGrabApi2 base;
    // Same copied frame as CopyFrame, with triggerDown interpreted using
    // HIGGS EnableTrigger. The copied frame still uses version 1. Returns
    // Unavailable across an unobserved or changed policy.
    Status (BS_CALL *CopyConfiguredFrame)(StockGrabFrame*);
    // Same exact request and dispatch receipt. A nonzero armor FormID must
    // still be worn within the same observed equipment episode, including
    // immediately before native submission.
    Status (BS_CALL *RequestConfiguredGrab)(const StockGrabRequest*, std::uint32_t requiredEquipmentFormId);
    // Check current worn state and continuous equipment history for the exact
    // published frame. Consumers performing their own effect check this first.
    Status (BS_CALL *ValidateEquipment)(std::uint64_t epoch, std::uint64_t frame, std::uint32_t form);
};

static_assert(sizeof(StockGrabFrame) == 544 && sizeof(StockGrabRequest) == 40);
static_assert(sizeof(StockGrabApi) == 24 && sizeof(StockGrabApi2) == 32 && sizeof(StockGrabApi3) == 56);
static_assert(sizeof(StockGrabApi) == 24 && sizeof(StockGrabApi2) == 32);
static_assert(std::is_trivially_copyable_v<StockGrabFrame>);
using QueryStockGrabInterface = const StockGrabApi* (BS_CALL *)(std::uint32_t, std::uint32_t);
} // namespace body_slots

// Native stock build export: BodySlots_QueryStockGrabInterface(version, sizeof(StockGrabApi)).
