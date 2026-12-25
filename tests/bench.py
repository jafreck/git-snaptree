#!/usr/bin/env python3
"""Reproducible multi-repo benchmark for git-snaptree vs. git worktree.

Measures marginal scaling across N = 1..count workspaces (default 10) on top
of an already-warmed main repo for 3 pinned real-world repositories per
toolchain (9 repos total):
  - TypeScript: inikulin/parse5, apollographql/datasource-rest, apollographql/apollo-server
  - C (Make):   facebook/zstd, lz4/lz4, Cyan4973/xxHash
  - Rust:       BurntSushi/ripgrep, sharkdp/fd, sharkdp/hyperfine

Each repo runs three independent "first build" passes on fresh workspaces:
  - worktree:       git worktree add -> (install) -> cold first build
                    (clean and 1-file-edit cold builds do identical work)
  - snaptree_clean: git snaptree add -> first build (no edits)
  - snaptree_dirty: git snaptree add -> trivial 1-file edit -> first build

Disk usage is measured via sync + df on a dedicated APFS sparse image on
macOS (eliminating host OS background write noise while preserving real APFS
CoW block-sharing accounting).
"""

import argparse
import html
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(SCRIPT_DIR)
SNAPTREE = os.path.join(REPO_ROOT, "bin", "git-snaptree")


def parse_args():
    p = argparse.ArgumentParser(
        prog="sh tests/bench.sh",
        description="Reproducible multi-repo benchmark for git-snaptree vs. git worktree.",
    )
    p.add_argument("--count", type=int, default=10, help="Number of workspaces per pass (default: 10)")
    p.add_argument("--only", choices=("all", "ts", "c", "rust"), default="all", help="Toolchain subset to run")
    p.add_argument("--out", default="bench-results", help="Output directory for results.json and SVGs")
    p.add_argument("--rust-profile", choices=("debug", "release"), default="debug", help="Cargo profile")
    p.add_argument("--render-only", default="", metavar="RESULTS_JSON", help="Re-render charts from existing results.json")
    p.add_argument("--update-readme", default="", metavar="README_MD", help="Update benchmark block in README")
    return p.parse_args()


ARGS = parse_args()
COUNT = ARGS.count
ONLY = ARGS.only
OUT_DIR = os.path.abspath(ARGS.out)
RUST_PROFILE = ARGS.rust_profile
RENDER_ONLY = ARGS.render_only
UPDATE_README = ARGS.update_readme

REPOS = {
    "ts": [
        {
            "name": "parse5",
            "url": "https://github.com/inikulin/parse5.git",
            "sha": "dfcb87d9cfb36b7a3251f73ab2ecd5e4e5c216ae",
            "build_cmd": ["npm", "run", "build"],
            "edit": "packages/parse5/lib/index.ts",
            "patch": "\nexport const _snaptreeBenchEdit = {i};\n",
            "cache_dir": "node_modules",
        },
        {
            "name": "datasource-rest",
            "url": "https://github.com/apollographql/datasource-rest.git",
            "sha": "43d9409fe0afb7b93711af141859d318ddbaed43",
            "build_cmd": ["npm", "run", "build"],
            "edit": "src/index.ts",
            "patch": "\nexport const _snaptreeBenchEdit = {i};\n",
            "cache_dir": "node_modules",
        },
        {
            "name": "apollo-server",
            "url": "https://github.com/apollographql/apollo-server.git",
            "sha": "a1803e74b8039cfb0b470a112e48d326ddb73e93",
            "build_cmd": ["npm", "run", "compile"],
            "edit": "packages/server/src/index.ts",
            "patch": "\nexport const _snaptreeBenchEdit = {i};\n",
            "cache_dir": "node_modules",
        },
    ],
    "c": [
        {
            "name": "zstd",
            "url": "https://github.com/facebook/zstd.git",
            "sha": "9943ea1f2693dc150750b9b90ab728544431091d",
            "build_cmd": ["make", "-j", "zstd"],
            "edit": "lib/common/error_private.c",
            "patch": "\nstatic const int _snaptree_bench_edit = {i};\n",
        },
        {
            "name": "lz4",
            "url": "https://github.com/lz4/lz4.git",
            "sha": "e77959bd33ba139156219bbe939206564062a5b3",
            "build_cmd": ["make", "-j"],
            "edit": "lib/lz4frame.c",
            "patch": "\nstatic const int _snaptree_bench_edit = {i};\n",
        },
        {
            "name": "xxHash",
            "url": "https://github.com/Cyan4973/xxHash.git",
            "sha": "2ec67caeb18ec15ae60c0853174331089acddfc0",
            "build_cmd": ["make", "-j"],
            "edit": "cli/xsum_sanity_check.c",
            "patch": "\nstatic const int _snaptree_bench_edit = {i};\n",
        },
    ],
    "rust": [
        {
            "name": "ripgrep",
            "url": "https://github.com/BurntSushi/ripgrep.git",
            "sha": "669cb4c755db20b26c3af3d923c042ae224c7496",
            "ref": "16.0.0",
            "edit": "crates/core/main.rs",
            "patch": "\n#[allow(dead_code, unused)] const _SNAPTREE_BENCH_EDIT: usize = {i};\n",
        },
        {
            "name": "fd",
            "url": "https://github.com/sharkdp/fd.git",
            "sha": "b2a287b3993768e0ec52f0852916917f23fb2a38",
            "ref": "v10.5.2",
            "edit": "src/main.rs",
            "patch": "\n#[allow(dead_code, unused)] const _SNAPTREE_BENCH_EDIT: usize = {i};\n",
        },
        {
            "name": "hyperfine",
            "url": "https://github.com/sharkdp/hyperfine.git",
            "sha": "b33755fe1fca8bcc1f182c773ca3ab040bfe517d",
            "ref": "v2.0.0",
            "edit": "src/main.rs",
            "patch": "\n#[allow(dead_code, unused)] const _SNAPTREE_BENCH_EDIT: usize = {i};\n",
        },
    ],
}

