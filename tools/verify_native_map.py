#!/usr/bin/env python3
"""Verify all 147 unique native IDs (+ VISE::_SHOW_HINT, VISE::_CREATE_VEHICLE), 61 unique anchors, 10 CT prologues, 62 RA sites, Kerosene vmods sig, PE identity, and forbidden patterns."""
import hashlib
import json
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXPECTED_EXE_SHA256 = "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993"

# 147 unique Americas 1.0.2.1 native IDs across Kuro (11), PlayerControl (+22), CameraFix/Diag (+9), Hotwire (+4), VehicleDiag (+38), VehicleReg (+17), GamePns (+4), menu input (+1), SavedVehicles (+22), Goal-Context DnD v3 (+5), No Restricted Areas (+6), and DevMode Combat Trace V2 snapshots (+8)
EXPECTED_NATIVES = {
    "PAD::DISABLE_CONTROL_ACTION": 0xF863094301664992,
    # Kuro core (11)
    "PLAYER::PLAYER_PED_ID": 0x6471F11FF69D8A77,
    "ENTITY::DOES_ENTITY_EXIST": 0xD1F0E9882BD42914,
    "PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_VALUE": 0xDBC5FD94E329B1B7,
    "PLAYER::_SET_STORY_CHARACTER_TEMPERAMENT_VALUE": 0x4FA3A918D3A62600,
    "PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_LEVEL": 0x6FD083FFCF8D1155,
    "PLAYER::_GET_STORY_CHARACTER_TEMPERAMENT_CONDITION": 0x8E7E5529D775CC9F,
    "PLAYER::_SET_STORY_CHARACTER_TEMPERAMENT_CONDITION": 0xB99BA0E3611EFFBB,
    "PLAYER::IS_SPECIAL_ABILITY_ENABLED": 0xA062B76B21937A68,
    "PLAYER::_CHANGE_PED_SPECIAL_ABILITY_METER": 0x8C63A2329E25363C,
    "PLAYER::_GET_PLAYER_SPECIAL_ABILITY_METER": 0xCB46515410D66217,
    "ANIMSCENE::_IS_CUTSCENE_PLAYING": 0x5729033625EDA6F2,
    # PlayerControl (+22 unique)
    "ENTITY::IS_ENTITY_DEAD": 0x18AFB44582A4E077,
    "PED::IS_PED_RAGDOLL": 0xA7E3A4AAB81B1688,
    "PED::SET_PED_CAN_RAGDOLL": 0xA95AB1D54ED7C88F,
    "PED::_REQUEST_RAGDOLL_FOR_PED": 0x54B629567F80CD9A,
    "PED::_UNBLOCK_PED_GETUP": 0x6D7347397E589D74,
    "PED::_BLOCK_PED_GETUP_FOR_TIME": 0xC3085EDD7CED87A3,
    "PED::_IS_RAGDOLL_TIMER_ACTIVE_FOR_PED": 0x65E43BCA5614451F,
    "CAMERA::GET_GAMEPLAY_CAM_ROT": 0xA7D6A859FDAD2D4A,
    "ENTITY::GET_ENTITY_SPEED": 0x5ACC207E04945AEF,
    "ENTITY::GET_ENTITY_SPEED_VECTOR": 0x95BE623A0D24F67E,
    "ENTITY::SET_ENTITY_VELOCITY": 0x91692E90E3664484,
    "ENTITY::FREEZE_ENTITY_POSITION": 0x294E68AB82610485,
    "ENTITY::GET_ENTITY_PROOFS": 0x05EF7715930F2528,
    "ENTITY::SET_ENTITY_PROOFS": 0x9076F4470511F663,
    "ENTITY::APPLY_FORCE_TO_ENTITY": 0xCCC0F63B0EA170A2,
    "PED::IS_PED_IN_ANY_VEHICLE": 0xE2DA35F466854298,
    "PED::GET_VEHICLE_PED_IS_USING": 0xE5D157829F6B52FE,
    "ENTITY::GET_ENTITY_MODEL": 0x6DEF2C9A2589560C,
    "MISC::GET_MODEL_DIMENSIONS": 0x2FAB58182347222A,
    "ENTITY::IS_ENTITY_IN_AIR": 0xB68DFF497791C813,
    "ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND": 0x5F709C16F2C4A451,
    "PHYSICS::ACTIVATE_PHYSICS": 0x0F1DF8CF8EFCEE52,
    # CameraFix & read-only Camera Diagnostics (+9 unique)
    "CAMERA::_FORCE_CINEMATIC_VEHICLE_CAM": 0x3D071693B6654C41,
    "CAMERA::IS_CINEMATIC_CAM_RENDERING": 0xCE552407408387F8,
    "CAMERA::_TRIGGER_CINEMATIC_CAM_EXIT": 0x2C3F3E766539A5C9,
    "CAMERA::IS_CINEMATIC_IDLE_CAM_RENDERING": 0x7A1B32DF74B52D9A,
    "CAMERA::IS_GAMEPLAY_CAM_RENDERING": 0xB7CB1BED799F158E,
    "CAMERA::IS_GAMEPLAY_HINT_ACTIVE": 0xFDDC69CD2E8ECC64,
    "CAMERA::_IS_VEHICLE_CAM_RENDERING": 0x7989721DEFD1FBB7,
    "CAMERA::GET_GAMEPLAY_CAM_FOV": 0x311391AF095691A5,
    "CAMERA::GET_FINAL_RENDERED_CAM_FOV": 0xE1AF7095FB508868,
    # Vehicle Hotwire Bypass (+4 unique; verified 1.0.2.1 hashes from MIT letilav0/VISE stock menu)
    "VEHICLE::SET_VEHICLE_DOORS_LOCKED": 0xF8A2AA2669087595,
    "VEHICLE::_SET_VEHICLE_NEEDS_KEYS": 0xE0EF4FFB6A7C23C7,
    "VEHICLE::_SET_VEHICLE_NEVER_UNLOCKS": 0xEF7185CF3B34C7C6,
    "VEHICLE::SET_VEHICLE_ENGINE_ON": 0x3465D18749B305EB,
    # Vehicle Diagnostics read-only dump (+16 unique; verified 1.0.2.1 hashes)
    "PED::_GET_LAST_VEHICLE_PED_WAS_USING": 0x1BAF6545A8D34CFD,
    "PLAYER::GET_PLAYERS_LAST_VEHICLE": 0xF4F4E615D069188D,
    "VEHICLE::GET_CLOSEST_VEHICLE": 0xC9BAE7E4AD0BA2FC,
    "ENTITY::GET_ENTITY_COORDS": 0x6C660BB25792A0F9,
    "VEHICLE::IS_VEHICLE_STOLEN": 0x14E9193CDDCCA2CF,
    "VEHICLE::GET_VEHICLE_CLASS": 0xB9A1D69F41F0839E,
    "VEHICLE::IS_VEHICLE_DRIVEABLE": 0xF09D8C864792D64E,
    "VEHICLE::GET_VEHICLE_ENGINE_HEALTH": 0xBC4DDF7E6F240053,
    "VEHICLE::GET_VEHICLE_BODY_HEALTH": 0x81CC3E91BDEEC47A,
    "VEHICLE::_VEHICLE_IS_KEY_LOCKED": 0x4ED3FB8C7EAA94AF,
    "VEHICLE::_SUPPORTS_VEHICLE_KEYS": 0xD7975CEE62DF45D9,
    "VEHICLE::GET_VEHICLE_DOOR_LOCK_STATUS": 0xB0DB962C379802EB,
    "VEHICLE::GET_VEHICLE_PLATE_TYPE": 0x326D86CE4371B078,
    "VEHICLE::_IS_VEHICLE_TREATED_AS_MISSION": 0x12AA8DACC19C47DC,
    "ENTITY::IS_ENTITY_A_MISSION_ENTITY": 0xB24B442EEC7E6F09,
    "PED::_IS_PED_OPERATING_STOLEN_VEHICLE": 0xEC62D94C3159124C,
    "VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE": 0xA94B764BC661FD57,
    "PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE": 0x822CE9FAF9E9B7DE,
    "VEHICLE::_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED": 0x55884961C95B8932,
    "VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE": 0x5F92584040AFFA8B,
    "VEHICLE::_GET_ITEM_VARIANT": 0x3B68CCEB6494CEB8,
    "DECORATOR::DECOR_IS_REGISTERED_AS_TYPE": 0x3F960D8D8DCAAD87,
    "DECORATOR::DECOR_EXIST_ON": 0xCB9B2320262E3240,
    "DECORATOR::DECOR_GET_BOOL": 0x8E544E68210C0E4F,
    "DECORATOR::DECOR_GET_INT": 0x889D0264BB249D8D,
    "AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG": 0x33E332430C7D36D3,
    "ENTITY::_GET_OWNED_ENTITY": 0x1717D2008BA47666,
    "PLAYER::GET_PLAYER_INDEX": 0x26A8372BB81C7A4F,
    "PLAYER::_GET_PLAYER_CHARACTER_HASH": 0x6BB683FC651CCE47,
    "AUDIO::_GET_ENTITY_RADIO_IS_ON": 0x2D6C7D8A73506B74,
    "AUDIO::_GET_ENTITY_RADIO_STATION": 0x383462BD52AD0E50,
    "VEHICLE::IS_BIG_VEHICLE": 0x3B8DE6D73078E050,
    "ITEMDATABASE::ITEMDATABASE_FILLOUT_ITEM_INFO": 0x4023EC4D016F5443,
    "ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_COUNT": 0xA86288EFBB6EAF97,
    "ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_INFO": 0x817C893075642F24,
    "ITEMDATABASE::_ITEMDATABASE_DOES_ITEM_HAVE_TAG": 0xA52A97A900A04A9F,
    "ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY": 0x55B7A478431ADA8F,
    "INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED": 0x5C09919CEC2DCB5D,
    # DevMode experimental Vehicle Registration (+17 unique; verified 1.0.2.1 hashes)
    "VEHICLE::SET_VEHICLE_IS_STOLEN": 0x200DA36593CD037E,
    "VEHICLE::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER": 0x12C6863A44A5C057,
    "VEHICLE::_ADD_VEHICLE_TO_STORED_STATES": 0xB06B500DCD937238,
    "VEHICLE::_GET_VEHICLE_MODEL_FROM_ITEM": 0x745232A5EAF4CDBF,
    "VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT": 0xAC7E989CA0303B7A,
    "VEHICLE::_GET_CURRENT_VEHICLE_ITEM": 0xDE8970004F3DF5DE,
    "VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE": 0xBAF45734DD937C4E,
    "VEHICLE::SET_VEHICLE_NEEDS_TO_BE_HOTWIRED": 0xE645C63385285F13,
    "VEHICLE::_TRACK_VEHICLE_POSITION": 0xB48B18AC6B115480,
    "ITEMDATABASE::_ITEMDATABASE_GET_DEFAULT_ITEM_SLOT": 0xA827E8BD9BAD4E2C,
    "AITRANSPORT::SET_TRANSPORT_CONFIG_FLAG": 0xD9CCAFF54577E7DE,
    "DECORATOR::DECOR_SET_BOOL": 0x64E3C88D01D91B9F,
    "DECORATOR::DECOR_SET_INT": 0xAD59F6F01770B280,
    "ENTITY::_SET_ENTITY_OWNER": 0x0E710EB3F36CCAC4,
    "VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE": 0xBEDBDBFD91A69E2E,
    "VEHICLE::_DOES_VEHICLE_HAVE_ANY_TAG": 0x1A15286F2D390FFA,
    "INVENTORY::_SET_ITEM_FOR_ENTITY": 0x9B10D2F10DC7C11E,
    # DevMode alternate Game PnS ScriptVM guards & stored-state persistence (+4 unique; verified 1.0.2.1 hashes)
    "MISC::_IS_SAVE_IN_PROGRESS": 0xF5B05E48C919637E,
    "SCRIPT::GET_ID_OF_THIS_THREAD": 0x9410969FAAADA3CB,
    "SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME": 0xA3D9B69F43D36D80,
    "VEHICLE::_UPDATE_KEPT_VEHICLE_STATE": 0x2D38D84FA78DE555,
    # Saved Vehicles Kerosene 1:1 garage & async spawner (+15 unique; verified 1.0.2.1 hashes)
    "ENTITY::GET_ENTITY_HEADING": 0x91D0AAF83DCF226A,
    "ENTITY::SET_ENTITY_AS_MISSION_ENTITY": 0xF7D1A79123E63D77,
    "ENTITY::_DELETE_ENTITY_DEFERRED": 0x18DF83E9A16B15F6,
    "STREAMING::REQUEST_MODEL": 0x9DB903CF05D701C5,
    "STREAMING::HAS_MODEL_LOADED": 0x622A2E49ED7C4747,
    "STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED": 0xD742B065B5269106,
    "STREAMING::IS_MODEL_VALID": 0xF848F103C6D37271,
    "STREAMING::IS_MODEL_A_VEHICLE": 0xD21824F5CAB09D98,
    "STREAMING::REQUEST_COLLISION_AT_COORD": 0x9D5FCC36F5C8DF0E,
    "VEHICLE::_ADD_MOD_ITEM_TO_VEHICLE": 0xF8D9720AB9633C40,
    "VEHICLE::_IS_MOD_INSTALLED_ON_VEHICLE": 0x2A3EF9B7C56C783A,
    "VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH": 0x6641A3E95C5A9BCF,
    "VEHICLE::_GET_POSSIBLE_PRESETS_FOR_VEHICLE": 0xC16C62D9131B10A7,
    "VEHICLE::GET_VEHICLE_DIRT_LEVEL": 0x08DEC77710F86AAA,
    "VEHICLE::SET_VEHICLE_DIRT_LEVEL": 0x116EA2F58A73CB9F,
    # Upstream Kerosene v0.14.0 No Restricted Areas (+13 unique; verified 1.0.2.1 hashes)
    "ENTITY::IS_ENTITY_A_PED": 0xD225B15A307E896E,
    "ENTITY::GET_ENTITY_HEALTH": 0x158C3F087DC97878,
    "ENTITY::GET_ENTITY_MAX_HEALTH": 0x92E8F3C3EA28A89F,
    "PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT": 0xF47CF152597E83EE,
    "PLAYER::GET_PLAYER_TARGET_ENTITY": 0x6637598F5199C222,
    "PED::GET_MELEE_TARGET_FOR_PED": 0xED6802C6E75C1611,
    "PED::IS_PED_DEAD_OR_DYING": 0x7736AFC7CCE82124,
    "PED::IS_PED_A_PLAYER": 0x73934974EDACB3CB,
    "PED::GET_PED_NEARBY_PEDS": 0x8173B594DC070A03,
    "AUDIO::STOP_PED_SPEAKING": 0xAADF1C2C629B28BF,
    "AUDIO::STOP_CURRENT_PLAYING_SPEECH": 0x907E26F2862D0F19,
    "AUDIO::IS_ANY_SPEECH_PLAYING": 0xA05C61368D6F8DCA,
    "AUDIO::_GET_PLAYING_SPEECH_CONTEXT": 0x56C92433B5671DD7,
    # Live Goal-Context Do Not Disturb (+5 unique; verified 1.0.2.1 hashes)
    "MISC::ACTIVATE_GOAL_CONTEXT": 0xA2BD4F18E965537B,
    "MISC::DEACTIVATE_GOAL_CONTEXT": 0xEB6E2CA502645108,
    "MISC::_ADD_CHILD_GOAL_CONTEXT": 0xB08642659114809D,
    "MISC::_REMOVE_CHILD_GOAL_CONTEXT": 0x98681D8AAD9781C2,
    "SCRIPT::IS_THREAD_ACTIVE": 0x27059BE8B91651C9,
    # DevMode Combat + Weapon-Restriction Trace read-only snapshots (+6 unique; verified 1.0.2.1 hashes)
    "WEAPON::GET_CURRENT_PED_WEAPON": 0x465FE2ABC5781BB4,
    "WEAPON::IS_WEAPON_A_GUN": 0x114246A28FA41D68,
    "WEAPON::IS_WEAPON_MELEE_WEAPON": 0x2BDFBF256A6C7C23,
    "WEAPON::GET_WEAPONTYPE_GROUP": 0xAE6600DA1235EB35,
    "WEAPON::_IS_WEAPON_SELECTION_DISABLED_FOR_PED": 0x1DCC2C16FEAFF6BF,
    "PLAYER::IS_PLAYER_FREE_AIMING": 0xB41E31626C906982,
    "PED::IS_PED_IN_MELEE_COMBAT": 0xE152AEA6B1DF64D3,
    "INTERIOR::GET_INTERIOR_FROM_ENTITY": 0xA89B909E4BE89767,
}

