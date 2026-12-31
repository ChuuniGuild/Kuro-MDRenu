#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mm {

inline constexpr const char* kPluginName    = "Kuro MDRenu";
inline constexpr const char* kPluginVersion = "0.2.4";
inline constexpr const char* kPluginAuthor  = "Chuuni";
inline constexpr const char* kBanner        = "Kuro MDRenu 0.2.4 (VISE)";

// Target binary identity: Americas / Sun VIulcan 1.0.2.1 (Helios 4.2)
inline constexpr const char* kExpectedExeSha256 =
    "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993";
inline constexpr uint32_t kExpectedPeImageSize = 184995840u;  // 0x0B06D000
inline constexpr uint32_t kExpectedCoffStamp   = 0x6AF783D4u;
inline constexpr uint64_t kPreferredImageBase  = 0x140000000ull;

// Byte-verified 1.0.2.1 RVAs (VA - 0x140000000)
// Core tier read-only globals:
inline constexpr uint32_t kRvaTempManagerPtr    = 0x0A94B7A8u;  // StoryCharacterManager* global
inline constexpr uint32_t kRvaActivePlayerPed      = 0x0AB56E38u;  // Active CPed* (0x140BF0840 & PLAYER_PED_ID)
inline constexpr uint32_t kRvaPedPoolPtr           = 0x0ABB6918u;  // Ped pool descriptor (0x1451CCAF0)
inline constexpr uint32_t kRvaMissionFlagByte      = 0x09E40E38u;  // uint8_t mission flag
inline constexpr uint32_t kRvaActionCategoriesByte = 0x09E24F51u;  // uint8_t global _DISABLE/_REENABLE_PLAYER_ACTION_CATEGORIES byte (read-only)

// Core tier code anchors (8 anchors):
inline constexpr uint32_t kRvaTempResolver      = 0x01B36C20u;  // Read-only SwissTable lookup(key)
inline constexpr uint32_t kRvaGetValueImpl      = 0x04516290u;  // _GET_STORY_CHARACTER_TEMPERAMENT_VALUE impl
inline constexpr uint32_t kRvaSetValueImpl      = 0x0450FB70u;  // _SET_STORY_CHARACTER_TEMPERAMENT_VALUE impl
inline constexpr uint32_t kRvaActivePedRecord   = 0x00BF0840u;  // Active CPed* -> record lookup wrapper
inline constexpr uint32_t kRvaFindRecByPed      = 0x051CCAF0u;  // SwissTable scan matching CPed* via pedPool
inline constexpr uint32_t kRvaFindRecByPedPool  = 0x051CCB77u;  // pedPool load inside 0x1451CCAF0
inline constexpr uint32_t kRvaMissionFlagSetter = 0x03E95DE0u;  // SET_MISSION_FLAG impl (shared with CameraFix)
inline constexpr uint32_t kRvaCutscenePredicate = 0x01D7B350u;  // bool __fastcall() cutscene predicate (shared)

// CameraFix detour tier code anchors (6 additional anchors; 14 unique anchors total):
inline constexpr uint32_t kRvaVehicleCamSetter  = 0x03CE3340u;  // void __fastcall(bool) vehicle cinematic setter
inline constexpr uint32_t kRvaCamMgrGetter      = 0x04E761D0u;  // mov rax, [rip+...]; ret
inline constexpr uint32_t kRvaHeadshotRegister  = 0x03CDF8F0u;  // optional pass-through observer only
inline constexpr uint32_t kRvaVehicleNativeHash = 0x03CD092Du;  // movabs rcx, 0x3D071693B6654C41
inline constexpr uint32_t kRvaTimeScaleImpl     = 0x03E957B0u;  // anchor only (NEVER hooked!)
inline constexpr uint32_t kRvaCamContextUpdate  = 0x05069930u;  // SM3 ContextUpdate(ctx, forceFlag, allowStop)