TOOLCHAIN_META = {
    "ts": {"label": "TypeScript", "order": 0},
    "c": {"label": "C (Make)", "order": 1},
    "rust": {"label": "Rust", "order": 2},
}

THEMES = {
    "light": {
        "bg": "#ffffff",
        "border": "#d0d7de",
        "title": "#1f2328",
        "subtitle": "#59636e",
        "legend": "#424a53",
        "grid": "#eaeef2",
        "axis": "#59636e",
        "wt_bar": "#8c959f",
        "clean_bar": "#0f766e",
        "dirty_bar": "#2563eb",
    },
    "dark": {
        "bg": "#0d1117",
        "border": "#30363d",
        "title": "#e6edf3",
        "subtitle": "#8b949e",
        "legend": "#9198a1",
        "grid": "#21262d",
        "axis": "#8b949e",
        "wt_bar": "#6e7681",
        "clean_bar": "#2dd4bf",
        "dirty_bar": "#60a5fa",
    },
}


def log(msg):
    print(msg, file=sys.stderr, flush=True)


def run(cmd, cwd=None, env=None, quiet=True):
    kwargs = {"cwd": cwd, "env": env}
    if quiet:
        kwargs["stdout"] = subprocess.DEVNULL
        kwargs["stderr"] = subprocess.DEVNULL
    return subprocess.check_call(cmd, **kwargs)


def out(cmd, cwd=None):
    return subprocess.check_output(cmd, cwd=cwd, text=True).strip()


def now_ms():
    return time.perf_counter() * 1000.0


def avail_kb(path):
    subprocess.run(["sync"], check=False)
    line = subprocess.check_output(["df", "-Pk", path], text=True).splitlines()[1]
    return int(line.split()[3])


def settle_avail_kb(path):
    """Wait briefly for async APFS/filesystem block reclamation after teardown."""
    prev = avail_kb(path)
    for _ in range(8):
        time.sleep(0.25)
        cur = avail_kb(path)
        if abs(cur - prev) < 256:
            return cur
        prev = cur
    return prev


def du_mb(path):
    line = subprocess.check_output(["du", "-sk", path], text=True).split()[0]
    return round(int(line) / 1024.0, 1)


def cpu_info():
    if shutil.which("sysctl"):
        r = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"],
                           capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.strip():
            return r.stdout.strip()
    if os.path.exists("/proc/cpuinfo"):
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.lower().startswith("model name"):
                    return line.split(":", 1)[1].strip()
    return platform.machine()


def have(tool):
    return shutil.which(tool) is not None


def clone_pinned_repo(url, sha, dest):
    os.makedirs(dest, exist_ok=True)
    run(["git", "-C", dest, "init", "-q"])
    run(["git", "-C", dest, "remote", "add", "origin", url])
    run(["git", "-C", dest, "fetch", "-q", "--depth", "1", "origin", sha])
    run(["git", "-C", dest, "checkout", "-q", "--detach", sha])
    commit = out(["git", "-C", dest, "rev-parse", "HEAD"])
    if commit != sha:
        raise RuntimeError(f"Expected {sha}, got {commit}")
    files = int(out(["git", "-C", dest, "ls-files"]).count("\n") + 1)
    return commit, files


def avg(vals):
    return round(sum(vals) / len(vals), 1) if vals else 0.0


def apply_dirty_edit(workspace, spec, idx):
    path = os.path.join(workspace, spec["edit"])
    with open(path, "a") as f:
        f.write(spec["patch"].format(i=idx))


