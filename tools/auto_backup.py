"""
Automatic backup of this project every 10 minutes, so work that is not
committed yet can be put back to any recent moment.

Windows Task Scheduler task "CendoriRC auto backup" runs "save" every 10 min
(with pythonw, no window). Each run stores every file git sees - committed
files and new ones, .gitignore respected (no .pio, no screenshots/) - as a
hidden snapshot refs/backup/YYYYMMDD-HHMMSS. Branches, commits, the staging
area and the files themselves are not touched, so the daily commit stays as
it is. A run where nothing changed stores nothing; only changed files take
space. Snapshots older than 14 days are deleted.

  python tools/auto_backup.py save                     store now
  python tools/auto_backup.py list [YYYY-MM-DD]        snapshot times (default today)

When something broke and the time is not known, start from the part:
  python tools/auto_backup.py history touch_buttons.cpp
        the times that file (or folder, e.g. src/io) changed, with +/- lines
  python tools/auto_backup.py diff "14:30" touch_buttons.cpp
        what is different now compared with that time

Put back (TIME = "2026-12-16 14:30", "14:30" = today; the last snapshot at
or before it is used; PATH = file or folder, a bare file name is searched):
  python tools/auto_backup.py restore TIME [PATH ...]
        copies that moment to backup_restore/<time>/ - the project is untouched
  python tools/auto_backup.py restore TIME [PATH ...] --here
        puts the project files (or only PATH) back to that moment. The state
        just before is stored first (undo = restore that time). Files made
        after that moment stay.

GitHub copy: once an hour (at the first "save" an hour after the last upload)
the newest snapshot is uploaded to the private repository (remote "mine",
supershopcover/cendori-work) as branch "backup", replaced each time. Only that
branch is written; firmware / main are never touched. If the PC is lost, the
work of at most about an hour is missing there.
  python tools/auto_backup.py push                     upload the newest snapshot now

Second folder: the tablet monitoring app
(%USERPROFILE%\\ProjectsFiles\\VisualStudioCode\\CendoriAppDC_widgetAI, its own git
repository whose "origin" belongs to the previous developer: never pushed to).
Each "save" here also runs "save --app": same 10-minute snapshots kept inside
that folder's .git, uploaded hourly to the same private repository as branch
"backup-monitor-app". Its snapshots hold only the files as they are now (no
link to that repository's commits) and leave out weather-config.js, because
that file and the old commits contain the weather API key.
Add --app to any command to work on it:
  python tools/auto_backup.py list --app
  python tools/auto_backup.py restore "14:30" weather.js --app

Python: %USERPROFILE%\\.platformio\\penv\\Scripts\\python.exe
Log: .git/auto_backup.log
"""
import datetime
import io
import os
import shutil
import subprocess
import sys
import tarfile
import time

RC_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# tablet monitoring app: the source the tablet's app is built from
APP_ROOT = os.path.join(os.path.expanduser("~"), "ProjectsFiles", "VisualStudioCode", "CendoriAppDC_widgetAI")
# its weather API key file is committed there: kept out of every snapshot, and snapshots get no parent
# commit, so the upload never carries that repository's history (which has the key too)
APP_SKIP = [":(exclude,glob)**/weather-config.js"]
PREFIX = "refs/backup/"
KEEP_DAYS = 14
REMOTE = "mine"                       # private: supershopcover/cendori-work (origin is public: never)
PUSH_EVERY_S = 3600


def select(root, remote_ref, with_head=True, skip=()):
    """Folder to work on, and the only GitHub ref this script writes for it.
    with_head False: snapshots start from nothing instead of the last commit and have no parent."""
    global ROOT, GIT_DIR, INDEX, LOG, RESTORE_DIR, REMOTE_REF, PUSHED, WITH_HEAD, EXTRA_SKIP
    ROOT = root
    WITH_HEAD = with_head
    EXTRA_SKIP = list(skip)
    GIT_DIR = os.path.join(ROOT, ".git")
    INDEX = os.path.join(GIT_DIR, "auto_backup_index")  # own staging file, never the real one
    LOG = os.path.join(GIT_DIR, "auto_backup.log")
    RESTORE_DIR = os.path.join(ROOT, "backup_restore")
    REMOTE_REF = remote_ref
    PUSHED = os.path.join(GIT_DIR, "auto_backup_pushed")  # "<commit> <unix time>" of the last upload