// Unlock, Inventory & Diagnostics tier (5 BSS globals + 18 code anchors; 31 unique anchors total):
inline constexpr uint32_t kRvaUnlockMgrPtr          = 0x0A922F90u;  // g_unlock_mgr* (BSS singleton)
inline constexpr uint32_t kRvaUnlockDispatcherPtr   = 0x07BD5A40u;  // Unlock-key dispatcher sorted array ptr (stride 0x40)
inline constexpr uint32_t kRvaUnlockDispatcherCount = 0x07BD5A48u;  // Unlock-key dispatcher u16 entry count
inline constexpr uint32_t kRvaInvalidTxSentinel     = 0x0AB3CD80u;  // u32 invalid inventory transaction sentinel
inline constexpr uint32_t kRvaInvalidGuid16         = 0x0ABB6900u;  // 16-byte default/invalid inventory GUID
inline constexpr uint32_t kRvaUnlockLookupPtr       = 0x0093E950u;  // u8* (mgr, u32 id)
inline constexpr uint32_t kRvaUnlockReadFlags       = 0x0093E920u;  // bool (mgr, u32 id, u8 mask)
inline constexpr uint32_t kRvaUnlockEnsureEntry     = 0x02B24F80u;  // void* (mgr, u32 id)
inline constexpr uint32_t kRvaUnlockSetFlags        = 0x02B25A80u;  // void (mgr, u32 id, u8* state, u8 val)
inline constexpr uint32_t kRvaUnlockWriteFlagsByte  = 0x02B25AE0u;  // void (u8* state, u32 id, u8 val)
inline constexpr uint32_t kRvaUnlockMarkPersist     = 0x02B25F00u;  // void (mgr, u32 id)
inline constexpr uint32_t kRvaLocalPlayerInventory  = 0x02EDE700u;  // CInventory* () (read-only walk root)
inline constexpr uint32_t kRvaItemDefLookup         = 0x03338D40u;  // const void* (u32 pathsetHash)
inline constexpr uint32_t kRvaPathsetStepLookup     = 0x03338DB0u;  // const void* (u32 pathId)
inline constexpr uint32_t kRvaBankBalance           = 0x00B7C940u;  // int64_t (void* inv)
inline constexpr uint32_t kRvaTotalMoney            = 0x00B7CAA0u;  // int64_t (void* inv)
inline constexpr uint32_t kRvaUnlockDispatcherBulk  = 0x02AD1BD0u;  // anchor gating 0x07BD5A40 / 0x07BD5A48 read
inline constexpr uint32_t kRvaInvTxBegin            = 0x02EC2410u;  // void* (inv, u32 reason, u8 flag, u32 srcCtx)
inline constexpr uint32_t kRvaInvAddItemOpInit      = 0x02EBA520u;  // void* (op, item, qty, parentGuid, slot, ...)
inline constexpr uint32_t kRvaInvAddItemOpAppend    = 0x015A4F20u;  // bool (tx, op, u8 flag)
inline constexpr uint32_t kRvaInvAddItemOpDtor      = 0x00BFE920u;  // void (op)
inline constexpr uint32_t kRvaInvTxSubmit           = 0x00DAABA0u;  // void (inv, u32* outTxId, void** inOutTx)
inline constexpr uint32_t kRvaUnlockIsUnlocked      = 0x01500390u;  // bool (u32 id); opt-in read-only poll observer target
inline constexpr std::size_t kUnlockIsUnlockedNearPatchLen = 6u;    // 56 57 48 83 EC 28 (push rsi; push rdi; sub rsp, 0x28)

// Camera Diagnostics tier (read-only globals + 5 opt-in DevMode-only observer anchors; 42 unique anchors total):
inline constexpr uint32_t kRvaCharSwapFlagByte     = 0x098F84A8u;  // uint8_t PLAYER::_GET_PLAYER_CHARACTER_SWAP_ACTIVE (NOT a mission flag!)
inline constexpr uint32_t kRvaTimeScaleLockByte    = 0x098F8278u;  // uint8_t time-scale lock byte (read-only)
inline constexpr uint32_t kRvaTimeScaleClampMode   = 0x0AB778B0u;  // uint32_t time-scale clamp mode switch (read-only)
inline constexpr uint32_t kRvaTimeScaleClampFloats = 0x06DD88F0u;  // 6 floats [0x6DD88F0..0x6DD8908] (read-only)
inline constexpr uint32_t kRvaTimeScaleEffectHead  = 0x0A9EC928u;  // void* time-scale effect list head (read-only)
inline constexpr uint32_t kRvaDirectorVariantByte  = 0x099FD464u;  // uint8_t director variant selector (read-only)
inline constexpr uint32_t kRvaDirectorSingletonPtr = 0x099FD478u;  // void* cinematic director singleton ptr (read-only)
inline constexpr uint32_t kRvaDirectorVtblA        = 0x065ADF90u;  // Variant A director vtable RVA
inline constexpr uint32_t kRvaDirectorVtblB        = 0x065AE0B0u;  // Variant B director vtable RVA
inline constexpr uint32_t kRvaForceCinRenderImpl   = 0x03CE3370u;  // void (bool render, bool extra); opt-in read-only observer
inline constexpr uint32_t kRvaAudioSlowmoActImpl   = 0x04C10C20u;  // void (u32 modeHash); opt-in read-only observer
inline constexpr uint32_t kRvaAudioSlowmoDeactImpl = 0x04C0C450u;  // void (u32 modeHash); opt-in read-only observer
inline constexpr uint32_t kRvaPlayBehaviourById    = 0x04166C40u;  // u64 (camMgr*, u32 behavId, float blend, u32 mode, u32 arg5); read-only observer
inline constexpr uint32_t kRvaPushBehaviourStack   = 0x05761F60u;  // u64 (camMgr*, behavRes*, float blend, u32 mode, u32 arg5); read-only observer
inline constexpr std::size_t kForceCinRenderNearPatchLen    = 6u;  // 56 53 48 83 EC 28 (push rsi; push rbx; sub rsp, 0x28)
inline constexpr std::size_t kAudioSlowmoNearPatchLen       = 7u;  // 56 48 83 EC 20 89 CE (push rsi; sub rsp, 0x20; mov esi, ecx)
inline constexpr std::size_t kPlayBehaviourByIdNearPatchLen = 6u;  // 56 57 48 83 EC 38 (push rsi; push rdi; sub rsp, 0x38)
inline constexpr std::size_t kPushBehaviourNearPatchLen     = 8u;  // 41 57 41 56 41 55 41 54 (push r15..r12)

// Byte-verified CameraManager runtime offsets & SM1 (0x04167AF0) behaviour class hashes
inline constexpr uint32_t kCamMgrOffActiveCamObj   = 0x230u;       // void* active camera object
inline constexpr uint32_t kCamMgrOffStackDepth     = 0x244u;       // uint32_t behaviour stack depth
inline constexpr uint32_t kCamMgrOffCurBehavPtr    = 0x250u;       // void* current behaviour pointer
inline constexpr uint32_t kCamMgrOffAuthState      = 0x258u;       // uint32_t authoritative camera state (3=gameplay, 1=cinematic)
inline constexpr uint32_t kCamMgrOffBehavHolder    = 0x298u;       // void* holder -> [[camMgr+0x298]] = u32 behaviour hash
inline constexpr uint32_t kCamMgrOffPrevCamObj     = 0x2B0u;       // void* previous camera object
inline constexpr uint32_t kCamBehavHashCombat      = 0xBAEE1CD8u;  // SM1 class 0 (+0x3F0 / +0x3F3): combat killcam
inline constexpr uint32_t kCamBehavHashVehicle     = 0x8EDAEADBu;  // SM1 class 1 (+0x3F1 / +0x3F4): vehicle slow-mo cinematic
inline constexpr uint32_t kCamBehavHashClass2      = 0xCE4830CBu;  // SM1 class 2 (+0x3F2 / +0x3F5): third cinematic class

