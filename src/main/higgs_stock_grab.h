#pragma once

#include "body_slots_stock_grab_api.h"
#include <array>

namespace HiggsPluginAPI { struct IHiggsInterface001; }

namespace body_slots { struct RuntimeTransform; }

namespace body_slots::game {
class EquipmentHistory;
enum class StockTrigger { Unavailable, Disabled, Enabled };
struct StockGrabControls { std::uint32_t device{}, gripDown{}, triggerDown{}; };
struct StockGrabInput {
    std::array<StockGrabControls, 2> hands{};
    StockTrigger trigger{StockTrigger::Unavailable};
};

void BindHiggsStockGrab(HiggsPluginAPI::IHiggsInterface001&, const EquipmentHistory&);
void InitializeHiggsStockControls() noexcept;
StockGrabInput ReadHiggsStockControls() noexcept;
void PublishHiggsStockGrabFrame(std::uint64_t epoch, std::uint64_t frame, const RuntimeTransform* handWorld,
                               std::uint32_t validMask, const StockGrabInput& controls, std::uint64_t equipmentObservation);
void InvalidateHiggsStockGrabFrame() noexcept;
const StockGrabApi* QueryStockGrabApi(std::uint32_t version, std::uint32_t size) noexcept;
} // namespace body_slots::game