# 61 unique anchors: 8 core + 6 CameraFix + 18 Unlock/BankTx/Poll + 5 CameraDiag + 5 VehicleDiag + 8 VehicleReg + 4 PaynSprayObs + 2 ScriptVM + 5 PlateCompat tier
EXPECTED_ANCHORS = [
    # Core tier (8)
    ("kRvaTempResolver",      0x01B36C20, "kBytesTempResolver",     24),
    ("kRvaGetValueImpl",      0x04516290, "kBytesGetValueImpl",     24),
    ("kRvaSetValueImpl",      0x0450FB70, "kBytesSetValueImpl",     24),
    ("kRvaActivePedRecord",   0x00BF0840, "kBytesActivePedRecord",  12),
    ("kRvaFindRecByPed",      0x051CCAF0, "kBytesFindRecByPed",     20),
    ("kRvaFindRecByPedPool",  0x051CCB77, "kBytesFindRecByPedPool", 15),
    ("kRvaMissionFlagSetter", 0x03E95DE0, "kBytesMissionSetter",    15),
    ("kRvaCutscenePredicate", 0x01D7B350, "kBytesCutscenePred",     14),
    # CameraFix detour tier (6)
    ("kRvaVehicleCamSetter",  0x03CE3340, "kBytesVehicleSetter",    38),
    ("kRvaCamMgrGetter",      0x04E761D0, "kBytesCamMgrGetter",      8),
    ("kRvaHeadshotRegister",  0x03CDF8F0, "kBytesHeadshotReg",      15),
    ("kRvaVehicleNativeHash", 0x03CD092D, "kBytesVehNativeHash",    10),
    ("kRvaTimeScaleImpl",     0x03E957B0, "kBytesTimeScaleImpl",    16),
    ("kRvaCamContextUpdate",  0x05069930, "kBytesCamContextUpdate", 16),
    # UnlockMgr tier (6 call-only code anchors; zero inline patches)
    ("kRvaUnlockLookupPtr",      0x0093E950, "kBytesUnlockLookupPtr",      11),
    ("kRvaUnlockReadFlags",      0x0093E920, "kBytesUnlockReadFlags",      11),
    ("kRvaUnlockEnsureEntry",    0x02B24F80, "kBytesUnlockEnsureEntry",    14),
    ("kRvaUnlockSetFlags",       0x02B25A80, "kBytesUnlockSetFlags",       13),
    ("kRvaUnlockWriteFlagsByte", 0x02B25AE0, "kBytesUnlockWriteFlagsByte", 13),
    ("kRvaUnlockMarkPersist",    0x02B25F00, "kBytesUnlockMarkPersist",    12),
    ("kRvaLocalPlayerInventory", 0x02EDE700, "kBytesLocalPlayerInventory", 12),
    ("kRvaItemDefLookup",        0x03338D40, "kBytesItemDefLookup",        12),
    ("kRvaPathsetStepLookup",    0x03338DB0, "kBytesPathsetStepLookup",    12),
    ("kRvaBankBalance",          0x00B7C940, "kBytesBankBalance",          16),
    ("kRvaTotalMoney",           0x00B7CAA0, "kBytesTotalMoney",           16),
    ("kRvaUnlockDispatcherBulk", 0x02AD1BD0, "kBytesUnlockDispatcherBulk", 14),
    ("kRvaInvTxBegin",           0x02EC2410, "kBytesInvTxBegin",           16),
    ("kRvaInvAddItemOpInit",     0x02EBA520, "kBytesInvAddItemOpInit",     16),
    ("kRvaInvAddItemOpAppend",   0x015A4F20, "kBytesInvAddItemOpAppend",   16),
    ("kRvaInvAddItemOpDtor",     0x00BFE920, "kBytesInvAddItemOpDtor",     16),
    ("kRvaInvTxSubmit",          0x00DAABA0, "kBytesInvTxSubmit",          16),
    ("kRvaUnlockIsUnlocked",     0x01500390, "kBytesUnlockIsUnlocked",     16),
    # Camera Diagnostics observer tier (5 opt-in DevMode-only anchors; zero patches when DevMode=false)
    ("kRvaForceCinRenderImpl",   0x03CE3370, "kBytesForceCinRenderImpl",   16),
    ("kRvaAudioSlowmoActImpl",   0x04C10C20, "kBytesAudioSlowmoActImpl",   16),
    ("kRvaAudioSlowmoDeactImpl", 0x04C0C450, "kBytesAudioSlowmoDeactImpl", 16),
    ("kRvaPlayBehaviourById",    0x04166C40, "kBytesPlayBehaviourById",    16),
    ("kRvaPushBehaviourStack",   0x05761F60, "kBytesPushBehaviourStack",   16),
    # Vehicle Diagnostics read-only tier (5 call/read anchors; zero inline patches)
    ("kRvaVehHandleToEntity",    0x00D35050, "kBytesVehHandleToEntity",    16),
    ("kRvaVehIdToCVehicle",      0x04FC0920, "kBytesVehIdToCVehicle",      16),
    ("kRvaVehIdToKeysObj",       0x050572A0, "kBytesVehIdToKeysObj",       32),
    ("kRvaVehIdToEventsObj",     0x008A1820, "kBytesVehIdToEventsObj",     32),
    ("kRvaStoredVehDetailed",    0x01B67140, "kBytesStoredVehDetailed",    16),
    # DevMode experimental Vehicle Registration tier (8 call-only 32B anchors; zero inline patches)
    ("kRvaVehIdToInvComp",       0x04E68150, "kBytesVehIdToInvComp",       32),
    ("kRvaModelItemKeysImpl",    0x04AAFC20, "kBytesModelItemKeysImpl",    32),
    ("kRvaInvRemoveItem",        0x02EC0D10, "kBytesInvRemoveItem",        32),
    ("kRvaItemDbFind",           0x00B1ED80, "kBytesItemDbFind",           32),
    ("kRvaKeysSetEntitled",      0x00767D60, "kBytesKeysSetEntitled",      32),
    ("kRvaKeysEntitledSet",      0x056F0CD0, "kBytesKeysEntitledSet",      32),
    ("kRvaVehIdToBindComp",      0x050DA490, "kBytesVehIdToBindComp",      32),
    ("kRvaVehBindSetter",        0x05DE4A50, "kBytesVehBindSetter",        32),
    # DevMode read-only Pay 'n' Spray Observer tier (4 32B anchors; zero startup patches)
    ("kRvaInvRemoveWorker",      0x01794D60, "kBytesInvRemoveWorker",      32),
    ("kRvaTreeAddEntry",         0x01113190, "kBytesTreeAddEntry",         32),
    ("kRvaTreeAddRecurse",       0x02EB6790, "kBytesTreeAddRecurse",       32),
    ("kRvaTreeAddValidate",      0x02EB65C0, "kBytesTreeAddValidate",      32),
    # DevMode alternate Game PnS ScriptVM tier (2 code anchors around TLS load; zero startup patches)
    ("kRvaScriptCall",           0x03DE1F10, "kBytesScriptCall",           21),
    ("kRvaScriptCallSuffix",     0x03DE1F2E, "kBytesScriptCallSuffix",     16),
    # Saved Vehicles license-plate text compatibility tier (5 call-only 16B anchors; zero inline patches)
    ("kRvaVehEcsToVisualC16",    0x04EC8C40, "kBytesVehEcsToVisualC16",    16),
    ("kRvaPlateDataFromOwner",   0x0037D880, "kBytesPlateDataFromOwner",   16),
    ("kRvaPlateSetText",         0x038A34C0, "kBytesPlateSetText",         16),
    ("kRvaPlateGetDecodedText",  0x012941F0, "kBytesPlateGetDecodedText",  16),
    ("kRvaPlateApplyShader",     0x03D3B2B0, "kBytesPlateApplyShader",     16),
]

