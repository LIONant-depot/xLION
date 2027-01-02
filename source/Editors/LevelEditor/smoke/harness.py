"""LevelEditor smoke-test harness: launches the editor, talks to its Command Console pipe, detects crashes.

The editor exposes one named pipe (byte mode, one request per connection): write "<command>\\n", read the
response until the server disconnects. Commands are dispatched on the editor's main thread, one per frame.

Command grammar (xeditor::host::dispatch):
    <Command> ...                   workspace command      (OpenLevel, Play, Stop, Save, ListLevels, ...)
    <Session name>\\<Command> ...    command on a session   (Main Level\\CreateEntity ...)
    help | list                     command names / open sessions
Edit commands return an EMPTY string on success and an error text on failure; query commands return text.
"""
from __future__ import annotations

import os
import ctypes
import json
import re
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import zlib
if os.name == "nt":
    from ctypes import wintypes
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

# Windows: a named pipe. Linux: an AF_UNIX stream socket (one request per connection, same framing), at $XEDITOR_PIPE or the default
# path the editor uses. Set XEDITOR_PIPE (to a path of your own) to run more than one editor on a machine, e.g. parallel CI jobs.
# On Windows the tests' own default is a pipe a workspace (this xLION folder: its parent's name and a number made of its path), not the one an editor
# started by hand listens on: two workspaces on one machine shared that one, and one's tests ended the other's (110 errors, 2026-12-31).
PERSONS_PIPE = r"\\.\pipe\xEditor_Console" if os.name == "nt" else "/tmp/xEditor_Console.sock"
_ROOT = Path(__file__).resolve().parents[4]
PIPE = os.environ.get("XEDITOR_PIPE") or (rf"\\.\pipe\xEditor_Console_tests_{re.sub(r'[^A-Za-z0-9]', '_', _ROOT.parent.name)}_{zlib.crc32(str(_ROOT).lower().encode()):08x}" if os.name == "nt" else PERSONS_PIPE)
os.environ["XEDITOR_PIPE"] = PIPE       # (what the tests start - editors, xeditorcli - takes it from here)
SMOKE_DIR = Path(__file__).resolve().parent
GOLDEN_DIR = SMOKE_DIR / "golden"
REPO = SMOKE_DIR.parents[3]
# The project the suite tests (E26, R247): XLION_PROJECT (the editor opens it too: LevelEditor_AppInit.h), else SmokeTests.lionprj next to
# the repository (<repo>/../SmokeTests.lionprj). Never example.lionprj by default: that is the public example for users, the tests live in
# SmokeTests. A suite run without either stops at import with the reason, instead of testing (and dirtying) the wrong project.
def _test_project() -> Path:
    asked = os.environ.get("XLION_PROJECT")
    if asked:
        return Path(asked)
    sibling = REPO.parent / "SmokeTests.lionprj"
    if not sibling.is_dir():
        raise RuntimeError(f"no test project: XLION_PROJECT is not set and {sibling} does not exist. Clone SmokeTests.lionprj there "
                           f"(from the private server) or set XLION_PROJECT to its folder.")
    os.environ["XLION_PROJECT"] = str(sibling)      # so every editor the suite starts (it inherits the environment) opens the same project
    return sibling


PROJECT = _test_project()
# Debug on purpose: asserts (CRT assert, IM_ASSERT, xproperty/xecs asserts) only exist there. Pass --exe for another build.
DEFAULT_EXE = (REPO / "Build" / "xLION.vs2022" / "Debug" / "xLION.exe") if os.name == "nt" else (REPO / "Build" / "xLION.linux" / "xLION_Headless")


def cxx_compiler() -> str:
    """The C++ compiler for the standalone programs the tests build on Linux: the one the editor's own build was configured with (the CI box has only clang++-20, no plain clang++), else one on the PATH."""
    try:
        for line in (DEFAULT_EXE.parent / "CMakeCache.txt").read_text(errors="replace").splitlines():
            if line.startswith("CMAKE_CXX_COMPILER:"):
                return line.split("=", 1)[1].strip()
    except OSError:
        pass
    for name in ("clang++", "clang++-20", "clang++-19", "clang++-18", "g++"):
        if shutil.which(name):
            return name
    return "clang++"


def compiler_exe(plugin: str) -> Path:
    """The resource compiler of plugins/<plugin>.plugin (xgame, xscript_module, ...): where the Windows build puts it, or the Linux one (ninja xlion_compilers)."""
    folder = REPO / "plugins" / f"{plugin}.plugin"
    if os.name == "nt":
        return folder / "build" / f"{plugin}_compiler.vs2022" / "Release" / f"{plugin}_compiler.exe"
    return folder / "Build" / f"{plugin}_compiler.linux" / "Release" / f"{plugin}_compiler"


def sibling(name: str) -> Path:
    """The executable next to the editor under test (xLION_Headless, xeditorcli): the Windows name has .exe, and conftest.py points DEFAULT_EXE at --exe."""
    return DEFAULT_EXE.with_name(name + (".exe" if os.name == "nt" else ""))


if os.name == "nt":
    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _k32.CreateFileW.restype = wintypes.HANDLE
    _k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    _k32.WriteFile.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
    _k32.ReadFile.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
    _k32.CancelIoEx.argtypes = [wintypes.HANDLE, wintypes.LPVOID]
    _k32.CloseHandle.argtypes = [wintypes.HANDLE]
    _k32.OpenProcess.restype = wintypes.HANDLE
    _INVALID_HANDLE = wintypes.HANDLE(-1).value
    _GENERIC_RW = 0xC0000000
    _OPEN_EXISTING = 3
    _EOF_ERRORS = (109, 233)      # ERROR_BROKEN_PIPE / ERROR_PIPE_NOT_CONNECTED: the server hung up after its reply


