"""17-screen automatic UI pixel diff & regression detector for CendoriRC.

Compares freshly rendered gallery PNGs against a saved baseline so an agent
(or developer) immediately sees WHICH screens changed and by how many pixels,
catching unintended regressions on screens that should NOT have moved.

Usage:
    # 1) Save current 17 screens as baseline before editing:
    python tools/ui_preview/ui_diff.py --save-baseline

    # 2) After editing src/ui/*, incrementally rebuild + render + diff:
    python tools/ui_preview/ui_diff.py

    # 3) Fail (exit code 1) if any screen outside the allowed list changed:
    python tools/ui_preview/ui_diff.py --expect ac_auto
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
import shutil
import subprocess
import sys
import time

from PIL import Image, ImageChops

BASE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(BASE, "..", ".."))
GALLERY_DIR = os.path.join(BASE, "out", "gallery")
BASELINE_DIR = os.path.join(BASE, "out", "baseline")
DIFF_DIR = os.path.join(BASE, "out", "diff")

sys.path.insert(0, BASE)
import build_sim  # noqa: E402


def compare_pair(item_id, cur_dir=GALLERY_DIR, base_dir=BASELINE_DIR, diff_dir=DIFF_DIR):
    cur_path = os.path.join(cur_dir, f"{item_id}.png")
    base_path = os.path.join(base_dir, f"{item_id}.png")
    if not os.path.exists(cur_path):
        return {"id": item_id, "status": "missing", "changed_px": 0, "pct": 0.0}
    if not os.path.exists(base_path):
        return {"id": item_id, "status": "new", "changed_px": 0, "pct": 0.0}

    with Image.open(cur_path).convert("RGB") as im_cur, Image.open(base_path).convert("RGB") as im_base:
        if im_cur.size != im_base.size:
            return {"id": item_id, "status": "size_changed", "changed_px": im_cur.size[0] * im_cur.size[1], "pct": 100.0}
        diff = ImageChops.difference(im_cur, im_base)
        bbox = diff.getbbox()
        if bbox is None:
            diff_out = os.path.join(diff_dir, f"{item_id}_diff.png")
            if os.path.exists(diff_out):
                try:
                    os.remove(diff_out)
                except OSError:
                    pass
            return {"id": item_id, "status": "unchanged", "changed_px": 0, "pct": 0.0, "bbox": None}

        # Count non-zero pixels and create magenta visual highlight overlay
        gray = diff.convert("L")
        hist = gray.histogram()
        total = im_cur.size[0] * im_cur.size[1]
        changed = total - hist[0]
        pct = round((changed * 100.0) / total, 3)

        os.makedirs(diff_dir, exist_ok=True)
        mask = gray.point(lambda v: 255 if v > 0 else 0)
        dimmed = im_cur.point(lambda v: int(v * 0.45))
        magenta = Image.new("RGB", im_cur.size, (255, 40, 180))
        vis = Image.composite(magenta, dimmed, mask)
        vis.save(os.path.join(diff_dir, f"{item_id}_diff.png"))

        return {
            "id": item_id,
            "status": "changed",
            "changed_px": changed,
            "pct": pct,
            "bbox": list(bbox),
        }


def compare_all(ids, cur_dir=GALLERY_DIR, base_dir=BASELINE_DIR, diff_dir=DIFF_DIR):
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        results = list(ex.map(lambda i: compare_pair(i, cur_dir, base_dir, diff_dir), ids))
    return results


def save_baseline(cur_dir=GALLERY_DIR, base_dir=BASELINE_DIR):
    os.makedirs(base_dir, exist_ok=True)
    count = 0
    for fn in os.listdir(cur_dir) if os.path.isdir(cur_dir) else []:
        if fn.endswith(".png") and not fn.startswith("draft_"):
            shutil.copy2(os.path.join(cur_dir, fn), os.path.join(base_dir, fn))
            count += 1
    return count


def render_fresh():
    out_exe = os.path.join(build_sim.BUILD, f"ui_sim_diff_{os.getpid()}.exe")
    exe, _ = build_sim.build_sim(force_cpp=False, out_exe=out_exe)
    os.makedirs(GALLERY_DIR, exist_ok=True)
    try:
        subprocess.run([exe, "--gallery", GALLERY_DIR], cwd=ROOT, check=True)
    finally:
        try:
            os.remove(exe)
        except OSError:
            pass

    ppms = [os.path.join(GALLERY_DIR, f) for f in os.listdir(GALLERY_DIR) if f.endswith(".ppm")]

    def conv(ppm):
        png = os.path.splitext(ppm)[0] + ".png"
        with Image.open(ppm) as im:
            im.save(png)
        os.remove(ppm)

    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        list(ex.map(conv, ppms))


def main():
    ap = argparse.ArgumentParser(description="Incremental UI render + 17-screen pixel diff report")
    ap.add_argument("--save-baseline", action="store_true", help="Copy current gallery PNGs into baseline/")
    ap.add_argument("--no-build", action="store_true", help="Compare existing gallery/ vs baseline/ without rebuilding")
    ap.add_argument("--expect", nargs="*", help="Only these screen IDs are expected to change; exit 1 if others change")
    ap.add_argument("--json", action="store_true", help="Output JSON report")
    args = ap.parse_args()

    t0 = time.time()
    if not args.no_build:
        render_fresh()

    ids = sorted(
        os.path.splitext(fn)[0]
        for fn in (os.listdir(GALLERY_DIR) if os.path.isdir(GALLERY_DIR) else [])
        if fn.endswith(".png") and not fn.startswith("draft_")
    )

    if args.save_baseline:
        n = save_baseline()
        print(f"Saved {n} baseline screens to {BASELINE_DIR} ({time.time() - t0:.2f}s)")
        return 0

    if not os.path.isdir(BASELINE_DIR) or not any(f.endswith(".png") for f in os.listdir(BASELINE_DIR)):
        n = save_baseline()
        print(f"No baseline existed yet; initialized baseline with {n} screens ({time.time() - t0:.2f}s)")
        return 0

    results = compare_all(ids)
    changed = [r for r in results if r["status"] == "changed"]
    dt = time.time() - t0

    if args.json:
        print(json.dumps({"elapsed_s": round(dt, 2), "changed": changed, "all": results}, ensure_ascii=False, indent=2))
    else:
        print(f"\n[UI DIFF] {len(changed)}/{len(results)} screen(s) changed ({dt:.2f}s):")
        if not changed:
            print("  (all screens identical to baseline)")
        for r in changed:
            bx = r["bbox"]
            print(
                f"  - {r['id']:<14} {r['pct']:>6.3f}% ({r['changed_px']:>6} px)  "
                f"bbox=({bx[0]},{bx[1]})..({bx[2]},{bx[3]})  diff: out/diff/{r['id']}_diff.png"
            )

    if args.expect is not None:
        allowed = set(args.expect)
        unexpected = [r["id"] for r in changed if r["id"] not in allowed]
        if unexpected:
            print(f"\n[UI DIFF] UNEXPECTED changes outside --expect: {', '.join(unexpected)}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
