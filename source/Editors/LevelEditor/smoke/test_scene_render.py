"""Meshes, lights and the Environment of a Level through the forward renderer (xlionrender::instance: shadows, probes, GI), DescribeScene says what the last render had.

The geometry is the Police Station of the test project (Police folder: a GeomStatic with 55 material instances, 99 textures). Its resources load the first time they are asked for,
so the numbers settle a few frames after a change.
"""
import re
import time

import pytest

pytestmark = pytest.mark.needs_window          # needs a window: the viewport renders (skipped for a headless editor, see conftest.py)

POLICE_STATION = "1B2E7050C4FC9D73, E5359948C52D26D1"


def scene(level, until, timeout: float = 60.0) -> dict:
    """The numbers of the last render, once `until` holds for them (or the timeout)."""
    deadline = time.time() + timeout
    while True:
        got = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", level.cmd("DescribeScene"))}
        if until(got) or time.time() > deadline:
            return got
        time.sleep(0.25)


def settled(level, timeout: float = 60.0) -> dict:
    """The numbers once the Level's own resources are loaded: ConstantSlots, Drawn and Waiting unchanged for 3 s. A material instance loads
    the first time it is asked for: AnimDemo showed 93 constant slots when it first had meshes and 5 after."""
    deadline, last, since = time.time() + timeout, None, time.time()
    while True:
        got = scene(level, lambda g: "Meshes" in g, timeout=20)
        now = (got.get("ConstantSlots"), got.get("Drawn"), got.get("Waiting"))
        if now != last:
            last, since = now, time.time()
        elif time.time() - since >= 3 or time.time() > deadline:
            return got
        time.sleep(0.25)


def gi_environment(level, eid: str) -> tuple[str, str]:
    """(scene, entity) of the Environment the render reads: the first one (xlionrender_system.h: SetEnvironment of the first it finds) - the
    Level's own when it has one (AnimDemo does: an Environment added next to it was never read, GIMeshes 0 since 2026-12-04), else a new one."""
    for scene_guid, _ in level.scenes:
        for e in level.entities(scene_guid):
            if re.search(r"\[\w{16}\] Environment\b", level.describe(e, scene_guid)):
                return scene_guid, e
    return level.scene, entity(level, eid, "Transform,Environment")


@pytest.fixture
def made(level):
    """The entities a test makes, undone after: the Level is left as it was found, nothing was saved."""
    yield level
    for _ in range(200):
        if level.cmd("Undo") != "Undo: done":
            break


@pytest.fixture(scope="module")
def surfel_editor(request):
    """An editor with the surfel GI on (XLION_GI_NO_SURFELS=0). The Level Editor's default is off (Tomas, 2026-11-08: dropped - with the voxel
    GI nothing visible read it, ~0.7 ms and ~300 MB); its two tests below guard the option until it is deleted. The session's editor is
    stopped first (two editors at once: too much for a small CI VM) and comes back for the next test (conftest's _editor_alive)."""
    from pathlib import Path
    from harness import Editor
    request.getfixturevalue("editor").stop()
    ed = Editor(Path(request.config.getoption("--exe")), extra_env={"XLION_GI_NO_SURFELS": "0"})
    ed.start()
    yield ed
    ed.stop()


@pytest.fixture
def surfel_made(surfel_editor):
    """made, in the surfel GI's editor."""
    from conftest import _open_level
    guid, name = surfel_editor.levels()[0]
    opened = _open_level(surfel_editor, guid, name)
    level = next(opened)
    yield level
    for _ in range(200):
        if level.cmd("Undo") != "Undo: done":
            break
    next(opened, None)


def entity(level, eid: str, components: str) -> str:
    level.ok(f"CreateEntity -Scene {level.scene} -Id {eid} -Folder 0 -Components {components}")
    return eid


def test_a_mesh_its_materials_and_the_lights_are_rendered(made):
    level = made
    before = settled(level)
    assert "Meshes" in before, level.cmd("DescribeScene")

    e = entity(level, "5CE00001", "Transform,Mesh")
    level.ok(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION}"')
    entity(level, "5CE00002", "Transform,LightSun")
    entity(level, "5CE00003", "Transform,LightPoint")
    entity(level, "5CE00004", "Transform,LightSpot")

    # Resources load a few frames after a change (see the module docstring); wait until the mesh AND
    # both local lights are in the last snapshot, not only Drawn/ConstantSlots (those can settle a
    # frame before LightSpot/LightPoint appear in DescribeScene).
    got = scene(level, lambda g: g.get("Drawn") == before["Drawn"] + 1 and g.get("ConstantSlots") == before["ConstantSlots"]
                and g.get("Sun", 0) >= 1 and g.get("Lights") == before.get("Lights", 0) + 2)
    assert got["Meshes"] == before["Meshes"] + 1 and got["Drawn"] == before["Drawn"] + 1, got
    assert got["ConstantSlots"] == before["ConstantSlots"], f"every material slot of the Police Station resolves to its material instance: {got}"
    assert got["Sun"] >= 1 and got["Lights"] == before["Lights"] + 2, got
    assert got["DrawsRendered"] >= 1, got