# Commands that write the developer's own project data. The suite runs against the real test project, so a
# test must opt in (allow_disk=True) instead of touching disk by accident.
DISK_WRITERS = frozenset({
    "Save", "SaveAssets", "SaveAll", "CreateAsset", "CreateLibrary", "RenameAsset", "MoveAsset", "DeleteAsset", "RestoreAsset",
    "RenameAssetFile", "MoveAssetFile", "DeleteAssetFileToTrash", "RestoreAssetFileFromTrash", "CopyAssetFile",
    "AddProjectModuleReference", "RemoveProjectModuleReference", "RegenerateProjectModuleSources", "SetLevelGame",
    "AddScriptSourceFile", "RemoveScriptSourceFile", "SetScriptSourceFileContent", "RenameScriptSourceFile", "RescanScriptModule",
    "SourceControlCommit", "SourceControlPull", "SourceControlPush", "SourceControlRevert", "SourceControlStage",
    "SourceControlLock", "SourceControlUnlock",
    "MakePrefab", "MakePrefabVariant", "ApplyOverrides", "UpgradeProject", "SetPrefabGame",
    "AddSceneDependency", "RemoveSceneDependency",
    "BindKey", "ResetKey",                       # write Project.config/Keymaps/<user>.keymap.txt
})
# Play (and Step from Stopped) saves the open level to disk first, so it is only safe on a clean document,
# where that save rewrites identical content.
SAVES_ON_START = frozenset({"Play", "Step"})


# What the Vulkan validation layers' complaints look like in the editor's stdout, and the one function that reads them from text: the way the harness has always found them. The editor
# also records each as a problem of the Logs (Editor.vulkan_problems); the report compares the two until the Logs are trusted alone.
VK_ERROR_RE   = re.compile(r"ERROR VK\d \([A-Z_]+\):\s*\n?([^\n]{0,200})")
VK_WARNING_RE = re.compile(r"WARNING VK\d \([A-Z_]+\):\s*\n?([^\n]{0,200})")


def vulkan_messages_from_text(text: str) -> tuple[dict, dict]:
    """({error message: count}, {warning message: count}) found in an editor's stdout."""
    errors, warnings = {}, {}
    for m in VK_ERROR_RE.finditer(text):
        errors[m[1].strip()] = errors.get(m[1].strip(), 0) + 1
    for m in VK_WARNING_RE.finditer(text):
        warnings[m[1].strip()] = warnings.get(m[1].strip(), 0) + 1
    return errors, warnings



def _allow_ptrace_by_parent() -> None:
    """In the editor's process before its exec: with kernel.yama.ptrace_scope 1 only an ancestor may attach, and gdb is the harness's child, not the
    editor's ancestor; PR_SET_PTRACER names the harness, whose children may then attach (the hang dump). Best effort: nothing else depends on it."""
    try:
        ctypes.CDLL(None).prctl(0x59616D61, os.getppid(), 0, 0, 0)
    except Exception:
        pass


class EditorCrashed(RuntimeError):
    pass


# ---------------------------------------------------------------------- what is compiling (timings are only valid when nothing is)
def compiler_processes() -> list[dict]:
    """Every resource compiler running on this machine, whoever started it (a harness editor, a person's editor): its process id, its parent's,
    its executable and the descriptor it compiles. System-wide and read-only - it never talks to another editor."""
    if os.name == "nt":
        ps = ("Get-CimInstance Win32_Process | Where-Object { $_.Name -like '*_compiler*' } | "
              "ForEach-Object { '{0}|{1}|{2}|{3}' -f $_.ProcessId, $_.ParentProcessId, $_.Name, $_.CommandLine }")
        out = subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True).stdout
    else:
        out = subprocess.run(["ps", "-eo", "pid=,ppid=,comm=,args="], capture_output=True, text=True).stdout
        out = "\n".join(f"{p[0]}|{p[1]}|{p[2]}|{p[3] if len(p) > 3 else ''}" for l in out.splitlines() if "_compiler" in l and (p := l.split(None, 3)))
    procs = []
    for line in out.splitlines():
        parts = line.strip().split("|", 3)
        if len(parts) < 4 or not parts[0].isdigit():
            continue
        m = re.search(r'-DESCRIPTOR\s+"?([^"]+?)"?(\s+-|$)', parts[3])
        procs.append({"pid": int(parts[0]), "parent": int(parts[1]), "exe": parts[2], "descriptor": m[1] if m else "", "cmd": parts[3]})
    return procs


def parse_compile_status(text: str) -> dict:
    """CompileStatus's reply: Compiling, Waiting, Failed (ints) and the waiting resources' names."""
    out = {k: int(m[1]) for k in ("Compiling", "Waiting", "Failed") if (m := re.search(rf"\b{k}=(\d+)", text))}
    out["waiting_names"] = re.findall(r"\[L\d+:([^\]]*?) guid=", text)
    return out


def compile_snapshot(editor: "Editor | None" = None) -> dict:
    """What is compiling now: the compiler processes on this machine and (given an editor of ours) its queue. idle: nothing anywhere."""
    snap = {"processes": compiler_processes()}
    if editor is not None:
        try:
            snap["editor"] = parse_compile_status(editor.cmd("CompileStatus", timeout=30))
        except Exception as e:                          # (a timing run records it; it never fails because of it)
            snap["editor"] = {"error": str(e)}
    e = snap.get("editor", {})
    snap["idle"] = not snap["processes"] and e.get("Compiling", 0) == 0 and e.get("Waiting", 0) == 0
    # the compilers of THIS editor's project only (XLION_PROJECT): another workspace's compiles say nothing about this editor (a land's editor
    # waited 30 min on other workspaces' compilers with its own queue empty, 2026-11-20)
    proj = os.environ.get("XLION_PROJECT", "").replace("\\", "/").rstrip("/").lower()
    snap["own"] = [p for p in snap["processes"] if not proj or proj in p.get("cmd", "").replace("\\", "/").lower()]
    snap["idle_own"] = not snap["own"] and e.get("Compiling", 0) == 0 and e.get("Waiting", 0) == 0
    return snap


