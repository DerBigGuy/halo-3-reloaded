#!/usr/bin/env python3
"""Work tracks: every piece of work on its own branch, combined automatically for the dev build.

  master          stable releases
  beta            what the next beta release contains; tracks reach it only through `ship`
  track/<name>    one piece of work, in its own folder (see `start`)
  dev             beta + every track's commits, checked out in the main folder and rebuilt
                  by `combine`; local only, never pushed

Commands
  start <name>            create a track from beta (or reuse it) and print its folder
  list                    show every track: commits, uncommitted files, clashes, in beta
  check [file]... [--release]
                          compile files of the current track with the dev build's flags
                          (no files: everything the track changed; a header or .inl: the
                          source that includes it). --release also checks them as the
                          release machines build them (Mac flags, no C library headers)
  dev [--only=a,b] [--require=a,b]
                          combine, then build the dev game. --only: beta plus just those
                          tracks (--only alone: plain beta), to try the exact mix that
                          will ship. --require: fail if one of them was left out
  ship <name>... [--push] [--dry-run] [--unbuilt]
                          merge the named tracks into beta and remove them. Refuses if
                          this exact mix has not been built (`dev --only`), or while a
                          release is held
  hold [reason] | release  stop / allow shipping, e.g. while a beta is being released
  finish <name> [--force] remove a track that is already in beta (--force: archive it anyway)
  adopt <name>            move uncommitted edits in the main folder onto a new track
  combine                 rebuild dev from beta + all tracks (the Dev shortcut does this)

The folder for tracks is `git config halo3.tracksdir` (default: <main folder>-tracks).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

TRACK_PREFIX = "track/"
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9-]{0,47}$")


def run(args, cwd=None, env=None, check=True, text=True, input=None):
    p = subprocess.run(args, cwd=cwd, env=env, capture_output=True, text=text, input=input)
    if check and p.returncode != 0:
        msg = (p.stderr or p.stdout or "").strip()
        raise SystemExit(f"error: {' '.join(args[:4])}...: {msg}")
    return p


def git(*args, cwd=None, env=None, check=True, input=None):
    return run(["git", *args], cwd=cwd or MAIN, env=env, check=check, input=input)


def out(*args, cwd=None, env=None):
    return git(*args, cwd=cwd, env=env).stdout.strip()


def norm(path):
    return os.path.normcase(os.path.normpath(os.path.abspath(path)))


def find_main():
    common = run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"]).stdout.strip()
    return os.path.dirname(os.path.normpath(common)), os.path.normpath(common)


MAIN, COMMON = find_main()


def tracks_dir():
    p = git("config", "--get", "halo3.tracksdir", check=False).stdout.strip()
    return os.path.normpath(p) if p else MAIN + "-tracks"


def worktrees():
    """branch name -> worktree path"""
    result, path = {}, None
    for line in out("worktree", "list", "--porcelain").splitlines():
        if line.startswith("worktree "):
            path = os.path.normpath(line[9:])
        elif line.startswith("branch refs/heads/") and path:
            result[line[18:]] = path
    return result


def tracks():
    names = out("for-each-ref", "--format=%(refname:short)", "refs/heads/" + TRACK_PREFIX).splitlines()
    wts = worktrees()
    return [(n[len(TRACK_PREFIX):], wts.get(n)) for n in sorted(names) if n]


def is_ancestor(a, b):
    return git("merge-base", "--is-ancestor", a, b, check=False).returncode == 0


def dirty_files(path, untracked=True):
    args = ["status", "--porcelain"] + ([] if untracked else ["--untracked-files=no"])
    lines = git(*args, cwd=path).stdout.splitlines()
    return [l[3:].split(" -> ")[-1].strip('"') for l in lines if l.strip()]


def snapshot(path):
    """Commit of the worktree as it is now (committed + uncommitted edits), without touching it."""
    head = out("rev-parse", "HEAD", cwd=path)
    if not dirty_files(path):
        return head
    index = out("rev-parse", "--path-format=absolute", "--git-path", "index", cwd=path)
    fd, tmp = tempfile.mkstemp(prefix="track-index-")
    os.close(fd)
    try:
        if os.path.exists(index):
            shutil.copyfile(index, tmp)
        else:
            os.remove(tmp)
        env = dict(os.environ, GIT_INDEX_FILE=tmp)
        git("add", "-A", cwd=path, env=env)
        tree = out("write-tree", cwd=path, env=env)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    return out("commit-tree", tree, "-p", head, "-m", "uncommitted work", cwd=path)


def merge(base_commit, other, message):
    """Merge `other` into `base_commit` without a checkout. Returns (commit, conflicted_files)."""
    p = git("merge-tree", "--write-tree", "--name-only", "--no-messages", base_commit, other, check=False)
    lines = p.stdout.strip().splitlines()
    if p.returncode == 1:
        return None, lines[1:]
    if p.returncode != 0:
        raise SystemExit("error: merge-tree: " + (p.stderr or "").strip())
    return out("commit-tree", lines[0], "-p", base_commit, "-p", other, "-m", message), []


def pid_alive(pid):
    if os.name != "nt":
        try:
            os.kill(pid, 0)
            return True
        except PermissionError:
            return True
        except OSError:
            return False
    import ctypes
    k = ctypes.windll.kernel32
    k.OpenProcess.restype = ctypes.c_void_p
    h = k.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return False
    code = ctypes.c_ulong()
    k.GetExitCodeProcess(ctypes.c_void_p(h), ctypes.byref(code))
    k.CloseHandle(ctypes.c_void_p(h))
    return code.value == 259  # STILL_ACTIVE


LOCK_FILE = os.path.join(COMMON, "track.lock")


def lock_owner():
    try:
        with open(LOCK_FILE, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


class Lock:
    """One combine, build or check at a time. A lock whose process is gone is ignored."""

    def __init__(self, what, pid=None, wait=3 * 3600):
        self.what, self.pid, self.wait = what, pid or os.getpid(), wait

    def __enter__(self):
        start, told = time.time(), False
        while True:
            try:
                fd = os.open(LOCK_FILE, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                with os.fdopen(fd, "w", encoding="utf-8") as f:
                    json.dump({"pid": self.pid, "what": self.what, "time": time.time()}, f)
                return self
            except FileExistsError:
                owner = lock_owner()
                if owner is None and time.time() - os.path.getmtime(LOCK_FILE) < 5:
                    time.sleep(1)  # just being written
                    continue
                if owner is None or not pid_alive(owner["pid"]):
                    try:
                        os.remove(LOCK_FILE)
                    except OSError:
                        pass
                    continue
                if owner["pid"] == self.pid:
                    return self
                if not told:
                    since = time.strftime("%H:%M", time.localtime(owner["time"]))
                    print(f"Waiting: another {owner['what']} is running (since {since}). "
                          "One at a time on this PC.", flush=True)
                    told = True
                if time.time() - start > self.wait:
                    raise SystemExit("error: gave up waiting for the other build")
                time.sleep(5)

    def __exit__(self, *exc):
        unlock(self.pid)


def unlock(pid):
    owner = lock_owner()
    if owner and owner["pid"] == pid:
        try:
            os.remove(LOCK_FILE)
        except OSError:
            pass


HOLD_FILE = os.path.join(COMMON, "track-hold")
MANIFEST = os.path.join(COMMON, "dev-manifest.json")
BUILT = os.path.join(COMMON, "dev-built.json")


# ---------------------------------------------------------------- commands

def cmd_start(name):
    if not NAME_RE.match(name):
        raise SystemExit("error: track names use a-z, 0-9 and '-', e.g. coop-host-fix")
    branch = TRACK_PREFIX + name
    wts = worktrees()
    if branch in wts:
        print(wts[branch])
        return
    path = os.path.join(tracks_dir(), name)
    if os.path.exists(path):
        raise SystemExit(f"error: {path} already exists")
    os.makedirs(tracks_dir(), exist_ok=True)
    exists = git("rev-parse", "--verify", "-q", "refs/heads/" + branch, check=False).returncode == 0
    if exists:
        git("worktree", "add", "-q", path, branch)
    else:
        git("worktree", "add", "-q", "-b", branch, path, "beta")
    print(path)


def is_new_track(branch):
    """True for a fresh track with no commits of its own."""
    return git("log", "-1", "--format=%s", branch).stdout == git("log", "-1", "--format=%s", "beta").stdout


def cmd_list():
    if os.path.exists(HOLD_FILE):
        with open(HOLD_FILE, encoding="utf-8") as f:
            print("Shipping is on hold: " + f.read().strip())
    rows = tracks()
    if not rows:
        print("No tracks. Start one with: python port/tools/track.py start <name>")
        return
    clashes = {}
    p = os.path.join(COMMON, "track-clashes.json")
    if os.path.exists(p):
        with open(p, encoding="utf-8") as f:
            clashes = json.load(f)
    for name, path in rows:
        branch = TRACK_PREFIX + name
        ahead = int(out("rev-list", "--count", "beta.." + branch))
        dirty = len(dirty_files(path)) if path and os.path.isdir(path) else 0
        when = out("log", "-1", "--format=%cr", branch)
        if ahead == 0 and dirty == 0:
            state = "nothing yet" if is_new_track(branch) else "in beta"
        elif ahead == 0:
            state = "not in dev build yet (commit it)"
        elif name in clashes:
            state = "CLASH: " + ", ".join(clashes[name][:4])
        else:
            state = "in dev build"
        if dirty and ahead:
            state += f" (+{dirty} uncommitted, not in it)"
        subject = out("log", "-1", "--format=%s", branch) if ahead else ""
        print(f"{name:28} {ahead:3} commit(s) {dirty:3} uncommitted  {when:16} {state}")
        if subject:
            print(f"{'':28} latest: {subject}")


def cmd_combine(quiet=False, only=None, require=()):
    main_dirty = dirty_files(MAIN, untracked=False)
    if main_dirty:
        print("Main folder has edits that are not on any track, so the dev build was not updated:")
        for f in main_dirty[:20]:
            print("  " + f)
        print("Move them onto a track with: python port/tools/track.py adopt <name>")
        return 1
    names = [n for n, _ in tracks()]
    for n in list(only or []) + list(require):
        if n not in names:
            raise SystemExit(f"error: no track called {n}")
    beta = current = out("rev-parse", "beta")
    used, clashes = [], {}
    for name in names:
        if only is not None and name not in only:
            continue
        tip = out("rev-parse", TRACK_PREFIX + name)
        if is_ancestor(tip, current):
            continue
        commit, files = merge(current, tip, f"dev: beta + track {name}")
        if commit is None:
            clashes[name] = files
            continue
        current = commit
        used.append((name, tip))
    with open(os.path.join(COMMON, "track-clashes.json"), "w", encoding="utf-8") as f:
        json.dump(clashes, f)
    missing = [n for n in require if n in clashes]
    if missing:
        for n in missing:
            print(f"error: {n} clashes with other work in " + ", ".join(clashes[n][:6]))
        return 1
    branch = out("rev-parse", "--abbrev-ref", "HEAD", cwd=MAIN)
    same = out("rev-parse", current + "^{tree}") == out("rev-parse", "HEAD^{tree}", cwd=MAIN)
    if not (branch == "dev" and same):
        p = git("checkout", "-q", "-B", "dev", current, cwd=MAIN, check=False)
        if p.returncode != 0:
            print("Could not update the main folder: " + (p.stderr or "").strip())
            return 1
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump({"dev": out("rev-parse", "HEAD", cwd=MAIN), "tree": out("rev-parse", "HEAD^{tree}", cwd=MAIN),
                   "beta": beta, "tracks": [{"name": n, "commit": c} for n, c in used],
                   "left_out": clashes, "only": only, "time": time.strftime("%Y-%m-%d %H:%M:%S")}, f, indent=1)
    if not quiet or used or clashes:
        print("Dev build = beta" + "".join(" + " + n for n, _ in used))
    for name, files in clashes.items():
        print(f"Left out {name}: it clashes with other work in " + ", ".join(files[:6]))
    return 0


def cmd_built():
    """The dev build finished: remember exactly what it was made from."""
    tree = out("rev-parse", "HEAD^{tree}", cwd=MAIN)
    data = {}
    if os.path.exists(MANIFEST):
        with open(MANIFEST, encoding="utf-8") as f:
            data = json.load(f)
    if data.get("tree") != tree or dirty_files(MAIN, untracked=False):
        return 0  # not a combined tree
    with open(BUILT, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=1)
    probe = os.path.join(MAIN, "build-pc", "win64", "probe")
    if os.path.isdir(probe):
        shutil.copyfile(MANIFEST, os.path.join(probe, "dev-manifest.json"))
    return 0


def cmd_dev(only=None, require=()):
    with Lock("dev build"):
        if cmd_combine(only=only, require=require) != 0:
            return 1
        script = os.path.join(MAIN, "build-pc", "win64", "play-dev.ps1")
        p = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script,
                            "--build-only"], cwd=MAIN, env=dict(os.environ, HALO3_TRACK_COMBINED="1"))
        if p.returncode == 0:
            cmd_built()
        return p.returncode


def compdb():
    build = os.path.join(MAIN, "build-pc", "win64")
    cache = os.path.join(COMMON, "track-compdb.json")
    ninja_file = os.path.join(build, "build.ninja")
    if not os.path.exists(cache) or os.path.getmtime(cache) < os.path.getmtime(ninja_file):
        data = run(["ninja", "-C", build, "-t", "compdb"]).stdout
        with open(cache, "w", encoding="utf-8") as f:
            f.write(data)
    with open(cache, encoding="utf-8") as f:
        return json.load(f)


def translate(cmd, here):
    """A main-folder compile command, pointed at the track (generated headers stay in main)."""
    for main_path in dict.fromkeys([MAIN.replace("\\", "/"), MAIN]):
        sep = "/" if "/" in main_path else "\\"
        track_path = here.replace("\\", "/") if sep == "/" else os.path.normpath(here)
        cmd = cmd.replace(main_path, track_path)
        cmd = cmd.replace(track_path + sep + "build-pc", main_path + sep + "build-pc")
    return cmd


def base_command(command):
    cmd = re.sub(r"\s-MD\b", "", command)
    cmd = re.sub(r"\s-M[TF]\s+\S+", "", cmd)
    return re.sub(r"\s-(o|c)\s+\S+", "", cmd)


def compile_entry(rel, here, by_file, entries):
    """(command without source or output, working folder) for a source file, or None."""
    main_file = norm(os.path.join(MAIN, rel))
    entry = by_file.get(main_file)
    if entry:
        return base_command(entry["command"]), entry["directory"]
    if norm(os.path.dirname(main_file)) == norm(os.path.join(MAIN, "port/probe/extra")):
        for e in entries:  # compiled by play-dev.ps1 with a tu/ unit's flags (see winprobe.sh)
            if e["file"].replace("\\", "/").endswith("/particle_system.cpp"):
                m = MAIN.replace("\\", "/")
                return (base_command(e["command"]) + f' -include "{m}/port/sdk/runtime/port_abi.h"'
                        f' -iquote "{m}/port/sdk" -iquote "{m}/port/probe/extra"'), e["directory"]
    folder, ext = os.path.dirname(main_file), os.path.splitext(main_file)[1]
    for k, e in by_file.items():  # new file: borrow the flags of a neighbour
        if os.path.dirname(k) == folder and k.endswith(ext):
            return base_command(e["command"]), e["directory"]
    return None


def includers(rel, here, by_file, depth=0, seen=None):
    """Source files (in the build) that include a header or .inl, directly or through others."""
    seen = seen if seen is not None else set()
    name = os.path.basename(rel)
    p = git("grep", "-l", "-F", '"' + name + '"', "--", "*.cpp", "*.c", "*.h", "*.inl", "*.hpp", cwd=here, check=False)
    p2 = git("grep", "-l", "-F", "/" + name + '"', "--", "*.cpp", "*.c", "*.h", "*.inl", "*.hpp", cwd=here, check=False)
    found, more = [], []
    for f in sorted(set((p.stdout + p2.stdout).splitlines())):
        if f in seen:
            continue
        seen.add(f)
        if f.endswith((".cpp", ".c")):
            if norm(os.path.join(MAIN, f)) in by_file or f.startswith("port/probe/extra/"):
                found.append(f)
        else:
            more.append(f)
    if not found and depth < 3:
        for f in more:
            found += includers(f, here, by_file, depth + 1, seen)
    return found


def cmd_check(files, release=False):
    here = out("rev-parse", "--show-toplevel", cwd=os.getcwd())
    if norm(here) == norm(MAIN):
        raise SystemExit("error: run check from your track's folder")
    if files:
        rels = [os.path.relpath(os.path.abspath(f), here).replace("\\", "/") for f in files]
    else:
        changed = git("diff", "--name-only", "--diff-filter=d", "beta...HEAD", cwd=here).stdout.splitlines()
        rels = sorted(set(changed + dirty_files(here)))
        rels = [r for r in rels if os.path.splitext(r)[1] in (".c", ".cpp", ".h", ".hpp", ".inl")]
        if not rels:
            print("This track changed no C or C++ files.")
            return 0
    status = 0
    with Lock("compile check"):
        entries = compdb()
        by_file = {norm(e["file"]): e for e in entries}
        sources = []
        for rel in rels:
            if rel.endswith((".h", ".hpp", ".inl")):
                users = [u for u in includers(rel, here, by_file) if u not in sources]
                if not users:
                    print(f"{rel}: no source in the build includes it")
                    continue
                pick = [u for u in users if u in rels] or users[:1]
                print(f"{rel}: checking through {', '.join(pick)}" +
                      (f" ({len(users)} files include it)" if len(users) > 1 else ""))
                sources += [u for u in pick if u not in sources]
            elif rel not in sources:
                sources.append(rel)
        for rel in sources:
            made = compile_entry(rel, here, by_file, entries)
            if made is None:
                print(f"{rel}: not part of the Windows build (no flags to borrow)")
                status = 1
                continue
            base, folder = made
            src = os.path.join(here, rel).replace("\\", "/")
            fd, obj = tempfile.mkstemp(suffix=".obj", prefix="trackcheck-")
            os.close(fd)
            runs = [("", f'{base} -c "{src}" -o "{obj.replace(chr(92), "/")}"')]
            if release:
                mac = re.sub(r"\s-DPORT_GAME_DIAGNOSTICS=1", "", base)
                runs.append((" [Mac flags]", f'{mac} -c "{src}" -fsyntax-only'))
                if "/d3d/" in rel or rel.startswith("port/data/"):
                    runs.append((" [no C library headers]", f'{base} -c "{src}" -fsyntax-only -nostdlibinc'))
            for label, cmd in runs:
                p = subprocess.run(translate(cmd, here), cwd=folder, capture_output=True, text=True, errors="replace")
                errors = [l for l in (p.stdout + p.stderr).splitlines() if "error" in l]
                print(f"{rel}{label}: {'ok' if p.returncode == 0 else 'FAILED'}", flush=True)
                for l in errors[:20]:
                    print("  " + l)
                status |= p.returncode != 0
            if os.path.exists(obj):
                os.remove(obj)
    return status


def remove_track(name, archive):
    branch = TRACK_PREFIX + name
    path = worktrees().get(branch)
    if archive:
        stamp = time.strftime("%Y%m%d-%H%M%S")
        tip = snapshot(path) if path and os.path.isdir(path) else out("rev-parse", branch)
        git("update-ref", f"refs/archive/tracks/{name}-{stamp}", tip)
    if path:
        git("worktree", "remove", "--force", path)
    git("branch", "-q", "-D", branch)


def cmd_ship(names, push=False, dry=False, unbuilt=False):
    known = dict(tracks())
    for n in names:
        if n not in known:
            raise SystemExit(f"error: no track called {n}")
    if os.path.exists(HOLD_FILE) and not dry:
        with open(HOLD_FILE, encoding="utf-8") as f:
            raise SystemExit("error: shipping is on hold: " + f.read().strip())
    if "beta" in worktrees():
        raise SystemExit("error: beta is checked out in " + worktrees()["beta"] + "; it must not be")
    with Lock("ship"):
        git("fetch", "-q", "origin", "beta", check=False)
        if git("rev-parse", "-q", "--verify", "refs/remotes/origin/beta", check=False).returncode == 0:
            if not is_ancestor("origin/beta", "beta"):
                if not is_ancestor("beta", "origin/beta"):
                    raise SystemExit("error: beta and origin/beta have split; sort that out first")
                git("update-ref", "refs/heads/beta", "refs/remotes/origin/beta")
                print("beta fast-forwarded to GitHub's version first")
        old = current = out("rev-parse", "beta")
        for n in names:
            tip = out("rev-parse", TRACK_PREFIX + n)
            path = known[n]
            left = dirty_files(path) if path and os.path.isdir(path) else []
            if left:
                print(f"{n}: {len(left)} uncommitted file(s) stay on the track and are not shipped")
            if is_ancestor(tip, current):
                print(f"{n}: already in beta")
                continue
            subjects = out("log", "--reverse", "--no-merges", "--format=- %s", current + ".." + tip)
            commit, files = merge(current, tip, f"Merge track {n} into beta\n\n{subjects}")
            if commit is None:
                raise SystemExit(f"error: {n} clashes with beta in {', '.join(files)}; nothing was shipped")
            current = commit
            print(f"{n}: ready")
        built = {}
        if os.path.exists(BUILT):
            with open(BUILT, encoding="utf-8") as f:
                built = json.load(f)
        if current != old and built.get("tree") != out("rev-parse", current + "^{tree}"):
            hint = "python port/tools/track.py dev --only=" + ",".join(names)
            if not unbuilt:
                raise SystemExit("error: this exact mix has never been built, so nothing was shipped.\n"
                                 f"Build it with: {hint}\n(--unbuilt skips this, for changes that do not affect the game)")
            print("note: this exact mix has not been built (--unbuilt)")
        if dry:
            print("dry run: beta not changed")
            return 0
        if push:
            git("push", "-q", "origin", f"{current}:refs/heads/beta")
            print("pushed beta to origin")
        git("update-ref", "refs/heads/beta", current, old)
        print("beta is now " + out("log", "-1", "--format=%h", current))
        for n in names:
            path = known[n]
            if is_ancestor(TRACK_PREFIX + n, "beta") and not (path and dirty_files(path)):
                remove_track(n, archive=False)
                print(f"{n}: shipped and removed")
        cmd_combine(quiet=True)
    return 0


def cmd_hold(reason):
    with open(HOLD_FILE, "w", encoding="utf-8") as f:
        f.write((reason or "a release is being made") + time.strftime(" (since %Y-%m-%d %H:%M)"))
    print("Shipping is on hold until: python port/tools/track.py release")
    return 0


def cmd_release():
    if os.path.exists(HOLD_FILE):
        os.remove(HOLD_FILE)
    print("Shipping is allowed.")
    return 0


def cmd_finish(name, force=False):
    if name not in dict(tracks()):
        raise SystemExit(f"error: no track called {name}")
    path = dict(tracks())[name]
    if not force and (not is_ancestor(TRACK_PREFIX + name, "beta") or (path and dirty_files(path))):
        raise SystemExit(f"error: {name} is not fully in beta; use --force to archive and remove it")
    remove_track(name, archive=force)
    print(f"{name}: removed" + (" (archived under refs/archive/tracks/)" if force else ""))
    return 0


def cmd_adopt(name):
    files = dirty_files(MAIN)
    if not files:
        raise SystemExit("Nothing to adopt: the main folder has no edits")
    snap = snapshot(MAIN)
    cmd_start(name)
    path = worktrees()[TRACK_PREFIX + name]
    if dirty_files(path):
        raise SystemExit(f"error: track {name} already has uncommitted edits; adopt into a new track")
    p = git("cherry-pick", "--no-commit", snap, cwd=path, check=False)
    if p.returncode != 0:
        git("cherry-pick", "--abort", cwd=path, check=False)
        git("reset", "-q", "--hard", cwd=path, check=False)
        raise SystemExit(f"error: could not move the edits onto {name}: {(p.stderr or p.stdout).strip()}\n"
                         f"The main folder was not changed. Snapshot: {snap}")
    git("reset", "-q", cwd=path)  # leave them as ordinary uncommitted edits
    git("update-ref", f"refs/archive/adopted/{name}-{time.strftime('%Y%m%d-%H%M%S')}", snap)
    untracked = [l[3:] for l in out("status", "--porcelain", cwd=MAIN).splitlines() if l.startswith("??")]
    git("checkout", "-q", "--", ".", cwd=MAIN)
    for f in untracked:
        full = os.path.join(MAIN, f)
        shutil.rmtree(full) if os.path.isdir(full) else os.remove(full)
    print(f"Moved {len(files)} edited file(s) onto track {name}: {path}")
    return 0


def names_of(value):
    return [n for n in (value or "").split(",") if n]


def main(argv):
    if not argv or argv[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0
    cmd, rest = argv[0], argv[1:]
    flags, args = {}, []
    for a in rest:
        if a.startswith("--"):
            key, _, value = a[2:].partition("=")
            flags[key] = value
        else:
            args.append(a)
    if cmd == "start" and len(args) == 1:
        return cmd_start(args[0]) or 0
    if cmd == "list":
        return cmd_list() or 0
    if cmd == "combine":
        if "locked" in flags:  # play-dev.ps1 holds the lock itself
            return cmd_combine("quiet" in flags)
        with Lock("combine"):
            return cmd_combine("quiet" in flags)
    if cmd == "lock" and "pid" in flags:
        Lock(args[0] if args else "dev build", pid=int(flags["pid"])).__enter__()
        return 0
    if cmd == "unlock" and "pid" in flags:
        unlock(int(flags["pid"]))
        return 0
    if cmd == "built":
        return cmd_built()
    if cmd == "dev":
        return cmd_dev(names_of(flags["only"]) if "only" in flags else None, names_of(flags.get("require")))
    if cmd == "check":
        return cmd_check(args, release="release" in flags)
    if cmd == "ship" and args:
        return cmd_ship(args, push="push" in flags, dry="dry-run" in flags, unbuilt="unbuilt" in flags)
    if cmd == "hold":
        return cmd_hold(" ".join(args))
    if cmd == "release":
        return cmd_release()
    if cmd == "finish" and len(args) == 1:
        return cmd_finish(args[0], force="force" in flags)
    if cmd == "adopt" and len(args) == 1:
        return cmd_adopt(args[0])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