FORBIDDEN_PATTERNS = [
    ("0x142B1C7F0 / 0x02B1C7F0 resolver ret", re.compile(r"0x(?:14)?0?2B1C7F0", re.I)),
    ("SET_TIME_SCALE native hash",            re.compile(r"0xAF7AB7A9697D509F", re.I)),
    ("invoked forbidden bone-pos ID",         re.compile(r"invoke_native\s*\(\s*0x27306B56B7FA2D4E", re.I)),
]


def rva_to_file_offset(exe_bytes: bytes, rva: int) -> int:
    pe_off = struct.unpack_from("<I", exe_bytes, 0x3C)[0]
    num_sec = struct.unpack_from("<H", exe_bytes, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", exe_bytes, pe_off + 20)[0]
    sec_off = pe_off + 24 + opt_sz
    for i in range(num_sec):
        s = sec_off + i * 40
        vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", exe_bytes, s + 8)
        span = max(vsize, rsize)
        if vaddr <= rva < vaddr + span:
            return rptr + (rva - vaddr)
    raise ValueError(f"RVA {rva:#x} not in any PE section")


def parse_byte_array(text: str, symbol: str) -> bytes:
    m = re.search(rf"{symbol}\s*=\s*\{{([^}}]+)\}}", text, re.S)
    if not m:
        raise ValueError(f"missing byte array {symbol}")
    vals = [int(h, 16) for h in re.findall(r"0x([0-9A-Fa-f]{2})u?", m.group(1))]
    return bytes(vals)


def locate_target_exe_by_sha256(target_path: Path, expected_sha256: str) -> bytes:
    if target_path.is_file():
        raw = target_path.read_bytes()
        if hashlib.sha256(raw).hexdigest().lower() == expected_sha256.lower():
            return raw
        raise ValueError(f"target executable {target_path} did not match pinned SHA-256 {expected_sha256}")
    if target_path.is_dir():
        for cand in sorted(target_path.glob("*.exe")):
            raw = cand.read_bytes()
            if hashlib.sha256(raw).hexdigest().lower() == expected_sha256.lower():
                return raw
        raise FileNotFoundError(f"no executable in {target_path} matched pinned SHA-256 {expected_sha256}")
    raise FileNotFoundError(f"KURO_TARGET_EXE path not found: {target_path}")


def main() -> int:
    assert len(EXPECTED_NATIVES) == 147, f"expected 147 unique natives, got {len(EXPECTED_NATIVES)}"
    assert len(EXPECTED_ANCHORS) == 61, f"expected 61 unique anchors, got {len(EXPECTED_ANCHORS)}"

    failures = []
    skipped = []
    passed = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal passed
        if cond:
            passed += 1
        else:
            failures.append(msg)

    # 1. Optional VISE 1.0.2.1 native catalog verification (set KURO_NATIVE_MAP to enable)
    map_env = os.environ.get("KURO_NATIVE_MAP", "").strip()
    if map_env:
        map_path = Path(map_env)
        if not map_path.is_file():
            failures.append(f"KURO_NATIVE_MAP not found: {map_path}")
        else:
            data = json.loads(map_path.read_text(encoding="utf-8"))
            natives = data["natives"]
            for name, expected in EXPECTED_NATIVES.items():
                matches = [n for n in natives if n["name"] == name]
                if len(matches) != 1:
                    failures.append(f"{name}: expected 1 map entry, found {len(matches)}")
                    continue
                entry = matches[0]
                actual = int(entry["hash"], 16)
                if actual != expected:
                    failures.append(f"{name}: hash {actual:#018x} != {expected:#018x}")
                elif not entry.get("rva"):
                    failures.append(f"{name}: missing verified handler RVA")
                elif name == "PAD::DISABLE_CONTROL_ACTION" and int(entry["rva"], 16) != 0x04BC94F0:
                    failures.append(f"{name}: unexpected 1.0.2.1 handler RVA")
                else:
                    passed += 1
    else:
        skipped.append("native catalog (set KURO_NATIVE_MAP)")

    # Verify all constants + VISE::_SHOW_HINT + VISE::_CREATE_VEHICLE exist in merged source files
    combined_src = "\n".join([
        (ROOT / "src" / "types.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "main.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "input_guard.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "vise_game.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "pc2" / "vise_game_api.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "cf" / "types.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "cf" / "vise_bridge.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "vehicle_diag.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "vehicle_reg.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "vehicle_reg_pns.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "saved_vehicles" / "saved_vehicles.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "saved_vehicles" / "saved_vehicles.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "dnd" / "vise_phone_dnd_ops.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "ra" / "ra_sites.h").read_text(encoding="utf-8"),
    ])
    for name, expected in EXPECTED_NATIVES.items():
        check(f"{expected:016X}ull" in combined_src, f"source missing constant {name} ({expected:#018x})")
    check('"VISE::_SHOW_HINT"' in combined_src, "source missing dynamic VISE::_SHOW_HINT lookup")
    check('"VISE::_CREATE_VEHICLE"' in combined_src, "source missing dynamic VISE::_CREATE_VEHICLE lookup")
    check("5649534543525631ull" in combined_src, "source missing VISE::_CREATE_VEHICLE expected hash constant")

    # 2. Forbidden pattern scan across ALL files under src/
    for src_file in sorted((ROOT / "src").rglob("*")):
        if not src_file.is_file():
            continue
        text = src_file.read_text(encoding="utf-8")
        for label, pat in FORBIDDEN_PATTERNS:
            check(pat.search(text) is None, f"{src_file.relative_to(ROOT)} contains forbidden {label}")

    # 3. Verify all 49 unique anchor definitions in src/types.h, and optionally verify PE identity + bytes against target executable
    types_src = (ROOT / "src" / "types.h").read_text(encoding="utf-8")
    exe_env = os.environ.get("KURO_TARGET_EXE", "").strip()
    exe_bytes = None
    if exe_env:
        try:
            exe_bytes = locate_target_exe_by_sha256(Path(exe_env), EXPECTED_EXE_SHA256)
            sha = hashlib.sha256(exe_bytes).hexdigest()
            check(sha == EXPECTED_EXE_SHA256, "target exe SHA-256 mismatch")
            pe_off = struct.unpack_from("<I", exe_bytes, 0x3C)[0]
            stamp = struct.unpack_from("<I", exe_bytes, pe_off + 8)[0]
            img_sz = struct.unpack_from("<I", exe_bytes, pe_off + 24 + 56)[0]
            check(stamp == 0x6AF783D4, f"COFF stamp {hex(stamp)} != 0x6AF783D4")
            check(img_sz == 184995840, f"SizeOfImage {img_sz} != 184995840")
        except Exception as exc:
            failures.append(str(exc))
    else:
        skipped.append("PE/anchor binary bytes (set KURO_TARGET_EXE)")

    for rva_sym, expected_rva, bytes_sym, expected_len in EXPECTED_ANCHORS:
        m = re.search(rf"{rva_sym}\s*=\s*(0x[0-9A-Fa-f]+)u?", types_src)
        check(m is not None and int(m.group(1), 16) == expected_rva, f"types.h RVA mismatch for {rva_sym}")
        arr = parse_byte_array(types_src, bytes_sym)
        check(len(arr) == expected_len, f"{bytes_sym} length {len(arr)} != {expected_len}")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, expected_rva)
            actual_bytes = exe_bytes[file_off:file_off + expected_len]
            check(actual_bytes == arr, f"anchor bytes mismatch in exe for {bytes_sym} at RVA {expected_rva:#x}")

    # 4. Verify all 10 Combat Trace Finder V2 20-byte prologues in src/ct/ct_sites.h
    ct_sites_src = (ROOT / "src" / "ct" / "ct_sites.h").read_text(encoding="utf-8")
    ct_matches = re.findall(
        r'"(C\d\d|W\d\d)",\s*"(\w+)",\s*(0x[0-9A-Fa-f]+)u,\s*\{([^}]+)\}',
        ct_sites_src,
    )
    check(len(ct_matches) == 10, f"ct_sites.h expected 10 sites, found {len(ct_matches)}")
    for code, name, rva_s, b_s in ct_matches:
        rva = int(rva_s, 16)
        arr = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", b_s))
        check(len(arr) == 20, f"ct_sites.h {code} {name} length {len(arr)} != 20")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, rva)
            actual_bytes = exe_bytes[file_off:file_off + 20]
            check(actual_bytes == arr, f"ct_sites.h prologue bytes mismatch in exe for {code} {name} at RVA {rva:#x}")

    # 5. Verify all 62 upstream Kerosene v0.14.0 No Restricted Areas signatures in src/ra/ra_sites.h (15 called + 35 detours + 12 IsFriendly sites)
    ra_src = (ROOT / "src" / "ra" / "ra_sites.h").read_text(encoding="utf-8")
    ra_consts = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"kRva(\w+)\s*=\s*(0x[0-9A-Fa-f]+)u", ra_src)}
    ra_called = re.findall(r'\{"(\w+)",\s*kRva(\w+),\s*\{([^}]+)\}\}', ra_src)
    check(len(ra_called) == 15, f"ra_sites.h expected 15 called sigs, found {len(ra_called)}")
    for nm, cname, bs_s in ra_called:
        rva = ra_consts[cname]
        arr = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", bs_s))
        check(len(arr) == 8, f"ra_sites.h called {nm} length != 8")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, rva)
            check(exe_bytes[file_off:file_off + 8] == arr, f"ra_sites.h called {nm} bytes mismatch at {rva:#x}")

    ra_detours = re.findall(r'\{(d\w+),\s*(0x[0-9A-Fa-f]+)u,\s*(\d+)u,\s*(\d+)u,\s*\{([^}]+)\},\s*"([^"]+)"\}', ra_src, re.S)
    check(len(ra_detours) == 35, f"ra_sites.h expected 35 detours, found {len(ra_detours)}")
    for dn, rva_s, hlen_s, clen_s, bs_s, _desc in ra_detours:
        rva = int(rva_s, 16)
        hlen = int(hlen_s)
        clen = int(clen_s)
        arr = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", bs_s))
        check(len(arr) == clen and hlen <= clen and (rva & 7) == 0, f"ra_sites.h detour {dn} invalid metadata")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, rva)
            check(exe_bytes[file_off:file_off + clen] == arr, f"ra_sites.h detour {dn} bytes mismatch at {rva:#x}")

    ra_fsites = re.findall(r'\{(0x[0-9A-Fa-f]+)u,\s*\{([^}]+)\},\s*(true|false),\s*"([^"]+)"\}', ra_src)
    check(len(ra_fsites) == 12, f"ra_sites.h expected 12 friend sites, found {len(ra_fsites)}")
    for rva_s, bs_s, _tf, desc in ra_fsites:
        rva = int(rva_s, 16)
        arr = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", bs_s))
        check(len(arr) == 5 and arr[0] == 0xE8, f"ra_sites.h friend site {desc} invalid E8 bytes")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, rva)
            check(exe_bytes[file_off:file_off + 5] == arr, f"ra_sites.h friend site {desc} bytes mismatch at {rva:#x}")

    # 6. Verify Kerosene vmods 22-byte kAddPartSig in src/saved_vehicles/kerosene_vmods.cpp
    kv_src = (ROOT / "src" / "saved_vehicles" / "kerosene_vmods.cpp").read_text(encoding="utf-8")
    add_sig = parse_byte_array(kv_src, "kAddPartSig\\[22\\]")
    check(len(add_sig) == 22, f"kerosene_vmods.cpp kAddPartSig length {len(add_sig)} != 22")
    if exe_bytes is not None:
        file_off = rva_to_file_offset(exe_bytes, 0x03D1E560)
        check(exe_bytes[file_off:file_off + 22] == add_sig, "kerosene_vmods.cpp kAddPartSig bytes mismatch at 0x03D1E560")

    if failures:
        print("\n".join("FAIL " + f for f in failures), file=sys.stderr)
        print(f"Summary: {passed} passed, {len(failures)} failed", file=sys.stderr)
        return 1

    skip_note = f"; skipped: {', '.join(skipped)}" if skipped else ""
    print(f"PASS {len(EXPECTED_NATIVES)}/{len(EXPECTED_NATIVES)} unique native IDs (+ VISE::_SHOW_HINT, VISE::_CREATE_VEHICLE), {len(EXPECTED_ANCHORS)}/{len(EXPECTED_ANCHORS)} unique anchors + 10/10 CT prologues + 62/62 RA sites + Kerosene vmods sig, PE identity, and forbidden checks ({passed} checks, 0 failures{skip_note})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