// Vehicle Diagnostics tier (2 .data globals + 5 read-only code anchors; zero hooks/writes):
inline constexpr uint32_t kRvaStoredVehCount       = 0x0A4B9C2Cu;  // uint32_t stored-vehicle-state registry entry count
inline constexpr uint32_t kRvaStoredVehArrayPtr    = 0x0A4B9C30u;  // uintptr_t* stored-vehicle-state entry pointer array
inline constexpr uint32_t kRvaVehHandleToEntity    = 0x00D35050u;  // void* __fastcall(const EntityHandle16*) -> CEntity* (veh)
inline constexpr uint32_t kRvaVehIdToCVehicle      = 0x04FC0920u;  // void* __fastcall(uint32_t entityId) -> CVehicle*
inline constexpr uint32_t kRvaVehIdToKeysObj       = 0x050572A0u;  // void* __fastcall(uint32_t entityId) -> keys sub-object
inline constexpr uint32_t kRvaVehIdToEventsObj     = 0x008A1820u;  // void* __fastcall(uint32_t entityId) -> events sub-object
inline constexpr uint32_t kRvaStoredVehDetailed    = 0x01B67140u;  // anchor gating 0x0A4B9C2C / 0x0A4B9C30 reads

// DevMode Experimental Vehicle Registration tier (4 .data globals + 8 code anchors; 50 unique anchors pre-observer):
inline constexpr uint32_t kRvaItemDbModelMgr       = 0x0A922F30u;  // ItemDB model->item-keys index manager ptr (read-only)
inline constexpr uint32_t kRvaItemDbArena          = 0x0AB83EC0u;  // ItemDB offset-arena base ptr (read-only)
inline constexpr uint32_t kRvaItemDbMgr            = 0x0ABB75A0u;  // ItemDB main sorted-row manager ptr (+0x58 rows, +0x60 u16 count, stride 0x68)
inline constexpr uint32_t kRvaKeysEntitledTable    = 0x07C331C8u;  // uint8_t* vehicle keys entitlement byte table (indexed by entityId & 0x1FFFF)
inline constexpr uint32_t kRvaVehIdToInvComp       = 0x04E68150u;  // void* __fastcall(uint32_t entityId) -> vehicle inv component (+0x2E0 item, +0x304/+0x308 mods)
inline constexpr uint32_t kRvaModelItemKeysImpl    = 0x04AAFC20u;  // anchor gating 0x0A922F30 / 0x0AB83EC0 model->item lookup
inline constexpr uint32_t kRvaInvRemoveItem        = 0x02EC0D10u;  // void __fastcall(void* invPlus190, uint32_t* outTxId, void* itemPtr, uint32_t reason)
inline constexpr uint32_t kRvaItemDbFind           = 0x00B1ED80u;  // anchor gating 0x0ABB75A0 ItemDB sorted-row lookup
inline constexpr uint32_t kRvaKeysSetEntitled      = 0x00767D60u;  // void __fastcall(void* keysObj, uint32_t entityId) -> syncs KeysObj bit 22 + callback
inline constexpr uint32_t kRvaKeysEntitledSet      = 0x056F0CD0u;  // void __fastcall(uint32_t entityId, uint8_t entitled) -> sets bit 1 in 0x07C331C8 table
inline constexpr uint32_t kRvaVehIdToBindComp      = 0x050DA490u;  // void* __fastcall(uint32_t entityId) -> slot-0x59 item-bind comp (+0x1030 invId, +0x1038 guid16; call in-place only)
inline constexpr uint32_t kRvaVehBindSetter        = 0x05DE4A50u;  // void __fastcall(void* compSlot59, uint32_t invId, const void* rawGuid16) -> binds verbatim + slot-0x77 notify

// DevMode read-only Pay 'n' Spray observer tier (4 additional 32B anchors; 54 unique anchors pre-ScriptVM; zero startup patches):
inline constexpr uint32_t kRvaInvRemoveWorker      = 0x01794D60u;  // CInventory remove worker (8B atomic near-relay steal)
inline constexpr uint32_t kRvaTreeAddEntry         = 0x01113190u;  // Vehicle/item tree-add entry (7B atomic near-relay steal)
inline constexpr uint32_t kRvaTreeAddRecurse       = 0x02EB6790u;  // Recursive tree-add child worker (8B atomic near-relay steal)
inline constexpr uint32_t kRvaTreeAddValidate      = 0x02EB65C0u;  // Per-line tree-add validator (6B atomic near-relay steal)
inline constexpr std::size_t kInvAddOpInitNearPatchLen   = 8u;
inline constexpr std::size_t kInvRemoveWorkNearPatchLen  = 8u;
inline constexpr std::size_t kTreeAddEntryNearPatchLen   = 7u;
inline constexpr std::size_t kTreeAddRecurseNearPatchLen = 8u;
inline constexpr std::size_t kTreeAddValNearPatchLen     = 6u;