select(RC_ROOT, "refs/heads/backup")
# backup_restore/ is kept out by .gitignore (naming an ignored folder here makes git add fail)
SKIP = [":(exclude,glob)**/__pycache__/**", ":(exclude,glob)**/*.pyc"]
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
GIT = shutil.which("git") or r"C:\Program Files\Git\cmd\git.exe"


def git(*args, env=None, check=True, raw=False, stdin=None, timeout=None):
    # autocrlf off: snapshots keep each file's bytes as they are (LF or CRLF),
    # so a restore gives back exactly the same files
    r = subprocess.run([GIT, "-c", "core.autocrlf=false", "-c", "core.safecrlf=false", *args],
                       cwd=ROOT, env=env, input=stdin, capture_output=True, creationflags=NO_WINDOW,
                       timeout=timeout)
    if check and r.returncode:
        raise RuntimeError("git %s: %s" % (args[0], r.stderr.decode("utf-8", "replace").strip()))
    return r.stdout if raw else r.stdout.decode("utf-8", "replace").strip()


def log(text):
    line = "%s %s\n" % (datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"), text)
    try:
        old = open(LOG, encoding="utf-8").readlines()[-300:] if os.path.exists(LOG) else []
        with open(LOG, "w", encoding="utf-8") as f:
            f.writelines(old + [line])
    except OSError:
        pass


def snapshots():
    """[(time, ref, commit, tree)] oldest first."""
    out = []
    for line in git("for-each-ref", "--sort=refname",
                    "--format=%(refname) %(objectname) %(tree)", PREFIX).splitlines():
        ref, sha, tree = line.split()
        try:
            t = datetime.datetime.strptime(ref[len(PREFIX):], "%Y%m%d-%H%M%S")
        except ValueError:
            continue
        out.append((t, ref, sha, tree))
    return out


def prune(snaps):
    limit = datetime.datetime.now() - datetime.timedelta(days=KEEP_DAYS)
    for t, ref, _, _ in snaps:
        if t < limit:
            git("update-ref", "-d", ref, check=False)


def current_tree():
    """Tree of the files as they are now (stored as objects, no commit made)."""
    lock = INDEX + ".lock"
    if os.path.exists(lock) and time.time() - os.path.getmtime(lock) > 600:
        os.remove(lock)  # left by a run that was killed
    env = dict(os.environ, GIT_INDEX_FILE=INDEX)
    head = git("rev-parse", "-q", "--verify", "HEAD", check=False)
    # from the last commit: keeps committed files .gitignore would hide
    git("read-tree", *([head] if head and WITH_HEAD else ["--empty"]), env=env)
    git("add", "-A", "--", ".", *SKIP, *EXTRA_SKIP, env=env)
    return git("write-tree", env=env), head


def save(reason="auto"):
    tree, head = current_tree()
    snaps = snapshots()
    if snaps and snaps[-1][3] == tree:
        prune(snaps)
        return None  # nothing changed since the last snapshot
    now = datetime.datetime.now()
    branch = git("symbolic-ref", "-q", "--short", "HEAD", check=False) or "no branch"
    msg = "%s backup %s (branch %s, commit %s)" % (reason, now.strftime("%Y-%m-%d %H:%M:%S"),
                                                  branch, head[:7] or "none")
    sha = git("commit-tree", tree, "-m", msg, *(["-p", head] if head and WITH_HEAD else []))
    ref = PREFIX + now.strftime("%Y%m%d-%H%M%S")
    git("update-ref", ref, sha)
    prune(snaps)
    git("gc", "--auto", "--quiet", check=False)
    return ref


def push(now=False):
    """Upload the newest snapshot as GitHub branch "backup" (hourly; now=True: at once).
    Returns the commit uploaded, or None when there is nothing new / it is not time yet."""
    snaps = snapshots()
    if not snaps:
        return None
    sha = snaps[-1][2]
    try:
        last_sha, last_t = open(PUSHED, encoding="utf-8").read().split()
        last_t = float(last_t)
    except (OSError, ValueError):
        last_sha, last_t = "", 0.0
    if sha == last_sha or (not now and time.time() - last_t < PUSH_EVERY_S):
        return None
    if not git("remote", "get-url", REMOTE, check=False):
        raise RuntimeError('no remote "%s" (the private GitHub repository)' % REMOTE)
    # never a sign-in window from the scheduled task: a missing login fails and is logged
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GCM_INTERACTIVE="never")
    git("push", "--quiet", REMOTE, "+%s:%s" % (sha, REMOTE_REF), env=env, timeout=300)
    with open(PUSHED, "w", encoding="utf-8") as f:
        f.write("%s %d\n" % (sha, time.time()))
    return sha


