"""Freeze the user-approved grab offsets into data/approved-grab-offsets/.

The approved set (local/offset_approvals.json) is the reference for fixing the remaining
objects. The editor's workspace, exports and approvals are untracked local files, and an
item's export can be older than its project, so each snapshot is built from the project: the
state the editor showed when the item was approved.

Per item, <plugin>_<id>.json holds the catalog identity, the ROCK offset (format 3, both hands,
encoded exactly as Pose.cpp exportOffset/exportBothHands) and the raw project hands and tuning.
index.json lists every item with its review state and whether its hands differ from the
imported baseline. Re-running replaces the whole folder with the current approved set.

    python -I tools/snapshot_approved_offsets.py
"""
import json
import math
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "data" / "approved-grab-offsets"
TUNING_SOURCE = "Documents/My Games/Fallout4VR/Mods_Config/ROCK/ROCK_Developer.ini"


def ni_rows(q):
    """Pose.cpp niRows: NiMatrix3 rows are the rotated axes (transpose of the column matrix)."""
    x, y, z, w = q
    n = math.sqrt(x * x + y * y + z * z + w * w)
    x, y, z, w = x / n, y / n, z / n, w / n
    m = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [m[c][r] for r in range(3) for c in range(3)]


def rock_hand(hand):
    values = hand["values"]
    return {
        "translate": hand["translate"],
        "rotate": ni_rows(hand["rotation"]),
        "finger": {"values": [values[i] for i in range(15) if i % 3 == 1], "jointValues": values},
        "exactFinger": {"rig": "frik-normal-authored-v1", "rotations": [ni_rows(q) for q in hand["joints"]]},
    }


def edited(hand, baseline):
    return any(abs(abs(sum(a * b for a, b in zip(p, q))) - 1) > 1e-5 for p, q in zip(hand["joints"], baseline["joints"])) \
        or any(abs(a - b) > 1e-4 for a, b in zip(hand["translate"], baseline["translate"]))


def main():
    approved = json.loads((ROOT / "local" / "offset_approvals.json").read_text())
    catalog = json.loads((ROOT / "data" / "vanilla-grab-catalog" / "catalog.json").read_text())
    items = {f"{i['plugin']}_{i['form_id']}": i for i in catalog["items"]}
    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True)
    index = []
    for key in sorted(approved):
        project = json.loads((ROOT / "workspace" / f"{key}.project.json").read_text())
        item = items[key]
        for side in ("right", "left"):
            if not project[side]["present"]:
                raise SystemExit(f"{key}: approved without a {side} hand")
        offset = dict(project.get("original") or {})
        offset.update(format=3, object={"plugin": project["plugin"], "id": "0x" + project["id"]}, objectName=project["name"])
        offset["right"], offset["left"] = rock_hand(project["right"]), rock_hand(project["left"])
        record = {
            "object": {"plugin": item["plugin"], "formId": item["form_id"], "editorId": item["editor_id"], "name": item["name"],
                       "recordType": item["record_type"], "model": project["model"], "objectBounds": item["object_bounds"],
                       "weight": item["weight"], "catalogGroup": item["group_id"]},
            "review": {"document": project["review"], "right": project["right"]["review"], "left": project["left"]["review"],
                       "rightNote": project["right"]["reviewNote"], "leftNote": project["left"]["reviewNote"]},
            "offset": offset,
            "project": {key_: project[key_] for key_ in ("hand", "right", "left", "baselineRight", "baselineLeft", "tuning") if key_ in project},
        }
        # Older saved projects label tuning with the machine's Documents path; the snapshot keeps the label only.
        if "tuning" in record["project"]:
            record["project"]["tuning"] = dict(record["project"]["tuning"], source=TUNING_SOURCE)
        (OUT / f"{key}.json").write_text(json.dumps(record, indent=1), encoding="utf-8")
        index.append({"key": key, "name": item["name"], "recordType": item["record_type"], "model": project["model"],
                      "review": project["review"],
                      "rightEdited": edited(project["right"], project["baselineRight"]),
                      "leftEdited": edited(project["left"], project["baselineLeft"])})
    (OUT / "index.json").write_text(json.dumps({"source": "local/offset_approvals.json", "count": len(index), "items": index}, indent=1), encoding="utf-8")
    print(f"wrote {len(index)} approved offsets to {OUT}")


if __name__ == "__main__":
    main()
