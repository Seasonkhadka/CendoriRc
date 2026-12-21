"""Deploy the UI simulator to the user's preview (http://127.0.0.1:8765).

The user's preview (watch.py, release mode) never compiles. It runs the build
this script copies to out/release/v<N>/ and switches to it in about 2 s. Work in
progress stays on the work preview (watch.py --dev, port 8766), so a half-done
change or a build error there never reaches the user.

    python tools/ui_preview/deploy.py            # deploy the current build
    python tools/ui_preview/deploy.py --list     # deployed versions

Steps: take the work preview's build (or build here if it is not running) ->
copy it -> run the scenario tests on the copy (stop on failure) -> render all
screens -> point current.json at it. The last 3 versions are kept.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.request

BASE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, BASE)

import build_sim  # noqa: E402
import scenarios  # noqa: E402
import watch  # noqa: E402  (item lists, paths; importing starts nothing)

from PIL import Image  # noqa: E402

DEV_URL = "http://127.0.0.1:8766"
KEEP = 3


def dev_status():
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    try:
        with opener.open(DEV_URL + "/api/status", timeout=2.0) as r:
            st = json.loads(r.read().decode("utf-8"))
            return st if st.get("mode", "dev") == "dev" else None
    except (OSError, ValueError):
        return None


def versions():
    out = []
    if os.path.isdir(watch.RELEASE_ROOT):
        for name in os.listdir(watch.RELEASE_ROOT):
            if name.startswith("v") and name[1:].isdigit():
                out.append(int(name[1:]))
    return sorted(out)


def take_build():
    """Path of a finished build: the work preview's, else a fresh one."""
    st = dev_status()
    if st is None:
        print("Work preview not running: building here...", flush=True)
        exe, _ = build_sim.build_sim(out_exe=build_sim.CACHED_EXE)
        return exe
    for _ in range(300):  # wait for a running build (up to ~5 min)
        if not st.get("building"):
            break
        time.sleep(1.0)
        st = dev_status() or st
    if st.get("error"):
        first = "\n".join(st["error"].splitlines()[:6])
        raise SystemExit(f"Not deployed: the work preview has an error.\n{first}")
    if not os.path.isfile(build_sim.CACHED_EXE):
        raise SystemExit("Not deployed: no build found.")
    return build_sim.CACHED_EXE


def render_gallery(exe, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    res = subprocess.run([exe, "--gallery", out_dir], cwd=watch.ROOT, capture_output=True, text=True)
    if res.returncode != 0:
        raise SystemExit(f"Not deployed: screen render failed.\n{res.stderr[-800:]}")
    for fn in os.listdir(out_dir):
        if fn.endswith(".ppm"):
            ppm = os.path.join(out_dir, fn)
            with Image.open(ppm) as im:
                im.save(ppm[:-4] + ".png")
            os.remove(ppm)


def deploy():
    src = take_build()
    vers = versions()
    ver = (vers[-1] if vers else 0) + 1
    d = os.path.join(watch.RELEASE_ROOT, f"v{ver}")
    os.makedirs(d)
    exe = os.path.join(d, "ui_sim.exe")
    shutil.copy2(src, exe)
    try:
        print(f"Testing v{ver}...", flush=True)
        passed, failed, lines = scenarios.run(exe, quiet=True)
        if failed:
            bad = "\n".join(ln for ln in lines if not ln.startswith("PASS"))
            raise SystemExit(f"Not deployed: {failed} scenario test(s) failed.\n{bad}")
        print(f"  scenarios: {passed} passed", flush=True)
        print("Rendering all screens...", flush=True)
        render_gallery(exe, os.path.join(d, "gallery"))
    except BaseException:
        shutil.rmtree(d, ignore_errors=True)
        raise

    watch.reload_item_lists()
    info = {
        "version": ver,
        "dir": f"v{ver}",
        "time": time.strftime("%m-%d %H:%M"),
        "gallery_items": [list(x) for x in watch.GALLERY_ITEMS],
        "draft_items": [list(x) for x in watch.DRAFT_ITEMS],
    }
    with open(os.path.join(d, "info.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, ensure_ascii=False, indent=1)
    tmp = watch.RELEASE_PTR + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(info, f, ensure_ascii=False, indent=1)
    os.replace(tmp, watch.RELEASE_PTR)  # the user's preview switches within ~2 s
    print(f"Deployed v{ver} ({info['time']}).", flush=True)

    for old in versions()[:-KEEP]:  # a running exe cannot be removed: skipped quietly
        shutil.rmtree(os.path.join(watch.RELEASE_ROOT, f"v{old}"), ignore_errors=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    if args.list:
        cur = watch.read_release_ptr()
        for v in versions():
            mark = " <- current" if cur and cur.get("version") == v else ""
            print(f"v{v}{mark}")
        return
    deploy()


if __name__ == "__main__":
    main()
