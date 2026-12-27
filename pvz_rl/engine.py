"""Line-oriented subprocess interface to the patched PvZ-Portable engine."""

import json
import os
from pathlib import Path
from queue import Empty, Queue
import subprocess
import tempfile
import threading

PIN = "156f8ba3be2acf6edaa5063a443eb7368efeb6e6"


class EngineError(RuntimeError):
    pass


def show_game(pid):
    """The training builds create a hidden SDL window. Show only this child process."""
    import ctypes as ct
    from ctypes import wintypes as win

    user = ct.WinDLL("user32", use_last_error=True)
    user.FindWindowExW.argtypes = (win.HWND, win.HWND, win.LPCWSTR, win.LPCWSTR)
    user.FindWindowExW.restype = win.HWND
    user.GetWindowThreadProcessId.argtypes = (win.HWND, ct.POINTER(win.DWORD))
    user.ShowWindowAsync.argtypes = (win.HWND, ct.c_int)
    owner = win.DWORD()
    handle = None
    while True:
        handle = user.FindWindowExW(None, handle, "SDL_app", None)
        if not handle:
            raise EngineError("Cannot locate this engine's SDL window")
        user.GetWindowThreadProcessId(handle, ct.byref(owner))
        if owner.value == pid:
            user.ShowWindowAsync(handle, 5)
            return


class Engine:
    def __init__(self, executable, assets, mode="fast", timeout=120):
        self.executable = Path(executable).resolve()
        self.assets = Path(assets).resolve()
        if mode not in ("fast", "render", "realtime"):
            raise ValueError(mode)
        if not self.executable.is_file():
            raise EngineError(f"patched PvZ-Portable executable missing: {self.executable}")
        assets_entries = (
            {p.name.lower(): p for p in self.assets.iterdir()} if self.assets.is_dir() else {}
        )
        if not (
            assets_entries.get("main.pak", Path()).is_file()
            and "properties" in assets_entries
            and assets_entries["properties"].is_dir()
        ):
            raise EngineError(
                f"licensed assets missing under {self.assets}: need main.pak and properties/"
            )
        self.work = tempfile.TemporaryDirectory(prefix="pvzrl-save-")
        self.logs = []
        self.timeout = timeout
        self.q = Queue()
        env = os.environ.copy()
        env["PATH"] = str(self.executable.parent) + os.pathsep + env.get("PATH", "")
        env["PVZ_RL"] = mode
        if mode != "render":
            env.setdefault("SDL_AUDIODRIVER", "dummy")
        if (
            mode != "render"
            and os.name != "nt"
            and not (env.get("DISPLAY") or env.get("WAYLAND_DISPLAY"))
        ):
            env.setdefault("SDL_VIDEODRIVER", "offscreen")
            env.setdefault("LIBGL_ALWAYS_SOFTWARE", "1")
        self.proc = subprocess.Popen(
            [str(self.executable), "-resdir", str(self.assets), "-savedir", self.work.name],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
            env=env,
        )
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()
        try:
            p = self._reply()
            if (p.get("protocol"), p.get("upstream")) != (1, PIN):
                raise EngineError(f"unexpected game handshake: {p}")
            if mode == "render" and os.name == "nt":
                show_game(self.proc.pid)
        except BaseException:
            self.close()
            raise

    def _read(self):
        try:
            for line in self.proc.stdout:
                if line.startswith("PVZRL "):
                    self.q.put(line[6:])
                else:
                    self.logs.append(line.rstrip())
                    self.logs[: max(0, len(self.logs) - 150)] = []
        finally:
            self.q.put(None)

    def _reply(self):
        try:
            raw = self.q.get(timeout=self.timeout)
        except Empty:
            raw = None
        if raw is None:
            raise EngineError(
                f"engine timed out/exited (code={self.proc.poll()}), log:\n"
                + "\n".join(self.logs[-30:])
            )
        d = json.loads(raw)
        if not isinstance(d, dict) or "error" in d:
            raise EngineError(str(d))
        return d

    def request(self, text):
        if self.proc.poll() is not None:
            raise EngineError("game process is already stopped")
        self.proc.stdin.write(text + "\n")
        self.proc.stdin.flush()
        return self._reply()

    def close(self):
        if self.proc.poll() is None:
            try:
                self.proc.stdin.write("QUIT\n")
                self.proc.stdin.flush()
                self.proc.wait(timeout=3)
            except (subprocess.TimeoutExpired, OSError):
                self.proc.terminate()
                try:
                    self.proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.proc.kill()
                    self.proc.wait()
        for stream in (self.proc.stdin, self.proc.stdout):
            stream.close()
        self.work.cleanup()

    ask = request