def test_a_click_picks_the_mesh_drawn_under_it(made):
    """The viewport click's first pick (PickPixel: the G-buffer prepass's id under the mouse, xRenderEditor version 14): the Police Station
    in the middle of the view is what its centre pixel picks - exact per pixel, not the boxes of the ray pick (a mesh the eye stands in,
    a skinned character: never picked by those, Bistro Game 2026-11-08)."""
    level = made
    before = scene(level, lambda g: "Meshes" in g, timeout=20)
    e = entity(level, "5CE00051", "Transform,Mesh")
    level.ok(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION}"')
    entity(level, "5CE00052", "Transform,LightSun")
    assert level.cmd("SetCamera -Mode orbit -Yaw 30 -Pitch -25 -Distance 45 -Target 0,3,0") == "SetCamera: done"     # (a query-style reply, not an edit's empty one: C105, ws3 5e03492 never landed)
    got = scene(level, lambda g: g.get("Drawn") == before["Drawn"] + 1 and g.get("ViewW", 0) > 0, timeout=90)
    assert got.get("ViewW", 0) > 0, got
    time.sleep(1.0)                                                         # (a few frames with the camera there)
    reply = level.cmd(f"PickPixel -X {got['ViewW'] // 2} -Y {got['ViewH'] // 2}")
    assert "PickPixel: hit" in reply and f"Id={e}" in reply, reply


def test_a_mesh_without_a_geometry_is_not_drawn_and_nothing_breaks(made):
    level = made
    before = scene(level, lambda g: "Meshes" in g, timeout=20)
    entity(level, "5CE00011", "Transform,Mesh")
    got = scene(level, lambda g: g.get("Meshes") == before["Meshes"] + 1, timeout=20)
    assert got["Meshes"] == before["Meshes"] + 1 and got["Drawn"] == before["Drawn"] and got["Waiting"] == before["Waiting"] + 1, got


# (before the surfel GI's tests: their editor is module-scoped and holds the command pipe until the module ends - this test, after them,
# found the session's editor unable to come back: "an editor is already running and owns the command pipe", 2026-12-08/09)
def test_a_mesh_is_picked_by_its_bounds(made):
    """A click on a Mesh selects it: the ray against the box of its geometry, placed by the entity (moved here, so nothing else is in the way)."""
    level = made
    e = entity(level, "5CE00031", "Transform,Mesh")
    level.ok(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION}"')
    level.ok(f"SetProperty -Scene {level.scene} -Id {e} -Component Transform -Path Transform/Position/Y -After 1000")
    scene(level, lambda g: g.get("Drawn", 0) >= 1, timeout=60)       # the geometry is loaded
    deadline = time.time() + 20
    while True:
        hit = level.cmd("PickRay -Origin -26,995,-200 -Dir 0,0,1")
        if "hit" in hit or time.time() > deadline: break
        time.sleep(0.25)
    assert f"Id={e}" in hit, hit
    assert "nothing" in level.cmd("PickRay -Origin -26,995,-200 -Dir 0,0,-1"), "a ray pointing away hits nothing"


@pytest.mark.no_editor
def test_gi_bakes_the_surfels_of_the_meshes_and_holds_its_ray_budget(surfel_made):
    """An Environment with GI on: the Police Station's surfels (baked by its GeomStatic compiler, saved in the geometry) are loaded, and the
    GPU path traces them (DescribeScene GIRays / GIUpdated). Environment GIRayBudget is the CPU-trace cap (or the GPU pick when
    GPUBudgetMs is 0); the default GPU path picks gpu_trace::BatchRays() = m_Budget * 4 (m_Budget starts at 32768), sliced by
    GPUBudgetMs, so GIRays can be larger than GIRayBudget. A runaway above the GPU clamp (1<<22 per slice-budget unit, times the
    4-frame batch) is still a failure."""
    level = surfel_made
    e = entity(level, "5CE00021", "Transform,Mesh")
    level.ok(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION}"')
    entity(level, "5CE00022", "Transform,LightSun")
    env_scene, env = gi_environment(level, "5CE00023")
    level.ok(f"SetProperty -Scene {env_scene} -Id {env} -Component Environment -Path Environment/GI -After true")
    level.ok(f"SetProperty -Scene {env_scene} -Id {env} -Component Environment -Path Environment/GIRayBudget -After 4096")
    # (each number is one frame's: the meshes are picked in one frame and their rays counted in a later one, when the GPU has given them back - they
    # are looked for one after the other, not in the same reply, which passed or failed by luck)
    got = scene(level, lambda g: g.get("GIUpdated", 0) > 0, timeout=90)
    assert got.get("GIUpdated", 0) > 0, got
    got = scene(level, lambda g: g.get("GIMeshes", 0) >= 1 and g.get("GIRays", 0) > 0, timeout=90)
    assert got.get("GIMeshes", 0) >= 1, got
    assert 0 < got["GIRays"] <= (1 << 22) * 4, f"the GI's ray count ran away: {got}"


@pytest.mark.no_editor
def test_gi_survives_flying_far_and_back(surfel_made):
    """The camera goes far (the Police Station's GI drops to its parent surfels) and comes back: no surfel's light may go bad. A buried
    surfel's validity used to decay into denormals; the reads at the ray hits divided by them into inf, then NaN that spread through the
    bounces until the whole mesh drew black (seen flying around the Police Level)."""
    level = surfel_made
    e = entity(level, "5CE00041", "Transform,Mesh")
    level.ok(f'SetProperty -Scene {level.scene} -Id {e} -Component Mesh -Path Mesh/Geom -After "{POLICE_STATION}"')
    entity(level, "5CE00042", "Transform,LightSun")
    env_scene, env = gi_environment(level, "5CE00043")
    level.ok(f"SetProperty -Scene {env_scene} -Id {env} -Component Environment -Path Environment/GI -After true")
    scene(level, lambda g: g.get("GIMeshes", 0) >= 1, timeout=90)
    for distance, seconds in ((20, 15), (250, 8), (20, 8), (250, 6), (20, 6)):
        assert level.cmd(f"SetCamera -Target 0,0,0 -Distance {distance}") == "SetCamera: done"
        deadline = time.time() + seconds
        while time.time() < deadline:
            got = scene(level, lambda g: "GIBad" in g, timeout=5)
            assert got.get("GIBad", -1) == 0, f"surfels went bad at distance {distance}: {got}"
            time.sleep(0.5)
