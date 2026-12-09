#pragma once

#include <array>
#include <string>
#include <vector>

namespace kuro {

inline constexpr int kCharacterCount = 2;
inline constexpr int kProfileCount = 5;
inline constexpr int kMaxRows = 10;

enum class Page { Home, Criminal, Focus, PlayerControl, CameraFix };
enum class RowKind { Link, Choice, Adjust, Toggle, Action, Info };

enum class ActionType {
    None,
    OpenPage,
    SetProfile,
    SetScore,
    ToggleLock,
    ToggleUnlimitedFocus,
    RefillFocus,
    ToggleStoryLock,
    TogglePlayerControl,
    TogglePlayerControlVehicle,
    TogglePlayerControlReleaseMode,
    ToggleCameraFix,
    ToggleCameraFixSuppressVehicle,
    ToggleCameraFixExitCinematics,
    ToggleCameraFixDiagnostics,
    ReloadConfig,
};

enum class CameraStatusKind {
    Inactive = 0,
    Active = 1,
    Blocked = 2,
    Conflict = 3,
    Unavailable = 4,
};

struct CharacterView {
    bool available = false;
    int profile = 0;             // 0..4; -1 when the record cannot be identified
    float score = 0.0f;
    int condition = 0;
    bool locked = false;
};

struct StoryState {
    bool known = false;
    bool mission = false;
    bool cutscene = false;
};

struct PlayerControlView {
    bool available = false;
    bool standaloneConflict = false;
    bool enabled = false;
    bool vehicleEnabled = true;
    bool blendAfterSettle = false;
    bool menuPaused = false;
    std::string phase = "Idle";
    std::string status = "Inactive";
    std::string detail;
};

struct CameraFixView {
    bool available = false;
    bool standaloneConflict = false;
    bool anchorsMatched = false;
    bool detourInstalled = false;
    bool enabled = false;
    bool suppressVehicleCam = true;
    bool exitActiveCinematics = true;
    bool diagnostics = true;
    CameraStatusKind statusKind = CameraStatusKind::Inactive;
    std::string status = "Inactive";
    std::string detourDetail = "Not installed";
    std::string detail;
};

struct FeatureView {
    std::array<CharacterView, kCharacterCount> characters{};
    StoryState story;
    bool storyBlocked = false;   // Gates ONLY Criminal Profile and CameraFix (never PlayerControl or Focus)
    bool criminalAvailable = false;
    bool focusAvailable = false;
    bool focusEnabled = false;
    bool unlimitedFocus = false;
    bool storyLock = true;       // Default ON, session-only, never persisted OFF
    float focusMeter = 0.0f;
    PlayerControlView playerControl;
    CameraFixView cameraFix;
    std::string status;
};

struct Row {
    RowKind kind = RowKind::Info;
    std::string label;
    std::string value;
    std::string detail;
    bool enabled = true;
    int character = -1;
    ActionType action = ActionType::None;
    int targetPage = 0;

    bool operator==(const Row&) const = default;
};

struct MenuInput {
    bool toggleOpen = false;
    bool closeEsc = false;
    bool navUp = false;
    bool navDown = false;
    bool navLeft = false;
    bool navRight = false;
    bool confirm = false;
};

struct MenuAction {
    ActionType type = ActionType::None;
    int page = 0;
    int character = -1;
    int index = 0;
    float value = 0.0f;
};

class MenuModel {
public:
    bool open = false;
    Page page = Page::Home;
    int selected = 0;
    std::array<int, kCharacterCount> profilePick{};
    std::array<float, kCharacterCount> scorePick{};
    std::array<bool, kCharacterCount> profileKnown{};
    std::array<bool, kCharacterCount> lock{};
    bool unlimitedFocus = false;
    std::vector<Row> rows;
    std::string feedback;
    std::string hotkeyLabel = "F7";

    void rebuild(const FeatureView& view);
    MenuAction handle(const MenuInput& input);
    void setFeedback(std::string text) { feedback = std::move(text); }

    static const char* pageName(Page page);
    static const char* profileName(int index);
    static float clampScore(float value);
    static int profileFromScore(float score);
};

} // namespace kuro
