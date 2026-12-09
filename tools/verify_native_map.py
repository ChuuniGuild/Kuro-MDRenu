#!/usr/bin/env python3
"""Verify all 36 unique native IDs (+ VISE::_SHOW_HINT), 13 unique anchors, PE identity, and forbidden patterns."""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXPECTED_EXE_SHA256 = "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993"

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--native-map", default=os.environ.get("KURO_NATIVE_MAP"), help="VISE natives.1.0.2.1.json")
parser.add_argument("--target-exe", default=os.environ.get("KURO_TARGET_EXE"), help="target executable matching the pinned SHA-256")
parser.add_argument("--bin-dir", default=os.environ.get("KURO_TARGET_BIN_DIR"), help="directory to search for the pinned target executable")
args = parser.parse_args()
MAP = Path(args.native_map).expanduser() if args.native_map else None
TARGET_EXE = Path(args.target_exe).expanduser() if args.target_exe else None
BIN_DIR = Path(args.bin_dir).expanduser() if args.bin_dir else None

# 36 unique Americas 1.0.2.1 native IDs across Kuro (11), PlayerControl (+22), and CameraFix (+3)
EXPECTED_NATIVES = {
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
    # CameraFix (+3 unique)
    "CAMERA::_FORCE_CINEMATIC_VEHICLE_CAM": 0x3D071693B6654C41,
    "CAMERA::IS_CINEMATIC_CAM_RENDERING": 0xCE552407408387F8,
    "CAMERA::_TRIGGER_CINEMATIC_CAM_EXIT": 0x2C3F3E766539A5C9,
}

# 13 unique anchors: 8 core tier + 5 CameraFix detour tier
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
    # CameraFix detour tier (5)
    ("kRvaVehicleCamSetter",  0x03CE3340, "kBytesVehicleSetter",    38),
    ("kRvaCamMgrGetter",      0x04E761D0, "kBytesCamMgrGetter",      8),
    ("kRvaHeadshotRegister",  0x03CDF8F0, "kBytesHeadshotReg",      15),
    ("kRvaVehicleNativeHash", 0x03CD092D, "kBytesVehNativeHash",    10),
    ("kRvaTimeScaleImpl",     0x03E957B0, "kBytesTimeScaleImpl",    16),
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


def locate_target_exe_by_sha256(bin_dir: Path, expected_sha256: str) -> bytes:
    for cand in sorted(bin_dir.glob("*.exe")):
        raw = cand.read_bytes()
        if hashlib.sha256(raw).hexdigest().lower() == expected_sha256.lower():
            return raw
    raise FileNotFoundError(f"no executable in {bin_dir} matched pinned SHA-256 {expected_sha256}")


def main() -> int:
    assert len(EXPECTED_NATIVES) == 36, f"expected 36 unique natives, got {len(EXPECTED_NATIVES)}"
    assert len(EXPECTED_ANCHORS) == 13, f"expected 13 unique anchors, got {len(EXPECTED_ANCHORS)}"

    failures = []
    passed = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal passed
        if cond:
            passed += 1
        else:
            failures.append(msg)

    # 1. Verify all 36 native IDs against the VISE 1.0.2.1 catalog when supplied.
    if MAP:
        data = json.loads(MAP.read_text(encoding="utf-8"))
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
            else:
                passed += 1
    else:
        print("SKIP native catalog check (set KURO_NATIVE_MAP or pass --native-map)")

    # Verify all 36 constants + VISE::_SHOW_HINT exist in merged source files
    combined_src = "\n".join([
        (ROOT / "src" / "vise_game.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "pc2" / "vise_game_api.cpp").read_text(encoding="utf-8"),
        (ROOT / "src" / "cf" / "types.h").read_text(encoding="utf-8"),
        (ROOT / "src" / "cf" / "vise_bridge.cpp").read_text(encoding="utf-8"),
    ])
    for name, expected in EXPECTED_NATIVES.items():
        check(f"{expected:016X}ull" in combined_src, f"source missing constant {name} ({expected:#018x})")
    check('"VISE::_SHOW_HINT"' in combined_src, "source missing dynamic VISE::_SHOW_HINT lookup")

    # 2. Forbidden pattern scan across ALL files under src/
    for src_file in sorted((ROOT / "src").rglob("*")):
        if not src_file.is_file():
            continue
        text = src_file.read_text(encoding="utf-8")
        for label, pat in FORBIDDEN_PATTERNS:
            check(pat.search(text) is None, f"{src_file.relative_to(ROOT)} contains forbidden {label}")

    # 3. Verify anchor definitions always; verify PE identity and bytes when a target is supplied.
    types_src = (ROOT / "src" / "types.h").read_text(encoding="utf-8")
    exe_bytes = None
    if TARGET_EXE:
        exe_bytes = TARGET_EXE.read_bytes()
    elif BIN_DIR:
        exe_bytes = locate_target_exe_by_sha256(BIN_DIR, EXPECTED_EXE_SHA256)
    else:
        print("SKIP target PE/anchor-byte check (set KURO_TARGET_EXE or KURO_TARGET_BIN_DIR)")

    if exe_bytes is not None:
        sha = hashlib.sha256(exe_bytes).hexdigest()
        check(sha == EXPECTED_EXE_SHA256, "target exe SHA-256 mismatch")
        pe_off = struct.unpack_from("<I", exe_bytes, 0x3C)[0]
        stamp = struct.unpack_from("<I", exe_bytes, pe_off + 8)[0]
        img_sz = struct.unpack_from("<I", exe_bytes, pe_off + 24 + 56)[0]
        check(stamp == 0x6AF783D4, f"COFF stamp {hex(stamp)} != 0x6AF783D4")
        check(img_sz == 184995840, f"SizeOfImage {img_sz} != 184995840")

    for rva_sym, expected_rva, bytes_sym, expected_len in EXPECTED_ANCHORS:
        m = re.search(rf"{rva_sym}\s*=\s*(0x[0-9A-Fa-f]+)u?", types_src)
        check(m is not None and int(m.group(1), 16) == expected_rva, f"types.h RVA mismatch for {rva_sym}")
        arr = parse_byte_array(types_src, bytes_sym)
        check(len(arr) == expected_len, f"{bytes_sym} length {len(arr)} != {expected_len}")
        if exe_bytes is not None:
            file_off = rva_to_file_offset(exe_bytes, expected_rva)
            actual_bytes = exe_bytes[file_off:file_off + expected_len]
            check(actual_bytes == arr, f"anchor bytes mismatch in exe for {bytes_sym} at RVA {expected_rva:#x}")

    if failures:
        print("\n".join("FAIL " + f for f in failures), file=sys.stderr)
        print(f"Summary: {passed} passed, {len(failures)} failed", file=sys.stderr)
        return 1

    scope = []
    scope.append("native catalog" if MAP else "native catalog SKIPPED")
    scope.append("target PE/anchors" if exe_bytes is not None else "target PE/anchors SKIPPED")
    print(f"PASS source constants, anchor definitions, and forbidden checks ({passed} checks, 0 failures; " + ", ".join(scope) + ")")
    return 0


if __name__ == "__main__":
    sys.exit(main())
