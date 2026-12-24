"""Writes mod/EmberUI.esp: a light plugin holding the one quest that registers the MCM page.

The quest runs SkyUI/MCM Helper's own MCM_ConfigBase script, so nothing needs compiling.
"""
import struct
from pathlib import Path

QUEST_ID = 0x01000800


def wstr(text):
    data = text.encode("ascii")
    return struct.pack("<H", len(data)) + data


def field(kind, data):
    return kind.encode() + struct.pack("<H", len(data)) + data


def record(kind, form_id, data, flags=0):
    return kind.encode() + struct.pack("<IIIHHHH", len(data), flags, form_id, 0, 0, 44, 0) + data


def vmad():
    out = struct.pack("<hhH", 5, 2, 1)
    out += wstr("MCM_ConfigBase") + struct.pack("<BH", 0, 1)
    out += wstr("ModName") + struct.pack("<BB", 2, 1) + wstr("EmberUI")
    # quest fragments (none), then the scripts on alias 0
    out += struct.pack("<bH", 2, 0) + wstr("") + struct.pack("<H", 1)
    out += struct.pack("<HhI", 0, 0, QUEST_ID)
    out += struct.pack("<hhH", 5, 2, 1)
    out += wstr("SKI_PlayerLoadGameAlias") + struct.pack("<BH", 0, 0)
    return out


def build():
    quest = record("QUST", QUEST_ID, b"".join([
        field("EDID", b"EmberUI_MCM\0"),
        field("VMAD", vmad()),
        field("FULL", b"EmberUI\0"),
        field("DNAM", struct.pack("<HBBII", 0x0111, 0, 0xFF, 0, 0)),
        field("NEXT", b""),
        field("ANAM", struct.pack("<I", 1)),
        field("ALST", struct.pack("<I", 0)),
        field("ALID", b"PlayerAlias\0"),
        field("FNAM", struct.pack("<I", 0)),
        field("ALFR", struct.pack("<I", 0x14)),
        field("VTCK", struct.pack("<I", 0)),
        field("ALED", b""),
    ]))
    group = b"GRUP" + struct.pack("<I4sIHHI", 24 + len(quest), b"QUST", 0, 0, 0, 0) + quest
    header = record("TES4", 0, b"".join([
        field("HEDR", struct.pack("<fiI", 1.7, 2, 0x801)),
        field("CNAM", b"amicbail\0"),
        field("MAST", b"Skyrim.esm\0"),
        field("DATA", struct.pack("<Q", 0)),
    ]), flags=0x200)
    return header + group


if __name__ == "__main__":
    target = Path(__file__).resolve().parent.parent / "mod" / "EmberUI.esp"
    target.write_bytes(build())
    print(f"wrote {target} ({target.stat().st_size} bytes)")
