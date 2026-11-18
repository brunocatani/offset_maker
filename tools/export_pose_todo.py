"""Write the items that still need a grab pose (to author by hand in game).

One row per listed library item (the same rows the editor shows): authorable, not approved, not a
family member, not listed in data/pose-todo-excluded.json, and no form with its world model saved
in game (data/in-game-grab-offsets/, written by tools/collect_default_offsets.py; run that first).
Forms in data/pose-review-requests.json are listed regardless, to be authored again, until
their own in-game save is collected. Inverted marks are included as a column. Output: exports/pose-todo.csv, and pose-todo.json (form
IDs) for tools/build_review_container.py.

    python -I tools/export_pose_todo.py
"""
import csv
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
VARIANT_WEAPON_NOTE = "gun_or_melee_separate_weapon_grip_pipeline"


def todo_items():
    catalog = json.loads((ROOT / "data" / "vanilla-grab-catalog" / "catalog.json").read_text())
    approved = set(json.loads((ROOT / "local" / "offset_approvals.json").read_text()))
    inverted_path = ROOT / "local" / "offset_inverted.json"
    inverted = set(json.loads(inverted_path.read_text())) if inverted_path.exists() else set()
    families = set(json.loads((ROOT / "data" / "offset-families.json").read_text())["members"])
    reps = {g["representative_form_id"] for g in catalog["groups"] if g.get("representative_form_id")}
    groups = {f"{item['plugin']}_{item['form_id']}": item.get("group_id") for item in catalog["items"]}
    in_game = json.loads((ROOT / "data" / "in-game-grab-offsets" / "index.json").read_text(encoding="utf-8"))["items"]
    saved_groups = {groups[entry["key"]] for entry in in_game if groups.get(entry["key"])}
    excluded = json.loads((ROOT / "data" / "pose-todo-excluded.json").read_text(encoding="utf-8"))["items"]
    requested = json.loads((ROOT / "data" / "pose-review-requests.json").read_text(encoding="utf-8"))["items"]
    saved_keys = {entry["key"] for entry in in_game}
    requested = {key for key in requested if key not in saved_keys}
    rows = []
    for item in catalog["items"]:
        key = f"{item['plugin']}_{item['form_id']}"
        if key not in requested and (
                item["form_id"] not in reps or item["excluded_reasons"] or item["record_type"] == "WEAP"
                or VARIANT_WEAPON_NOTE in item.get("notes", []) or key in approved or key in families
                or key in excluded or item.get("group_id") in saved_groups):
            continue
        rows.append({"plugin": item["plugin"], "formId": item["form_id"], "name": item["name"], "type": item["record_type"],
                     "model": item["group_model"], "inverted": key in inverted})
    return rows


def main():
    rows = todo_items()
    out = ROOT / "exports"
    with open(out / "pose-todo.csv", "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["plugin", "formId", "name", "type", "model", "inverted"])
        writer.writeheader()
        writer.writerows(rows)
    (out / "pose-todo.json").write_text(json.dumps(rows, indent=1), encoding="utf-8")
    print(f"{len(rows)} items ({sum(r['inverted'] for r in rows)} marked inverted) -> {out / 'pose-todo.csv'}")


if __name__ == "__main__":
    main()