// DevMode experimental Game PnS Script VM tier (2 code anchors around TLS load + 3 .data globals; 56 unique anchors total):
inline constexpr uint32_t kRvaScriptCall               = 0x03DE1F10u;  // scrThread script_call entry (21B prefix before 9B TLS load)
inline constexpr uint32_t kRvaScriptCallSuffix         = 0x03DE1F2Eu;  // script_call 16B suffix immediately after 9B TLS load
inline constexpr uint32_t kRvaScriptTlsIndex           = 0x06E08B2Cu;  // PE TLS AddressOfIndex slot
inline constexpr uint32_t kRvaScriptLoadedPrograms     = 0x0AB76980u;  // Diagnostic-only loaded scrProgram table pointer (16B entries)
inline constexpr uint32_t kRvaScriptLoadedProgramCount = 0x0AB76988u;  // Diagnostic-only loaded scrProgram table count (u16)
inline constexpr uint32_t kRvaScriptYoungHeap          = 0x0ABCE178u;  // Script VM young heap base pointer
inline constexpr uint32_t kRvaScriptOldHeap            = 0x0ABCE1E8u;  // Script VM old heap base pointer

// Saved Vehicles plate compatibility tier (5 additional 16B anchors; 61 unique anchors total; reuses kRvaVehHandleToEntity + kRvaVehIdToInvComp):
inline constexpr uint32_t kRvaVehEcsToVisualC16        = 0x04EC8C40u;  // uintptr_t(uint32_t ecsHandle) -> C16 visual comp (+0x08 tagged owner)
inline constexpr uint32_t kRvaPlateDataFromOwner       = 0x0037D880u;  // uintptr_t(void* taggedOwner) -> CPlateData (0x90 bytes)
inline constexpr uint32_t kRvaPlateSetText             = 0x038A34C0u;  // int(void* plateData, const char* text, int, int maxLen)
inline constexpr uint32_t kRvaPlateGetDecodedText      = 0x012941F0u;  // const char*(void* plateData) -> decoded 8-char plate string
inline constexpr uint32_t kRvaPlateApplyShader         = 0x03D3B2B0u;  // void(void* taggedOwner, void* plateData) -> uploads plate glyphs to shader

// Byte-verified SwissTable & StoryCharacterRecord layout (proven from 0x141B36C20 & 0x1451CCAF0)
inline constexpr uint32_t kMgrOffConfigObj      = 0x140u;
inline constexpr uint32_t kMgrOffBucketCount    = 0x148u;
inline constexpr uint32_t kMgrOffBucketsPtr     = 0x150u;
inline constexpr uint32_t kBucketHeaderSize     = 0x10u;
inline constexpr uint32_t kSlotsPerBucket       = 16u;
inline constexpr uint32_t kSlotStride           = 0x170u;
inline constexpr uint32_t kBucketStride         = 0x1710u;
inline constexpr uint32_t kEntryOffKey          = 0x00u;
inline constexpr uint32_t kEntryOffObject       = 0x08u;
inline constexpr uint32_t kObjOffPedHandle      = 0x00u;
inline constexpr uint32_t kObjOffScoreFloat     = 0x144u;
inline constexpr uint32_t kObjOffCondition      = 0x148u;
inline constexpr uint32_t kMaxSafeBucketCount   = 4096u;

// Ped pool descriptor layout (proven from 0x1451CCB84..0x1451CCBC9)
inline constexpr uint32_t kPedPoolOffEntries    = 0x00u;
inline constexpr uint32_t kPedPoolOffStride     = 0x08u;
inline constexpr uint32_t kPedPoolOffFlags      = 0x28u;
inline constexpr uint32_t kPedPoolOffReqMask    = 0x30u;
inline constexpr uint32_t kPedHandleEmpty       = 0x1FFFFu;
inline constexpr uint32_t kPedHandleIndexMask   = 0x1FFFFu;
inline constexpr uint32_t kPedHandleGenMask     = 0xFFFE0000u;
inline constexpr uint32_t kPedFlagGenMask       = 0x07FE0000u;

// Verified VISE 1.0.2.1 native hashes (core subset + DevMode Combat/Weapon snapshot subset)
inline constexpr uint64_t kNatGetTempValue             = 0xDBC5FD94E329B1B7ull;
inline constexpr uint64_t kNatSetTempValue             = 0x4FA3A918D3A62600ull;
inline constexpr uint64_t kNatGetCurrentPedWeapon      = 0x465FE2ABC5781BB4ull;
inline constexpr uint64_t kNatIsWeaponAGun             = 0x114246A28FA41D68ull;
inline constexpr uint64_t kNatIsWeaponMeleeWeapon      = 0x2BDFBF256A6C7C23ull;
inline constexpr uint64_t kNatGetWeaponTypeGroup       = 0xAE6600DA1235EB35ull;
inline constexpr uint64_t kNatIsWeaponSelectionDis     = 0x1DCC2C16FEAFF6BFull;
inline constexpr uint64_t kNatIsPlayerFreeAiming       = 0xB41E31626C906982ull;
inline constexpr uint64_t kNatIsPedInMeleeCombat       = 0xE152AEA6B1DF64D3ull;
inline constexpr uint64_t kNatGetInteriorFromEntity    = 0xA89B909E4BE89767ull;
inline constexpr uint64_t kNatGetTempLevel      = 0x6FD083FFCF8D1155ull;
inline constexpr uint64_t kNatGetTempCondition  = 0x8E7E5529D775CC9Full;
inline constexpr uint64_t kNatIsTempLow         = 0x4C95611645602345ull;
inline constexpr uint64_t kNatIsTempMedium      = 0x6CCA5195C8F61FA8ull;
inline constexpr uint64_t kNatIsTempHigh        = 0x80DAB6C990766F75ull;
inline constexpr uint64_t kNatIsCutscenePlaying = 0x5729033625EDA6F2ull;