class BenchVolume:
    """Dedicated APFS sparse image on macOS to eliminate host OS write noise."""

    def __init__(self):
        self.outer = tempfile.mkdtemp(prefix="snaptree-bench-")
        self.img = None
        self.mount = None
        self.root = self.outer
        self.isolated = False

    def __enter__(self):
        if platform.system() == "Darwin" and have("hdiutil"):
            self.img = os.path.join(self.outer, "bench.sparseimage")
            self.mount = os.path.join(self.outer, "mnt")
            os.makedirs(self.mount)
            log("Creating dedicated APFS sparse image for noise-free disk measurement...")
            run([
                "hdiutil", "create", "-size", "16g", "-type", "SPARSE",
                "-fs", "APFS", "-volname", "snaptree-bench", self.img,
            ])
            run(["hdiutil", "attach", "-mountpoint", self.mount, "-nobrowse", "-quiet", self.img])
            self.root = self.mount
            self.isolated = True
        else:
            log("Warning: hdiutil unavailable; falling back to temp dir (may include OS write noise)")
        return self

    def __exit__(self, exc_type, exc, tb):
        if self.mount and self.isolated:
            r = subprocess.run(["hdiutil", "detach", "-quiet", self.mount])
            if r.returncode != 0:
                subprocess.run(["hdiutil", "detach", "-force", "-quiet", self.mount], check=False)
        shutil.rmtree(self.outer, ignore_errors=True)


def run_pass(prefix, dirty, base_dir, commit, disk_root, create_fn, install_fn, build_fn, spec, teardown_fn):
    os.makedirs(base_dir)
    avail0 = settle_avail_kb(disk_root)
    pts = []
    creates, installs, builds = [], [], []
    cum_create = cum_install = cum_build = 0.0

    for i in range(1, COUNT + 1):
        d = os.path.join(base_dir, f"{prefix}{i}")
        t0 = now_ms()
        create_fn(d, commit)
        dc = now_ms() - t0
        di = install_fn(d) if install_fn is not None else 0.0
        if dirty:
            apply_dirty_edit(d, spec, i)
        t0 = now_ms()
        build_fn(d)
        db = now_ms() - t0
        disk_kb = max(0, avail0 - avail_kb(disk_root))
        creates.append(dc)
        installs.append(di)
        builds.append(db)
        cum_create += dc
        cum_install += di
        cum_build += db
        pts.append({
            "n": i,
            "create_ms": round(dc, 1),
            "install_ms": round(di, 1),
            "build_ms": round(db, 1),
            "cum_create_ms": round(cum_create, 1),
            "cum_install_ms": round(cum_install, 1),
            "cum_build_ms": round(cum_build, 1),
            "cum_total_s": round((cum_create + cum_install + cum_build) / 1000.0, 2),
            "real_disk_mb": round(disk_kb / 1024.0, 1),
        })

    t0 = now_ms()
    teardown_fn(base_dir)
    td_ms = round(now_ms() - t0, 1)

    return {
        "points": pts,
        "first_create_ms": round(creates[0], 1),
        "rest_create_avg_ms": avg(creates[1:] or creates),
        "create_avg_ms": avg(creates),
        "install_avg_ms": avg(installs),
        "build_avg_ms": avg(builds),
        "teardown_ms": td_ms,
    }


def make_teardown_wt(repo, base_dir):
    for i in range(1, COUNT + 1):
        run(["git", "-C", repo, "worktree", "remove", "--force", os.path.join(base_dir, f"w{i}")])


def make_teardown_st(repo, base_dir, prefix):
    for i in range(1, COUNT + 1):
        run([SNAPTREE, "remove", "--force", os.path.join(base_dir, f"{prefix}{i}")], cwd=repo)
    run([SNAPTREE, "prune"], cwd=repo)


def create_wt(repo, d, c):
    run(["git", "-C", repo, "worktree", "add", "--detach", "-q", d, c])


def create_st(repo, d, c):
    run([SNAPTREE, "add", d, c], cwd=repo)


