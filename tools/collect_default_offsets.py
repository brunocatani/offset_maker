"""Collect every grab offset ROCK should ship as a default, in one file.

Authored offsets, highest priority first, chosen per hand:
1. in-game: offsets saved in game with ROCK's save gesture, added from
   Documents/My Games/Fallout4VR/Mods_Config/ROCK/SavedGrabOffsets to data/in-game-grab-offsets/
   (accumulative: moving files out of the game folder keeps them in the snapshot).
2. offset-maker: the approved reference set, data/approved-grab-offsets/.
Forms listed in data/pose-copies.json take their group source's pose (unless saved in game
themselves), including forms outside the grab catalog such as activators made movable at runtime.
Other forms without their own offset are aliases of the authored form that serves them: a member of
data/offset-families.json uses its source, and another form with the same world model (catalog
group) uses its representative.

Output: data/default-grab-offsets.json with "offsets" (authored form -> ROCK offset, format 3, and
the source of each hand) and "aliases" (form -> authored form). Re-running replaces the output.

    python -I tools/collect_default_offsets.py [--saved-dir <folder>] [--no-snapshot]
"""
import ctypes
import json
import re
import shutil
import sys
import uuid
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IN_GAME = ROOT / "data" / "in-game-grab-offsets"
APPROVED = ROOT / "data" / "approved-grab-offsets"
OUTPUT = ROOT / "data" / "default-grab-offsets.json"
FILE_NAME = re.compile(r"^(?P<plugin>.+)_(?P<id>[0-9A-Fa-f]{8})(?:_(?P<variant>[A-Za-z]+))?\.json$")


def documents_folder():
    """The Documents known folder, as ROCK resolves it (never a hard-coded user profile)."""
    class GUID(ctypes.Structure):
        _fields_ = [("data1", wintypes.DWORD), ("data2", wintypes.WORD), ("data3", wintypes.WORD),
                    ("data4", ctypes.c_ubyte * 8)]

    raw = uuid.UUID("FDD39AD0-238F-46AF-ADB4-6C85480369C7").bytes_le
    guid = GUID.from_buffer_copy(raw)
    path = ctypes.c_wchar_p()
    if ctypes.windll.shell32.SHGetKnownFolderPath(ctypes.byref(guid), 0, None, ctypes.byref(path)) != 0:
        raise SystemExit("Documents folder could not be resolved")
    try:
        return Path(path.value)
    finally:
        ctypes.windll.ole32.CoTaskMemFree(path)


def snapshot_in_game(saved_dir):
    """Add ROCK's saved offset files to the snapshot unchanged, then index the whole snapshot.

    Accumulative: a file replaces the snapshot copy of the same object, and nothing is removed,
    so offsets stay in the defaults after the player moves the baked-in files out of the game folder.
    """
    IN_GAME.mkdir(parents=True, exist_ok=True)
    copied = 0
    for path in sorted(saved_dir.glob("*.json")):
        if not FILE_NAME.match(path.name):
            print(f"skipped {path.name}: not a saved offset file name")
            continue
        shutil.copy2(path, IN_GAME / path.name)
        copied += 1
    index = []
    for path in sorted(IN_GAME.glob("*.json")):
        match = FILE_NAME.match(path.name)
        if not match:
            continue
        document = json.loads(path.read_text(encoding="utf-8"))
        index.append({"key": f"{match['plugin']}_{match['id'].upper()}", "variant": match["variant"] or "",
                      "file": path.name, "name": document.get("objectName", ""),
                      "right": "right" in document, "left": "left" in document})
    (IN_GAME / "index.json").write_text(json.dumps({"source": saved_dir.name, "count": len(index), "items": index},
                                                   indent=1), encoding="utf-8")
    return copied, index


def load_in_game():
    index = json.loads((IN_GAME / "index.json").read_text(encoding="utf-8"))["items"]
    return {(entry["key"], entry["variant"]): json.loads((IN_GAME / entry["file"]).read_text(encoding="utf-8"))
            for entry in index}


def load_approved():
    index = json.loads((APPROVED / "index.json").read_text(encoding="utf-8"))["items"]
    return {entry["key"]: json.loads((APPROVED / f"{entry['key']}.json").read_text(encoding="utf-8"))["offset"]
            for entry in index}


