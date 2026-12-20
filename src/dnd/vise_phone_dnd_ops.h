// vise_phone_dnd_ops.h -- Live VISE native adapter for Goal-Context Do Not Disturb (v3).
#pragma once

#include "phone_dnd.h"

#include "../../sdk/vise/vise.hpp"

#include <cstdint>

namespace kuro::dnd {

// Verified 1.0.2.1 native IDs (natives.1.0.2.1.json + byte-verified handlers in game exe).
inline constexpr uint64_t kNativeActivateGoalContext    = 0xA2BD4F18E965537Bull;  // MISC::ACTIVATE_GOAL_CONTEXT
inline constexpr uint64_t kNativeDeactivateGoalContext  = 0xEB6E2CA502645108ull;  // MISC::DEACTIVATE_GOAL_CONTEXT
inline constexpr uint64_t kNativeAddChildGoalContext    = 0xB08642659114809Dull;  // MISC::_ADD_CHILD_GOAL_CONTEXT
inline constexpr uint64_t kNativeRemoveChildGoalContext = 0x98681D8AAD9781C2ull;  // MISC::_REMOVE_CHILD_GOAL_CONTEXT
inline constexpr uint64_t kNativeGetIdOfThisThread      = 0x9410969FAAADA3CBull;  // SCRIPT::GET_ID_OF_THIS_THREAD
inline constexpr uint64_t kNativeIsThreadActive         = 0x27059BE8B91651C9ull;  // SCRIPT::IS_THREAD_ACTIVE
inline constexpr uint64_t kNativeGetHashOfThisScript    = 0xA3D9B69F43D36D80ull;  // SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME

class VisePhoneDndOps final : public IPhoneDndGoalContextOps {
public:
    explicit constexpr VisePhoneDndOps(vise::Host host = {}) noexcept : host_(host) {}

    void setHost(vise::Host host) noexcept {
        host_   = host;
        probed_ = false;
        ready_  = false;
    }

    // Lazy native probe: call on first live script tick where host.has_natives() is true.
    // Never probe eagerly inside VISE_PLUGIN_ENTRY.
    bool ensureProbed() noexcept;

    [[nodiscard]] bool isAvailable() const noexcept override { return probed_ && ready_; }
    [[nodiscard]] uint32_t getCurrentScriptThreadId() noexcept override;
    [[nodiscard]] ThreadActiveQuery queryScriptThreadActive(uint32_t threadId) noexcept override;
    [[nodiscard]] uint32_t getCurrentScriptNameHash() noexcept override;
    [[nodiscard]] bool addChildGoalContext(uint32_t parentHash,
                                           uint32_t childHash,
                                           uint32_t mode) noexcept override;
    [[nodiscard]] bool removeChildGoalContext(uint32_t parentHash,
                                              uint32_t childHash) noexcept override;
    [[nodiscard]] bool activateGoalContext(uint32_t parentHash,
                                           uint32_t& returnedHandleOut) noexcept override;
    [[nodiscard]] bool deactivateGoalContext(uint32_t handle) noexcept override;

private:
    [[nodiscard]] bool resolve(const char* name, uint64_t expected) const noexcept;

    vise::Host host_{};
    bool       probed_ = false;
    bool       ready_  = false;
};

}  // namespace kuro::dnd