def bench_generic_repo(tc, spec, root, warm_fn, create_st_fn, install_wt_fn, build_fn):
    name = spec["name"]
    sha = spec["sha"]
    label = f"{TOOLCHAIN_META[tc]['label']}/{name}"
    log(f"[{label}] Cloning {spec['url']} @ {sha[:10]}...")
    work = os.path.join(root, f"{tc}-{name}")
    os.makedirs(work)
    t_repo0 = time.perf_counter()
    try:
        repo = os.path.join(work, "repo")
        commit, files = clone_pinned_repo(spec["url"], sha, repo)
        log(f"[{label}] Warming main repo...")
        base_meta = warm_fn(work, repo)

        wt_res = run_pass(
            "w", False, os.path.join(work, "wt"), commit, root,
            lambda d, c: create_wt(repo, d, c),
            (lambda d: install_wt_fn(work, d)) if install_wt_fn else None,
            lambda d: build_fn(work, d),
            spec,
            lambda bd: make_teardown_wt(repo, bd),
        )
        log(f"[{label}] worktree       {COUNT}/{COUNT}: {wt_res['points'][-1]['cum_total_s']}s, {wt_res['points'][-1]['real_disk_mb']} MB")

        st_clean = run_pass(
            "sc", False, os.path.join(work, "st-clean"), commit, root,
            lambda d, c: create_st_fn(repo, d, c),
            None,
            lambda d: build_fn(work, d),
            spec,
            lambda bd: make_teardown_st(repo, bd, "sc"),
        )
        log(f"[{label}] snaptree/clean {COUNT}/{COUNT}: {st_clean['points'][-1]['cum_total_s']}s, {st_clean['points'][-1]['real_disk_mb']} MB")

        st_dirty = run_pass(
            "sd", True, os.path.join(work, "st-dirty"), commit, root,
            lambda d, c: create_st_fn(repo, d, c),
            None,
            lambda d: build_fn(work, d),
            spec,
            lambda bd: make_teardown_st(repo, bd, "sd"),
        )
        log(f"[{label}] snaptree/dirty {COUNT}/{COUNT}: {st_dirty['points'][-1]['cum_total_s']}s, {st_dirty['points'][-1]['real_disk_mb']} MB (repo elapsed {time.perf_counter()-t_repo0:.1f}s)")

        return {
            "name": name,
            "url": spec["url"],
            "sha": sha,
            "ref": spec.get("ref", sha[:10]),
            "edit_file": spec["edit"],
            "tracked_files": files,
            **base_meta,
            "worktree": wt_res,
            "snaptree_clean": st_clean,
            "snaptree_dirty": st_dirty,
        }
    finally:
        shutil.rmtree(work, ignore_errors=True)


def bench_ts_repo(spec, root):
    install_flags = spec.get("install_flags", [])
    build_cmd = spec.get("build_cmd", ["npm", "run", "build"])

    def warm(work, repo):
        npm_cache = os.path.join(work, "npm-cache")
        os.makedirs(npm_cache)
        t0 = now_ms()
        run(["npm", "ci"] + install_flags + ["--cache", npm_cache, "--ignore-scripts", "--no-audit", "--no-fund"], cwd=repo)
        base_install_ms = round(now_ms() - t0, 1)
        t0 = now_ms()
        run(build_cmd, cwd=repo)
        base_build_ms = round(now_ms() - t0, 1)
        return {
            "base_cache_mb": du_mb(os.path.join(repo, spec["cache_dir"])),
            "base_install_ms": base_install_ms,
            "base_build_ms": base_build_ms,
        }

    def install_wt(work, d):
        npm_cache = os.path.join(work, "npm-cache")
        t0 = now_ms()
        run(["npm", "ci", "--offline"] + install_flags + ["--cache", npm_cache, "--ignore-scripts", "--no-audit", "--no-fund"], cwd=d)
        return now_ms() - t0

    def create_st_checked(repo, d, c):
        create_st(repo, d, c)
        if not os.path.isdir(os.path.join(d, "node_modules")):
            raise RuntimeError(f"node_modules missing in {d}")

    return bench_generic_repo(
        "ts", spec, root, warm, create_st_checked, install_wt,
        lambda work, d: run(build_cmd, cwd=d),
    )


def bench_c_repo(spec, root):
    build_cmd = spec["build_cmd"]

    def warm(work, repo):
        before_mb = du_mb(repo)
        t0 = now_ms()
        run(build_cmd, cwd=repo)
        base_build_ms = round(now_ms() - t0, 1)
        after_mb = du_mb(repo)
        return {"base_cache_mb": round(max(0.0, after_mb - before_mb), 1), "base_build_ms": base_build_ms}

    return bench_generic_repo(
        "c", spec, root, warm, create_st, None,
        lambda work, d: run(build_cmd, cwd=d),
    )


def bench_rust_repo(spec, root):
    cargo_flags = ["--release"] if RUST_PROFILE == "release" else []

    def warm(work, repo):
        run(["cargo", "fetch", "--locked"], cwd=repo)
        t0 = now_ms()
        run(["cargo", "build", "--offline", "--locked"] + cargo_flags, cwd=repo)
        base_build_ms = round(now_ms() - t0, 1)
        return {"base_cache_mb": du_mb(os.path.join(repo, "target")), "base_build_ms": base_build_ms}

    return bench_generic_repo(
        "rust", spec, root, warm, create_st, None,
        lambda work, d: run(["cargo", "build", "--offline", "--locked"] + cargo_flags, cwd=d),
    )


