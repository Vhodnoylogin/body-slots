#pragma once

namespace RE {
class PlayerCharacter;
class NiAVObject;
class TESObjectCELL;
}

namespace body_slots::game::vrik {
struct Scene {
    RE::PlayerCharacter* player{};
    RE::NiAVObject* root{};
    RE::TESObjectCELL* cell{};
};

bool Installed() noexcept;
// Borrowed observations for the caller's current game update phase.
Scene ReadPlayerScene();
RE::NiAVObject* ReadHandNode(RE::NiAVObject& root, bool left);
} // namespace body_slots::game::vrik
