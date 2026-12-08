#pragma once

#include "body_slots_stock_grab_api.h"
#include <array>

namespace HiggsPluginAPI { struct IHiggsInterface001; }

namespace body_slots { struct RuntimeTransform; }

namespace body_slots::game {
struct StockGrabControls { std::uint32_t device{}, gripDown{}, triggerDown{}; };
using StockGrabInput = std::array<StockGrabControls, 2>;

void BindHiggsStockGrab(HiggsPluginAPI::IHiggsInterface001&);
void InitializeHiggsStockControls() noexcept;
StockGrabInput ReadHiggsStockControls() noexcept;
void PublishHiggsStockGrabFrame(std::uint64_t epoch, std::uint64_t frame, const RuntimeTransform* handWorld,
                               std::uint32_t validMask, const StockGrabInput& controls);
void InvalidateHiggsStockGrabFrame() noexcept;
const StockGrabApi* QueryStockGrabApi(std::uint32_t version, std::uint32_t size) noexcept;
} // namespace body_slots::game
