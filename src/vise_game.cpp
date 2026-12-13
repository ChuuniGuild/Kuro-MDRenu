#include "game_bridge.h"

#include "../sdk/vise/vise.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <windows.h>

namespace kuro {
namespace {

constexpr uint64_t kPlayerPedId       = 0x6471F11FF69D8A77ull;
constexpr uint64_t kDoesEntityExist   = 0xD1F0E9882BD42914ull;
constexpr uint64_t kGetScore          = 0xDBC5FD94E329B1B7ull;
constexpr uint64_t kSetScore          = 0x4FA3A918D3A62600ull;
constexpr uint64_t kGetProfile        = 0x6FD083FFCF8D1155ull;
constexpr uint64_t kGetCondition      = 0x8E7E5529D775CC9Full;
constexpr uint64_t kSetCondition      = 0xB99BA0E3611EFFBBull;
constexpr uint64_t kFocusEnabled      = 0xA062B76B21937A68ull;
constexpr uint64_t kFocusCharge       = 0x8C63A2329E25363Cull;
constexpr uint64_t kFocusMeter        = 0xCB46515410D66217ull;
constexpr uint64_t kIsCutscenePlaying = 0x5729033625EDA6F2ull;
// Vehicle Hotwire Bypass natives (100% verified 1.0.2.1 hashes from MIT letilav0/VISE stock menu):
constexpr uint64_t kGetVehicleUsing   = 0xE5D157829F6B52FEull;
constexpr uint64_t kSetVehDoorsLocked = 0xF8A2AA2669087595ull;
constexpr uint64_t kSetVehHotwireA    = 0xE0EF4FFB6A7C23C7ull;
constexpr uint64_t kSetVehHotwireB    = 0xEF7185CF3B34C7C6ull;
constexpr uint64_t kSetVehEngineOn    = 0x3465D18749B305EBull;
constexpr uint32_t kCharacterKeys[2]  = {0x257E5BACu, 0x2FE5AF54u};
constexpr int kFocusSlot = 0;

} // namespace

class ViseGameBridge final : public IGameBridge {
public:
    ViseGameBridge(const vise_host_api_v1* host, const mm::TargetImageMatch& target)
        : host_(host), target_(target) {}

    // Lazy native probe: called on the first live script tick where host.has_natives() is true.
    // Fails closed before probe succeeds.
    bool ensureProbed() override {
        if (probed_) return true;
        if (!host_.has_natives()) return false;
        probed_ = true;
        criminal_ = resolve("PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_VALUE", kGetScore) &&
                    resolve("PLAYER::_SET_STORY_CHARACTER_TEMPERAMENT_VALUE", kSetScore) &&
                    resolve("PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_LEVEL", kGetProfile) &&
                    resolve("PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_CONDITION", kGetCondition) &&
                    resolve("PLAYER::_SET_STORY_CHARACTER_TEMPERAMENT_CONDITION", kSetCondition);
        cutscene_ = resolve("ANIMSCENE::_IS_CUTSCENE_PLAYING", kIsCutscenePlaying);
        focus_ = resolve("PLAYER::PLAYER_PED_ID", kPlayerPedId) &&
                 resolve("ENTITY::DOES_ENTITY_EXIST", kDoesEntityExist) &&
                 resolve("PLAYER::IS_SPECIAL_ABILITY_ENABLED", kFocusEnabled) &&
                 resolve("PLAYER::_CHANGE_PED_SPECIAL_ABILITY_METER", kFocusCharge) &&
                 resolve("PLAYER::_GET_PLAYER_SPECIAL_ABILITY_METER", kFocusMeter);
        hotwire_ = resolve("PLAYER::PLAYER_PED_ID", kPlayerPedId) &&
                   resolve("ENTITY::DOES_ENTITY_EXIST", kDoesEntityExist) &&
                   resolve("PED::GET_VEHICLE_PED_IS_USING", kGetVehicleUsing) &&
                   resolve("VEHICLE::SET_VEHICLE_DOORS_LOCKED", kSetVehDoorsLocked) &&
                   resolve("VEHICLE::_SET_VEHICLE_NEEDS_KEYS", kSetVehHotwireA) &&
                   resolve("VEHICLE::_SET_VEHICLE_NEVER_UNLOCKS", kSetVehHotwireB) &&
                   resolve("VEHICLE::SET_VEHICLE_ENGINE_ON", kSetVehEngineOn);
        uint64_t hintId = 0u;
        if (host_.resolve_native_name("VISE::_SHOW_HINT", &hintId) == VISE_OK && hintId != 0u) {
            hintNative_ = hintId;
        }
        return true;
    }

    bool isProbed() const override { return probed_; }

