#pragma once
#include <cstdint>
#include <limits>

namespace body_slots::detail {

// Advances only on a real main-phase observation. The caller retains the named
// objects across observations so a recycled pointer cannot continue an old dwell.
class StandaloneRegionScope {
public:
    struct Scene {
        std::uint64_t save{};
        const void* body{};
        const void* world{};
        std::uint32_t cell{};
        bool operator==(const Scene&) const = default;
        bool Complete() const noexcept { return save && body && world && cell; }
    };

    bool Playable() const noexcept { return playableSave_ != 0; }
    bool AwaitingInitialScene() const noexcept { return initialSave_ != 0; }

    void EnableInitialScene(std::uint64_t save) noexcept {
        if (!initialClosed_ && !initialSave_) initialSave_ = save;
    }

    std::uint64_t ObserveInitialScene(Scene scene) noexcept {
        if (!initialSave_ || scene.save != initialSave_ || !scene.Complete()) {
            initialScene_ = {};
            return 0;
        }
        if (scene != initialScene_) {
            initialScene_ = scene;
            return 0;
        }
        playableSave_ = scene.save;
        CloseInitialScene();
        return Observe(scene);
    }

    void BeforeReset(std::uint64_t currentSave) noexcept {
        CloseInitialScene();
        saveBeforeReset_ = currentSave;
        playableSave_ = 0;
        scene_ = {};
    }

    void LoadFinished(bool success, std::uint64_t currentSave) noexcept {
        CloseInitialScene();
        playableSave_ = success && saveBeforeReset_ && currentSave != saveBeforeReset_ ? currentSave : 0;
        saveBeforeReset_ = 0;
        scene_ = {};
    }

    template<class ReadScene>
    std::uint64_t ObserveFrame(ReadScene&& readScene) noexcept {
        if (!Playable()) return Observe({});
        try { return Observe(readScene()); } catch (...) { return Observe({}); }
    }

    std::uint64_t Observe(Scene scene) noexcept {
        if (scene.save != playableSave_ || !scene.Complete()) {
            scene_ = {};
            return 0;
        }
        if (scene == scene_) return epoch_;
        if (epoch_ == std::numeric_limits<std::uint64_t>::max()) return 0;
        scene_ = scene;
        return ++epoch_;
    }

private:
    void CloseInitialScene() noexcept {
        initialClosed_ = true;
        initialSave_ = 0;
        initialScene_ = {};
    }

    Scene scene_{}, initialScene_{};
    std::uint64_t playableSave_{}, epoch_{}, saveBeforeReset_{}, initialSave_{};
    bool initialClosed_{};
};
}
