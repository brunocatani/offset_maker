"""Generate ROCK's grab pose library as C++ source.

ROCK seats an object that has no authored offset by borrowing the pose of the authored objects
shaped most like it (ROCK: src/physics-interaction/grab/GrabPoseLibrary.h). This tool writes the
table that solve reads: for each authored hand pose with a known mesh, the object's shape
signature and the pose expressed in the object's upright shape frame.

Input: data/default-grab-offsets.json (tools/collect_default_offsets.py) and a folder of object
meshes, one <form id>.npz per Fallout4.esm form with "triangles" (n, 3, 3) in the object's root
space. Forms without a mesh file are left out of the library; they keep their own offset.

The shape functions here are the reference for ROCK's C++ (grab_pose_library::describeShape,
sampleSurface, transfer); --fixture writes cases ROCK's test compares against.

    python tools/export_rock_grab_library.py --meshes <folder> --out <ROCK>/src/physics-interaction/grab/GrabPoseLibraryData.cpp
        [--fixture <ROCK>/tests/fixtures/grab_pose_library.json]
"""
import json
import math
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
PROFILE_BINS = 8
SURFACE_SAMPLES = 400
PALM_FOOTPRINT = 3.0
# Fraction of an extent within which a vertex counts as lying on a dividing plane.
EDGE_MARGIN = 1e-4
# R2 low-discrepancy sequence (plastic number), for sample positions inside a triangle.
R2_A1, R2_A2 = 0.7548776662466927, 0.5698402909980532


def sample_surface(triangles, count=SURFACE_SAMPLES):
    """count surface points spread by area: one every total/count of accumulated area, walking the
    triangles in order; the point inside its triangle comes from the R2 sequence."""
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
    total = float(area.sum())
    if not total > 0:
        return np.zeros((0, 3))
    step = total / count
    out = []
    accumulated = 0.0
    next_at = step / 2
    for i in range(len(triangles)):
        accumulated += float(area[i])
        while next_at <= accumulated and len(out) < count:
            n = len(out) + 1
            u, v = (0.5 + R2_A1 * n) % 1.0, (0.5 + R2_A2 * n) % 1.0
            if u + v > 1.0:
                u, v = 1.0 - u, 1.0 - v
            out.append(a[i] + (b[i] - a[i]) * u + (c[i] - a[i]) * v)
            next_at += step
    return np.array(out)


def describe_shape(triangles):
    """Upright shape frame and signature of a mesh in its root space.

    e3 is the authored up (+Z), e1 the principal horizontal axis of the surface pointing toward the
    thinner end, e2 = e3 x e1. Returns center, axes (rows e1 e2 e3), extents along them, features.
    """
    verts = triangles.reshape(-1, 3)
    a, b, c = triangles[:, 0], triangles[:, 1], triangles[:, 2]
    area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2 + 1e-9
    cent = (a + b + c) / 3
    w = area / area.sum()
    mean_xy = (w[:, None] * cent[:, :2]).sum(0)
    d = cent[:, :2] - mean_xy
    sxx, sxy, syy = float((w * d[:, 0] * d[:, 0]).sum()), float((w * d[:, 0] * d[:, 1]).sum()), float((w * d[:, 1] * d[:, 1]).sum())
    # Major axis of the 2x2 covariance, closed form.
    angle = 0.5 * math.atan2(2.0 * sxy, sxx - syy)
    e1 = np.array([math.cos(angle), math.sin(angle), 0.0])
    e3 = np.array([0.0, 0.0, 1.0])
    e2 = np.cross(e3, e1)
    proj = np.array([verts @ e1, verts @ e2, verts[:, 2]])
    lo, hi = proj.min(1), proj.max(1)
    center = e1 * (lo[0] + hi[0]) / 2 + e2 * (lo[1] + hi[1]) / 2 + e3 * (lo[2] + hi[2]) / 2
    dims = np.maximum(hi - lo, 1e-3)
    rel = verts - center
    t = rel @ e1
    spread = np.abs(rel @ e2) + np.abs(rel[:, 2])
    # Vertices on the dividing plane belong to neither half (rounding must not move them).
    margin = EDGE_MARGIN * dims[0]
    upper, lower = spread[t > margin], spread[t < -margin]
    if len(upper) and len(lower) and median(upper) > median(lower):
        e1, e2 = -e1, -e2
    axes = np.array([e1, e2, e3])
    profile = np.concatenate([radial_profile(rel, axes[0], dims[0]), radial_profile(rel, axes[2], dims[2])])
    features = np.concatenate([np.log(dims), 2.0 * np.array([dims[1] / dims[0], dims[2] / max(dims[0], dims[1])]),
                               0.6 * profile])
    return center, axes, dims, features


