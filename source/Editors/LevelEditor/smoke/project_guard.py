"""Leaves the test project (harness.PROJECT: SmokeTests.lionprj unless XLION_PROJECT says otherwise) exactly as the suite found it.

The suite drives a real editor against the developer's real test project. Tests never save, but Play does: it writes the
open level to disk first (the "V1" Stop restores from), entities the test made in memory included. That leaves ids in
Scene/*/entity_db that no scene lists any more, and rewrites scene files.

This plugin (loaded by pytest.ini) snapshots Descriptors/ and Project.config/ when the session starts and, when it ends:
  - deletes files that did not exist before and were written during the run (never anything older),
  - puts back the Scene/, Level/ and Texture/ files the run rewrote (a test that compiles a texture saves its descriptor; a prefab a test saves), byte for byte, from a backup taken at the start.
Work in progress the developer had before the run is therefore kept: it is restored to what it was, not to git's version.
A module of tests that make assets also removes them after each test (the fixture new_assets_removed, below): the session's sweep runs
only when the whole run ends, and a run cut short skips it.
"""
import os
import re
import shutil
import tempfile
import time
from pathlib import Path

import pytest

from harness import REPO, PROJECT, EditorCrashed

WATCHED = [PROJECT / "Descriptors", PROJECT / "Project.config"]
RESTORABLE = [PROJECT / "Descriptors" / "Scene", PROJECT / "Descriptors" / "Level", PROJECT / "Descriptors" / "Texture", PROJECT / "Descriptors" / "ScriptModule", PROJECT / "Descriptors" / "Game", PROJECT / "Descriptors" / "Prefab", PROJECT / "Descriptors" / "MaterialInstance", PROJECT / "Descriptors" / "GeomStatic", PROJECT / "Descriptors" / "GeomSkin", PROJECT / "Descriptors" / "Skeleton", PROJECT / "Descriptors" / "AnimPackage"
              , PROJECT / "Project.config" / "Script.config.txt", PROJECT / "Project.config" / "SystemOrder.config.txt"
              , PROJECT / "Project.config" / "Keymaps"]      # (Keymaps: SaveKeymapAs writes a keymap people share, and the editor writes it once more as it closes, after the test's own restore - 2026-12-31)   # what a saved level rewrites, and a resource editor's Compile; the material instances UpgradeProject writes in the new form; the Game's module list and which Game the project builds; the saved order of the systems

_state = {}


def _files(root: Path):
    for p in root.rglob("*"):
        if p.is_file():
            st = p.stat()
            yield p, (st.st_size, st.st_mtime_ns)


def wait_idle(editor, timeout=180, settle=3.0):
    """Nothing compiles or waits, and the queue's run is over (IsCompiling=false), for settle seconds in a row: a skin's package compiles before its
    skeleton is made, fails, and is retried when the run ends - in between the queue reads Compiling=0 Waiting=0 with IsCompiling=true
    (the package had no log yet, test_skin_import 2026-12-09)."""
    deadline, since = time.time() + timeout, None
    time.sleep(1)
    while time.time() < deadline:
        status = editor.cmd("CompileStatus")
        if "Compiling=0 Waiting=0" not in status or "IsCompiling=false" not in status:
            since = None
        elif time.time() - (since := since or time.time()) >= settle:
            return
        time.sleep(0.5)


@pytest.fixture
def new_assets_removed(request):
    """The assets a test makes (and every other file it adds to Descriptors/) are gone when the test ends, not only when the run ends (remove_new
    says why). A module of tests that make assets asks for it first - pytestmark = pytest.mark.usefixtures("new_assets_removed") - so it is torn
    down after the Level and the editors the test opened are closed. A file it cannot remove fails the test's teardown.
    (A fixture of this plugin, not of conftest.py: a change to conftest.py or harness.py selects every test file in impact.py.)"""
    editor = request.getfixturevalue("editor") if "editor" in request.fixturenames else None      # (a no_editor test has none)
    root = PROJECT / "Descriptors"
    before, started = set(root.rglob("*")), time.time_ns()
    yield
    left = remove_new(editor, before, started)
    assert not left, f"the test's files could not be removed: {[str(p) for p in left[:5]]}"


