#!/usr/bin/env python3
"""Work tracks: every piece of work on its own branch, combined automatically for the dev build.

  master          stable releases
  beta            what the next beta release contains; tracks reach it only through `ship`
  track/<name>    one piece of work, in its own folder (see `start`)
  dev             beta + every track (including uncommitted edits), checked out in the main
                  folder and rebuilt by `combine`; local only, never pushed

Commands
  start <name>            create a track from beta (or reuse it) and print its folder
  list                    show every track: commits, uncommitted files, clashes, shipped
  combine                 rebuild dev from beta + all tracks and update the main folder
  dev                     combine, then build the dev game (play-dev.ps1 --build-only)
  check <file>...         compile files of the current track with the dev build's flags
  ship <name>... [--push] [--dry-run]
                          merge the named tracks' commits into beta; remove them when done
  finish <name> [--force] remove a track that is already in beta (--force: archive it anyway)
  adopt <name>            move uncommitted edits in the main folder onto a new track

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
    return [l[3:] for l in out(*args, cwd=path).splitlines() if l.strip()]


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


class Lock:
    def __init__(self, name="track.lock", wait=1800):
        self.path, self.wait = os.path.join(COMMON, name), wait

    def __enter__(self):
        start = time.time()
        while True:
            try:
                fd = os.open(self.path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                os.write(fd, str(os.getpid()).encode())
                os.close(fd)
                return self
            except FileExistsError:
                if time.time() - os.path.getmtime(self.path) > 3 * 3600:
                    os.remove(self.path)  # stale
                    continue
                if time.time() - start > self.wait:
                    raise SystemExit("error: another combine or build is running (" + self.path + ")")
                time.sleep(5)

    def __exit__(self, *exc):
        try:
            os.remove(self.path)
        except OSError:
            pass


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


def cmd_list():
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
            state = "in beta"
        elif name in clashes:
            state = "CLASH: " + ", ".join(clashes[name][:4])
        else:
            state = "in dev build"
        subject = out("log", "-1", "--format=%s", branch) if ahead else ""
        print(f"{name:28} {ahead:3} commit(s) {dirty:3} uncommitted  {when:16} {state}")
        if subject:
            print(f"{'':28} latest: {subject}")


def cmd_combine(quiet=False):
    main_dirty = dirty_files(MAIN, untracked=False)
    if main_dirty:
        print("Main folder has edits that are not on any track, so the dev build was not updated:")
        for f in main_dirty[:20]:
            print("  " + f)
        print("Move them onto a track with: python port/tools/track.py adopt <name>")
        return 1
    current = out("rev-parse", "beta")
    used, clashes = [], {}
    for name, path in tracks():
        tip = snapshot(path) if path and os.path.isdir(path) else out("rev-parse", TRACK_PREFIX + name)
        if is_ancestor(tip, current):
            continue
        commit, files = merge(current, tip, f"dev: beta + track {name}")
        if commit is None:
            clashes[name] = files
            continue
        current = commit
        used.append(name)
    with open(os.path.join(COMMON, "track-clashes.json"), "w", encoding="utf-8") as f:
        json.dump(clashes, f)
    branch = out("rev-parse", "--abbrev-ref", "HEAD", cwd=MAIN)
    same = out("rev-parse", current + "^{tree}") == out("rev-parse", "HEAD^{tree}", cwd=MAIN)
    if not (branch == "dev" and same):
        p = git("checkout", "-q", "-B", "dev", current, cwd=MAIN, check=False)
        if p.returncode != 0:
            print("Could not update the main folder: " + (p.stderr or "").strip())
            return 1
    if not quiet or used or clashes:
        print("Dev build = beta" + "".join(" + " + n for n in used))
    for name, files in clashes.items():
        print(f"Left out {name}: it clashes with other work in " + ", ".join(files[:6]))
    return 0


def cmd_dev():
    with Lock():
        if cmd_combine() != 0:
            return 1
        script = os.path.join(MAIN, "build-pc", "win64", "play-dev.ps1")
        p = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script,
                            "--build-only"], cwd=MAIN, env=dict(os.environ, HALO3_TRACK_COMBINED="1"))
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


def cmd_check(files):
    here = out("rev-parse", "--show-toplevel", cwd=os.getcwd())
    if norm(here) == norm(MAIN):
        raise SystemExit("error: run check from your track's folder")
    entries = compdb()
    by_file = {norm(e["file"]): e for e in entries}
    status = 0
    for f in files:
        rel = os.path.relpath(os.path.abspath(f), here)
        main_file = norm(os.path.join(MAIN, rel))
        entry = by_file.get(main_file)
        if entry is None:  # new file: borrow the flags of a neighbour in the same folder
            folder = os.path.dirname(main_file)
            ext = os.path.splitext(main_file)[1]
            for k, e in by_file.items():
                if os.path.dirname(k) == folder and k.endswith(ext):
                    entry = dict(e, file=main_file, command=e["command"].replace(e["file"], main_file))
                    break
        if entry is None:
            print(f"{rel}: not part of the Windows build (no flags to borrow)")
            status = 1
            continue
        cmd = entry["command"]
        cmd = re.sub(r"\s-MD\b", "", cmd)
        cmd = re.sub(r"\s-M[TF]\s+\S+", "", cmd)
        fd, obj = tempfile.mkstemp(suffix=".obj", prefix="trackcheck-")
        os.close(fd)
        cmd = re.sub(r"\s-o\s+\S+", ' -o "' + obj.replace("\\", "/") + '"', cmd)
        for main_path in {MAIN.replace("\\", "/"), MAIN}:
            track_path = here.replace("\\", "/") if "/" in main_path else os.path.normpath(here)
            cmd = cmd.replace(main_path, track_path)
            # the build folder (generated headers) stays the main folder's
            cmd = cmd.replace(track_path + ("/" if "/" in main_path else "\\") + "build-pc",
                              main_path + ("/" if "/" in main_path else "\\") + "build-pc")
        p = subprocess.run(cmd, cwd=entry["directory"], capture_output=True, text=True)
        os.remove(obj) if os.path.exists(obj) else None
        errors = [l for l in (p.stdout + p.stderr).splitlines() if "error" in l]
        print(f"{rel}: {'ok' if p.returncode == 0 else 'FAILED'}")
        for l in errors[:20]:
            print("  " + l)
        status |= p.returncode != 0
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


def cmd_ship(names, push=False, dry=False):
    known = dict(tracks())
    for n in names:
        if n not in known:
            raise SystemExit(f"error: no track called {n}")
    with Lock():
        current = out("rev-parse", "beta")
        for n in names:
            tip = out("rev-parse", TRACK_PREFIX + n)
            path = known[n]
            left = dirty_files(path) if path and os.path.isdir(path) else []
            if left:
                print(f"{n}: {len(left)} uncommitted file(s) stay on the track and are not shipped")
            if is_ancestor(tip, current):
                print(f"{n}: already in beta")
                continue
            commit, files = merge(current, tip, f"Merge track {n} into beta")
            if commit is None:
                raise SystemExit(f"error: {n} clashes with beta in {', '.join(files)}; nothing was shipped")
            current = commit
            print(f"{n}: ready")
        if dry:
            print("dry run: beta not changed")
            return 0
        git("update-ref", "refs/heads/beta", current)
        print("beta is now " + out("log", "-1", "--format=%h", current))
        if push:
            git("push", "-q", "origin", "beta")
            print("pushed beta to origin")
        for n in names:
            path = known[n]
            if is_ancestor(TRACK_PREFIX + n, "beta") and not (path and dirty_files(path)):
                remove_track(n, archive=False)
                print(f"{n}: shipped and removed")
        cmd_combine(quiet=True)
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


def main(argv):
    if not argv or argv[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0
    cmd, rest = argv[0], argv[1:]
    flags = {a for a in rest if a.startswith("--")}
    args = [a for a in rest if not a.startswith("--")]
    if cmd == "start" and len(args) == 1:
        return cmd_start(args[0]) or 0
    if cmd == "list":
        return cmd_list() or 0
    if cmd == "combine":
        with Lock():
            return cmd_combine("--quiet" in flags)
    if cmd == "dev":
        return cmd_dev()
    if cmd == "check" and args:
        return cmd_check(args)
    if cmd == "ship" and args:
        return cmd_ship(args, push="--push" in flags, dry="--dry-run" in flags)
    if cmd == "finish" and len(args) == 1:
        return cmd_finish(args[0], force="--force" in flags)
    if cmd == "adopt" and len(args) == 1:
        return cmd_adopt(args[0])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