class CommandError(AssertionError):
    """An edit command answered with an error text instead of an empty success reply."""


def quote(text: str) -> str:
    """A value as the editor's command line wants it: in quotes, a quote as \\" and the backslashes in front of one doubled (the Windows command line rules)."""
    out, backslashes = ['"'], 0
    for ch in text:
        if ch == "\\":
            backslashes += 1
        elif ch == '"':
            out.append("\\" * (2 * backslashes + 1) + '"'); backslashes = 0
        else:
            out.append("\\" * backslashes + ch); backslashes = 0
    out.append("\\" * (2 * backslashes) + '"')
    return "".join(out)


@dataclass
class Session:
    name: str
    type_guid: str
    guid: str
    dirty: bool

    def __str__(self) -> str:
        return self.name


class Editor:
    def __init__(self, exe: Path = DEFAULT_EXE, *, log_dir: Optional[Path] = None, min_gap: float = 0.05, extra_env: Optional[dict] = None, args: Optional[list] = None) -> None:
        self.extra_env = dict(extra_env or {})
        self.args = [str(x) for x in (args or [])]        # the command line of the editor (a project folder, ...)
        self.exe = Path(exe)
        self.log_dir = Path(log_dir) if log_dir else SMOKE_DIR / ".logs"
        self.min_gap = min_gap
        self.proc: Optional[subprocess.Popen] = None
        self.launches = 0
        self._last_cmd_at = 0.0

    # ------------------------------------------------------------------ process
    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def exit_code(self) -> Optional[int]:
        return None if self.proc is None else self.proc.poll()


    def _dump_hang_stacks(self) -> None:
        """Linux: every thread's stack of a wedged editor, before it is killed, next to its log (editor_N.hang.txt, in smoke_logs.tgz). Never in the way of the kill."""
        if os.name == "nt" or os.environ.get("XLION_TEST_GDB"):
            return
        out = self.log_dir / f"editor_{self.launches}.hang.txt"
        if not shutil.which("gdb"):
            out.write_text("no gdb: no stacks of the hang\n")
            return
        try:
            run = subprocess.run(["gdb", "-q", "-batch", "-p", str(self.proc.pid), "-ex", "thread apply all bt"], capture_output=True, text=True, timeout=90)
            out.write_text(run.stdout + run.stderr)
        except (OSError, subprocess.SubprocessError) as e:
            out.write_text(f"gdb could not dump the stacks: {e}\n")
    @staticmethod
    def _persons_editor_here() -> int | None:
        """The pid of the editor that listens on the default pipe when it is this workspace's (its exe is under this xLION folder): the tests and it
        would work in the same project. Another workspace's editor is nobody's business here."""
        if os.name != "nt" or PIPE == PERSONS_PIPE:
            return None
        h = _k32.CreateFileW(PERSONS_PIPE, _GENERIC_RW, 0, None, _OPEN_EXISTING, 0, None)
        if h == _INVALID_HANDLE:
            return None
        pid = wintypes.DWORD()
        try:
            if not _k32.GetNamedPipeServerProcessId(wintypes.HANDLE(h), ctypes.byref(pid)):
                return None
        finally:
            _k32.CloseHandle(h)
        p = _k32.OpenProcess(0x1000, False, pid)        # PROCESS_QUERY_LIMITED_INFORMATION
        if not p:
            return None
        name, size = ctypes.create_unicode_buffer(1024), wintypes.DWORD(1024)
        ok = _k32.QueryFullProcessImageNameW(wintypes.HANDLE(p), 0, name, ctypes.byref(size))
        _k32.CloseHandle(wintypes.HANDLE(p))
        return pid.value if ok and Path(name.value).resolve().is_relative_to(_ROOT) else None

    def start(self, ready_timeout: float = 120.0) -> None:
        if not self.exe.is_file():
            raise FileNotFoundError(f"editor exe not found: {self.exe} (build xLION or pass --exe)")
        # A new launch, a new idle watch: the trip of the editor the watch killed stays with that editor (it raised EditorCrashed from the probe
        # below, so one hung command failed every later test in setup - test_script_module_compiler, test_visual_studio: logs/land/flaky.txt, B2)
        self._idle = None
        # The pipe admits one server. If something already answers on it, it is somebody's editor (maybe a person's, with unsaved work):
        # the tests must not drive it by accident. Close it, or run the suite when no editor is open.
        try:
            self._roundtrip("help", timeout=1.0)
        except (OSError, TimeoutError):
            pass
        else:
            raise RuntimeError("an editor is already running and owns the command pipe; close it before running the smoke tests (refusing to drive it)")
        if (theirs := self._persons_editor_here()) is not None:
            raise RuntimeError(f"an editor of this workspace is already running (pid {theirs}), started by hand: the tests write files of the project it has open; close it before running the smoke tests (it owns the command pipe {PERSONS_PIPE})")
        self.log_dir.mkdir(exist_ok=True)
        # The editor's own trace (LevelEditor.trace.log, with the crash handler's stack when it ran) is truncated by every launch: keep the one of
        # the launch that is ending, so an editor that died (and is being restarted) leaves its evidence behind.
        trace = self.exe.parent / "LevelEditor.trace.log"
        if self.launches and trace.is_file():
            try:
                shutil.copy2(trace, self.log_dir / f"trace_{self.launches}.log")
            except OSError:
                pass
        self.launches += 1
        log = open(self.log_dir / f"editor_{self.launches}.log", "wb")
        argv = [str(self.exe), *self.args]
        if os.name != "nt" and os.environ.get("XLION_TEST_GDB") and shutil.which("gdb"):
            # Linux: run the editor under gdb so a crash leaves its backtrace in the editor log (there is no crash handler writing LevelEditor.trace.log)
            argv = ["gdb", "-q", "-batch", "-ex", "handle SIGPIPE nostop noprint", "-ex", "run", "-ex", "bt 30", "--args", *argv]
        self._idle = None                    # (a new launch gets a new watchdog)
        self.proc = subprocess.Popen(argv, cwd=str(self.exe.parent), stdout=log, stderr=subprocess.STDOUT, preexec_fn=None if os.name == "nt" else _allow_ptrace_by_parent,
                                     env={**os.environ, "XEDITOR_NO_ASSERT_DIALOG": "1", "XEDITOR_VIRTUAL_INPUT": "1", "XEDITOR_NO_START_LEVEL": "1", "XLION_STAND_INS": os.environ.get("XLION_STAND_INS", "0"), "XLOG_USER_DIR": str(SMOKE_DIR / ".logs" / "user"), "XLOG_LOGS_DIR": str(SMOKE_DIR / ".logs" / "sessions"), **self.extra_env})   # an assert is logged + ends the editor, never a dialog nobody clicks
        self._record()
        try:
            deadline = time.monotonic() + ready_timeout
            while time.monotonic() < deadline:
                if not self.alive():
                    raise EditorCrashed(f"editor exited during startup (exit {self.describe_exit()}){self.crash_summary()}")
                try:
                    self._roundtrip("help", timeout=5.0)
                    self._watch_idle()
                    return
                except (OSError, TimeoutError):
                    time.sleep(0.5)
            raise TimeoutError(f"editor pipe not ready after {ready_timeout}s")
        except BaseException:
            self.stop()                     # never leave a half-started editor holding the pipe
            raise

    def _record(self, running: bool = True) -> None:
        """XEDITOR_RECORD=<file>: says there which windowed editor the tests have running, so that others on the machine do not take it for a person's."""
        if not (file := os.environ.get("XEDITOR_RECORD")) or self.exe.stem != "xLION" or self.proc is None:
            return
        try:
            if running:
                Path(file).write_text(json.dumps({"pid": self.proc.pid, "pipe": PIPE, "exe": str(self.exe), "log": str(self.log_dir / f"editor_{self.launches}.log"), "since": time.time()}))
            elif json.loads(Path(file).read_text())["pid"] == self.proc.pid:
                Path(file).unlink()
        except (OSError, ValueError, KeyError):
            pass

    def stop(self, graceful: bool = True) -> None:
        """Ends the editor: it is asked to exit first (so its Logs end the launch cleanly, the way a person closing it does) and is killed if it has not gone in a few seconds."""
        if self.alive() and graceful:
            try:
                self.cmd("Exit", timeout=5.0)
            except Exception:
                pass
            try:
                self.proc.wait(timeout=8)
            except Exception:
                pass
        if self.dying():                    # it crashed on the way out: the core is being written (WSL's crash capture takes longer than a kill's wait); wait it out
            self.wait_dead()
        killed = self.alive()
        if killed:
            self.proc.kill()
            self.wait_dead(timeout=60)      # a kill that lands while the core is written is only seen when the dump ends
        if not self.alive():
            self._record(running=False)
        if graceful and not killed and self.proc is not None and self.proc.returncode is not None and self.proc.returncode < 0:      # (proc None: start() refused before launching)
            sig = signal.Signals(-self.proc.returncode).name
            print(f"[harness] the editor died of {sig} while exiting (launch {self.launches}): see LevelEditor.problems.log / {self.log_dir}", file=sys.stderr)

    def ensure_running(self) -> None:
        if not self.alive():
            self.start()

    def log_text(self) -> str:
        """Everything the editor process has printed so far (its stdout is redirected to this run's log file)."""
        return (self.log_dir / f"editor_{self.launches}.log").read_text(errors="replace")

    def log_samples(self, marker: str, n: int, timeout: float = 600.0) -> list[str]:
        """The next n lines with marker the editor prints (after the ones already printed): the periodic timing lines (XLION_FRAME_TIMES,
        XLION_GPU_TIMES) as samples. Fewer when it times out."""
        seen = sum(1 for l in self.log_text().splitlines() if marker in l)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            lines = [l for l in self.log_text().splitlines() if marker in l]
            if len(lines) >= seen + n:
                return lines[seen:seen + n]
            time.sleep(0.5)
        return [l for l in self.log_text().splitlines() if marker in l][seen:]

    def describe_exit(self) -> str:
        code = self.exit_code()
        if code is None:
            return "running"
        if os.name != "nt" and code < 0:                    # POSIX: killed by a signal (Popen's -N), not an exit code
            try:
                return f"signal {signal.Signals(-code).name}"
            except ValueError:
                return f"signal {-code}"
        return f"{code & 0xFFFFFFFF:#010x}"

    def dying(self) -> bool:
        """Linux: the editor already took its fatal signal and the kernel is writing its core (WSL's core_pattern pipes it to /wsl-capture-crash, which takes
        longer than a command's timeout): alive to poll(), answering nothing - a crash, not a hang."""
        if os.name == "nt" or not self.alive():
            return False
        try:
            status = Path(f"/proc/{self.proc.pid}/status").read_text()
        except OSError:
            return False
        return bool(re.search(r"^CoreDumping:\s*1", status, re.M) or re.search(r"^State:\s*[ZX]", status, re.M))

    def wait_dead(self, timeout: float = 180.0) -> None:
        """Waits out a dying editor (dying()) so its exit says the signal; killed if the core takes longer than that."""
        try:
            self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=10)

    def crash_summary(self, frames: int = 8) -> str:
        """What the editor itself wrote about how it died (its LevelEditor.trace.log: the assert or exception and the frames of the editor's own code), so a failure says it without a trip to the log."""
        trace = self.exe.parent / "LevelEditor.trace.log"
        try:
            lines = trace.read_text(errors="replace").splitlines()
        except OSError:
            return ""
        starts = [i for i, l in enumerate(lines) if l.startswith(("CRT report", "SEH exception"))]
        if not starts:
            return ""
        block = lines[starts[-1]:]
        head = block[0][:240]
        mine = [l.split(" ", 2)[2][:200] for l in block[1:] if l.startswith(("CRT stack", "SEH stack")) and re.search(r"(xecs::|xlevel::|xscene::|xlioncore::|level_editor::|xeditor::)", l) and "CrtReportHook" not in l]
        if not mine:                                                          # no frame of the editor's own code: the first frames as they are
            mine = [l.split(" ", 2)[2][:200] for l in block[1:] if l.startswith(("CRT stack", "SEH stack")) and "CrtReportHook" not in l]
        return "\n  " + "\n  ".join([head] + mine[:frames])

    # ------------------------------------------------------------------ pipe
    def _roundtrip_unix(self, line: str, timeout: float) -> str:
        """The Linux transport: connect to the editor's socket, write "<command>\\n", read until the server closes (same as the pipe)."""
        deadline = time.monotonic() + timeout
        while True:
            sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                sock.settimeout(max(0.1, deadline - time.monotonic()))
                sock.connect(PIPE)
                break
            except OSError as e:
                sock.close()
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"pipe not available for {line!r}: {e}")
                time.sleep(0.05)
        try:
            sock.sendall(line.encode() + b"\n")
            chunks = []
            while True:
                sock.settimeout(max(0.1, deadline - time.monotonic()))
                try:
                    data = sock.recv(4096)
                except socket.timeout:
                    raise TimeoutError(f"no complete reply to {line!r} within {timeout}s")
                if not data:
                    break
                chunks.append(data)
            return b"".join(chunks).decode(errors="replace")
        finally:
            sock.close()

    # ------------------------------------------------------------------ idle watchdog
    # An editor this harness started that neither writes to its log nor gets a real command for IDLE_S seconds (status polls do not count)
    # is stopped: a test editor left waiting on nothing holds the machine's one editor slot (2026-11-20: a test editor sat 25 min with an
    # empty compile queue). The command in flight, and every one after, fails with "IDLE <n> min: <last command>". XEDITOR_IDLE_S: the
    # seconds (default 300; 0 = off).
    IDLE_S = float(os.environ.get("XEDITOR_IDLE_S") or 300)
    IDLE_POLLS = ("CompileStatus", "GetPlayState", "help")

    def _watch_idle(self, check_s: float = 15.0) -> None:
        if self.IDLE_S <= 0 or getattr(self, "_idle", None) is not None:
            return
        self._idle = st = {"at": time.monotonic(), "last": "(none yet)", "tripped": None}
        proc = self.proc

        def log_size() -> int:
            try:
                return (Path(self.log_dir) / f"editor_{self.launches}.log").stat().st_size
            except OSError:
                return -1

        def run() -> None:
            size, size_at = log_size(), time.monotonic()
            while proc.poll() is None and self.proc is proc:
                time.sleep(check_s)
                if (now := log_size()) != size:
                    size, size_at = now, time.monotonic()
                quiet = time.monotonic() - max(size_at, st["at"])
                if quiet < self.IDLE_S:
                    continue
                # a compiler of its own still running is work, not idleness (a cold workspace: a skin and its animations compile for minutes
                # without a log line - the watch killed that editor mid-compile, B2); up to 3 x IDLE_S, so a compiler that hangs still ends it
                if quiet < 3 * self.IDLE_S and any(p["parent"] == proc.pid for p in compiler_processes()):
                    continue
                st["tripped"] = f"IDLE {self.IDLE_S / 60:g} min: {st['last']}"
                print(f"(harness: {st['tripped']} - the log and the commands were quiet for {quiet:.0f} s; stopping editor pid {proc.pid})", flush=True)
                try:
                    proc.kill()
                except OSError:
                    pass
                return
        threading.Thread(target=run, daemon=True).start()

    def _roundtrip(self, line: str, timeout: float) -> str:
        """One request/response. Connecting retries while the server re-creates its pipe instance; a reply
        that does not finish within `timeout` is cancelled and raises TimeoutError."""
        st = getattr(self, "_idle", None)
        if st is not None:
            if st["tripped"] and self.proc is not None and self.proc.poll() is not None:
                raise EditorCrashed(st["tripped"])
            if not str(line).split(" -", 1)[0].replace("/", "\\").split("\\")[-1].startswith(self.IDLE_POLLS):
                st["at"], st["last"] = time.monotonic(), str(line)[:120]
        if os.name != "nt":
            return self._roundtrip_unix(line, timeout)
        deadline = time.monotonic() + timeout
        while True:
            h = _k32.CreateFileW(PIPE, _GENERIC_RW, 0, None, _OPEN_EXISTING, 0, None)
            if h != _INVALID_HANDLE:
                break
            err = ctypes.get_last_error()
            if time.monotonic() >= deadline:
                raise TimeoutError(f"pipe not available for {line!r}: {ctypes.WinError(err)}")
            time.sleep(0.05)

        timer = threading.Timer(max(0.1, deadline - time.monotonic()), lambda: _k32.CancelIoEx(h, None))
        timer.start()
        try:
            data = line.encode() + b"\n"
            written = wintypes.DWORD()
            if not _k32.WriteFile(h, data, len(data), ctypes.byref(written), None):
                raise OSError(f"write to pipe failed: {ctypes.WinError(ctypes.get_last_error())}")
            chunks, buf, got = [], ctypes.create_string_buffer(4096), wintypes.DWORD()
            while True:
                if not _k32.ReadFile(h, buf, len(buf), ctypes.byref(got), None):
                    if ctypes.get_last_error() in _EOF_ERRORS:
                        break
                    raise TimeoutError(f"no complete reply to {line!r} within {timeout}s")
                if got.value == 0:
                    break
                chunks.append(buf.raw[:got.value])
            return b"".join(chunks).decode(errors="replace")
        finally:
            timer.cancel()
            _k32.CloseHandle(h)

    def focus(self, title: str) -> None:
        """Give the keyboard to one panel by its tab's title (a Level's name, Assets, ...), as a click would, before real keys (post_key)."""
        self.wait_for(f"FocusPanel -Name {title}", rf"^Focused {re.escape(title)}$", timeout=10)   # (a new Level's tab says "Level" until it is drawn)

    def cmd(self, line: str, *, timeout: float = 30.0, allow_disk: bool = False) -> str:
        """Send one command; returns the reply with trailing whitespace trimmed."""
        name = re.split(r"[\\/]", line.split(" -", 1)[0])[-1].split()[0]   # "<session>\<Cmd> -Opt ..." or "LevelEditor/Edit/<Cmd>"
        if name in DISK_WRITERS and not allow_disk:
            raise PermissionError(f"{name} writes project data; pass allow_disk=True if this test really means to")
        if name in SAVES_ON_START and any(s.dirty for s in self.sessions()):
            raise PermissionError(f"{name} saves the open level first; refusing while a session has unsaved edits")
        gap = self.min_gap - (time.monotonic() - self._last_cmd_at)
        if gap > 0:
            time.sleep(gap)
        try:
            reply = self._roundtrip(line, timeout)
        except (TimeoutError, OSError) as e:
            if self.dying():
                self.wait_dead()
            if not self.alive():
                raise EditorCrashed(f"editor died running {line!r} (exit {self.describe_exit()}){self.crash_summary()}") from e
            if isinstance(e, TimeoutError):
                # Alive but answering nothing: it is wedged. Left running, every later test would wait out its own timeout against it (the run stalled for an hour that way):
                # it is killed, this test fails with the reason, and the next one starts a fresh editor.
                self._dump_hang_stacks()
                self.proc.kill()
                self.wait_dead(timeout=60)      # (as stop(): a killed Debug editor took over 10 s to go, the wait raised and left it running - the next launch exited 1 and the next test found the pipe taken: test_logs' cold cascade, B2 2026-12-09)
                raise EditorCrashed(f"editor did not answer {line!r} within {timeout}s (hung): killed, the next test gets a new one") from e
            raise
        finally:
            self._last_cmd_at = time.monotonic()
        if not reply:                       # success for an edit command - but also all a dying editor leaves behind
            time.sleep(0.05)
            if not self.alive():
                raise EditorCrashed(f"editor died running {line!r} (exit {self.describe_exit()}){self.crash_summary()}")
        return reply.rstrip()

    def ok(self, line: str, **kw) -> None:
        """An edit command: success is an empty reply."""
        reply = self.cmd(line, **kw)
        if reply:
            raise CommandError(f"{line!r} -> {reply!r}")

    def fails(self, line: str, **kw) -> str:
        """A command that must be refused with a message (never crash, never succeed silently)."""
        reply = self.cmd(line, **kw)
        assert reply, f"{line!r} was accepted but should have been refused"
        return reply

    def vulkan_problems(self) -> list[dict]:
        """What the editor's Logs hold of the Vulkan validation layers' complaints: [{Severity, Code, Occurrences, Title}], one per problem. The editor records them
        (xeditor::LogGpuError / LogGpuWarning) as problems of producer vulkan.validation; the tests that make up a line use another producer, so they are not in this."""
        reply = self.cmd('LogProblems -Query "producer:vulkan.validation" -Limit 500')
        head, _, body = reply.partition("\n\n")
        lines = [l for l in body.splitlines() if l]
        if len(lines) < 2:
            return []
        names = lines[0].split("\t")
        return [dict(zip(names, l.split("\t"))) for l in lines[1:]]

    @staticmethod
    def _need_win32_window() -> None:
        """post_key / wheel / click post Win32 window messages to the editor's window: nothing to post them to on Linux or in headless."""
        if os.name != "nt":
            import pytest
            pytest.skip("posts Win32 window messages to the editor's window (Windows only)")

    # The input helpers below drive the editor with its virtual mouse and keyboard (XEDITOR_VIRTUAL_INPUT, the VirtualInput commands): they
    # never move the person's pointer, press their keys or take the focus. Points are SCREEN pixels, what ImGui and the editor's queries
    # report; MouseMove -Screen true converts them in the editor (the main window's origin), so nothing here looks at the machine's windows.

    # Win32 virtual-key code -> the xgpu key name the Key command takes (the keys the tests press; add more as tests need them)
    _VK_TO_KEY = {0x08: "BACK", 0x09: "TAB", 0x0D: "RETURN", 0x10: "LSHIFT", 0x11: "LCONTROL", 0x12: "LMENU", 0x1B: "ESCAPE", 0x20: "SPACE",
                  0x25: "LEFT", 0x26: "UP", 0x27: "RIGHT", 0x28: "DOWN", 0x2E: "DELETE",
                  **{0x70 + i: f"F{i + 1}" for i in range(12)}, **{c: chr(c) for c in range(0x41, 0x5B)}}

    def _windows(self) -> list[int]:
        """The editor's visible, titled windows (the main one and any ImGui pulled out of it: they all have the same title)."""
        import ctypes
        from ctypes import wintypes
        user32 = ctypes.windll.user32
        pid, found = self.proc.pid, []

        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def each(hwnd, _):
            owner = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
            if owner.value == pid and user32.IsWindowVisible(hwnd) and user32.GetWindowTextLengthW(hwnd) > 0:
                found.append(hwnd)
            return True

        user32.EnumWindows(each, 0)
        if not found:
            raise AssertionError("the editor has no visible window")
        return found

    def _move(self, x: float, y: float) -> None:
        """The virtual mouse to the SCREEN point (x, y): the editor converts it (its main window's origin), also over a window ImGui pulled out."""
        self._virtual(f"MouseMove -X {int(x)} -Y {int(y)} -Screen true")

    def _frames(self, n: int = 3, timeout: float = 10.0) -> None:
        """Waits until the editor has drawn n more frames (so ImGui has seen what the virtual input did)."""
        def frames() -> int:
            reply = self.cmd("InputFrames")
            digits = "".join(c if c.isdigit() else " " for c in reply).split()
            return int(digits[0]) if digits else 0
        start, deadline = frames(), time.monotonic() + timeout
        while frames() < start + n:
            if time.monotonic() > deadline:
                raise TimeoutError(f"the editor drew no {n} frames in {timeout}s")
            time.sleep(0.02)

    def _virtual(self, line: str) -> None:
        reply = self.cmd(line)
        if "virtual input is off" in reply:
            raise AssertionError(f"{line}: {reply} (the harness starts the editor with XEDITOR_VIRTUAL_INPUT; a test turned it off?)")

    def _key(self, name: str, down: bool) -> None:
        self._virtual(f"Key -Key {name} -Down {'true' if down else 'false'}")

    def post_key(self, vk: int, hold: float = 0.15, sys: bool = False, while_down=None, win32: bool = False):
        """A key press: down for the hold time, then up. vk is a Win32 virtual-key code (VK_F1 = 0x70). while_down, if given, is called once the
        key has been down for the hold time (before it is released); its result is returned.
        Normally a virtual key (the Key command). win32=True instead posts WM_KEYDOWN / WM_KEYUP to the editor's window - sys=True the SYS
        variants, which is how Windows delivers Alt and every key pressed while Alt is held - for the tests of that path itself
        (test_keyboard_modifiers); messages posted to the editor's window touch nothing of the person's, but the editor only reads them while
        virtual input is off, so it is off for the press."""
        if not win32:
            name = self._VK_TO_KEY.get(vk)
            if name is None:
                raise AssertionError(f"post_key: no xgpu key name for VK 0x{vk:02X} (add it to Editor._VK_TO_KEY)")
            self._key(name, True)
            self._frames()
            time.sleep(hold)
            result = while_down() if while_down else None
            self._key(name, False)
            self._frames()
            return result

        self._need_win32_window()
        import ctypes
        user32 = ctypes.windll.user32
        windows = self._windows()
        self.cmd("VirtualInput -On false")
        try:
            scan = user32.MapVirtualKeyW(vk, 0)
            for hwnd in windows:
                user32.PostMessageW(hwnd, 0x0104 if sys else 0x0100, vk, 1 | (scan << 16))      # WM_KEYDOWN / WM_SYSKEYDOWN
            time.sleep(hold)                                                                     # a few frames, so ImGui sees it down
            result = while_down() if while_down else None
            for hwnd in windows:
                user32.PostMessageW(hwnd, 0x0105 if sys else 0x0101, vk, 1 | (scan << 16) | (1 << 30) | (1 << 31)) # WM_KEYUP / WM_SYSKEYUP
            time.sleep(0.1)
        finally:
            self.cmd("VirtualInput -On true")
        return result

    def double_click(self, x: float, y: float) -> None:
        """Two quick left clicks at the SCREEN point (x, y): what ImGui calls a double click."""
        self.click(x, y, double=True)

    def wheel(self, x: float, y: float, notches: int, ctrl: bool = False) -> None:
        """The (virtual) mouse wheel turned by `notches` (positive = away from the person, the way that scrolls up) with the pointer at the SCREEN
        point (x, y), Ctrl held if asked."""
        self._need_win32_window()
        self._move(x, y)
        self._frames()
        if ctrl:
            self._key("LCONTROL", True)
            self._frames()
        try:
            for _ in range(abs(notches)):
                self._virtual(f"MouseWheel -Delta {1 if notches > 0 else -1}")
                self._frames()
        finally:
            if ctrl:
                self._key("LCONTROL", False)
                self._frames()

    def drag(self, x: float, y: float, to_x: float, to_y: float) -> None:
        """Press at the SCREEN point (x, y), move to (to_x, to_y) in steps, release (see click)."""
        self.click(x, y, to=(to_x, to_y))

    def click(self, x: float, y: float, hold: float = 0.15, shift: bool = False, right: bool = False, to: tuple[float, float] | None = None, double: bool = False) -> None:
        """A left (or right) click at the SCREEN point (x, y) - the coordinates ImGui and the editor's queries (LogWindow's BackAt...) report - with the
        virtual mouse: it goes there, frames pass with it over the item, it presses and releases. Shift held if asked; `to` makes it a drag."""
        self._need_win32_window()
        button = "right" if right else "left"
        self._move(x, y)
        self._frames()                                            # frames pass with the pointer over the item
        if shift:
            self._key("LSHIFT", True)
            self._frames()
        try:
            # A double click: the editor plays press, release, press a frame apart (inside ImGui's 0.3 s; command round trips are slower)
            self._virtual(f"MouseButton -Button {button} -Down true" + (" -Clicks 2" if double else ""))
            self._frames(5 if double else 3)
            time.sleep(hold)
            if to:
                for i in range(1, 11):                            # a drag: the pointer travels, frames pass on the way
                    self._move(x + (to[0] - x) * i / 10, y + (to[1] - y) * i / 10)
                    self._frames(1)
                self._frames()
        finally:
            self._virtual(f"MouseButton -Button {button} -Down false")
            self._frames()
            if shift:
                self._key("LSHIFT", False)
                self._frames()

    def wait_for(self, line: str, pattern: str, *, timeout: float = 60.0, poll: float = 0.25) -> str:
        """Poll a query until its reply matches the regex."""
        deadline = time.monotonic() + timeout
        reply = ""
        while time.monotonic() < deadline:
            reply = self.cmd(line)
            if re.search(pattern, reply):
                return reply
            time.sleep(poll)
        raise TimeoutError(f"{line!r} never matched /{pattern}/ within {timeout}s (last: {reply!r})")

    # ------------------------------------------------------------------ typed helpers
    def commands(self) -> list[str]:
        """Workspace command names, in the order `help` prints them."""
        lines = self.cmd("help").splitlines()
        if "Sessions:" in lines: return [l.strip() for l in lines[1:lines.index("Sessions:")]]      # (the layout before 2026-12-30)
        # Since 9ac2a99 help is one line for each command, "Name - what it does", and the commands of the open editors come at the end
        # as "Editor\Name". The workspace's own are those without a backslash in the name. An answer that holds none is not a list:
        # say so (an empty list made a test fail far from the cause).
        names = [n for n in (l.split(" - ", 1)[0].strip() for l in lines[1:]) if n and "\\" not in n and " " not in n]
        assert names, f"help did not come back as a list of commands: {lines[:2]}"
        return names

    def sessions(self) -> list[Session]:
        out = []
        for line in self.cmd("list").splitlines():
            m = re.match(r"(.+?)\s{2}type=(\w+) inst=(\w+) dirty=(\d)", line)
            if m:
                out.append(Session(m[1], m[2], m[3], m[4] == "1"))
        return out

    def levels(self) -> list[tuple[str, str]]:
        """[(guid, name)] from ListLevels, sorted by name (the editor's own order is not stable)."""
        return sorted(((m[1], m[2].strip()) for l in self.cmd("ListLevels").splitlines() if (m := re.match(r"(\w{16})\s+(.*)", l))), key=lambda g: g[1])

    def play_state(self) -> str:
        return re.search(r"PlayState=(\w+)", self.cmd("GetPlayState"))[1]

    def wait_play_state(self, state: str, timeout: float = 60.0) -> None:
        self.wait_for("GetPlayState", rf"PlayState={state}\b", timeout=timeout)

    def entities(self, session: str, scene: str) -> dict[str, str]:
        """{entity id: label} for a scene."""
        return {m[1]: m[2] for l in self.cmd(f"{session}\\ListEntities -Scene {scene}").splitlines()
                if (m := re.match(r"(\w{16}|\w{8})\s+(.*)", l))}      # an id prints with 8 hex digits, or 16 when it does not fit in 32 bits

    def describe(self, session: str, scene: str, entity: str) -> str:
        return self.cmd(f"{session}\\DescribeEntity -Scene {scene} -Id {entity}")

    def property_value(self, session: str, scene: str, entity: str, path: str) -> str:
        m = re.search(rf"^\s*{re.escape(path)} = (\S+)", self.describe(session, scene, entity), re.M)
        assert m, f"{path} not found in DescribeEntity for {entity}"
        return m[1]

    # ------------------------------------------------------------------ compilation (timings are only valid when nothing compiles)
    def wait_compile_idle(self, timeout: float = 1800.0, poll: float = 5.0, settle: float = 3.0, machine: bool = False, stuck: float = 120.0) -> dict:
        """Waits until nothing compiles for settle seconds in a row: this editor's queue empty and none of its project's compilers running
        (machine=True: no compiler anywhere on the machine - a timing measurement). Returns the last snapshot (idle False: it gave up).
        It gives up at the timeout, or when nothing changed for `stuck` seconds while not idle (a compile that never ends), saying what runs."""
        key = "idle" if machine else "idle_own"
        deadline, quiet_since, same_since, last = time.monotonic() + timeout, None, time.monotonic(), None
        while True:
            if self.proc is not None and not self.alive():      # (a dead editor never gets idle: this waited out the whole timeout for one)
                raise EditorCrashed(f"editor died while its compiles were waited for (exit {self.describe_exit()}){self.crash_summary()}")
            snap = compile_snapshot(self)
            if snap[key]:
                quiet_since = quiet_since or time.monotonic()
                if time.monotonic() - quiet_since >= settle:
                    return snap
            else:
                quiet_since = None
                now = (sorted(p["pid"] for p in snap["processes" if machine else "own"]), snap.get("editor", {}).get("Compiling"), snap.get("editor", {}).get("Waiting"))
                if now != last:
                    last, same_since = now, time.monotonic()
                elif time.monotonic() - same_since > stuck:
                    print(f"wait_compile_idle: no change for {stuck:.0f} s, giving up: queue {snap.get('editor')}, compilers "
                          + "; ".join(f"{p['exe']} {p['descriptor']}" for p in snap["processes" if machine else "own"][:5]), flush=True)
                    return snap
            if time.monotonic() > deadline:
                return snap
            time.sleep(poll)

    # ------------------------------------------------------------------ libraries / assets (resource editors)
    def libraries(self) -> list[tuple[str, str]]:
        """[(guid, path)] from ListLibraries."""
        return [(m[1], m[2].strip()) for l in self.cmd("ListLibraries").splitlines() if (m := re.match(r"(\S+)\s+(.*)", l))]

    def list_assets(self, library: str, parent: str | None = None) -> list[tuple[str, str, str]]:
        """[(guid, type, name)] - one folder level of ListAssets (Folder rows included)."""
        cmd = f"ListAssets -Library {library}" + (f" -Parent {parent}" if parent else "")
        out = []
        for l in self.cmd(cmd).splitlines():
            m = re.match(r"(\S+)\s+(\S+)\s+(.*)", l.strip())
            if m:
                out.append((m[1], m[2], m[3].strip()))
        return out

    def find_asset(self, type_name: str, library: str | None = None) -> tuple[str, str] | None:
        """(guid, name) of the first non-Trash, non-"Default*" asset of type_name found by walking the asset
        tree breadth-first. "Default*" placeholders are skipped - several are shipped uncompiled in this dev
        project (empty Cache/Resources folder) and asserting on that is a separate, pre-existing gap, not
        something a resource-editor smoke test should trip over."""
        lib = library or self.libraries()[0][0]
        queue: list[str | None] = [None]
        seen: set[str | None] = set()
        while queue:
            parent = queue.pop(0)
            if parent in seen:
                continue
            seen.add(parent)
            for guid, typ, name in self.list_assets(lib, parent):
                if typ == "Folder":
                    if name != "Trash":
                        queue.append(guid)
                elif typ == type_name and "Default" not in name:
                    return guid, name
        return None