def run_toolchain(tc, root):
    if tc == "ts":
        if not have("npm"):
            log("[TS] skipped (npm not installed)")
            return None
        ver = f"node {out(['node', '--version'])} / npm {out(['npm', '--version'])}"
        repos = [bench_ts_repo(s, root) for s in REPOS["ts"]]
    elif tc == "c":
        if not have("make"):
            log("[C] skipped (make not installed)")
            return None
        ver = f"{out(['cc', '--version']).splitlines()[0]} / {out(['make', '--version']).splitlines()[0]}"
        repos = [bench_c_repo(s, root) for s in REPOS["c"]]
    elif tc == "rust":
        if not have("cargo"):
            log("[Rust] skipped (cargo not installed)")
            return None
        ver = f"{out(['rustc', '--version'])} ({RUST_PROFILE})"
        repos = [bench_rust_repo(s, root) for s in REPOS["rust"]]
    else:
        raise SystemExit(f"error: unknown --only value: {tc}")

    return {
        "id": tc,
        "label": TOOLCHAIN_META[tc]["label"],
        "toolchain_version": ver,
        "repos": repos,
    }


def format_size(mb):
    if mb >= 1024.0:
        return f"{mb / 1024.0:.2f} GB" if mb < 10240.0 else f"{mb / 1024.0:.1f} GB"
    return f"{mb:.0f} MB" if mb >= 10.0 else f"{mb:.1f} MB"


def format_duration(sec):
    return f"{sec:.1f}s" if sec < 100.0 else f"{sec:.0f}s"


