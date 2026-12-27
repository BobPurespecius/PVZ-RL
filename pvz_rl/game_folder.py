"""Find a local PC GOTY installation without reading or changing saved games."""

import os
import re
from pathlib import Path

from .runtime import ROOT

SAVED = ROOT / ".pvz-assets.txt"


def usable(path):
    return (path / "main.pak").is_file() and (path / "properties").is_dir()


def steam_roots():
    try:
        import winreg

        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
            yield Path(winreg.QueryValueEx(key, "SteamPath")[0])
    except (OSError, ImportError):
        pass
    for var in ("ProgramFiles(x86)", "ProgramFiles"):
        if var in os.environ:
            yield Path(os.environ[var]) / "Steam"


def steam_games(root):
    libraries = [root]
    index = root / "steamapps" / "libraryfolders.vdf"
    if index.is_file():
        paths = re.findall(r'"path"\s+"([^"]+)"', index.read_text("utf-8", errors="replace"))
        libraries.extend(Path(p.replace("\\\\", "\\")) for p in paths)
    for folder in dict.fromkeys(libraries):
        apps = folder / "steamapps"
        meta = apps / "appmanifest_3590.acf"
        if meta.is_file():
            info = meta.read_text("utf-8", errors="replace")
            match = re.search(r'"installdir"\s+"([^"]+)"', info)
            if match and Path(match[1]).name == match[1]:
                yield apps / "common" / match[1]
        yield apps / "common" / "Plants Vs Zombies"


def discover():
    yield ROOT / "assets"
    if SAVED.is_file():
        yield Path(SAVED.read_text("utf-8").strip())
    for root in dict.fromkeys(steam_roots()):
        try:
            yield from steam_games(root)
        except OSError:
            continue


def locate(explicit=None, interactive=False):
    supplied = explicit or os.getenv("PVZ_ASSETS")
    if supplied:
        return Path(supplied).expanduser()
    for candidate in discover():
        if usable(candidate):
            return candidate
    if not interactive:
        return ROOT / "assets"

    print("Select your PC GOTY folder containing main.pak and properties/.", flush=True)
    try:
        import tkinter as tk
        from tkinter import filedialog, messagebox
    except ImportError:
        return ROOT / "assets"
    root = tk.Tk()
    root.withdraw()
    try:
        while True:
            folder = filedialog.askdirectory(
                title="选择 PC 年度版目录（包含 main.pak 和 properties）", parent=root
            )
            if not folder:
                raise SystemExit("No game folder selected. See README.md for setup.")
            path = Path(folder)
            if usable(path):
                try:
                    SAVED.write_text(str(path), "utf-8")
                except OSError:
                    print("Cannot save the folder preference. Using it for this run.")
                return path
            messagebox.showerror(
                "未找到游戏资源",
                "请选择同时包含 main.pak 和 properties 文件夹的游戏目录。",
                parent=root,
            )
    finally:
        root.destroy()