// Exact byte-verified 1.0.2.1 core anchors (8) from the target executable (SHA-256 e95020b2...a08993)
inline constexpr std::array<uint8_t, 24> kBytesTempResolver = {
    0x56u, 0x57u, 0x48u, 0x8Bu, 0x15u, 0x7Fu, 0x4Bu, 0xE1u,
    0x08u, 0x8Bu, 0x82u, 0x48u, 0x01u, 0x00u, 0x00u, 0x48u,
    0x85u, 0xC0u, 0x0Fu, 0x84u, 0xB5u, 0x00u, 0x00u, 0x00u
};

inline constexpr std::array<uint8_t, 24> kBytesGetValueImpl = {
    0x48u, 0x83u, 0xECu, 0x28u, 0xE8u, 0x87u, 0x09u, 0x62u,
    0xFDu, 0x48u, 0x85u, 0xC0u, 0x74u, 0x0Du, 0xC5u, 0xFAu,
    0x10u, 0x80u, 0x44u, 0x01u, 0x00u, 0x00u, 0x48u, 0x83u
};

inline constexpr std::array<uint8_t, 24> kBytesSetValueImpl = {
    0x48u, 0x83u, 0xECu, 0x38u, 0xC5u, 0xF8u, 0x29u, 0x74u,
    0x24u, 0x20u, 0xC5u, 0xF8u, 0x28u, 0xF1u, 0xE8u, 0x9Du,
    0x70u, 0x62u, 0xFDu, 0x48u, 0x85u, 0xC0u, 0x74u, 0x08u
};

inline constexpr std::array<uint8_t, 12> kBytesActivePedRecord = {
    0x48u, 0x8Bu, 0x0Du, 0xF1u, 0x65u, 0xF6u, 0x09u, 0xE9u,
    0xA4u, 0xC2u, 0x5Du, 0x04u
};

inline constexpr std::array<uint8_t, 20> kBytesFindRecByPed = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x8Bu,
    0x15u, 0xABu, 0xECu, 0x77u, 0x05u, 0x8Bu, 0x82u, 0x48u,
    0x01u, 0x00u, 0x00u, 0x48u
};

inline constexpr std::array<uint8_t, 15> kBytesFindRecByPedPool = {
    0x4Cu, 0x8Bu, 0x1Du, 0x9Au, 0x9Du, 0x9Eu, 0x05u, 0x49u,
    0x83u, 0xC1u, 0x10u, 0x31u, 0xC0u, 0x8Bu, 0x5Cu
};

inline constexpr std::array<uint8_t, 15> kBytesMissionSetter = {
    0x38u, 0x0Du, 0x52u, 0xB0u, 0xFAu, 0x05u, 0x74u, 0x06u,
    0x88u, 0x0Du, 0x4Au, 0xB0u, 0xFAu, 0x05u, 0xC3u
};

inline constexpr std::array<uint8_t, 14> kBytesCutscenePred = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x30u, 0xE8u, 0x26u, 0x00u,
    0x00u, 0x00u, 0x84u, 0xC0u, 0x74u, 0x1Du
};

// Exact byte-verified 1.0.2.1 CameraFix detour tier anchors (5 additional; 13 unique total)
inline constexpr std::array<uint8_t, 38> kBytesVehicleSetter = {
    0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x89u, 0xCBu, 0xE8u,
    0x84u, 0x2Eu, 0x19u, 0x01u, 0x8Au, 0x88u, 0xF7u, 0x03u,
    0x00u, 0x00u, 0xC0u, 0xE3u, 0x05u, 0x80u, 0xE1u, 0xDFu,
    0x08u, 0xD9u, 0x88u, 0x88u, 0xF7u, 0x03u, 0x00u, 0x00u,
    0x48u, 0x83u, 0xC4u, 0x20u, 0x5Bu, 0xC3u
};

inline constexpr std::array<uint8_t, 8> kBytesCamMgrGetter = {
    0x48u, 0x8Bu, 0x05u, 0xA1u, 0xB2u, 0xA4u, 0x04u, 0xC3u
};

inline constexpr std::array<uint8_t, 15> kBytesHeadshotReg = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x38u,
    0x48u, 0x8Bu, 0x01u, 0x48u, 0x8Bu, 0x49u, 0x08u
};

inline constexpr std::array<uint8_t, 10> kBytesVehNativeHash = {
    0x48u, 0xB9u, 0x41u, 0x4Cu, 0x65u, 0xB6u, 0x93u, 0x16u, 0x07u, 0x3Du
};

inline constexpr std::array<uint8_t, 16> kBytesTimeScaleImpl = {
    0x48u, 0x83u, 0xECu, 0x18u, 0xC5u, 0xF8u, 0x29u, 0x34u,
    0x24u, 0x80u, 0x3Du, 0xB8u, 0x2Au, 0xA6u, 0x05u, 0x00u
};

inline constexpr std::array<uint8_t, 16> kBytesCamContextUpdate = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x28u,
    0x48u, 0x89u, 0xCEu, 0x8Au, 0x49u, 0x34u, 0x89u, 0xD5u
};

// Exact byte-verified 1.0.2.1 Unlock Manager tier anchors (6 additional; 19 unique total)
inline constexpr std::array<uint8_t, 11> kBytesUnlockLookupPtr = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x48u, 0x8Du, 0x71u, 0x28u
};

inline constexpr std::array<uint8_t, 11> kBytesUnlockReadFlags = {
    0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x83u, 0x79u, 0x04u, 0x00u, 0x44u, 0x89u
};

