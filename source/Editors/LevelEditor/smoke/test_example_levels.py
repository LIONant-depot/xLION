"""The example project's Levels (example.lionprj: the showcase, the tutorials, the zoos and the gym): each one opens, compiles, plays and stops,
and the thing that is meant to move when you press Play moves. Run with XLION_PROJECT pointed at the example (the suite's own project is the
test project, which has none of these Levels: there every test here is skipped):

    set XLION_PROJECT=<xLION>\\example.lionprj
    python -m pytest test_example_levels.py

The tests never save: the example stays as it is in the repository.
"""
import re
import time

import pytest

from conftest import _open_level
from harness import DEFAULT_EXE, Editor, SMOKE_DIR

SHOWCASE = "E7A0000000000001"

# Level guid -> (the name it has, the entity that moves on Play or None, its scene)
LEVELS = {
    SHOWCASE:           ("Showcase",                          "00000400", "E7A0000000000003"),   # the wrecking ball
    "E7A0000000010001": ("Lesson 1 - A Lit Scene",            "00000150", "E7A0000000010003"),   # the rolling ball
    "E7A0000000020001": ("Lesson 2 - Physics",                "00000120", "E7A0000000020003"),   # the crate on the ice ramp
    "E7A0000000030001": ("Lesson 3 - A Small Script",         "00000120", "E7A0000000030003"),   # a Spinner (the lesson's script moves it)
    "E7A0000000040001": ("Lesson 4 - Prefabs and Materials",  "00000402", "E7A0000000040003"),   # the chrome ball down the street
    "E7A00000000B0001": ("Lesson 5 - An Animated Character", None,       "E7A00000000B0003"),   # (its player: test_the_lesson_5_humanoid_follows_its_player)
    "E7A0000000050001": ("Material Zoo",                      None,       "E7A0000000050003"),
    "E7A0000000060001": ("Light Zoo",                         "00000150", "E7A0000000060003"),   # the ball through the lights
    "E7A0000000070001": ("Physics Zoo",                       "00000130", "E7A0000000070003"),   # the lift (a prismatic joint with a motor)
    "E7A0000000080001": ("Text Zoo",                          None,       "E7A0000000080003"),
    "E7A0000000090001": ("Physics Gym",                       "00000310", "E7A0000000090003"),   # the bowling ball
    "E7A00000000A0001": ("Player Gym",                        "00000260", "E7A00000000A0003"),   # the moving platform (a prismatic joint with a motor)
}


def _example_levels(editor) -> dict:
    return {g.lstrip("0").upper(): n for g, n in editor.levels()}


@pytest.fixture
def example(editor):
    if SHOWCASE.lstrip("0") not in _example_levels(editor):
        pytest.skip("not the example project (set XLION_PROJECT to example.lionprj)")
    return editor


def _position(editor, level_name, scene, entity):
    reply = editor.cmd(f"{level_name}\\GetWorldPose -Scene {scene} -Id {entity}")
    return [float(v) for v in re.search(r"Position=(\S+)", reply)[1].split(",")]


@pytest.mark.parametrize("guid", list(LEVELS), ids=[v[0] for v in LEVELS.values()])
def test_an_example_level_opens_plays_and_moves(example, guid):
    name, mover, scene = LEVELS[guid]
    levels = _example_levels(example)
    assert guid.lstrip("0") in levels, f"{name} is not in the example project"
    gen = _open_level(example, guid, levels[guid.lstrip("0")])
    level = next(gen)
    try:
        status = example.wait_compile_idle(timeout=1800, stuck=600)
        assert "Failed=0" in example.cmd("CompileStatus"), f"{name}: a resource failed to compile: {status}"
        before = _position(example, level.name, scene, mover) if mover else None
        assert example.cmd(f"{level.name}\\Play", allow_disk=True).startswith("Play requested")
        example.wait_play_state("Playing", timeout=240)
        time.sleep(3.0)
        if mover:
            after = _position(example, level.name, scene, mover)
            moved = max(abs(a - b) for a, b in zip(after, before))
            assert moved > 0.1, f"{name}: {mover} did not move in 3 s of Play ({before} -> {after})"
        example.cmd(f"{level.name}\\Stop -Keep false")
        example.wait_play_state("Stopped")
    finally:
        next(gen, None)


FALL_SECONDS, FALL_Y = 12.0, -2.0          # (every example's floor is at y 0: a body under -2 m has left the world)


