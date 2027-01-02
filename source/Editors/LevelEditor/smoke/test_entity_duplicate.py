"""Copying an entity (DuplicateEntity, Level/Entity/Duplicate on Ctrl+D), and what a save writes after Undo and Redo.

What these tests hold:

  * a copy has the components and the values of the entity it was made from, under a new id; Undo takes it away, Redo brings it back;
  * a child comes with its parent: the copy's child is a new entity under the copy, the first child stays under the first parent;
  * an id that is in use is refused in words, and nothing changes;
  * the action a person reaches with Ctrl+D makes the copy and selects it, and one Undo takes both back;
  * what the files hold afterwards: an entity that was made, undone and made again (by CreateEntity, DuplicateEntity or InstantiatePrefab)
    is in the scene after a save and an open, and the scene saves again. Before 2026-12-31 a CreateEntity, Undo, Redo, Save listed the
    entity in the scene without writing its file, and after the next open the scene refused to save.
"""
import re

import pytest
from test_prefabs import _components, _instantiate, _make_prefab, _position_x, _reload, _set_position_x, level_files_restored      # noqa: F401

pytestmark = pytest.mark.usefixtures("new_assets_removed")


def _with_transform(level, parent: str | None = None) -> str:
    _, _, transform = level.find_with_component("Transform")
    entity = f"7E57{next(level._ids):04X}"
    level.ok(f"CreateEntity -Scene {level.scene} -Id {entity} -Folder 0" + (f" -Parent {parent}" if parent else ""))
    level.ok(f"AddComponent -Scene {level.scene} -Id {entity} -Component {transform}")
    return entity


def _free_id(level) -> str:
    return f"7E57{next(level._ids):04X}"


def _undo(level) -> None:
    assert level.cmd("Undo") == "Undone"


def _redo(level) -> None:
    assert level.cmd("Redo") == "Redone"


def _parent_handle(level, entity: str) -> str:
    """The runtime handle of the entity's parent, as DescribeEntity prints it ('' without a parent): equal for two children of one parent."""
    m = re.search(r"Parent/Parent = runtime-entity ([0-9A-F]+)", level.describe(entity))
    return m[1] if m else ""


def _duplicate(level, entity: str) -> str:
    copy = _free_id(level)
    level.ok(f"DuplicateEntity -Scene {level.scene} -Id {entity} -NewId {copy}")
    return copy


# ---- in the editor -------------------------------------------------------------------------------------------------------------------------------

def test_a_copy_has_the_components_and_values_and_undo_and_redo_work(level):
    first = _with_transform(level)
    _set_position_x(level, first, "3.5")
    before = set(level.entities())

    copy = _duplicate(level, first)
    assert set(level.entities()) == before | {copy}
    assert _components(level, copy) == _components(level, first)
    assert _position_x(level, copy) == 3.5

    _set_position_x(level, copy, "-2")                   # the copy is its own entity
    assert _position_x(level, first) == 3.5

    _undo(level); _undo(level)                   # the move, then the copy
    assert set(level.entities()) == before
    _redo(level)
    assert set(level.entities()) == before | {copy} and _position_x(level, copy) == 3.5


def test_a_child_comes_with_its_parent(level):
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    _set_position_x(level, child, "7")
    before = set(level.entities())
    was = _parent_handle(level, child)

    copy = _duplicate(level, parent)
    new = set(level.entities()) - before
    assert copy in new and len(new) == 2, new
    copy_child = (new - {copy}).pop()
    assert _position_x(level, copy_child) == 7
    first_parent = _parent_handle(level, child)
    assert _parent_handle(level, copy_child) not in ("", first_parent), "the copy's child hangs under the copy, not under the first parent"
    assert _parent_handle(level, copy) == "", "the copy of a root is a root"
    assert first_parent == was, "the first child stays where it was"

    _undo(level)
    assert set(level.entities()) == before


def test_a_child_alone_is_copied_under_the_same_parent(level):
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    copy = _duplicate(level, child)
    assert _parent_handle(level, copy) == _parent_handle(level, child) != ""
    _undo(level)
    assert copy not in level.entities() and child in level.entities()


def test_an_id_in_use_is_refused(level):
    first = _with_transform(level)
    other = _with_transform(level)
    before = set(level.entities())
    reply = level.cmd(f"DuplicateEntity -Scene {level.scene} -Id {first} -NewId {other}")
    assert "in use" in reply, reply
    assert set(level.entities()) == before


