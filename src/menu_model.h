#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace kuro {

inline constexpr int kCharacterCount = 2;
inline constexpr int kProfileCount = 5;
inline constexpr int kMaxRows = 14;
inline constexpr const char* kDevModeWarning =
    "Don't report issues with this on unless told to do so.";
// Camera capture is independent of the retired unlock dumps and Cyberpunk page.
inline constexpr bool kEnableDevCameraGrab = true;
inline constexpr bool kEnableLegacyDevDumps = false;

enum class Page {
    Home,
    Criminal,
    Focus,
    PlayerControl,
    CameraFix,
    RestrictedAreas,
    SavedVehicles,
    SavedVehicleDetail,
    SavedVehicleNamePrompt,
    SavedVehicleDeleteConfirm,
    ToolsUnlocks,
    CyberpunkWip,
};

enum class NamePromptMode : uint8_t {
    None = 0,
    SaveNew,
    RenameExisting,
};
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
    TogglePlayerControlActivateMode,
    TogglePlayerControlReleaseMode,
    ToggleCameraFix,
    ToggleCameraFixSuppressVehicle,
    ToggleCameraFixSuppressCombat,
    ToggleCameraFixExitCinematics,
    ToggleCameraFixDiagnostics,
    ToggleRestrictedAreas,
    ToggleRestrictedUseWeapons,
    ToggleRestrictedAttackAnyone,
    ToggleRestrictedSpareStory,
    ToggleRestrictedStealCars,
    BypassVehicleHotwire,
    UnlockBankAccount,
    UnlockWorkshops,
    ToggleUnlockPollRecord,
    DumpUnlockSnapshot,
    DumpVehicleInfo,
    RegisterCurrentVehiclePns,
    RegisterCurrentVehiclePnsDev,
    TogglePaynSprayObserver,
    TriggerPhoneTraceGrab,
    TogglePhoneAutoGrab,
    TriggerCombatTraceGrab,
    ToggleCombatAutoGrab,
    TogglePhoneDnd,
    DumpCameraSnapshot,
    ToggleCameraTraceRecord,
    ToggleCameraAutoGrab,
    SaveCurrentVehicle,
    SavedVehiclesPrevPage,
    SavedVehiclesNextPage,
    OpenSavedVehicleDetail,
    OpenSavedVehicleRename,
    SavedVehiclePickPreset,
    SavedVehiclePickChar,
    SavedVehicleNameBackspace,
    SavedVehicleNameClear,
    CommitSavedVehicleName,
    CancelSavedVehicleName,
    SpawnSavedVehicle,
    ApplySavedVehicleToCurrent,
    OverwriteSavedVehicle,
    OpenSavedVehicleDeleteConfirm,
    ConfirmDeleteSavedVehicle,
    AddMoreSavedVehicleSlots,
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
    bool toggleActivate = false;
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
    bool suppressCombatCam = true;
    bool exitActiveCinematics = true;
    bool diagnostics = true;
    CameraStatusKind statusKind = CameraStatusKind::Inactive;
    std::string status = "Inactive";
    std::string detourDetail = "Not installed";
    std::string detail;
    bool        cameraTraceEnabled      = false;
    bool        cameraDiagReady         = false;
    bool        cameraTraceRecording    = false;
    bool        cameraAutoGrab          = false;
    bool        cameraRollingArmed      = false;
    uint32_t    cameraTraceRemainingSec = 0u;
    std::string cameraDumpKeyLabel{};
};