def _fallen(editor, level_name, scene):
    """Every entity of the scene under FALL_Y: [(id, position)]."""
    out = []
    for e in re.findall(r"\b([0-9A-F]{8})\b", editor.cmd(f"{level_name}\\ListEntities -Scene {scene}")):
        m = re.search(r"Position=(\S+)", editor.cmd(f"{level_name}\\GetWorldPose -Scene {scene} -Id {e}"))
        if m and float(m[1].split(",")[1]) < FALL_Y: out.append((e, m[1]))
    return out


@pytest.mark.parametrize("guid", list(LEVELS), ids=[v[0] for v in LEVELS.values()])
def test_nothing_falls_out_of_an_example_level(example, guid):
    """12 s of Play: no body, character or prop, ends below the floor (2026-12-19, Tomas: 'the character was falling... out of the world';
    the probe found the Showcase's whole tower and several rolling balls going off their floors into the void). Its known cases: the
    Showcase before its edge (14 bodies at y -3000), Lesson 1 (none)."""
    name, _, scene = LEVELS[guid]
    levels = _example_levels(example)
    gen = _open_level(example, guid, levels[guid.lstrip("0")])
    level = next(gen)
    try:
        example.wait_compile_idle(timeout=1800, stuck=600)
        assert not _fallen(example, level.name, scene), f"{name}: below the floor before Play"
        assert example.cmd(f"{level.name}\\Play", allow_disk=True).startswith("Play requested")
        example.wait_play_state("Playing", timeout=240)
        time.sleep(FALL_SECONDS)
        fell = _fallen(example, level.name, scene)
        example.cmd(f"{level.name}\\Stop -Keep false")
        example.wait_play_state("Stopped")
        assert not fell, f"{name}: {len(fell)} bodies left the world in {FALL_SECONDS:.0f} s of Play: " + ", ".join(f"{e} at {p}" for e, p in fell[:8])
    finally:
        next(gen, None)


def _gpu_mb(editor, level_name):
    """The driver's VRAM in use (MB) and xGPU's own device-local allocations (MB), from TextureResidency -Memory."""
    r = editor.cmd(f"{level_name}\\TextureResidency -Memory 20")
    if "Unable find" in r: r = editor.cmd("TextureResidency -Memory 20")       # (an editor command, not a Level's: the Level prefix finds no such command)
    d = re.search(r"driver: VRAM ([\d.]+)", r); a = re.search(r"allocations: \d+ live, ([\d.]+) MB device local", r)
    return (float(d[1]) if d else None), (float(a[1]) if a else None), r


GPU_MARGIN_MB = 96.0       # (a second round may keep a little more: caches, a block kept empty per memory type)


def test_closing_example_levels_gives_their_gpu_memory_back(example):
    """Every example level opened and closed twice in one editor: the GPU memory after the second round is back where the first round left it,
    within GPU_MARGIN_MB (2026-12-20: an editor that opened the example's levels one after another ran out of VRAM on the 8th and died - a
    new user browsing the example hits exactly that)."""
    levels = _example_levels(example)
    seen = []
    for rnd in range(2):
        for guid, (name, _, _) in LEVELS.items():
            gen = _open_level(example, guid, levels[guid.lstrip("0")])
            level = next(gen)
            try:
                example.wait_compile_idle(timeout=1800, stuck=600)
                time.sleep(2.0)
                drv, own, rep = _gpu_mb(example, level.name)
                seen.append((rnd, name, drv, own))
            finally:
                next(gen, None)
    end = {r: next((d, o) for rr, _, d, o in reversed(seen) if rr == r) for r in (0, 1)}
    table = "\n  ".join(f"round {r + 1} {n:34s} driver {d} MB, xGPU {o} MB" for r, n, d, o in seen)
    print("\n  " + table)
    (d0, o0), (d1, o1) = end[0], end[1]
    assert o1 is not None and o1 - o0 < GPU_MARGIN_MB, f"xGPU's device memory grew {o1 - o0:.0f} MB in a second round of the same levels:\n  {table}\n{rep}"
    if d0 is not None and d1 is not None:
        assert d1 - d0 < GPU_MARGIN_MB, f"the driver's VRAM grew {d1 - d0:.0f} MB in a second round of the same levels:\n  {table}\n{rep}"


SWITCH_MS = 1500.0          # (a hidden Level shown again: its renderer's first frame - measured 2026-12-20 on an 8 GB laptop GPU, see the record)
HIDDEN_LEVEL_MB = 120.0     # (a hidden Level keeps its world, assets and text: 10-60 MB each on the example's levels; its renderer, ~0.9 GB, goes)


