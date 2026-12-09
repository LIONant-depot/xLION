"""The asset reference of the inspectors: one widget (xresource_editor::RenderAssetReference) for every property that names a source file of the project (the file of a texture, the mesh of a
geometry...) - the name of the file over three actions: open it the way the Assets tab does, find it in the Assets tab, and clear it; a file dragged out of the Assets tab sets it.

"Find" is the LocateAsset command here (the button does the same): the Assets tab of the drawer shows the file - its folder is the current one, what would hide it (the search) is cleared, it is the
selection - and the drawer is open on that tab. GetBrowserState says where the tab is (AssetsFolder, AssetsSelected).
"""
import contextlib
import re
import time

import pytest

from harness import PROJECT

ASSETS_TAB = "1"


def state(editor) -> dict:
    reply = editor.cmd("GetBrowserState")
    assert reply.startswith("GetBrowserState: ok"), reply
    return {key: value for key, value in re.findall(r"^(\w+)=(.*)$", reply, re.M)}


@pytest.mark.needs_window
def test_finding_a_file_shows_it_in_the_assets_tab_and_opens_the_drawer_on_it(editor):
    editor.cmd("SetBrowserSearch -Text this_matches_no_file_at_all")
    assert editor.cmd("LocateAsset -Path Assets/SheKnewMe.tga") == "LocateAsset: ok"
    with contextlib.suppress(TimeoutError):                          # the drawer takes the tab it is asked for when it next draws
        editor.wait_for("GetBrowserState", rf"(?m)^DrawerTab={ASSETS_TAB}$", timeout=5)
    now = state(editor)
    assert now["Drawer"] == "open" and now["DrawerTab"] == ASSETS_TAB, "the drawer is open on the Assets tab"
    assert now["Search"] == "", "the search that hid the file is cleared"
    assert now["AssetsSelected"] == "SheKnewMe.tga", "and it is the selection"
    assert now["AssetsFolder"] == "", "its folder (the root of the Assets) is the current one"


@pytest.mark.needs_window          # the Assets tab only exists in an editor that renders (a headless one has no tabs to reveal the file in)
def test_finding_a_file_in_a_folder_makes_that_folder_the_current_one(editor):
    assert editor.cmd("LocateAsset -Path Assets\\PuppyDog\\textures\\White-4096x4096.png") == "LocateAsset: ok"
    now = state(editor)
    assert now["AssetsFolder"].replace("/", "\\") == "PuppyDog\\textures"          # the editor says it with the separator of its system
    assert now["AssetsSelected"] == "White-4096x4096.png"


def test_finding_a_file_that_is_not_there_is_refused(editor):
    assert "no open library has that file" in editor.cmd("LocateAsset -Path Assets/not_a_file_of_this_project.png")
    assert "required option" in editor.cmd("LocateAsset")


# ---- the menu of a file in the Assets tab: "Find Resource" and "Open Resource" list the resources that point at it ------------------------------------------------------------------------

def dependents(editor, path: str) -> list[tuple[str, str]]:
    reply = editor.cmd(f"ListAssetDependents -Path {path}")
    assert reply.startswith("ListAssetDependents: "), reply
    lines = reply.splitlines()
    assert int(lines[0].split(": ")[1]) == len(lines) - 1, "the count is the number of lines"
    return [(m[1], m[2]) for l in lines[1:] if (m := re.match(r"([0-9A-F]{32})  (.*)", l))]


@pytest.mark.needs_window
def test_a_file_that_resources_point_at_lists_them(editor):
    """The items of the menu act on these: Find Resource is LocateResource of each one, Open Resource is its editor."""
    found = dependents(editor, "Assets/SheKnewMe.tga")
    assert found, "SheKnewMe.tga is the source of a texture of the example project"
    for guid, path in found:
        assert path, "each one has its full path in the resource browser"
        assert editor.cmd(f"LocateResource -Asset {guid}") == "LocateResource: ok", "finding a resource of the menu shows it in the resource browser"
        assert state(editor)["DrawerTab"] == "0", "and the drawer is open on the Resources tab"


def test_a_file_that_no_resource_points_at_lists_nothing(editor):
    assert editor.cmd("ListAssetDependents -Path Assets/meadow_2_4k---cube.dds").splitlines()[0] == "ListAssetDependents: 0"


def test_the_dependents_of_a_file_that_is_not_there_are_refused(editor):
    assert "no open library has that file" in editor.cmd("ListAssetDependents -Path Assets/not_a_file_of_this_project.png")
    assert "required option" in editor.cmd("ListAssetDependents")


def made_from(editor, type_name: str, source: str) -> tuple[str, str] | None:
    """(guid, name) of a resource of type_name whose descriptor imports source - not the first of its type (find_asset): in SmokeTests the first
    Skeleton is CMUSkeleton, made from another file (red on main since 2026-12-04)."""
    want, lib, queue = '"' + source.replace("/", "\\\\") + '"', editor.libraries()[0][0], [None]
    while queue:
        for guid, typ, name in editor.list_assets(lib, queue.pop(0)):
            if typ == "Folder" and name != "Trash":
                queue.append(guid)
            elif typ == type_name:
                v = int(guid[:16], 16)
                d = PROJECT / "Descriptors" / type_name / f"{v & 0xFF:02X}" / f"{(v >> 8) & 0xFF:02X}" / f"{v:X}.desc" / "Descriptor.txt"
                if d.is_file() and want in d.read_text(errors="replace"):
                    return guid, name
    return None


def test_the_skeleton_the_skin_and_the_animations_of_a_file_are_its_dependents(editor):
    """The compilers of a skeleton, a skin and an animation package register their source file as a dependency (the way the texture and the static geometry always did): the file counts them
    and lists them in the Assets tab. A resource compiled before that has no dependency file until it is compiled again, so each one is compiled here."""
    source = "Assets/WalkingSkin/Walking.fbx"
    for type_name in ("Skeleton", "GeomSkin", "AnimPackage"):
        hit = made_from(editor, type_name, source)
        assert hit, f"the example project has a {type_name} made from {source}"
        guid, name = hit
        editor.cmd(f"OpenResourceEditor -Asset {guid}")
        assert editor.cmd(f"{name}\\Compile", allow_disk=True).startswith("Compile: saved, compile queued")      # then " (order N)": test_compile_orders_live.py
        deadline = time.monotonic() + 120
        while guid not in [g for g, _ in dependents(editor, source)]:
            assert time.monotonic() < deadline, f"the {type_name} {name} never became a dependent of {source}"
            time.sleep(0.5)
        editor.cmd(f"CloseResourceEditor -Asset {guid}")
