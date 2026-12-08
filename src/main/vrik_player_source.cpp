#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <RE/Skyrim.h>
#include <Windows.h>
#include "vrik_player_source.h"

namespace body_slots::game::vrik {
bool Installed() noexcept {
    return GetModuleHandleW(L"vrik.dll") != nullptr;
}

Scene ReadPlayerScene() {
    auto* player = RE::PlayerCharacter::GetSingleton();
    return player ? Scene{player, player->Get3D(false), player->GetParentCell()} : Scene{};
}

RE::NiAVObject* ReadHandNode(RE::NiAVObject& root, bool left) {
    return root.GetObjectByName(RE::BSFixedString(left ? "NPC L Hand [LHnd]" : "NPC R Hand [RHnd]"));
}
} // namespace body_slots::game::vrik