def render_triptych_line_svg(title, panels, key, kind, theme_name):
    """Render 3 side-by-side normalized line-chart panels (git worktree at N=count = 100%).

    panels: list of dict {"label": str, "wt": [pts], "clean": [pts], "dirty": [pts]}
    """
    t = THEMES[theme_name]
    W, H = 780, 298
    outer_l, outer_r = 46, 20
    panel_gap = 24
    n_panels = max(len(panels), 1)
    pw = (W - outer_l - outer_r - panel_gap * (n_panels - 1)) / n_panels
    pt, ph = 80, 128

    parts = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" font-family="system-ui,-apple-system,Segoe UI,sans-serif" font-size="11">',
        f'<rect x="0.5" y="0.5" width="{W-1}" height="{H-1}" fill="{t["bg"]}" stroke="{t["border"]}" rx="8"/>',
        f'<text x="20" y="25" font-size="15" font-weight="650" fill="{t["title"]}">{html.escape(title)}</text>',
        f'<line x1="20" y1="44" x2="40" y2="44" stroke="{t["wt_bar"]}" stroke-width="2" stroke-dasharray="5,3"/>',
        f'<text x="46" y="48" font-size="11" fill="{t["legend"]}">git worktree (100%)</text>',
        f'<line x1="170" y1="44" x2="190" y2="44" stroke="{t["dirty_bar"]}" stroke-width="2.4"/>',
        f'<text x="196" y="48" font-size="11" fill="{t["legend"]}">snaptree (dirty)</text>',
        f'<line x1="302" y1="44" x2="322" y2="44" stroke="{t["clean_bar"]}" stroke-width="2.4"/>',
        f'<text x="328" y="48" font-size="11" fill="{t["legend"]}">snaptree (clean)</text>',
    ]

    for p_idx, panel in enumerate(panels):
        x0 = outer_l + p_idx * (pw + panel_gap)
        wt_list = panel["wt"]
        cl_list = panel["clean"]
        dr_list = panel["dirty"]
        n_max = max(len(wt_list), 1)
        wt_end = max(wt_list[-1][key], 1e-6)

        max_pct = 100.0
        for lst in (wt_list, cl_list, dr_list):
            for p in lst:
                max_pct = max(max_pct, (p[key] / wt_end) * 100.0)
        y_max = 100.0 if max_pct <= 102.0 else max(125.0, ((int(max_pct) + 24) // 25) * 25.0)

        def xp(n):
            return x0 + (n / n_max) * pw

        def yp(val):
            pct = (val / wt_end) * 100.0
            return pt + ph - (pct / y_max) * ph

        # Panel title
        parts.append(f'<text x="{x0 + pw/2:.1f}" y="{pt - 10}" text-anchor="middle" font-size="12" font-weight="650" fill="{t["title"]}">{html.escape(panel["label"])}</text>')

        # Horizontal gridlines (leftmost panel gets Y-axis labels)
        ticks = [0, 50, 100] if y_max == 100.0 else [0, 50, 100, int(y_max)]
        for pct in ticks:
            gy = pt + ph - (pct / y_max) * ph
            dash = "" if pct == 0 else ' stroke-dasharray="3,3"'
            parts.append(f'<line x1="{x0:.1f}" y1="{gy:.1f}" x2="{x0 + pw:.1f}" y2="{gy:.1f}" stroke="{t["grid"]}"{dash}/>')
            if p_idx == 0:
                parts.append(f'<text x="{x0 - 6:.1f}" y="{gy + 3.5:.1f}" text-anchor="end" font-size="9.5" fill="{t["axis"]}">{pct}%</text>')

        # X-axis ticks (0, mid, N)
        mid = n_max // 2
        x_ticks = [0, mid, n_max] if mid not in (0, n_max) else [0, n_max]
        for xn in x_ticks:
            parts.append(f'<text x="{xp(xn):.1f}" y="{pt + ph + 13}" text-anchor="middle" font-size="9.5" fill="{t["axis"]}">{xn}</text>')

        # Subtle shaded band between worktree and snaptree (clean)
        wt_pts = [(0, 0.0)] + [(p["n"], p[key]) for p in wt_list]
        dr_pts = [(0, 0.0)] + [(p["n"], p[key]) for p in dr_list]
        cl_pts = [(0, 0.0)] + [(p["n"], p[key]) for p in cl_list]

        band_pts = " ".join(f"{xp(n):.1f},{yp(v):.1f}" for n, v in wt_pts) + " " + " ".join(f"{xp(n):.1f},{yp(v):.1f}" for n, v in reversed(cl_pts))
        parts.append(f'<polygon points="{band_pts}" fill="{t["clean_bar"]}" fill-opacity="0.08"/>')

        # Lines
        wt_poly = " ".join(f"{xp(n):.1f},{yp(v):.1f}" for n, v in wt_pts)
        dr_poly = " ".join(f"{xp(n):.1f},{yp(v):.1f}" for n, v in dr_pts)
        cl_poly = " ".join(f"{xp(n):.1f},{yp(v):.1f}" for n, v in cl_pts)
        parts.append(f'<polyline fill="none" stroke="{t["wt_bar"]}" stroke-width="1.8" stroke-dasharray="5,3" stroke-linejoin="round" points="{wt_poly}"/>')
        parts.append(f'<polyline fill="none" stroke="{t["dirty_bar"]}" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round" points="{dr_poly}"/>')
        parts.append(f'<polyline fill="none" stroke="{t["clean_bar"]}" stroke-width="2.2" stroke-linejoin="round" stroke-linecap="round" points="{cl_poly}"/>')

        # End dots
        for pts_line, col in ((wt_pts, t["wt_bar"]), (dr_pts, t["dirty_bar"]), (cl_pts, t["clean_bar"])):
            en, ev = pts_line[-1]
            parts.append(f'<circle cx="{xp(en):.1f}" cy="{yp(ev):.1f}" r="2.8" fill="{col}"/>')

        # Compact 3-line summary legend under each panel
        wt_val = wt_pts[-1][1]
        dr_val = dr_pts[-1][1]
        cl_val = cl_pts[-1][1]
        if kind == "disk":
            def fmt_delta(v):
                s = (1.0 - v / wt_end) * 100.0
                pct_s = f"−{s:.1f}%" if s >= 99.5 and v > 0 else (f"−{round(s)}%" if s >= 0 else f"+{round(-s)}%")
                return f"{pct_s} · {format_size(v)}"
            wt_txt = f"worktree: {format_size(wt_val)}"
        else:
            def fmt_delta(v):
                sp = wt_end / max(v, 1e-6)
                sp_s = f"{sp:.1f}× faster" if sp >= 1.0 else f"{1.0/sp:.1f}× slower"
                return f"{sp_s} · {format_duration(v)}"
            wt_txt = f"worktree: {format_duration(wt_val)}"

        sy = pt + ph + 46
        for row_idx, (col, text_line, weight, txt_col) in enumerate([
            (t["wt_bar"], wt_txt, "400", t["axis"]),
            (t["dirty_bar"], f"snaptree (dirty): {fmt_delta(dr_val)}", "600", t["title"]),
            (t["clean_bar"], f"snaptree (clean): {fmt_delta(cl_val)}", "600", t["title"]),
        ]):
            ry = sy + row_idx * 14
            parts.append(f'<circle cx="{x0 + 5:.1f}" cy="{ry - 3.5:.1f}" r="2.8" fill="{col}"/>')
            parts.append(f'<text x="{x0 + 13:.1f}" y="{ry:.1f}" font-size="9.8" font-weight="{weight}" fill="{txt_col}">{html.escape(text_line)}</text>')

    axis_cx = outer_l + (W - outer_l - outer_r) / 2
    parts.append(f'<text x="{axis_cx:.1f}" y="{pt + ph + 28}" text-anchor="middle" font-size="10.5" fill="{t["axis"]}">Workspace count</text>')
    parts.append("</svg>")
    return "\n".join(parts)


def make_repo_panels(suite, key):
    return [
        {
            "label": r["name"],
            "wt": r["worktree"]["points"],
            "clean": r["snaptree_clean"]["points"],
            "dirty": r["snaptree_dirty"]["points"],
        }
        for r in suite["repos"]
    ]


def mean_points(repos, side_key, key):
    n_max = len(repos[0][side_key]["points"])
    return [
        {
            "n": idx + 1,
            key: sum(r[side_key]["points"][idx][key] for r in repos) / len(repos),
        }
        for idx in range(n_max)
    ]


def make_composite_panels(suites, key):
    return [
        {
            "label": s["label"],
            "wt": mean_points(s["repos"], "worktree", key),
            "clean": mean_points(s["repos"], "snaptree_clean", key),
            "dirty": mean_points(s["repos"], "snaptree_dirty", key),
        }
        for s in suites
    ]


def picture_block(rel_dir, stem, alt):
    return (
        "<picture>\n"
        f'  <source media="(prefers-color-scheme: dark)" srcset="{rel_dir}/{stem}-dark.svg">\n'
        f'  <source media="(prefers-color-scheme: light)" srcset="{rel_dir}/{stem}-light.svg">\n'
        f'  <img alt="{alt}" src="{rel_dir}/{stem}-light.svg" width="780">\n'
        "</picture>"
    )


def build_readme_block(suites, rel_dir):
    blocks = [
        picture_block(rel_dir, "disk", "Composite real disk usage vs. git worktree"),
        picture_block(rel_dir, "time", "Composite setup and build time vs. git worktree"),
    ]
    for s in suites:
        repo_names = ", ".join(r["name"] for r in s["repos"])
        lines = [
            picture_block(rel_dir, f"{s['id']}-disk", f"{s['label']} real disk usage vs. git worktree"),
            "",
            picture_block(rel_dir, f"{s['id']}-time", f"{s['label']} setup and build time vs. git worktree"),
        ]
        blocks.append(
            "<details>\n"
            f"<summary><b>{s['label']}</b> ({repo_names})</summary>\n\n"
            + "\n".join(lines)
            + "\n\n</details>"
        )
    return "\n\n".join(blocks)


def compute_composite_headline(data, st_key):
    suites = data["suites"]
    all_wt_t = all_st_t = all_wt_d = all_st_d = 0.0
    for s in suites:
        repos = s["repos"]
        all_wt_t += sum(r["worktree"]["points"][-1]["cum_total_s"] for r in repos) / len(repos)
        all_st_t += sum(r[st_key]["points"][-1]["cum_total_s"] for r in repos) / len(repos)
        all_wt_d += sum(r["worktree"]["points"][-1]["real_disk_mb"] for r in repos) / len(repos)
        all_st_d += sum(r[st_key]["points"][-1]["real_disk_mb"] for r in repos) / len(repos)
    return all_wt_t / max(all_st_t, 0.01), round((1.0 - all_st_d / max(all_wt_d, 0.1)) * 100.0)


def update_readme_file(readme_path, data):
    suites = data["suites"]
    rel_dir = os.path.relpath(OUT_DIR, os.path.dirname(os.path.abspath(readme_path))).replace(os.sep, "/")
    block = build_readme_block(suites, rel_dir)
    with open(readme_path, "r") as f:
        text = f.read()

    pattern = re.compile(r"<!-- BENCHMARKS:START -->.*?<!-- BENCHMARKS:END -->", re.DOTALL)
    replacement = f"<!-- BENCHMARKS:START -->\n{block}\n<!-- BENCHMARKS:END -->"
    if not pattern.search(text):
        raise SystemExit(f"error: markers <!-- BENCHMARKS:START --> / <!-- BENCHMARKS:END --> not found in {readme_path}")

    with open(readme_path, "w") as f:
        f.write(pattern.sub(replacement, text, count=1))
    log(f"Updated benchmark charts block in {readme_path}")


def write_outputs(data):
    os.makedirs(OUT_DIR, exist_ok=True)
    suites = data["suites"]
    count = data["count"]
    env_meta = data["environment"]

    with open(os.path.join(OUT_DIR, "results.json"), "w") as f:
        json.dump(data, f, indent=2)

    svgs_light = {}

    for theme in ("light", "dark"):
        cd = render_triptych_line_svg(
            "Real Disk Usage",
            make_composite_panels(suites, "real_disk_mb"), "real_disk_mb", "disk", theme,
        )
        ct = render_triptych_line_svg(
            "Setup + Build Time",
            make_composite_panels(suites, "cum_total_s"), "cum_total_s", "time", theme,
        )
        with open(os.path.join(OUT_DIR, f"disk-{theme}.svg"), "w") as f:
            f.write(cd)
        with open(os.path.join(OUT_DIR, f"time-{theme}.svg"), "w") as f:
            f.write(ct)
        if theme == "light":
            svgs_light["disk"] = cd
            svgs_light["time"] = ct

        for s in suites:
            sd = render_triptych_line_svg(
                f"Real Disk Usage: {s['label']}",
                make_repo_panels(s, "real_disk_mb"), "real_disk_mb", "disk", theme,
            )
            st = render_triptych_line_svg(
                f"Setup + Build Time: {s['label']}",
                make_repo_panels(s, "cum_total_s"), "cum_total_s", "time", theme,
            )
            with open(os.path.join(OUT_DIR, f"{s['id']}-disk-{theme}.svg"), "w") as f:
                f.write(sd)
            with open(os.path.join(OUT_DIR, f"{s['id']}-time-{theme}.svg"), "w") as f:
                f.write(st)
            if theme == "light":
                svgs_light[f"{s['id']}-disk"] = sd
                svgs_light[f"{s['id']}-time"] = st

    if not UPDATE_README:
        cards = [
            f"<div class='grid'><div class='card'>{svgs_light['disk']}</div>"
            f"<div class='card'>{svgs_light['time']}</div></div>"
        ]
        for s in suites:
            cards.append(
                f"<h2>{html.escape(s['label'])}</h2>"
                f"<div class='grid'><div class='card'>{svgs_light[s['id']+'-disk']}</div>"
                f"<div class='card'>{svgs_light[s['id']+'-time']}</div></div>"
            )
        report = (
            "<!DOCTYPE html><html><head><meta charset='utf-8'>"
            "<title>git-snaptree benchmark report</title>"
            "<style>"
            "body{font-family:system-ui,-apple-system,sans-serif;max-width:1280px;margin:24px auto;padding:0 16px;color:#1f2328;background:#f6f8fa}"
            ".grid{display:grid;grid-template-columns:1fr 1fr;gap:14px;margin-bottom:14px}"
            ".card svg{width:100%;height:auto;display:block}"
            "</style></head><body>"
            f"<h1>git-snaptree vs. git worktree</h1><p>{html.escape(env_meta)}</p>"
            f"{''.join(cards)}"
            "</body></html>"
        )
        with open(os.path.join(OUT_DIR, "report.html"), "w") as f:
            f.write(report)

    if UPDATE_README:
        update_readme_file(UPDATE_README, data)


def print_summary(data):
    count = data["count"]
    print(f"\nBenchmark summary ({data['environment']}, N={count} workspaces, warm main repo):\n")
    for s in data["suites"]:
        print(f"### {s['label']} ({s['toolchain_version']})")
        print("| Repo | `worktree` (cold) | `snaptree` (clean) | `snaptree` (dirty) | Clean delta | Dirty delta |")
        print("| --- | ---: | ---: | ---: | --- | --- |")
        for r in s["repos"]:
            wl = r["worktree"]["points"][-1]
            cl = r["snaptree_clean"]["points"][-1]
            dl = r["snaptree_dirty"]["points"][-1]
            def fmt_delta(st_last):
                sp = wl["cum_total_s"] / max(st_last["cum_total_s"], 0.01)
                dk = ((st_last["real_disk_mb"] - wl["real_disk_mb"]) / max(wl["real_disk_mb"], 0.1)) * 100
                sp_str = f"{sp:.2f}× faster" if sp >= 1.0 else f"{1.0/max(sp,0.01):.2f}× slower"
                return f"{sp_str} · {dk:+.1f}% disk"
            print(
                f"| `{r['name']}` @ `{r['ref']}` | "
                f"{wl['cum_total_s']:.2f}s / {wl['real_disk_mb']:.1f} MB | "
                f"**{cl['cum_total_s']:.2f}s / {cl['real_disk_mb']:.1f} MB** | "
                f"**{dl['cum_total_s']:.2f}s / {dl['real_disk_mb']:.1f} MB** | "
                f"{fmt_delta(cl)} | {fmt_delta(dl)} |"
            )
        print()
    cs, cd = compute_composite_headline(data, "snaptree_clean")
    ds, dd = compute_composite_headline(data, "snaptree_dirty")
    print(f"Composite clean: **{cs:.1f}× faster · −{cd}% disk**")
    print(f"Composite dirty: **{ds:.1f}× faster · −{dd}% disk**")
    print(f"Generated charts and results.json in `{OUT_DIR}/`.")


def main():
    if RENDER_ONLY:
        with open(RENDER_ONLY, "r") as f:
            data = json.load(f)
        write_outputs(data)
        print_summary(data)
        return

    env_meta = f"{platform.system()} ({platform.machine()}, {cpu_info()}), {out(['git', '--version'])}"
    suites_to_run = ["ts", "c", "rust"] if ONLY == "all" else [ONLY]
    suites = []

    with BenchVolume() as vol:
        disk_note = "isolated APFS sparse image" if vol.isolated else "host temp dir"
        env_meta = f"{env_meta}, {disk_note}"
        for tc in suites_to_run:
            res = run_toolchain(tc, vol.root)
            if res is not None:
                suites.append(res)

    if not suites:
        raise SystemExit("error: no benchmark suites ran")

    data = {
        "environment": env_meta,
        "methodology": "Three fresh first-build passes (worktree cold, snaptree clean, snaptree dirty) for N=1..count workspaces on top of an already-warmed main repo.",
        "count": COUNT,
        "suites": suites,
    }
    write_outputs(data)
    print_summary(data)


if __name__ == "__main__":
    main()