struct ToolsUnlocksView {
    bool        hotwireAvailable    = false;
    std::string hotwireKeyLabel     = "L";
    bool        unlockEngineReady    = false;
    bool        unlockPollReady      = false;
    bool        unlockPollHostHooked = false;
    bool        unlockTableLoaded    = false;
    uint32_t    workshopsConfigured = 0u;
    uint32_t    workshopsUnlocked   = 0u;
    bool        bankInventoryLoaded = false;
    bool        bankReady           = false;
    bool        bankSeeding         = false;
    int64_t     bankBalance         = 0;
    bool        pollRecording       = false;
    uint32_t    pollRemainingSec    = 0u;
    bool        vehicleRegPnsReady       = false;
    bool        vehicleRegPnsBusy        = false;
    bool        vehicleRegPnsFaulted     = false;
    bool        vehicleRegPnsDevReady    = false;
    bool        vehicleRegPnsDevBusy     = false;
    bool        vehicleRegPnsDevFaulted  = false;
    bool        unlockTraceEnabled       = false;
    bool        vehicleDiagEnabled       = false;
    bool        paynSprayTraceEnabled    = false;
    bool        paynSprayObsReady        = false;
    bool        paynSprayObsActive   = false;
    uint32_t    paynSprayObsElapsedS = 0u;
    uint32_t    paynSprayObsEvents   = 0u;
    std::string paynSprayObsKeyLabel{};
    bool        phoneTraceOptIn       = false;
    bool        phoneTraceActive      = false;
    bool        phoneDndArmed         = false;
    bool        phoneDndActive        = false;
    bool        phoneDndPending       = false;
    bool        phoneDndFaulted       = false;
    bool        phoneTraceCapturing   = false;
    bool        phoneTraceAutoGrab    = true;
    bool        phoneDndEnabled       = false;
    uint32_t    phoneTraceRemSec      = 0u;
    uint32_t    phoneTraceSitesOk     = 0u;
    uint32_t    phoneTraceSitesTotal  = 0u;
    uint32_t    phoneTraceSavedCount  = 0u;
    uint64_t    phoneDndBlockedCount  = 0u;
    std::string phoneTraceKeyLabel{};
    std::string phoneTraceError{};
    std::string phoneDndError{};
    bool        combatTraceOptIn      = false;
    bool        combatTraceActive     = false;
    bool        combatTraceAutoGrab   = false;
    bool        combatTraceCapturing  = false;
    uint32_t    combatTraceRemSec     = 0u;
    uint32_t    combatTraceSitesOk    = 0u;
    uint32_t    combatTraceSitesTotal = 0u;
    uint32_t    combatTraceSavedCount = 0u;
    uint32_t    combatTraceAutoSaved  = 0u;
    std::string combatTraceKeyLabel   = "O";
    std::string combatTraceError{};
    bool        viseTracerAvailable  = false;
    std::string unlockEngineDetail;
    std::string unlockPollDetail;
};

struct RestrictedAreasView {
    bool        enabled              = false;
    bool        useWeapons           = true;
    bool        attackAnyone         = true;
    bool        spareStoryCharacters = true;
    bool        stealCars            = true;
    bool        installed            = false;
    bool        unavailable          = false;
    bool        active               = false;
    bool        blockedByStory       = false;
    int         inPlace              = 0;
    int         total                = 47;
    int64_t     lifts                = 0;
    std::string status               = "OFF";
    std::string why;
};

struct SavedVehicleSummary {
    int         slotIndex  = 0;
    std::string name;
    std::string modelLabel;
    std::string plateText;
    uint64_t    modelHash  = 0u;
    uint32_t    slotCount  = 0u;
    uint32_t    partCount  = 0u;
    uint32_t    kitHash    = 0u;
};

struct SavedVehiclesView {
    bool                             loaded                  = true;
    bool                             writable                = true;
    int                              slotCapacity            = 10;
    bool                             captureReady            = false;
    bool                             spawnReady              = false;
    bool                             vmodsSupported          = false;
    bool                             plateTextSupported      = false;
    bool                             spawnBusy               = false;
    bool                             inVehicle               = false;
    uint64_t                         currentVehicleModelHash = 0u;
    std::string                      errorDetail;
    std::vector<SavedVehicleSummary> entries;
};

struct FeatureView {
    std::array<CharacterView, kCharacterCount> characters{};
    StoryState story;
    bool storyBlocked = false;   // Gates Criminal Profile, CameraFix, Restricted Areas, Unlock writes, and Saved Vehicle Spawn/Apply
    bool criminalAvailable = false;
    bool focusAvailable = false;
    bool focusEnabled = false;
    bool unlimitedFocus = false;
    bool storyLock = true;       // Default ON, session-only, never persisted OFF
    bool devMode = false;        // Default OFF from KuroMDRenu.ini [General] DevMode
    float focusMeter = 0.0f;
    PlayerControlView playerControl;
    CameraFixView cameraFix;
    RestrictedAreasView restrictedAreas;
    SavedVehiclesView savedVehicles;
    ToolsUnlocksView toolsUnlocks;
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
    std::string targetName;
};

class MenuModel {
public:
    bool open = false;
    Page page = Page::Home;
    int selected = 0;
    int savedVehiclesPage = 0;
    std::string selectedSavedVehicleName;
    NamePromptMode namePromptMode = NamePromptMode::None;
    std::string namePromptOriginalName;
    std::string namePromptDraft;
    int namePromptPresetIdx = 0;
    int namePromptCharIdx = 0;
    std::array<int, kCharacterCount> profilePick{};
    std::array<float, kCharacterCount> scorePick{};
    std::array<bool, kCharacterCount> profileKnown{};
    std::array<bool, kCharacterCount> lock{};
    bool unlimitedFocus = false;
    std::vector<Row> rows;
    std::string feedback;
    std::string hotkeyLabel = "F11";

    void rebuild(const FeatureView& view);
    MenuAction handle(const MenuInput& input);
    void setFeedback(std::string text) { feedback = std::move(text); }

    static const char* pageName(Page page);
    static const char* profileName(int index);
    static float clampScore(float value);
    static int profileFromScore(float score);
    static float presetScoreForProfile(int profile);
};

} // namespace kuro