def median(values):
    """Upper median (element n // 2 of the sorted values), as std::nth_element gives it."""
    return float(np.sort(values)[len(values) // 2])


def radial_profile(rel, axis, length):
    """Per band along the axis, the 90th percentile distance of the vertices from it, scaled to 1."""
    t = rel @ axis
    radial = np.linalg.norm(rel - np.outer(t, axis), axis=1)
    out = np.zeros(PROFILE_BINS)
    for i in range(PROFILE_BINS):
        lo = -length / 2 + length * i / PROFILE_BINS
        hi = -length / 2 + length * (i + 1) / PROFILE_BINS
        # A vertex on a band edge counts for both bands, whichever side rounding puts it.
        band = np.sort(radial[(t >= lo - EDGE_MARGIN * length) & (t <= hi + EDGE_MARGIN * length)])
        if len(band):
            out[i] = band[min(len(band) - 1, int(0.9 * len(band)))]
    return out / max(float(out.max()), 1e-6)


def clearance(points):
    """Distance out of the palm (-Y of the palm frame, origin at the palm point) to the nearest
    surface point inside the palm footprint; None when the footprint is empty."""
    inside = np.hypot(points[:, 0], points[:, 2]) < PALM_FOOTPRINT
    return float((-points[inside, 1]).min()) if inside.any() else None


def transfer(exemplar, center, axes, dims, samples, heading):
    """The exemplar's grip on a mesh at a quarter-turn heading about its up axis.
    Returns (R, t): object point p -> palm frame R @ p + t."""
    c, s = (1, 0, -1, 0)[heading], (0, 1, 0, -1)[heading]
    turned = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]], float) @ axes
    turned_dims = dims[[1, 0, 2]] if heading % 2 else dims
    r = np.array(exemplar["canonToPalm"]).reshape(3, 3) @ turned
    palm_object = center + turned.T @ (np.array(exemplar["palmNorm"]) * turned_dims)
    t = -r @ palm_object
    have = clearance(samples @ r.T + t)
    if have is not None and exemplar["hasClearance"]:
        t = t + np.array([0.0, min(6.0, max(-6.0, have - exemplar["clearance"])), 0.0])
    return r, t


def number(value):
    value = float(value)
    if not math.isfinite(value):
        raise SystemExit(f"non-finite value {value}")
    text = f"{value:.7g}"
    if "e" not in text and "." not in text:
        text += ".0"
    return text + "f"


def floats(values):
    return "{ " + ", ".join(number(v) for v in values) + " }"