inline constexpr std::array<uint8_t, 14> kBytesUnlockEnsureEntry = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0x90u
};

inline constexpr std::array<uint8_t, 13> kBytesUnlockSetFlags = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u,
    0xECu, 0x20u, 0x4Du, 0x85u, 0xC0u
};

inline constexpr std::array<uint8_t, 13> kBytesUnlockWriteFlagsByte = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x38u, 0x44u, 0x88u,
    0x01u, 0x41u, 0xF6u, 0xC0u, 0x02u
};

inline constexpr std::array<uint8_t, 12> kBytesUnlockMarkPersist = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x48u, 0x41u, 0xB0u,
    0x01u, 0x89u, 0xD7u, 0x48u
};

inline constexpr std::array<uint8_t, 12> kBytesLocalPlayerInventory = {
    0x48u, 0x8Bu, 0x05u, 0x31u, 0x87u, 0xC7u, 0x07u, 0x48u,
    0x85u, 0xC0u, 0x74u, 0x0Bu
};

inline constexpr std::array<uint8_t, 12> kBytesItemDefLookup = {
    0x56u, 0x48u, 0x8Bu, 0x05u, 0x58u, 0xE8u, 0x87u, 0x07u,
    0x48u, 0x85u, 0xC0u, 0x74u
};

inline constexpr std::array<uint8_t, 12> kBytesPathsetStepLookup = {
    0x56u, 0x48u, 0x8Bu, 0x05u, 0xE8u, 0xE7u, 0x87u, 0x07u,
    0x48u, 0x85u, 0xC0u, 0x74u
};

inline constexpr std::array<uint8_t, 16> kBytesBankBalance = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x28u, 0x48u, 0x85u,
    0xC9u, 0x74u, 0x33u, 0xBAu, 0x83u, 0x70u, 0x40u, 0x7Cu
};

inline constexpr std::array<uint8_t, 16> kBytesTotalMoney = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x48u,
    0x85u, 0xC9u, 0x74u, 0x51u, 0x48u, 0x89u, 0xCEu, 0xE8u
};

inline constexpr std::array<uint8_t, 14> kBytesUnlockDispatcherBulk = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0xD0u
};

inline constexpr std::array<uint8_t, 16> kBytesInvTxBegin = {
    0x48u, 0x83u, 0xECu, 0x28u, 0x89u, 0xD0u, 0x48u, 0x8Du,
    0x54u, 0x24u, 0x27u, 0x44u, 0x88u, 0x02u, 0x41u, 0x89u
};

inline constexpr std::array<uint8_t, 16> kBytesInvAddItemOpInit = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u,
    0x48u, 0x81u, 0xECu, 0x48u, 0x01u, 0x00u, 0x00u, 0x44u
};

inline constexpr std::array<uint8_t, 16> kBytesInvAddItemOpAppend = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x53u, 0x48u, 0x81u, 0xECu,
    0x18u, 0x02u, 0x00u, 0x00u, 0x48u, 0x8Du, 0x5Cu, 0x24u
};

inline constexpr std::array<uint8_t, 16> kBytesInvAddItemOpDtor = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u, 0x53u, 0x48u,
    0x83u, 0xECu, 0x20u, 0x48u, 0x8Du, 0x05u, 0xAEu, 0xB8u
};

inline constexpr std::array<uint8_t, 16> kBytesInvTxSubmit = {
    0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x48u,
    0x89u, 0xD6u, 0x49u, 0x8Bu, 0x10u, 0x48u, 0x8Du, 0x1Du
};

inline constexpr std::array<uint8_t, 16> kBytesUnlockIsUnlocked = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x28u, 0x48u, 0x8Bu,
    0x3Du, 0xF3u, 0x2Bu, 0x42u, 0x09u, 0x89u, 0xCEu, 0x89u
};

// Exact byte-verified 1.0.2.1 Camera Diagnostics observer anchors (5 additional; 36 unique total)
inline constexpr std::array<uint8_t, 16> kBytesForceCinRenderImpl = {
    0x56u, 0x53u, 0x48u, 0x83u, 0xECu, 0x28u, 0x89u, 0xD3u,
    0x89u, 0xCEu, 0xE8u, 0x51u, 0x2Eu, 0x19u, 0x01u, 0x80u
};

inline constexpr std::array<uint8_t, 16> kBytesAudioSlowmoActImpl = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x20u, 0x89u, 0xCEu, 0x31u,
    0xC9u, 0xE8u, 0x22u, 0x65u, 0xD6u, 0xFCu, 0x89u, 0xC1u
};

inline constexpr std::array<uint8_t, 16> kBytesAudioSlowmoDeactImpl = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x20u, 0x89u, 0xCEu, 0x31u,
    0xC9u, 0xE8u, 0xF2u, 0xACu, 0xD6u, 0xFCu, 0x89u, 0xC1u
};

inline constexpr std::array<uint8_t, 16> kBytesPlayBehaviourById = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x38u, 0xC5u, 0xF8u,
    0x29u, 0x74u, 0x24u, 0x20u, 0x89u, 0xD0u, 0x48u, 0x8Bu
};

inline constexpr std::array<uint8_t, 16> kBytesPushBehaviourStack = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x48u
};

// Exact byte-verified 1.0.2.1 Vehicle Diagnostics read-only tier anchors (5 additional; 42 unique total)
inline constexpr std::array<uint8_t, 16> kBytesVehHandleToEntity = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x20u, 0xE8u, 0x76u, 0x22u,
    0x70u, 0xFFu, 0x48u, 0x85u, 0xC0u, 0x74u, 0x1Eu, 0x48u
};