def remove_new(editor, before: set, started: int) -> list[Path]:
    """What one test added to Descriptors/ (paths not in `before`, written since `started`) removed when that test ends. A run cut short (a
    timeout kills the tree, a lease is taken back) never reaches pytest_sessionfinish, and every earlier test's prefabs and imported skins
    stayed in the checkout: 364 files of PfEd prefabs, SmokeSkinImport and SmokeVirtualCleanup in ws2, ws3 and ws8 (2026-12-10).
    The editor lets go of each new asset first, once its compiles are over (a compile still running writes the generated resources after
    the files are gone): DeleteAsset moves it to the trash and SaveAssets writes that, so nothing it holds in memory writes the files back.
    DeleteAsset leaves the files on disk (MoveToTrash is the only removal the library has; EmptyTrash would also delete what the project
    keeps in its trash), so the files go here, as the session's sweep would. Returns what could not be removed."""
    root = PROJECT / "Descriptors"
    new = lambda: [p for p in root.rglob("*") if p not in before and p.is_file() and p.stat().st_mtime_ns >= started]
    if editor is not None and editor.alive() and new():
        try:
            wait_idle(editor)
            lib, trashed = editor.libraries()[0][0], 0
            for info in sorted(p for p in new() if p.name.lower() == "info.txt" and p.parent.suffix == ".desc"):
                m = re.search(r'"Info/Details/GUID"\s*;full_guid\s+#([0-9A-F]+)\s+#([0-9A-F]+)', info.read_text(errors="replace"), re.I)
                if m:
                    reply = editor.cmd(f"DeleteAsset -Library {lib} -Asset {int(m[1], 16):016X}{int(m[2], 16):016X}", allow_disk=True)
                    trashed += 1
                    if reply:
                        print(f"\n[project_guard] DeleteAsset of {info.parent.name}: {reply}")
            if trashed:
                editor.cmd("SaveAssets", allow_disk=True)
                wait_idle(editor)
        except EditorCrashed:                       # the editor ended meanwhile (test_prefabs' known exit 0, flaky.txt): nothing holds the assets, the files still go
            pass
    for attempt in range(50):                       # a file the pipeline's watcher is reading may refuse for a moment
        left = []
        for p in new():
            try:
                p.unlink()
            except OSError:
                left.append(p)
        if not left:
            break
        time.sleep(0.2)
    for d in sorted((p for p in root.rglob("*") if p not in before and p.is_dir()), key=lambda p: len(p.parts), reverse=True):
        if not any(d.iterdir()):
            d.rmdir()
    return left


def pytest_sessionstart(session):
    snap, dirs = {}, set()
    for root in WATCHED:
        if root.exists():
            snap.update(dict(_files(root)))
            dirs.update(p for p in root.rglob("*") if p.is_dir())
    backup = Path(tempfile.mkdtemp(prefix="xlion_smoke_backup_"))
    for root in RESTORABLE:
        if root.is_dir():
            shutil.copytree(root, backup / root.relative_to(PROJECT), dirs_exist_ok=True)
        elif root.is_file():
            (backup / root.relative_to(PROJECT)).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(root, backup / root.relative_to(PROJECT))
    _state.update(snapshot=snap, dirs=dirs, backup=backup, started=time.time_ns())


def pytest_sessionfinish(session, exitstatus):
    if not _state:
        return
    snap, backup, started = _state["snapshot"], _state["backup"], _state["started"]
    removed, restored = [], []

    now = {}
    for root in WATCHED:
        if root.exists():
            now.update(dict(_files(root)))

    for path, (size, mtime) in now.items():
        if path not in snap:
            if mtime >= started:                     # written by this run: safe to remove
                path.unlink(missing_ok=True)
                removed.append(path)
        elif snap[path] != (size, mtime):
            src = backup / path.relative_to(PROJECT)
            if src.exists():
                shutil.copy2(src, path)
                restored.append(path)
            else:
                print(f"\n[project_guard] WARNING: the run changed {path}, which is outside what the guard can put back")

    # folders this run created and left empty
    for root in WATCHED:
        if root.exists():
            for d in sorted((p for p in root.rglob("*") if p.is_dir()), key=lambda p: len(p.parts), reverse=True):
                if d not in _state["dirs"] and not any(d.iterdir()):
                    d.rmdir()

    shutil.rmtree(backup, ignore_errors=True)
    if removed or restored:
        print(f"\n[project_guard] put {PROJECT.name} back: {len(restored)} file(s) restored, {len(removed)} file(s) the run created removed")
    _state.clear()
