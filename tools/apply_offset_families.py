"""Give every family member its approved source's offset (data/offset-families.json).

Source poses come from the frozen reference set data/approved-grab-offsets/. For each member:
- workspace project: both hands take the source's hand (object transform, joints, values), review
  offline_reviewed with a note naming the source; identity, baselines, original and asset hash stay.
- exports/<member>.json: format 3, both hands, encoded exactly as Pose.cpp exportBothHands.
Never touches approved items, the approval list or the game folder.

    python -I tools/apply_offset_families.py [--dry-run]
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from snapshot_approved_offsets import rock_hand  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
HAND_FIELDS = ("translate", "rotation", "scale", "joints", "values")


def main(dry_run):
    families = json.loads((ROOT / "data" / "offset-families.json").read_text())["members"]
    approved = set(json.loads((ROOT / "local" / "offset_approvals.json").read_text()))
    snapshot = ROOT / "data" / "approved-grab-offsets"
    sources = {}
    written = 0
    for member, entry in sorted(families.items()):
        if member in approved:
            raise SystemExit(f"{member} is approved; families never overwrite approved items")
        source = entry["source"]
        if source not in sources:
            sources[source] = json.loads((snapshot / f"{source}.json").read_text())
        src = sources[source]
        path = ROOT / "workspace" / f"{member}.project.json"
        project = json.loads(path.read_text())
        note = f"Family of {src['object']['name']} ({source}, {entry['kind']}): approved reference pose."
        for side in ("right", "left"):
            hand = project[side]
            for field in HAND_FIELDS:
                hand[field] = src["project"][side][field]
            hand.update(present=True, review="offline_reviewed", reviewNote=note)
        project["review"] = "offline_reviewed"
        offset = dict(project.get("original") or {})
        offset.update(format=3, object={"plugin": project["plugin"], "id": "0x" + project["id"]}, objectName=project["name"])
        offset["right"], offset["left"] = rock_hand(project["right"]), rock_hand(project["left"])
        if not dry_run:
            path.write_text(json.dumps(project, indent=4), encoding="utf-8")
            (ROOT / "exports" / f"{member}.json").write_text(json.dumps(offset, indent=4), encoding="utf-8")
        written += 1
    print(f"{'would write' if dry_run else 'wrote'} {written} family members from {len(sources)} approved sources")


if __name__ == "__main__":
    main("--dry-run" in sys.argv)
