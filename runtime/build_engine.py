"""Materialize the matching PvZ-Portable source tree, optionally configure and compile it."""

import argparse
import shutil
import subprocess
from pathlib import Path
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
NAMES = {
    "day": "day-live.exe",
    "single": "pvz-adventure-fixed.exe",
    "sequence": "tides.exe",
    "hybrid": "arena34.exe",
}


def extract(role, output):
    output.mkdir(parents=True, exist_ok=False)
    with ZipFile(HERE / "engine-src.zip") as archive:
        for layer in ("common", role):
            for filename in archive.namelist():
                if not filename.startswith(layer + "/"):
                    continue
                f = (output / filename.split("/", 1)[1]).resolve()
                if not f.is_relative_to(output.resolve()):
                    raise ValueError(filename)
                f.parent.mkdir(exist_ok=True, parents=True)
                f.write_bytes(archive.read(filename))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("policy", choices=NAMES)
    p.add_argument("--out", type=Path, required=True, help="new directory")
    p.add_argument(
        "--ucrt",
        type=Path,
        help="UCRT64 include/lib root. Omit to extract sources only.",
    )
    p.add_argument("--configure-only", action="store_true")
    args = p.parse_args()
    dest = args.out.resolve()
    if dest.exists():
        p.error("Use a new --out folder to keep any edits to earlier extractions.")
    source = dest / "source"
    extract(args.policy, source)
    print("Source tree", source, flush=True)
    if not args.ucrt:
        return
    prefix = args.ucrt.resolve()
    mixer = dest / "mixer"
    mixer.mkdir()
    (mixer / "SDL3_mixerConfig.cmake").write_text(
        "add_library(SDL3_mixer::SDL3_mixer SHARED IMPORTED)\n"
        "set_target_properties(SDL3_mixer::SDL3_mixer PROPERTIES\n"
        f' IMPORTED_IMPLIB "{prefix.as_posix()}/lib/libSDL3_mixer.dll.a"\n'
        f' IMPORTED_LOCATION "{HERE.as_posix()}/win-x64/SDL3_mixer.dll"\n'
        f' INTERFACE_INCLUDE_DIRECTORIES "{prefix.as_posix()}/include")\n',
        encoding="utf8",
    )
    build = dest / "build"
    launch = [
        "cmake",
        "-G",
        "Ninja",
        "-S",
        str(source),
        "-B",
        str(build),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DBUILD_STATIC=OFF",
        "-DCONSOLE=ON",
        "-DDO_FIX_BUGS=OFF",
        "-DPVZ_DEBUG=OFF",
        "-DLOW_MEMORY=OFF",
        f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}",
        f"-DSDL3_mixer_DIR={mixer.as_posix()}",
    ]
    for key, tool in [("C", "clang"), ("CXX", "clang++"), ("RC", "llvm-windres")]:
        exe = shutil.which(tool)
        if not exe:
            p.error(f"Add LLVM-MinGW bin to PATH. Missing {tool}")
        launch.append(f"-DCMAKE_{key}_COMPILER={Path(exe).as_posix()}")
    subprocess.run(launch, check=True)
    if args.configure_only:
        return
    subprocess.run(["cmake", "--build", str(build), "--parallel", "2"], check=True)
    exe = dest / NAMES[args.policy]
    shutil.copyfile(build / "pvz-portable.exe", exe)
    for dll in (HERE / "win-x64").glob("*.dll"):
        shutil.copyfile(dll, dest / dll.name)
    print("Built", exe)


if __name__ == "__main__":
    main()
