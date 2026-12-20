#include "vise_phone_dnd_ops.h"

namespace kuro::dnd {

bool VisePhoneDndOps::resolve(const char* name, uint64_t expected) const noexcept {
    if (!host_ || !host_.has_natives()) return false;
    uint64_t actual = 0u;
    const vise_status_t st = host_.resolve_native_name(name, &actual);
    // Strict fail-closed match: require VISE_OK AND the exact 1.0.2.1 hash (never accept NOT_FOUND).
    return st == VISE_OK && actual == expected;
}

bool VisePhoneDndOps::ensureProbed() noexcept {
    if (probed_) return ready_;
    if (!host_ || !host_.has_natives()) return false;
    probed_ = true;
    ready_  = resolve("MISC::ACTIVATE_GOAL_CONTEXT", kNativeActivateGoalContext) &&
              resolve("MISC::DEACTIVATE_GOAL_CONTEXT", kNativeDeactivateGoalContext) &&
              resolve("MISC::_ADD_CHILD_GOAL_CONTEXT", kNativeAddChildGoalContext) &&
              resolve("MISC::_REMOVE_CHILD_GOAL_CONTEXT", kNativeRemoveChildGoalContext) &&
              resolve("SCRIPT::GET_ID_OF_THIS_THREAD", kNativeGetIdOfThisThread) &&
              resolve("SCRIPT::IS_THREAD_ACTIVE", kNativeIsThreadActive) &&
              resolve("SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME", kNativeGetHashOfThisScript);
    return ready_;
}

uint32_t VisePhoneDndOps::getCurrentScriptThreadId() noexcept {
    if (!isAvailable()) return 0u;
    vise::NativeCall call;
    if (host_.invoke_native(kNativeGetIdOfThisThread, call) != VISE_OK) return 0u;
    return call.return_u32();
}

ThreadActiveQuery VisePhoneDndOps::queryScriptThreadActive(uint32_t threadId) noexcept {
    if (!isAvailable() || threadId == 0u) return ThreadActiveQuery::QueryFailed;
    // Verified 1.0.2.1 ABI at RVA 0x04469A40: 2 args (u32 threadId, bool flag = false).
    vise::NativeCall call;
    call.push_u32(threadId);
    call.push_bool(false);
    if (host_.invoke_native(kNativeIsThreadActive, call) != VISE_OK) {
        return ThreadActiveQuery::QueryFailed;
    }
    return call.return_bool() ? ThreadActiveQuery::Active : ThreadActiveQuery::Inactive;
}

uint32_t VisePhoneDndOps::getCurrentScriptNameHash() noexcept {
    if (!isAvailable()) return 0u;
    vise::NativeCall call;
    if (host_.invoke_native(kNativeGetHashOfThisScript, call) != VISE_OK) return 0u;
    return call.return_u32();
}

bool VisePhoneDndOps::addChildGoalContext(uint32_t parentHash,
                                          uint32_t childHash,
                                          uint32_t mode) noexcept {
    if (!isAvailable()) return false;
    // Verified 1.0.2.1 ABI at RVA 0x03C04490: 3 args (u32 parent, u32 child, u32 mode) -> void.
    vise::NativeCall call;
    call.push_u32(parentHash);
    call.push_u32(childHash);
    call.push_u32(mode);
    return host_.invoke_native(kNativeAddChildGoalContext, call) == VISE_OK;
}

bool VisePhoneDndOps::removeChildGoalContext(uint32_t parentHash,
                                             uint32_t childHash) noexcept {
    if (!isAvailable()) return false;
    // Verified 1.0.2.1 ABI at RVA 0x03C10B60: 2 args (u32 parent, u32 child) -> void.
    vise::NativeCall call;
    call.push_u32(parentHash);
    call.push_u32(childHash);
    return host_.invoke_native(kNativeRemoveChildGoalContext, call) == VISE_OK;
}

bool VisePhoneDndOps::activateGoalContext(uint32_t parentHash,
                                          uint32_t& returnedHandleOut) noexcept {
    returnedHandleOut = 0u;
    if (!isAvailable()) return false;
    // Verified 1.0.2.1 ABI at RVA 0x03C04220: 1 arg (u32 parent) -> u32 (parentHash echoed, or 0 if already active).
    vise::NativeCall call;
    call.push_u32(parentHash);
    if (host_.invoke_native(kNativeActivateGoalContext, call) != VISE_OK) return false;
    returnedHandleOut = call.return_u32();
    return true;
}

bool VisePhoneDndOps::deactivateGoalContext(uint32_t handle) noexcept {
    if (!isAvailable()) return false;
    // Verified 1.0.2.1 ABI at RVA 0x03C06EA0: 1 arg (u32 handle = parentHash) -> void.
    vise::NativeCall call;
    call.push_u32(handle);
    return host_.invoke_native(kNativeDeactivateGoalContext, call) == VISE_OK;
}

}  // namespace kuro::dnd