def test_the_action_copies_the_selected_entity_in_one_undo_step(level):
    first = _with_transform(level)
    level.ok(f"Select -Scene {level.scene} -Id {first}")
    before = set(level.entities())

    reply = level.ed.cmd("RunAction -Path Level/Entity/Duplicate")
    assert "did not run" not in reply and "not found" not in reply, reply
    new = set(level.entities()) - before
    assert len(new) == 1, new
    assert "Ctrl+D" in next(l for l in level.ed.cmd("ListActions").splitlines() if l.startswith("Level/Entity/Duplicate\t"))

    _undo(level)                                     # the copy and the selection moving onto it are one step
    assert set(level.entities()) == before


# ---- what the files hold -------------------------------------------------------------------------------------------------------------------------

def _saves_again(level) -> None:
    reply = level.cmd("Save", allow_disk=True)
    assert "rror" not in reply and "not saved" not in reply, reply


def test_made_undone_and_made_again_is_saved(level, level_files_restored):
    """CreateEntity, Undo, Redo, Save, open, Save again."""
    entity = level.new_entity()
    _undo(level); _redo(level)
    assert entity in level.entities()
    _reload(level)
    assert entity in level.entities(), "the entity was listed in the scene without a file"
    _saves_again(level)


def test_made_saved_and_undone_is_gone_from_the_files(level, level_files_restored):
    """The other side of the same marks: an Undo after a save takes the entity's file away at the next save."""
    entity = level.new_entity()
    _saves_again(level)
    _undo(level)
    _reload(level)
    assert entity not in level.entities()
    _saves_again(level)


def test_made_saved_undone_and_made_again_is_still_there(level, level_files_restored):
    entity = level.new_entity()
    _saves_again(level)
    _undo(level); _redo(level)
    _reload(level)
    assert entity in level.entities()
    _saves_again(level)


def test_deleted_saved_and_brought_back_by_undo_is_saved(level, level_files_restored):
    """DeleteEntity, Save (the file goes), Undo (the entity is back), Save, open: the entity is there and the scene saves again."""
    entity = _with_transform(level)
    _saves_again(level)
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {entity}")
    _saves_again(level)
    _undo(level)
    assert entity in level.entities()
    _reload(level)
    assert entity in level.entities(), "the entity came back by Undo after a save, and the next save did not write its file"
    _saves_again(level)


def test_a_copy_undone_and_made_again_is_saved(level, level_files_restored):
    parent = _with_transform(level)
    _with_transform(level, parent)
    before = set(level.entities())
    copy = _duplicate(level, parent)
    new = set(level.entities()) - before
    _undo(level); _redo(level)
    assert set(level.entities()) - before == new
    _reload(level)
    assert new <= set(level.entities()) and copy in new
    _saves_again(level)


def test_a_prefab_instance_undone_and_made_again_is_saved(level, level_files_restored):
    prefab = _make_prefab(level)
    entity = _instantiate(level, prefab)
    _undo(level); _redo(level)
    assert entity in level.entities()
    _reload(level)
    assert entity in level.entities(), "the instance was listed in the scene without a file"
    _saves_again(level)


def test_a_copy_of_a_prefab_instance_is_an_instance_too(level, level_files_restored):
    prefab = _make_prefab(level, with_child=True)
    entity = _instantiate(level, prefab)
    copy = _duplicate(level, entity)
    assert copy in level.entities()
    assert _components(level, copy) == _components(level, entity)
    _reload(level)
    assert copy in level.entities() and _components(level, copy) == _components(level, entity)
    _saves_again(level)


def test_deleted_and_brought_back_without_a_save_between_is_as_before(level, level_files_restored):
    """DeleteEntity, Undo, Save: the file is written again and holds what it held."""
    entity = _with_transform(level)
    _set_position_x(level, entity, "4.25")
    _saves_again(level)
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {entity}")
    _undo(level)
    _reload(level)
    assert entity in level.entities() and _position_x(level, entity) == 4.25
    _saves_again(level)


def test_a_value_changed_saved_and_undone_is_the_old_value_in_the_files(level, level_files_restored):
    """SetProperty, Save, Undo, Save, open: the files hold the value the Undo put back, not the one the first save wrote."""
    entity = _with_transform(level)
    _set_position_x(level, entity, "1.5")
    _saves_again(level)
    _set_position_x(level, entity, "9")
    _saves_again(level)
    _undo(level)
    assert _position_x(level, entity) == 1.5
    _reload(level)
    assert _position_x(level, entity) == 1.5, "the Undo after a save did not reach the files"
    _saves_again(level)


# ---- Copy and Paste: Ctrl+C remembers the selected entity, Ctrl+V makes the copy ------------------------------------------------------------------

