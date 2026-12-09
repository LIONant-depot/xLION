"""Compilation orders in the running editor (dependencies/xresource_pipeline_v2/source/editor/xresource_editor_compile_orders.h, library_mgr::RequestCompile /
CancelCompile): Compile makes an order at once (the editor does not wait for the file monitor), the order is the manager's - an editor closed and opened again
still sees it, Compile again gives the same order, Cancel takes a waiting order out of the queue - and an order is over when everything its compile made is.
The Arial font (its atlas is made by its compile) is the resource; the queue is paused so the order waits, and always resumed.
"""
import re
import time

import pytest

from harness import parse_compile_status, quote

FONT = "5549D8C8E92200013285CB58BB79E1AD"          # Arial, MTSDF (Descriptors/Font/01/00)


def _state(editor) -> str:
    return re.search(r"state: ([^\n]*)", editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd CompileStatus"))[1]


def _later(editor, state, deadline, seconds=60):
    """The deadline of a wait, put off while the font is queued behind compiles that run: on a cold workspace (compilers rebuilt) every
    resource compiles again, every worker can be busy for minutes and resources queue as what they depend on is made - the font waited past
    60 s in three lands (2026-12-08/09, B2); neither idle (the Bistro exterior geom alone takes 860 s) nor an empty queue (it fills again) is
    a moment to wait for. Queued while nothing else compiles is what the test catches."""
    if state.startswith("queued") and parse_compile_status(editor.cmd("CompileStatus")).get("Compiling", 0):
        return time.time() + seconds
    return deadline


def _wait(editor, done, seconds=60):
    deadline, cap = time.time() + seconds, time.time() + 1800
    while time.time() < min(deadline, cap):
        state = _state(editor)
        if done(state):
            return state
        deadline = _later(editor, state, deadline, seconds)
        time.sleep(0.05)
    pytest.fail(f"the state never became what the test waits for (last: {_state(editor)})")


@pytest.fixture
def font_editor(editor):
    lib = editor.libraries()[0][0]
    editor.ok(f"OpenResourceEditor -Asset {FONT} -Library {lib}", timeout=30)
    editor.cmd("CompilePause -State false")
    _wait(editor, lambda s: not s.startswith(("queued", "compiling")))        # whatever the startup scan left
    yield lib
    editor.cmd("CompilePause -State false")
    editor.cmd(f"CloseResourceEditor -Asset {FONT}")


def test_compile_makes_an_order_at_once_and_it_is_over_only_when_what_it_made_is(editor, font_editor):
    reply = editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd Compile")
    assert re.search(r"compile queued \(order \d+\)", reply), reply
    seen = []
    deadline, cap = time.time() + 60, time.time() + 1800
    while time.time() < min(deadline, cap):
        state = _state(editor)
        if not seen or seen[-1] != state:
            seen.append(state)
        if state.startswith(("success", "failed", "cancelled")):
            break
        deadline = _later(editor, state, deadline)
        time.sleep(0.01)
    assert seen[0].startswith(("queued", "compiling")), f"the editor knew of the compile when it was asked for: {seen}"
    assert seen[-1].startswith("success"), seen


def test_a_waiting_order_is_cancelled_out_of_the_queue_and_the_resource_compiles_again_after(editor, font_editor):
    editor.cmd("CompilePause -State true")
    editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd Compile")
    assert _state(editor).startswith("queued"), "paused: the order waits"
    # (the font by its guid among the waiting: on a cold workspace hundreds of other resources wait too - Waiting=270, 2026-12-09)
    assert f"guid={FONT[:16]}" in editor.cmd("CompileStatus"), "it is in the queue"

    assert "cancelling" in editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd CancelCompile")
    assert _state(editor).startswith("cancelled"), "the order ended as cancelled without a worker"
    assert f"guid={FONT[:16]}" not in editor.cmd("CompileStatus"), "it left the queue"
    assert "no compile is running" in editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd CancelCompile"), "a second cancel finds no order"

    editor.cmd("CompilePause -State false")
    editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd Compile")
    assert _wait(editor, lambda s: s.startswith(("success", "failed", "cancelled"))).startswith("success"), "the resource compiles after a cancel"


def test_the_order_is_the_managers_not_the_editors(editor, font_editor):
    """Close the editor and open another one on the same resource while the order waits: it still sees it (Cancel would be shown); Compile again is the same order."""
    editor.cmd("CompilePause -State true")
    first = re.search(r"order (\d+)", editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd Compile"))[1]
    editor.cmd(f"CloseResourceEditor -Asset {FONT}")
    editor.ok(f"OpenResourceEditor -Asset {FONT} -Library {font_editor}", timeout=30)
    assert _state(editor).startswith("queued"), "the new editor finds the order of its resource"

    again = re.search(r"order (\d+)", editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd Compile"))[1]
    assert again == first, "Compile while an order is open gives that order"

    editor.cmd(f"ResourceEditorCommand -Asset {FONT} -Cmd CancelCompile")        # the new editor cancels what the old one asked for
    assert _state(editor).startswith("cancelled")