def parse_when(text):
    text = text.strip()
    for fmt in ("%Y-%m-%d %H:%M:%S", "%Y-%m-%d %H:%M", "%Y-%m-%d"):
        try:
            t = datetime.datetime.strptime(text, fmt)
            return t.replace(hour=23, minute=59, second=59) if fmt == "%Y-%m-%d" else t
        except ValueError:
            pass
    for fmt in ("%H:%M:%S", "%H:%M"):
        try:
            t = datetime.datetime.strptime(text, fmt).time()
            return datetime.datetime.combine(datetime.date.today(), t)
        except ValueError:
            pass
    raise SystemExit('time not understood: "%s" (use "2026-12-16 14:30" or "14:30")' % text)


def at(when):
    """Last snapshot at or before the given time."""
    t = parse_when(when)
    snaps = [s for s in snapshots() if s[0] <= t]
    if not snaps:
        raise SystemExit("no snapshot at or before %s" % t)
    return snaps[-1]


def resolve(paths, *trees):
    """Files / folders as git paths; a bare file name (touch_buttons.cpp) is
    looked up in the given trees and may match more than one file."""
    out, known = [], None
    for path in paths:
        p = path.replace("\\", "/")
        if os.path.isabs(path):
            p = os.path.relpath(path, ROOT).replace("\\", "/")
        p = p.strip("/")
        if "/" in p or os.path.exists(os.path.join(ROOT, p)):
            out.append(p)
            continue
        if known is None:
            known = set()
            for t in trees:
                known.update(git("ls-tree", "-r", "--name-only", t).splitlines())
        hits = sorted(f for f in known if f.rsplit("/", 1)[-1] == p)
        if not hits:
            raise SystemExit("no file named %s in the backups" % path)
        out.extend(hits)
    return out


def files_in(tree, specs):
    return git("ls-tree", "-r", "--name-only", tree, "--", *specs).splitlines()


def numstat(lines):
    """{file: (added, removed)} from --numstat lines."""
    out = {}
    for line in lines:
        a, d, f = line.split("\t", 2)
        out[f] = (int(a) if a.isdigit() else 0, int(d) if d.isdigit() else 0)
    return out


def cmd_list(day=None):
    d = parse_when(day).date() if day else datetime.date.today()
    snaps = snapshots()
    shown = 0
    for i, (t, ref, sha, tree) in enumerate(snaps):
        if t.date() != d:
            continue
        n = len(git("diff", "--name-only", snaps[i - 1][3], tree).splitlines()) if i else "-"
        print("%s  %3s file(s) changed  %s" % (t.strftime("%Y-%m-%d %H:%M:%S"), n,
                                               git("log", "-1", "--format=%s", sha)))
        shown += 1
    days = sorted({t.date() for t, _, _, _ in snaps})
    print("%d snapshot(s) on %s. Days with snapshots: %s" % (
        shown, d, ", ".join(x.strftime("%m-%d") for x in days) or "none"))


def cmd_history(paths):
    snaps = snapshots()
    if not snaps:
        raise SystemExit("no snapshots yet")
    now, _ = current_tree()
    specs = resolve(paths, snaps[-1][3], now)
    names = files_in(snaps[-1][3], specs) or files_in(now, specs)
    if not names:
        raise SystemExit("no file matches %s" % " ".join(paths))
    print("files: %s" % ", ".join(names[:6]) + (" ... (%d)" % len(names) if len(names) > 6 else ""))
    pairs = "".join("%s %s\n" % (a[3], b[3]) for a, b in zip(snaps, snaps[1:]))
    out = git("diff-tree", "--stdin", "-r", "--numstat", "--", *specs, stdin=pairs.encode()) if pairs else ""
    changes, cur = {}, None
    for line in out.splitlines():
        if "\t" not in line:
            cur = line.strip()  # "<older tree> <newer tree>"
            continue
        changes.setdefault(cur, []).append(line)
    print("%s  first backup" % snaps[0][0].strftime("%Y-%m-%d %H:%M:%S"))
    count = 0
    for older, (t, _, _, tree) in zip(snaps, snaps[1:]):
        pair = "%s %s" % (older[3], tree)
        if pair not in changes:
            continue
        st = numstat(changes[pair])
        add, rem = sum(a for a, _ in st.values()), sum(d for _, d in st.values())
        what = ", ".join(os.path.basename(f) for f in list(st)[:3]) + (" ..." if len(st) > 3 else "")
        print("%s  +%-4d -%-4d %s" % (t.strftime("%Y-%m-%d %H:%M:%S"), add, rem, what))
        count += 1
    if git("diff", "--name-only", snaps[-1][3], now, "--", *specs):
        print("(now)                changed again since the last backup")
    print("%d change(s) in the backups. Older history: the daily commits (git log -- %s)"
          % (count, " ".join(specs)))