inline constexpr std::array<uint8_t, 16> kBytesVehIdToCVehicle = {
    0xB8u, 0x11u, 0x05u, 0x00u, 0x00u, 0x48u, 0x8Du, 0x15u,
    0x84u, 0xEAu, 0xBFu, 0x05u, 0xC4u, 0xE2u, 0x78u, 0xF7u
};

inline constexpr std::array<uint8_t, 32> kBytesVehIdToKeysObj = {
    0x89u, 0xC8u, 0x25u, 0x00u, 0x00u, 0x3Eu, 0x00u, 0x3Du,
    0x00u, 0x00u, 0x04u, 0x00u, 0x75u, 0x3Au, 0x81u, 0xE1u,
    0xFFu, 0xFFu, 0x01u, 0x00u, 0x0Fu, 0xAFu, 0x0Du, 0x29u,
    0x6Du, 0xB6u, 0x05u, 0x48u, 0x8Bu, 0x05u, 0x2Eu, 0x6Du
};

inline constexpr std::array<uint8_t, 32> kBytesVehIdToEventsObj = {
    0x89u, 0xC8u, 0x25u, 0x00u, 0x00u, 0x3Eu, 0x00u, 0x3Du,
    0x00u, 0x00u, 0x04u, 0x00u, 0x75u, 0x3Au, 0x81u, 0xE1u,
    0xFFu, 0xFFu, 0x01u, 0x00u, 0x0Fu, 0xAFu, 0x0Du, 0xA9u,
    0xC7u, 0x31u, 0x0Au, 0x48u, 0x8Bu, 0x05u, 0xAEu, 0xC7u
};

inline constexpr std::array<uint8_t, 16> kBytesStoredVehDetailed = {
    0x8Bu, 0x05u, 0xE6u, 0x2Au, 0x95u, 0x08u, 0x48u, 0x85u,
    0xC0u, 0x74u, 0x21u, 0x48u, 0x8Bu, 0x15u, 0xDEu, 0x2Au
};

// Exact byte-verified 1.0.2.1 DevMode Vehicle Registration anchors (6 additional; 48 unique pre-observer)
inline constexpr std::array<uint8_t, 32> kBytesVehIdToInvComp = {
    0x89u, 0xC8u, 0x25u, 0x00u, 0x00u, 0x3Eu, 0x00u, 0x3Du,
    0x00u, 0x00u, 0x04u, 0x00u, 0x75u, 0x3Au, 0x81u, 0xE1u,
    0xFFu, 0xFFu, 0x01u, 0x00u, 0x0Fu, 0xAFu, 0x0Du, 0x79u,
    0x5Eu, 0xD5u, 0x05u, 0x48u, 0x8Bu, 0x05u, 0x7Eu, 0x5Eu
};

inline constexpr std::array<uint8_t, 32> kBytesModelItemKeysImpl = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0x48u,
    0x02u, 0x00u, 0x00u, 0x48u, 0x8Bu, 0x05u, 0xF6u, 0x32u,
    0xE7u, 0x05u, 0x80u, 0x78u, 0x20u, 0x01u, 0x75u, 0x06u
};

inline constexpr std::array<uint8_t, 32> kBytesInvRemoveItem = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x28u,
    0x49u, 0x8Bu, 0x00u, 0x48u, 0x89u, 0xD6u, 0x48u, 0x89u,
    0xCBu, 0x4Cu, 0x89u, 0xC1u, 0xBAu, 0xD3u, 0x07u, 0xD3u,
    0x4Du, 0x44u, 0x89u, 0xCDu, 0x4Cu, 0x89u, 0xC7u, 0xFFu
};

inline constexpr std::array<uint8_t, 32> kBytesItemDbFind = {
    0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x28u, 0x89u, 0xD6u,
    0x48u, 0x89u, 0xCFu, 0xE8u, 0x80u, 0xFBu, 0xE1u, 0xFFu,
    0x84u, 0xC0u, 0x74u, 0x13u, 0x89u, 0xF1u, 0xE8u, 0x35u,
    0xAAu, 0x81u, 0x02u, 0x48u, 0x85u, 0xFFu, 0x0Fu, 0x94u
};

inline constexpr std::array<uint8_t, 32> kBytesKeysSetEntitled = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x53u, 0x48u, 0x83u, 0xECu,
    0x28u, 0x48u, 0x89u, 0xCEu, 0x89u, 0xD1u, 0xE8u, 0xDDu,
    0xB9u, 0x74u, 0x04u, 0x31u, 0xDBu, 0xBFu, 0x00u, 0x00u,
    0x00u, 0x00u, 0x48u, 0x85u, 0xC0u, 0x75u, 0x22u, 0x8Bu
};

inline constexpr std::array<uint8_t, 32> kBytesKeysEntitledSet = {
    0x81u, 0xE1u, 0xFFu, 0xFFu, 0x01u, 0x00u, 0x81u, 0xF9u,
    0xFFu, 0xFFu, 0x01u, 0x00u, 0x74u, 0x17u, 0x48u, 0x8Bu,
    0x05u, 0xE3u, 0x24u, 0x54u, 0x02u, 0x00u, 0xD2u, 0x44u,
    0x8Au, 0x04u, 0x08u, 0x41u, 0x80u, 0xE0u, 0xFDu, 0x44u
};

