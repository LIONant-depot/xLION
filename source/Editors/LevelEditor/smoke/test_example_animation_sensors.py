"""Lesson 5's animation, read by the animation sensors (animcheck: what a person would see, each sensor against motion capture). The editor
writes every animated character's world bones each frame (XLION_ANIM_TRACE); after a scripted walk and run of the player the pedestal clips must
have no FAIL, and the player must face where it goes and keep its feet planted. Run with XLION_PROJECT pointed at the example (as
test_example_levels.py). animcheck comes from the folder XLION_ANIMCHECK names, or else from a tools folder of a repository beside this one, and needs
numpy: without either, the test is skipped.
"""
import importlib.util
import json
import os
import re
import sys
import tempfile
import time
from pathlib import Path

import pytest

from conftest import _open_level
import harness
from harness import Editor, SMOKE_DIR

LESSON5, SCENE, PLAYER = "E7A00000000B0001", "E7A00000000B0003", "00000400"
SHOW = ["Idle", "Talk", "Dance", "Spell", "Spell Idle", "Sword Idle", "Pistol", "Torch", "Crouch"]      # lesson5's pedestals, in its layout
ALLOW = {"Crouch": ("pose.hips_ratio_lo",)}                                                            # (a crouch is meant to be low)
# the player's moves (x, z, seconds) at its clips' own speeds (walk 0.98, jog 5.3 m/s): stride stays near 1
MOVES = [(0, 0, 1.5), (0, -0.98, 5), (0, 0, 2), (5.3, 0, 1.5), (0, 0, 2), (-0.98, 0, 4), (0, 0, 1.5)]


def _build_stamp(exe):
    """Which build is judged: its config (the exe's folder), when it was built, and each engine repo's HEAD. A C++ source of those repos edited
    AFTER the exe was built is code the exe does not have: the gate stops there (2026-12-20: a Debug editor built before the mirror fix reported
    the old 90-deg-off player on new code). (File times, not commit times: committing what was already built changes nothing.)"""
    import subprocess
    exe = Path(exe)                                     # (built: its newest binary - the engine is in its DLLs, the exe is a launcher that seldom relinks)
    built = max([f.stat().st_mtime for f in [exe] + list(exe.parent.glob("*.dll")) if f.exists()], default=0)
    repos = [harness.REPO] + [harness.REPO / "dependencies" / n for n in ("xLIONRender", "xLIONCore", "xAnimation")]
    heads, stale = [], []
    for r in repos:
        if not (r / ".git").exists(): continue
        head = subprocess.run(["git", "-C", str(r), "log", "-1", "--format=%h"], capture_output=True, text=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(r), "status", "--porcelain", "-uno"], capture_output=True, text=True).stdout.strip()
        heads.append(f"{r.name} {head}{'+edits' if dirty else ''}")
        files = subprocess.run(["git", "-C", str(r), "ls-files", "*.h", "*.cpp", "*.hpp"], capture_output=True, text=True).stdout.split()
        newer = [f for f in files if (r / f).exists() and (r / f).stat().st_mtime > built + 5]
        if newer: stale.append(f"{r.name}: {newer[0]}" + (f" (+{len(newer) - 1})" if len(newer) > 1 else ""))
    stamp = f"{exe.parent.name} build of {time.strftime('%Y-%m-%d %H:%M', time.localtime(built))} ({exe}); HEADs: {', '.join(heads)}"
    return stamp, stale


def _animcheck():
    try:
        import numpy  # noqa: F401
    except ImportError:
        pytest.skip("numpy is not installed (animcheck needs it)")
    here = Path(__file__).resolve()
    asked, beside = os.environ.get("XLION_ANIMCHECK"), here.parents[4].parent
    tools = Path(asked) if asked else next((p.parent for p in sorted(beside.glob("*/tools/animcheck.py"))), None)
    if not tools or not (tools / "animcheck.py").exists():
        pytest.skip(f"animcheck not found ({asked or beside / '*' / 'tools'}); set XLION_ANIMCHECK")
    sys.path.insert(0, str(tools))
    spec = importlib.util.spec_from_file_location("animcheck", tools / "animcheck.py")
    mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(mod)
    return mod


KEEP = {}                                               # a failing test keeps the trace (and its report beside it)


def _keep(trace, text):
    KEEP["failed"] = True
    Path(str(trace) + ".report.txt").write_text(text, encoding="utf-8")


def _pedestal(x, z):
    """lesson5.py's layout: five to a row, 3 m apart from x -6, rows 3.5 m apart from z -4."""
    k, row = round((x + 6.0) / 3.0), round((-4.0 - z) / 3.5)
    i = row * 5 + k
    return SHOW[i] if 0 <= k < 5 and 0 <= i < len(SHOW) else None