def test_example_levels_open_side_by_side_without_running_out_of_gpu_memory(example):
    """Every example level opened in its own tab, none closed (OpenLevel opens beside the open ones): a Level whose tab is hidden gives its
    renderer back (xRenderEditor::ReleaseScene, 5 s after its view was last drawn), so each more open Level costs at most HIDDEN_LEVEL_MB, and
    the first one, shown again, draws again (2026-12-20: each open Level kept ~0.9 GB, so the 8th ran an 8 GB card out of VRAM and the editor
    died)."""
    levels = _example_levels(example)
    example.cmd("Close -Save 0")
    names, seen = [], []
    try:
        for guid, (name, _, _) in LEVELS.items():
            name = levels[guid.lstrip("0")]
            example.cmd(f"OpenLevel -Level {guid} -Save 0", timeout=240)
            example.wait_for("GetPlayState", r"Building=false", timeout=240)
            example.wait_compile_idle(timeout=1800, stuck=600)
            names.append(name)
            time.sleep(7.0)                                     # (the one hidden just now: past its 5 s)
            drv, own, rep = _gpu_mb(example, name)
            seen.append((name, drv, own))
        table = "\n  ".join(f"{n:34s} driver {d} MB, xGPU {o} MB" for n, d, o in seen)
        print("\n  " + table)
        per = (seen[-1][2] - seen[0][2]) / (len(seen) - 1)
        assert per < HIDDEN_LEVEL_MB, f"each more open Level kept {per:.0f} MB of xGPU memory (most {HIDDEN_LEVEL_MB:.0f}):\n  {table}\n{rep}"
        # switching through them twice (OpenLevel of an open Level: its tab to the front): each one shown again makes its renderer anew -
        # within SWITCH_MS on its first frame - and the memory after the second round is where the first left it; no Vulkan problem on the way
        made = lambda: [float(x) for x in re.findall(r"SCENE RENDERER made again: its first frame took ([\d.]+) ms", example.log_text())]
        n0, after = len(made()), []
        for rnd in range(2):
            for guid in LEVELS:
                example.cmd(f"OpenLevel -Level {guid} -Save 0", timeout=240)
                time.sleep(7.0)                                 # (the one hidden just now: past its 5 s)
            after.append(_gpu_mb(example, names[-1]))
        ms = made()[n0:]
        print(f"\n  shown again: {len(ms)} renderers made again, first frame {min(ms, default=0):.0f}-{max(ms, default=0):.0f} ms; "
              f"xGPU after round 1 {after[0][1]} MB, after round 2 {after[1][1]} MB")
        assert len(ms) >= len(LEVELS), f"only {len(ms)} of {2 * len(LEVELS)} Levels shown again made their renderer anew (a hidden one kept it, or never drew)"
        assert max(ms) < SWITCH_MS, f"a Level shown again took {max(ms):.0f} ms on its first frame (most {SWITCH_MS:.0f}): {ms}"
        assert after[1][1] - after[0][1] < GPU_MARGIN_MB, f"switching through the Levels again kept {after[1][1] - after[0][1]:.0f} MB more:\n{after[1][2]}"
        r = after[1][2]
        assert "Shadows: shadow atlas" in r, f"the Level in front has no renderer:\n{r}"
        assert not example.vulkan_problems(), f"Vulkan problems while switching Levels: {example.vulkan_problems()[:5]}"
    finally:
        for name in reversed(names):
            if example.alive(): example.cmd(f"{name}\\Close -Save 0")


def test_the_example_opens_on_its_showcase(example):
    """Project.config\\Editor.config.txt names the Level the editor opens with the project (StartLevel: the showcase). The suite's editors skip it
    (XEDITOR_NO_START_LEVEL=1, harness.py); this one does not."""
    example.stop()
    try:
        other = Editor(DEFAULT_EXE, log_dir=SMOKE_DIR / ".logs" / "example_start_level", extra_env={"XEDITOR_NO_START_LEVEL": "0"})
        other.start()
        try:
            other.wait_for("Showcase\\ListScenes", r"E7A0000000000003", timeout=240)
        finally:
            other.stop()
    finally:
        example.start()


def _camera(editor, level_name):
    reply = editor.cmd(f"{level_name}\\GetCamera")
    values = dict(re.findall(r"^(\w+): (\S+)$", reply, re.M))
    return {"pitch": float(values["pitch"]), "distance": float(values["distance"]), "mode": values["mode"],
            "target": [float(v) for v in values["target"].split(",")]}