def _action_line(level, path: str) -> str:
    return next(l for l in level.ed.cmd("ListActions").splitlines() if l.startswith(path + "\t"))


def test_copy_and_paste_are_on_their_usual_keys(level):
    assert "Ctrl+C" in _action_line(level, "Level/Entity/Copy") and "Ctrl+V" in _action_line(level, "Level/Entity/Paste")
    assert "No problems" in level.ed.cmd("ActionProblems"), "the Assets tab has Copy and Paste on the same keys: each is live in its own panel only"


def test_paste_makes_a_copy_with_children_each_time_and_undo_takes_one_back(level):
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    _set_position_x(level, child, "6")
    level.ok(f"Select -Scene {level.scene} -Id {parent}")
    before = set(level.entities())

    assert "did not run" not in level.ed.cmd("RunAction -Path Level/Entity/Copy")
    assert set(level.entities()) == before, "Copy changes nothing"
    assert "did not run" not in level.ed.cmd("RunAction -Path Level/Entity/Paste")
    first = set(level.entities()) - before
    assert len(first) == 2, first

    level.ok(f"Select -Scene {level.scene} -Id {child}")             # what is selected at Paste does not matter: Copy remembered the parent
    assert "did not run" not in level.ed.cmd("RunAction -Path Level/Entity/Paste")
    assert len(set(level.entities()) - before) == 4

    _undo(level)
    assert set(level.entities()) - before == first


# ---- the clip is a snapshot (CopyEntity, PasteEntity, Cut) ----------------------------------------------------------------------------------------

def _copy(level, entity: str) -> str:
    reply = level.cmd(f"CopyEntity -Scene {level.scene} -Id {entity}")
    m = re.search(r"clip (\d+)", reply)
    assert m, reply
    return m[1]


def _paste(level, clip: str) -> str:
    new = _free_id(level)
    level.ok(f"PasteEntity -Scene {level.scene} -Clip {clip} -NewId {new}")
    return new


def test_a_paste_is_the_entity_as_it_was_when_it_was_copied(level):
    entity = _with_transform(level)
    _set_position_x(level, entity, "4")
    before = set(level.entities())
    clip = _copy(level, entity)
    assert set(level.entities()) == before, "CopyEntity changes nothing in the scene"
    _set_position_x(level, entity, "9")                      # changed after the copy
    pasted = _paste(level, clip)
    assert _position_x(level, pasted) == 4.0 and _position_x(level, entity) == 9.0
    assert _components(level, pasted) == _components(level, entity)
    _undo(level)
    assert pasted not in level.entities()
    _redo(level)
    assert _position_x(level, pasted) == 4.0, "a Redo reads the clip again"


def test_a_paste_works_after_the_copied_entity_was_deleted(level):
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    _set_position_x(level, child, "6")
    clip = _copy(level, parent)
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {parent}")
    before = set(level.entities())
    pasted = _paste(level, clip)
    made = set(level.entities()) - before
    assert len(made) == 2 and pasted in made, made
    (pasted_child,) = made - {pasted}
    assert _position_x(level, pasted_child) == 6.0
    assert _parent_handle(level, pasted_child) != "", "the child hangs under the pasted parent"
    assert "no such clip" in level.cmd(f"PasteEntity -Scene {level.scene} -Clip 99999 -NewId {_free_id(level)}")


def test_a_child_copied_alone_goes_back_under_its_parent_and_stands_alone_when_the_parent_is_gone(level):
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    clip = _copy(level, child)
    beside = _paste(level, clip)
    assert _parent_handle(level, beside) == _parent_handle(level, child) != ""
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {parent}")
    alone = _paste(level, clip)
    assert alone in level.entities() and _parent_handle(level, alone) == ""


def test_cut_takes_the_entity_away_in_one_undo_step_and_paste_brings_a_copy(level):
    assert "Ctrl+X" in _action_line(level, "Level/Entity/Cut")
    parent = _with_transform(level)
    child = _with_transform(level, parent)
    _set_position_x(level, parent, "3")
    level.ok(f"Select -Scene {level.scene} -Id {parent}")
    before = set(level.entities())

    assert "did not run" not in level.ed.cmd("RunAction -Path Level/Entity/Cut")
    assert before - set(level.entities()) == {parent, child}
    _undo(level)
    assert set(level.entities()) == before, "one Undo brings the cut entity back"
    _redo(level)
    assert before - set(level.entities()) == {parent, child}

    assert "did not run" not in level.ed.cmd("RunAction -Path Level/Entity/Paste")
    made = set(level.entities()) - (before - {parent, child})
    assert len(made) == 2, made
    assert 3.0 in {_position_x(level, e) for e in made}