@pytest.fixture(scope="module")
def traced_lesson5(editor):
    from test_example_levels import _example_levels
    if LESSON5.lstrip("0") not in _example_levels(editor):
        pytest.skip("not the example project (set XLION_PROJECT to example.lionprj)")
    ac = _animcheck()
    trace = Path(tempfile.gettempdir()) / f"xlion_lesson5_anim_{os.getpid()}.jsonl"
    stamp, stale = _build_stamp(harness.DEFAULT_EXE)
    print(f"\nlesson 5 sensors judge: {stamp}")
    if stale: pytest.fail(f"the editor is older than the code it would judge ({', '.join(stale)} edited after it was built): rebuild it. {stamp}")
    KEEP["stamp"] = stamp
    editor.stop()                                       # (the trace is read once, at the editor's start: an editor of its own)
    own = Editor(harness.DEFAULT_EXE, log_dir=SMOKE_DIR / ".logs" / "example_anim_sensors", extra_env={"XLION_ANIM_TRACE": str(trace)})
    own.start()
    try:
        levels = {g.lstrip("0").upper(): n for g, n in own.levels()}
        gen = _open_level(own, LESSON5, levels[LESSON5.lstrip("0")])
        level = next(gen)
        try:
            own.wait_compile_idle(timeout=1800, stuck=600)
            assert own.cmd(f"{level.name}\\Play", allow_disk=True).startswith("Play requested")
            own.wait_play_state("Playing", timeout=240)
            time.sleep(1.5)
            own.cmd(f'{level.name}\\SetProperty -Scene {SCENE} -Id {PLAYER} -Component CharacterController -Path "CharacterController/Player" -After "false"')
            for x, z, seconds in MOVES:
                for axis, v in (("X", x), ("Z", z)):
                    own.cmd(f'{level.name}\\SetProperty -Scene {SCENE} -Id {PLAYER} -Component Locomotion -Path "Locomotion/Move/{axis}" -After "{v}"')
                time.sleep(seconds)
            assert own.alive(), "the editor died while Lesson 5 played"
            own.cmd(f"{level.name}\\Stop -Keep false")
            own.wait_play_state("Stopped")
        finally:
            next(gen, None)
    finally:
        own.stop()
        editor.start()
    yield ac, trace
    if not KEEP.get("failed"): trace.unlink(missing_ok=True)
    else: print(f"\nthe trace is kept for a look: {trace}")


def _play_characters(ac, trace):
    """The characters of Play: the player is the one moved; the Play window is its time span (the edit world can share Play's number)."""
    span, player = None, None
    with open(trace, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith('{"t"') and '"move":[' in line:
                m = re.search(r'"move":\[([-\d.e]+),([-\d.e]+)\]', line)
                if m and (abs(float(m[1])) + abs(float(m[2]))) > 0:
                    d = json.loads(line); player = (d["w"], d["e"])
                    span = (d["t"], d["t"]) if span is None else (span[0], d["t"])
    assert span, "no character moved: the player did not walk"
    # Play starts where Play's player first appears (its handle is Play's own); a fixed time before its first move reached back into the
    # edit world now and then (its characters do not play: time.frozen 4.6 s on every pedestal, 1 run in 6, 2026-12-19)
    key = f'"w":{player[0]},"e":{player[1]},'
    with open(trace, encoding="utf-8", errors="replace") as f:
        ts = [float(l[5:l.index(",")]) for l in f if l.startswith('{"t"') and key in l]
    sliced = ac.slice_trace(str(trace), ts[0] + 0.5, ts[-1])                     # (and it ends where Play's player does: Stop)
    return [m for m in ac.load_trace(sliced, player[0]) ], player


def test_lesson_5_animation_passes_the_sensors(traced_lesson5):
    ac, trace = traced_lesson5
    chars, player = _play_characters(ac, trace)
    seen, failures = set(), []
    for m in chars:
        V, info = ac.measure(m, m.ground)
        if m.key == player:
            for s in ("facing.vs_travel_p90", "facing.warp_p90", "feet.slide_speed_p90", "loco.stride_warp_p90", "pose.knee_hyperext"):
                if ac.verdict(s, V.get(s, float("nan"))) == "FAIL": failures.append(f"player {s} = {V[s]:.2f}")
            continue
        name = _pedestal(float(m.P[0][0]), float(m.P[0][2]))
        if name is None: continue
        seen.add(name)
        r = ac.report(name, V, info, as_json=True, allow=ALLOW.get(name, ()))
        failures += [f"{name} {row['sensor']} = {row['value']:.2f} ({row['see']})" for row in r["rows"] if row["trusted"] and row["verdict"] == "FAIL"]
    if seen != set(SHOW) or failures:
        _keep(trace, f"pedestals traced: {sorted(seen)}\n" + "\n".join(failures))
    assert seen == set(SHOW), f"pedestals traced: {sorted(seen)} (trace kept: {trace})"
    assert not failures, f"the animation sensors FAIL on {KEEP.get('stamp', '?')} (trace kept: {trace}):\n  " + "\n  ".join(failures)


@pytest.mark.xfail(strict=True, reason="2026-12-19: the UAL walk and jog loops do not close (the package compiler's loop gate REFUSED them): "
                                       "the player pops at their loop seams and a foot dips 5 cm there. Drop this mark when they are fixed.")
def test_lesson_5_player_has_no_pops(traced_lesson5):
    ac, trace = traced_lesson5
    chars, player = _play_characters(ac, trace)
    m = next(m for m in chars if m.key == player)
    V, _ = ac.measure(m, m.ground)
    assert V["time.pops"] == 0 and V["feet.penetration"] < 5.0, f"pops {V['time.pops']}, penetration {V['feet.penetration']:.1f} cm"