def cmd_diff(when, paths):
    st, _, _, tree = at(when)
    now, _ = current_tree()
    specs = resolve(paths, tree, now) or ["."]
    out = git("diff", "--stat", "-p", tree, now, "--", *specs)
    print("%s -> now%s" % (st, ": no difference" if not out else ""))
    if out:
        print(out)


def cmd_restore(when, paths, here):
    st, _, sha, tree = at(when)
    specs = resolve(paths, tree, current_tree()[0]) if paths else []
    names = files_in(tree, specs) if specs else None
    if specs:
        missing = [p for p in specs if not files_in(tree, [p])]
        if missing:
            print("not in the %s backup (made later), left as they are: %s" % (st, ", ".join(missing)))
        if not names:
            raise SystemExit("nothing to restore")
    if here:
        before = save("before-restore") or snapshots()[-1][1]  # unchanged: the last one is that state
        git("restore", "--source", sha, "--worktree", "--", *(names or ["."]))
        print("put back to %s: %s" % (st, "%d file(s)" % len(names) if names else "the whole project"))
        print('undo: restore "%s"%s --here' % (
            datetime.datetime.strptime(before[len(PREFIX):], "%Y%m%d-%H%M%S"),
            "".join(" " + p for p in paths)))
        return
    dest = os.path.join(RESTORE_DIR, st.strftime("%Y%m%d-%H%M%S"))
    if os.path.exists(dest):
        raise SystemExit("already there: %s" % dest)
    data = git("archive", "--format=tar", sha, *(["--"] + names if names else []), raw=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        tar.extractall(dest)
    print("%s of %s copied to %s" % ("%d file(s)" % len(names) if names else "the project", st, dest))


def main(argv):
    args = argv[1:]
    app = "--app" in args
    args = [a for a in args if a != "--app"]
    if app:
        select(APP_ROOT, "refs/heads/backup-monitor-app", with_head=False, skip=APP_SKIP)
    cmd = args[0] if args else "help"  # the scheduled task passes "save"
    rest = [a for a in args[1:] if a != "--here"]
    if cmd == "save" and not app and os.path.isdir(os.path.join(APP_ROOT, ".git")):
        # the monitoring app too, in its own process: a problem there never stops this backup
        try:
            subprocess.run([sys.executable, os.path.abspath(__file__), "save", "--app"],
                           creationflags=NO_WINDOW, timeout=900)
        except Exception as e:  # noqa: BLE001
            log("monitoring app backup FAILED: %s" % e)
    try:
        if cmd == "save":
            ref = save()
            log("saved " + ref if ref else "no change")
            if sys.stdout:
                print(ref or "no change since the last snapshot")
            try:  # an upload problem (offline, login) never stops the local backup
                up = push()
                if up:
                    log("uploaded %s to %s %s" % (up[:7], REMOTE, REMOTE_REF))
            except Exception as e:  # noqa: BLE001
                log("upload FAILED (retried at the next save): %s" % e)
        elif cmd == "push":
            up = push(now=True)
            msg = ("uploaded %s to %s %s" % (up[:7], REMOTE, REMOTE_REF)) if up else "already uploaded"
            log(msg)
            print(msg)
        elif cmd == "list":
            cmd_list(rest[0] if rest else None)
        elif cmd == "history" and rest:
            cmd_history(rest)
        elif cmd == "diff" and rest:
            cmd_diff(rest[0], rest[1:])
        elif cmd == "restore" and rest:
            cmd_restore(rest[0], rest[1:], "--here" in args)
        else:
            print(__doc__)
            return 2
    except Exception as e:  # noqa: BLE001 - the log is the only output under pythonw
        log("FAILED %s: %s" % (cmd, e))
        if sys.stderr:
            print("FAILED: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