def main(argv):
    if "--no-snapshot" not in argv:
        saved_dir = Path(argv[argv.index("--saved-dir") + 1]) if "--saved-dir" in argv else \
            documents_folder() / "My Games" / "Fallout4VR" / "Mods_Config" / "ROCK" / "SavedGrabOffsets"
        copied, index = snapshot_in_game(saved_dir)
        print(f"{copied} file(s) copied from {saved_dir}; snapshot holds {len(index)} in-game offsets")

    catalog = json.loads((ROOT / "data" / "vanilla-grab-catalog" / "catalog.json").read_text())
    items = {f"{i['plugin']}_{i['form_id']}": i for i in catalog["items"]}
    families = json.loads((ROOT / "data" / "offset-families.json").read_text())["members"]
    in_game = load_in_game()
    approved = load_approved()

    # Authored offsets, stored once. Each hand comes from the highest-priority source that has it.
    offsets = {}
    for key, variant in sorted({(key, "") for key in approved} | set(in_game)):
        document = in_game.get((key, variant), {})
        item = items.get(key)
        plugin, form_id = key.rsplit("_", 1)
        offset = {"format": 3, "object": {"plugin": plugin, "id": "0x" + form_id}}
        if variant:
            offset["object"]["variant"] = variant
        offset["objectName"] = item["name"] if item else document.get("objectName", "")
        sources = {}
        for side in ("right", "left"):
            if side in document:
                offset[side], sources[side] = document[side], "in-game"
            elif not variant and side in approved.get(key, {}):
                offset[side], sources[side] = approved[key][side], "offset-maker"
        name = f"{key}_{variant}" if variant else key
        offsets[name] = {"name": offset["objectName"], "recordType": item["record_type"] if item else "",
                         "model": item["group_model"] if item else "", "sources": sources, "offset": offset}

    # Pose copies: a member takes its group source's pose instead of its own offset-maker pose or
    # family. A member's own in-game save still wins: it was authored after the copy was asked for.
    copies = {}
    for group in json.loads((ROOT / "data" / "pose-copies.json").read_text(encoding="utf-8"))["groups"]:
        if group["source"] not in offsets:
            print(f"pose copy group {group['name']}: source {group['source']} has no offset, skipped")
            continue
        for member in group["members"]:
            if member != group["source"] and "in-game" not in offsets.get(member, {}).get("sources", {}).values():
                offsets.pop(member, None)
                copies[member] = group["source"]

    # Forms without their own offset point at the authored form that serves them.
    def served_by(key):
        if key in offsets:
            return key
        return families[key]["source"] if key in families and families[key]["source"] in offsets else None

    aliases = {}
    for key, item in sorted(items.items()):
        if key in offsets:
            continue
        if key in copies:
            aliases[key] = {"source": copies[key], "via": "copy"}
            continue
        if source := served_by(key):
            aliases[key] = {"source": source, "via": "family"}
            continue
        representative = item.get("representative_form_id")
        if representative and representative != item["form_id"]:
            if source := served_by(f"{item['plugin']}_{representative}"):
                aliases[key] = {"source": source, "via": "group"}
    # Copy members outside the catalog (activators another mod makes movable) have no catalog item.
    for key, source in sorted(copies.items()):
        if key not in items and key not in offsets:
            aliases[key] = {"source": source, "via": "copy"}

    def count(source):
        return sum(1 for entry in offsets.values() if source in entry["sources"].values())

    summary = {"authored": len(offsets), "inGame": count("in-game"), "offsetMaker": count("offset-maker"),
               "aliases": len(aliases), "formsCovered": len(offsets) + len(aliases),
               "oneHandOnly": sorted(name for name, entry in offsets.items() if len(entry["sources"]) == 1)}
    OUTPUT.write_text(json.dumps({"rule": __doc__.split("\n\n")[1], "summary": summary, "offsets": offsets,
                                  "aliases": aliases}, indent=1), encoding="utf-8")
    print(json.dumps({k: (len(v) if isinstance(v, list) else v) for k, v in summary.items()}), "->", OUTPUT)


if __name__ == "__main__":
    main(sys.argv[1:])