    bool readStory(StoryState& out) override {
        out = {};
        // Fail closed before lazy live probe completes or if core target identity did not match.
        if (!probed_ || !target_.coreMatched) return false;
        __try {
            out.mission = *reinterpret_cast<const volatile uint8_t*>(target_.va(mm::kRvaMissionFlagByte)) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        if (cutscene_) {
            vise::NativeCall call;
            if (host_.invoke_native(kIsCutscenePlaying, call) == VISE_OK) {
                out.cutscene = (call.return_u64(0u) & 0xFFull) != 0u;
                out.known = true;
                return true;
            }
            // Cutscene native invocation error MUST fail closed (Unknown) immediately;
            // NEVER fall through to raw predicate on native invocation failure.
            out = {};
            return false;
        }
        __try {
            using Predicate = uint8_t(__fastcall*)();
            const auto predicate = reinterpret_cast<Predicate>(target_.va(mm::kRvaCutscenePredicate));
            out.cutscene = predicate() != 0u;
            out.known = true;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            out = {};
            return false;
        }
    }

    bool readCharacter(int index, CharacterView& out) override {
        out = {};
        if (!probed_ || !criminal_ || index < 0 || index >= 2) return false;
        const int32_t key = static_cast<int32_t>(kCharacterKeys[index]);
        vise::NativeCall profileCall;
        profileCall.push_i32(key);
        if (host_.invoke_native(kGetProfile, profileCall) != VISE_OK) return false;
        const int rawProfile = profileCall.return_i32();
        if (rawProfile == 6) return false; // the engine's unambiguous missing-record marker

        vise::NativeCall scoreCall;
        scoreCall.push_i32(key);
        if (host_.invoke_native(kGetScore, scoreCall) != VISE_OK) return false;
        vise::NativeCall conditionCall;
        conditionCall.push_i32(key);
        if (host_.invoke_native(kGetCondition, conditionCall) != VISE_OK) return false;

        out.available = true;
        out.score = scoreCall.return_f32();
        if (!std::isfinite(out.score)) return false;
        out.condition = conditionCall.return_i32();
        if (out.condition == 3) out.profile = 4;
        else if (rawProfile == 7) out.profile = 0;
        else if (rawProfile == 5) out.profile = 1;
        else if (rawProfile == 4) out.profile = 2;
        else if (rawProfile == 2) out.profile = 3;
        else out.profile = MenuModel::profileFromScore(out.score);
        return true;
    }

    bool writeCharacter(int index, int profile, float score, bool setProfile, bool setScore, int condition) override {
        if (!probed_ || !criminal_ || index < 0 || index >= 2 || profile < 0 || profile >= 5 || !std::isfinite(score)) return false;
        const int32_t key = static_cast<int32_t>(kCharacterKeys[index]);
        const int targetCondition = setProfile ? (profile == 4 ? 3 : condition) : 0;

        CharacterView before{};
        const bool hadBefore = readCharacter(index, before);

        if (setProfile) {
            if (!hadBefore || before.condition != targetCondition) {
                vise::NativeCall conditionCall;
                conditionCall.push_i32(key);
                conditionCall.push_i32(targetCondition);
                if (host_.invoke_native(kSetCondition, conditionCall) != VISE_OK) return false;
            }
        } else if (setScore) {
            // Setting a score clears Irredeemable override (condition 3 -> 0), matching Kerosene.
            if (!hadBefore || before.condition == 3) {
                vise::NativeCall conditionCall;
                conditionCall.push_i32(key);
                conditionCall.push_i32(0);
                if (host_.invoke_native(kSetCondition, conditionCall) != VISE_OK) return false;
            }
        }

        const float clamped = MenuModel::clampScore(score);
        if (setScore) {
            vise::NativeCall scoreCall;
            scoreCall.push_i32(key);
            scoreCall.push_f32(clamped);
            if (host_.invoke_native(kSetScore, scoreCall) != VISE_OK) return false;
        }

        CharacterView check{};
        if (!readCharacter(index, check)) return false;
        if (setProfile && (check.profile != profile || check.condition != targetCondition)) return false;
        if (setScore && std::fabs(check.score - clamped) >= 0.01f) return false;
        return true;
    }

    bool readFocus(bool& enabled, float& meter) override {
        enabled = false;
        meter = 0.0f;
        if (!probed_ || !focus_) return false;
        const auto ped = playerPed();
        if (!ped.valid()) return false;
        vise::NativeCall existsCall;
        existsCall.push_handle(ped);
        if (host_.invoke_native(kDoesEntityExist, existsCall) != VISE_OK || !existsCall.return_bool()) return false;
        vise::NativeCall enabledCall;
        enabledCall.push_handle(ped);
        enabledCall.push_i32(kFocusSlot);
        if (host_.invoke_native(kFocusEnabled, enabledCall) != VISE_OK) return false;
        enabled = enabledCall.return_bool();
        if (!enabled) return true;
        vise::NativeCall meterCall;
        meterCall.push_handle(ped);
        meterCall.push_i32(kFocusSlot);
        if (host_.invoke_native(kFocusMeter, meterCall) != VISE_OK) return false;
        meter = meterCall.return_f32();
        return std::isfinite(meter);
    }

    bool chargeFocus(bool requireStoryEnabled) override {
        if (!probed_ || !focus_) return false;
        bool enabled = false;
        float meter = 0.0f;
        if (!readFocus(enabled, meter) || (requireStoryEnabled && !enabled)) return false;
        const auto ped = playerPed();
        for (int i = 0; i < 12; ++i) {
            vise::NativeCall charge;
            charge.push_handle(ped);
            charge.push_i32(kFocusSlot);
            charge.push_f32(100.0f);
            charge.push_bool(true);
            charge.push_bool(false);
            if (host_.invoke_native(kFocusCharge, charge) != VISE_OK) return false;
            bool stillEnabled = false;
            float now = 0.0f;
            if (!readFocus(stillEnabled, now) || (requireStoryEnabled && !stillEnabled)) return false;
            if (now <= meter + 0.01f) return true;
            meter = now;
        }
        return true;
    }

    bool hotwireAvailable() const override {
        return probed_ && hotwire_;
    }

    bool bypassVehicleHotwire(bool& inVehicleOut) override {
        inVehicleOut = false;
        if (!probed_ || !hotwire_) return false;

        const auto ped = playerPed();
        if (!ped.valid()) return false;

        vise::NativeCall vehCall;
        vehCall.push_handle(ped);
        if (host_.invoke_native(kGetVehicleUsing, vehCall) != VISE_OK) return false;
        const auto veh = vehCall.return_handle();
        if (!veh.valid()) return false;

        vise::NativeCall existsCall;
        existsCall.push_handle(veh);
        if (host_.invoke_native(kDoesEntityExist, existsCall) != VISE_OK || !existsCall.return_bool()) {
            return false;
        }

        inVehicleOut = true;

        vise::NativeCall unlockCall;
        unlockCall.push_handle(veh);
        unlockCall.push_i32(1);
        const bool okUnlock = (host_.invoke_native(kSetVehDoorsLocked, unlockCall) == VISE_OK);

        vise::NativeCall hwACall;
        hwACall.push_handle(veh);
        hwACall.push_bool(false);
        const bool okA = (host_.invoke_native(kSetVehHotwireA, hwACall) == VISE_OK);

        vise::NativeCall hwBCall;
        hwBCall.push_handle(veh);
        hwBCall.push_bool(false);
        const bool okB = (host_.invoke_native(kSetVehHotwireB, hwBCall) == VISE_OK);

        vise::NativeCall engCall;
        engCall.push_handle(veh);
        engCall.push_bool(true);
        engCall.push_bool(true);
        engCall.push_bool(false);
        const bool okEng = (host_.invoke_native(kSetVehEngineOn, engCall) == VISE_OK);

        return okUnlock && okA && okB && okEng;
    }

    void showHint(const std::string& text) override {
        if (!probed_ || hintNative_ == 0u || text.empty()) return;
        static constexpr char kTitle[] = "Kuro MDRenu";
        std::array<char, 256> body{};
        body.fill('\0');
        std::size_t out = 0u;
        for (std::size_t i = 0u; i < text.size() && out < 255u; ++i) {
            const unsigned char c = static_cast<unsigned char>(text[i]);
            body[out++] = (c < 0x20u || c == 0x7Fu) ? ' ' : static_cast<char>(c);
        }
        // VISE::_SHOW_HINT(title_ptr, body_ptr, seconds_f32, f34, f38, f3c, f40) -> i32
        vise::NativeCall call;
        call.push_u64(reinterpret_cast<uint64_t>(kTitle));
        call.push_u64(reinterpret_cast<uint64_t>(body.data()));
        call.push_f32(3.0f);
        call.push_u32(0u);
        call.push_u32(0u);
        call.push_u32(0u);
        call.push_u32(0u);
        (void)host_.invoke_native(hintNative_, call);
    }

private:
    bool resolve(const char* name, uint64_t expected) {
        if (!host_.has_natives()) return false;
        uint64_t actual = 0;
        const vise_status_t status = host_.resolve_native_name(name, &actual);
        return status == VISE_ERR_NOT_FOUND || (status == VISE_OK && actual == expected);
    }

    vise::NativeHandle playerPed() {
        vise::NativeCall call;
        if (host_.invoke_native(kPlayerPedId, call) != VISE_OK) return {};
        return call.return_handle();
    }

    vise::Host host_;
    mm::TargetImageMatch target_;
    bool probed_ = false;
    bool criminal_ = false;
    bool focus_ = false;
    bool cutscene_ = false;
    bool hotwire_ = false;
    uint64_t hintNative_ = 0u;
};

std::unique_ptr<IGameBridge> makeViseGameBridge(const vise_host_api_v1* host, const mm::TargetImageMatch& target) {
    // Do NOT probe eagerly at VISE_PLUGIN_ENTRY; lazy-probe on first live script tick.
    return std::make_unique<ViseGameBridge>(host, target);
}

} // namespace kuro