inline constexpr std::array<uint8_t, 32> kBytesVehIdToBindComp = {
    0xB8u, 0x11u, 0x05u, 0x00u, 0x00u, 0x48u, 0x8Du, 0x15u,
    0x14u, 0x4Fu, 0xAEu, 0x05u, 0xC4u, 0xE2u, 0x78u, 0xF7u,
    0xC1u, 0x4Cu, 0x69u, 0xC0u, 0x38u, 0x02u, 0x00u, 0x00u,
    0x41u, 0x8Bu, 0x44u, 0x10u, 0x14u, 0x85u, 0xC0u, 0x74u
};

inline constexpr std::array<uint8_t, 32> kBytesVehBindSetter = {
    0x48u, 0x83u, 0xECu, 0x28u, 0x89u, 0x91u, 0x30u, 0x10u,
    0x00u, 0x00u, 0xC4u, 0xC1u, 0x78u, 0x10u, 0x00u, 0xC5u,
    0xF8u, 0x11u, 0x81u, 0x38u, 0x10u, 0x00u, 0x00u, 0x48u,
    0x8Bu, 0x41u, 0x08u, 0x48u, 0x83u, 0xE0u, 0xF0u, 0x74u
};

// Exact byte-verified 1.0.2.1 DevMode Pay 'n' Spray observer anchors (4 additional; 54 unique total)
inline constexpr std::array<uint8_t, 32> kBytesInvRemoveWorker = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u,
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x58u,
    0x8Bu, 0x2Du, 0x0Au, 0x80u, 0x3Au, 0x09u, 0x4Cu, 0x8Bu,
    0x71u, 0x08u, 0x48u, 0x89u, 0xD6u, 0x49u, 0x89u, 0xCFu
};

inline constexpr std::array<uint8_t, 32> kBytesTreeAddEntry = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x56u, 0x57u, 0x53u, 0x48u,
    0x83u, 0xECu, 0x40u, 0x4Cu, 0x89u, 0xCEu, 0x4Du, 0x89u,
    0xC6u, 0x48u, 0x89u, 0xD7u, 0x48u, 0x89u, 0xCBu, 0xE8u,
    0x64u, 0xB7u, 0x82u, 0xFFu, 0x84u, 0xC0u, 0x74u, 0x24u
};

inline constexpr std::array<uint8_t, 32> kBytesTreeAddRecurse = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x81u, 0xECu, 0x30u, 0x01u, 0x00u,
    0x00u, 0x48u, 0x8Bu, 0xBCu, 0x24u, 0x98u, 0x01u, 0x00u,
    0x00u, 0x4Cu, 0x8Bu, 0xB4u, 0x24u, 0x90u, 0x01u, 0x00u
};

inline constexpr std::array<uint8_t, 32> kBytesTreeAddValidate = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u,
    0xECu, 0x20u, 0x48u, 0x83u, 0x79u, 0x10u, 0x00u, 0x4Cu,
    0x89u, 0xC6u, 0x48u, 0x89u, 0xD7u, 0x48u, 0x89u, 0xCBu,
    0x4Cu, 0x8Du, 0x71u, 0x10u, 0x74u, 0x22u, 0x48u, 0x83u
};

inline constexpr std::array<uint8_t, 21> kBytesScriptCall = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x30u, 0x48u, 0x8Bu,
    0x41u, 0x08u, 0x48u, 0x89u, 0xCEu
};

inline constexpr std::array<uint8_t, 16> kBytesScriptCallSuffix = {
    0x4Cu, 0x89u, 0xCBu, 0x44u, 0x89u, 0xC5u, 0x49u, 0x89u,
    0xD6u, 0x44u, 0x8Bu, 0xB8u, 0x48u, 0x03u, 0x00u, 0x00u
};

inline constexpr std::array<uint8_t, 16> kBytesVehEcsToVisualC16 = {
    0x89u, 0xC8u, 0x25u, 0x00u, 0x00u, 0x3Eu, 0x00u, 0x3Du,
    0x00u, 0x00u, 0x04u, 0x00u, 0x75u, 0x3Au, 0x81u, 0xE1u
};

inline constexpr std::array<uint8_t, 16> kBytesPlateDataFromOwner = {
    0x48u, 0x83u, 0xE1u, 0xF0u, 0x48u, 0x8Bu, 0x41u, 0x28u,
    0x48u, 0x85u, 0xC0u, 0x74u, 0x12u, 0x8Bu, 0x88u, 0x54u
};

inline constexpr std::array<uint8_t, 16> kBytesPlateSetText = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u,
    0x55u, 0x53u, 0x48u, 0x83u, 0xB9u, 0x88u, 0x00u, 0x00u
};

inline constexpr std::array<uint8_t, 16> kBytesPlateGetDecodedText = {
    0x48u, 0x8Bu, 0x81u, 0x88u, 0x00u, 0x00u, 0x00u, 0x48u,
    0x8Du, 0x91u, 0x80u, 0x00u, 0x00u, 0x00u, 0x48u, 0x89u
};

inline constexpr std::array<uint8_t, 16> kBytesPlateApplyShader = {
    0x48u, 0x83u, 0xE1u, 0xF0u, 0x48u, 0x8Bu, 0x41u, 0x28u,
    0x48u, 0x85u, 0xC0u, 0x74u, 0x15u, 0x49u, 0x89u, 0xD0u
};

enum class Scope : uint8_t {
    Off      = 0,
    FreeRoam = 1,
    Always   = 2,
};

enum class GuardState : uint8_t {
    Inactive = 0,
    Active   = 1,
    Unknown  = 2,
};

inline constexpr const char* guardStateName(GuardState g) noexcept {
    switch (g) {
    case GuardState::Inactive: return "inactive";
    case GuardState::Active:   return "active";
    case GuardState::Unknown:  return "unknown";
    default:                   return "unknown";
    }
}

}  // namespace mm