def test_the_play_camera_follows_the_player(example):
    """Player Gym: the player has a CameraFollow (xlioncore_camera_follow.h). In Play the camera orbits around it (its Pitch and Distance), its
    target goes where the player goes, and Stop gives the editor's camera back."""
    guid, scene, player = "E7A00000000A0001", "E7A00000000A0003", "00000100"
    levels = _example_levels(example)
    assert guid.lstrip("0") in levels, "Player Gym is not in the example project"
    gen = _open_level(example, guid, levels[guid.lstrip("0")])
    level = next(gen)
    try:
        example.wait_compile_idle(timeout=1800, stuck=600)
        editing = _camera(example, level.name)
        assert example.cmd(f"{level.name}\\Play", allow_disk=True).startswith("Play requested")
        example.wait_play_state("Playing", timeout=240)
        time.sleep(1.5)
        # the player's physics material (Player, guid 0D132D643A138AF1: its folder has no leading zero) is read, not replaced by the defaults
        assert "could not read material 0D132D643A138AF1" not in example.log_text(), "the leading-zero physics material did not load"
        cam, pos = _camera(example, level.name), _position(example, level.name, scene, player)
        assert cam["mode"] == "orbit" and abs(cam["pitch"] + 18) < 0.5 and abs(cam["distance"] - 6.5) < 0.05, cam
        assert max(abs(c - p) for c, p in zip(cam["target"], (pos[0], pos[1] + 1.6, pos[2]))) < 0.15, (cam, pos)
        # a scripted walk (Player off: Locomotion.Move drives it), and the camera goes with it
        example.cmd(f'{level.name}\\SetProperty -Scene {scene} -Id {player} -Component CharacterController -Path "CharacterController/Player" -After "false"')
        example.cmd(f'{level.name}\\SetProperty -Scene {scene} -Id {player} -Component Locomotion -Path "Locomotion/Move/Z" -After "-2"')
        time.sleep(3.0)
        cam, after = _camera(example, level.name), _position(example, level.name, scene, player)
        assert pos[2] - after[2] > 2.0, f"the player did not walk: {pos} -> {after}"
        assert max(abs(c - p) for c, p in zip(cam["target"], (after[0], after[1] + 1.6, after[2]))) < 0.5, (cam, after)
        example.cmd(f"{level.name}\\Stop -Keep false")
        example.wait_play_state("Stopped")
        time.sleep(0.5)
        back = _camera(example, level.name)
        assert max(abs(a - b) for a, b in zip(back["target"], editing["target"])) < 1e-3 and back["mode"] == editing["mode"], (editing, back)
    finally:
        next(gen, None)


def test_the_lesson_5_humanoid_follows_its_player(example):
    """Lesson 5: the xLION Humanoid plays Quaternius' CC0 clips retargeted onto it, and its player is a capsule (CharacterController) drawn as the
    humanoid: the Animation follows the capsule (FollowParent) and motion matching picks the clip. A scripted walk moves the capsule and the
    humanoid goes with it; reading the capsule's velocity killed the editor now and then (LIONRender.dll never synced physics_dynamics' bit id)."""
    guid, scene, player, look = "E7A00000000B0001", "E7A00000000B0003", "00000400", "00000401"
    levels = _example_levels(example)
    assert guid.lstrip("0") in levels, "Lesson 5 is not in the example project"
    gen = _open_level(example, guid, levels[guid.lstrip("0")])
    level = next(gen)
    try:
        status = example.wait_compile_idle(timeout=1800, stuck=600)
        assert "Failed=0" in example.cmd("CompileStatus"), f"Lesson 5: a resource failed to compile: {status}"
        assert example.cmd(f"{level.name}\\Play", allow_disk=True).startswith("Play requested")
        example.wait_play_state("Playing", timeout=240)
        time.sleep(1.5)
        pos = _position(example, level.name, scene, player)
        example.cmd(f'{level.name}\\SetProperty -Scene {scene} -Id {player} -Component CharacterController -Path "CharacterController/Player" -After "false"')
        for axis, v, seconds in (("Z", "-1.6", 2.5), ("Z", "0", 0.1), ("X", "4.5", 1.5), ("X", "0", 1.0)):
            example.cmd(f'{level.name}\\SetProperty -Scene {scene} -Id {player} -Component Locomotion -Path "Locomotion/Move/{axis}" -After "{v}"')
            time.sleep(seconds)
        after = _position(example, level.name, scene, player)
        assert example.alive(), "the editor died while the humanoid followed its player"
        assert pos[2] - after[2] > 2.0 and after[0] - pos[0] > 3.0, f"the player did not walk and run: {pos} -> {after}"
        assert re.search(r"Animation/FollowParent = true", example.describe(level.name, scene, look)), "the humanoid follows its capsule"
        example.cmd(f"{level.name}\\Stop -Keep false")
        example.wait_play_state("Stopped")
    finally:
        next(gen, None)