def main(argv):
    if "--out" not in argv or "--meshes" not in argv:
        raise SystemExit("usage: export_rock_grab_library.py --meshes <folder> --out <GrabPoseLibraryData.cpp> [--fixture <json>]")
    out = Path(argv[argv.index("--out") + 1])
    meshes = Path(argv[argv.index("--meshes") + 1])
    source = json.loads((ROOT / "data" / "default-grab-offsets.json").read_text(encoding="utf-8"))

    exemplars = {"right": [], "left": []}
    fixture_meshes = []
    missing = 0
    for name, entry in sorted(source["offsets"].items()):
        obj = entry["offset"]["object"]
        path = meshes / f"{int(obj['id'], 16):08X}.npz"
        if obj["plugin"] != "Fallout4.esm" or obj.get("variant") or not path.exists():
            missing += 1
            continue
        triangles = np.load(path)["triangles"].astype(float)
        if len(triangles) < 4:
            missing += 1
            continue
        center, axes, dims, features = describe_shape(triangles)
        samples = sample_surface(triangles)
        for side in ("right", "left"):
            hand = entry["offset"].get(side)
            if not hand or hand.get("bodyNode"):
                continue
            # Rows of the saved rotation are the object's axes in the palm frame.
            r = np.array(hand["rotate"], float).reshape(3, 3).T
            t = np.array(hand["translate"], float)
            palm_object = r.T @ (-t)
            have = clearance(samples @ r.T + t)
            finger = hand.get("finger", {}).get("values")
            exemplars[side].append({
                "name": entry["name"], "plugin": obj["plugin"].lower(), "formId": int(obj["id"], 16),
                "features": features.tolist(), "canonToPalm": (r @ axes.T).reshape(-1).tolist(),
                "palmNorm": ((axes @ (palm_object - center)) / dims).tolist(),
                "clearance": have if have is not None else 0.0, "hasClearance": have is not None,
                "fingerValues": finger or [1.0] * 5,
            })
        # Fixture meshes have a clear long side: a round footprint has no defined heading to compare.
        if (len(fixture_meshes) < 6 and 40 <= len(triangles) <= 400 and dims[1] < 0.7 * dims[0] and
                len(fixture_meshes) * 150 <= len(exemplars["right"])):
            fixture_meshes.append((entry["name"], triangles, center, axes, dims, features, samples))

    lines = []
    for side in ("right", "left"):
        lines.append(f"        constexpr Exemplar k{side.capitalize()}Exemplars[] = {{")
        for e in exemplars[side]:
            label = e["name"].replace("\\", "").replace('"', "")
            lines.append("            { " + ", ".join([
                f'"{label}"', f'"{e["plugin"]}"', f'0x{e["formId"]:08X}u', floats(e["features"]),
                floats(e["canonToPalm"]), floats(e["palmNorm"]), number(e["clearance"]),
                "true" if e["hasClearance"] else "false", floats(e["fingerValues"])]) + " },")
        lines.append("        };")
        lines.append("")

    text = "\n".join([
        "// Generated by the grab-offset authoring tool (Offset Maker,",
        "// tools/export_rock_grab_library.py) from its default offset set and the objects' meshes.",
        "// Do not edit by hand: change the authoring data and regenerate. Declared in GrabPoseLibrary.h.",
        f"// {len(exemplars['right'])} right-hand and {len(exemplars['left'])} left-hand exemplars.",
        '#include "physics-interaction/grab/GrabPoseLibrary.h"',
        "",
        "namespace rock::grab_pose_library",
        "{",
        "    namespace",
        "    {",
        "        // clang-format off",
        *lines[:-1],
        "        // clang-format on",
        "    }",
        "",
        "    std::span<const Exemplar> exemplars(bool left) noexcept",
        "    {",
        "        return left ? std::span<const Exemplar>(kLeftExemplars) : std::span<const Exemplar>(kRightExemplars);",
        "    }",
        "}",
        "",
    ])
    out.write_text(text, encoding="ascii", errors="replace", newline="\r\n")
    print(f"{len(exemplars['right'])} right and {len(exemplars['left'])} left exemplars, {missing} authored objects "
          f"without a mesh -> {out} ({out.stat().st_size} bytes)")

    if "--fixture" in argv:
        cases = []
        for index, (name, triangles, *_) in enumerate(fixture_meshes):
            # The expectations describe exactly the triangles the fixture stores.
            triangles = np.round(triangles, 5).astype(np.float32).astype(float)
            center, axes, dims, features = describe_shape(triangles)
            samples = sample_surface(triangles)
            exemplar = exemplars["right"][(index * 131 + 7) % len(exemplars["right"])]
            transfers = []
            for heading in range(4):
                r, t = transfer(exemplar, center, axes, dims, samples, heading)
                transfers.append({"heading": heading, "rotate": r.reshape(-1).tolist(), "translate": t.tolist()})
            cases.append({
                "name": name, "triangles": triangles.reshape(-1).tolist(),
                "center": center.tolist(), "axes": axes.reshape(-1).tolist(), "dims": dims.tolist(),
                "features": features.tolist(), "sampleCount": len(samples),
                "sampleFirst": samples[0].tolist(), "sampleLast": samples[-1].tolist(),
                "exemplar": {k: exemplar[k] for k in ("canonToPalm", "palmNorm", "clearance", "hasClearance")},
                "transfers": transfers,
            })
        fixture = Path(argv[argv.index("--fixture") + 1])
        fixture.write_text(json.dumps({"cases": cases}), encoding="ascii")
        print(f"{len(cases)} fixture cases -> {fixture} ({fixture.stat().st_size} bytes)")


if __name__ == "__main__":
    main(sys.argv[1:])