def test_a_pasted_entity_is_saved_and_read_back(level, level_files_restored):
    entity = _with_transform(level)
    _set_position_x(level, entity, "5")
    clip = _copy(level, entity)
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {entity}")
    pasted = _paste(level, clip)
    _undo(level); _redo(level)
    _saves_again(level)
    _reload(level)
    assert pasted in level.entities() and entity not in level.entities() and _position_x(level, pasted) == 5.0
    _saves_again(level)


def test_paste_after_the_copied_entity_is_gone_still_pastes(level):
    entity = _with_transform(level)
    level.ok(f"Select -Scene {level.scene} -Id {entity}")
    level.ed.cmd("RunAction -Path Level/Entity/Copy")
    level.ok(f"DeleteEntity -Scene {level.scene} -Id {entity}")
    before = set(level.entities())
    reply = level.ed.cmd("RunAction -Path Level/Entity/Paste")
    assert "did not run" not in reply, reply
    assert len(set(level.entities()) - before) == 1


def _second_level(level):
    """The Soccer Level opened BESIDE the test's Level (the level fixtures close what is open, so two of them cannot be used together)."""
    import itertools
    from conftest import SOCCER_LEVEL, Level
    ed = level.ed
    guid, name = next((g, n) for g, n in ed.levels() if g.lstrip("0").upper() == SOCCER_LEVEL.lstrip("0"))
    ed.cmd(f"OpenLevel -Level {guid} -Save 0", timeout=240)
    ed.wait_for("GetPlayState", r"Building=false", timeout=240)
    scenes = [(m[1], m[2].strip()) for l in ed.cmd(f"{name}\\ListScenes").splitlines() if (m := re.match(r"(\w{16})\s+(.*)", l))]
    assert scenes, f"{name} has no scene open"
    return Level(ed, guid, name, scenes, itertools.count(0x900))


def test_a_clip_is_pasted_into_another_level(level):
    """Copied in one Level, pasted into a Scene of another one that is open beside it: the entities and their values come, a child stays under its
    pasted parent, and the pasted root has no parent (what it pointed at outside itself is not in that Scene)."""
    outer = _with_transform(level)
    parent = _with_transform(level, outer)
    child = _with_transform(level, parent)
    _set_position_x(level, parent, "4")
    _set_position_x(level, child, "7")
    clip = _copy(level, parent)

    game_level = _second_level(level)
    assert game_level.scene != level.scene
    before = set(game_level.entities())
    new = f"7E57{next(game_level._ids):04X}"
    game_level.ok(f"PasteEntity -Scene {game_level.scene} -Clip {clip} -NewId {new}")
    made = set(game_level.entities()) - before
    assert len(made) == 2 and new in made, made
    (new_child,) = made - {new}
    assert _position_x(game_level, new) == 4.0 and _position_x(game_level, new_child) == 7.0
    assert _parent_handle(game_level, new) == "", "its parent was an entity of the other Level"
    assert _parent_handle(game_level, new_child) != ""
    assert parent in level.entities() and child in level.entities(), "the Level it was copied from is untouched"

    assert game_level.cmd("Undo") == "Undone"
    assert set(game_level.entities()) == before
    assert game_level.cmd("Redo") == "Redone"
    assert set(game_level.entities()) - before == made
    assert game_level.cmd("Undo") == "Undone"
    game_level.cmd("Close -Save 0")


def test_a_clip_outlives_the_level_it_was_copied_from(level):
    """Copied in one Level, that Level closed without a save, then pasted into the Level that stays: the clip is a snapshot of its own, so the
    entities come with their values though nothing of their first Level is open any more."""
    game_level = _second_level(level)
    parent = _with_transform(game_level)
    child = _with_transform(game_level, parent)
    _set_position_x(game_level, parent, "4")
    _set_position_x(game_level, child, "7")
    clip = _copy(game_level, parent)
    game_level.cmd("Close -Save 0")

    before = set(level.entities())
    new = f"7E57{next(level._ids):04X}"
    level.ok(f"PasteEntity -Scene {level.scene} -Clip {clip} -NewId {new}")
    made = set(level.entities()) - before
    assert len(made) == 2 and new in made, made
    (new_child,) = made - {new}
    assert _position_x(level, new) == 4.0 and _position_x(level, new_child) == 7.0
    assert _parent_handle(level, new) == "" and _parent_handle(level, new_child) != ""
    assert level.cmd("Undo") == "Undone"
    assert set(level.entities()) == before

