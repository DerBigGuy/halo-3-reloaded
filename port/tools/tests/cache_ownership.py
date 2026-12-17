"""Win64 CPU tests for resource ownership, map changes and teardown.

Run python -B port/tools/tests/cache_ownership.py build-pc/win64 from the repository root.
Use the configured game's compiler flags and exact function bodies without linking the game.
"""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
ENGINE = ROOT / "tu/blamlibxbox"


def game_flags(build):
    with (build / "build.ninja").open(encoding="utf-8") as rules:
        target = next(line.split(": ")[0][6:] for line in rules if line.startswith("build ")
                      and "/cache_file_tag_resource_runtime.cpp.obj: " in line)
    command = subprocess.check_output(["ninja", "-t", "commands", target], cwd=build, text=True).splitlines()[-1]
    flags = command.split(" --target=", 1)[1].split(" -MD ", 1)[0]
    if not flags.startswith("x86_64-pc-windows-msvc "):
        raise ValueError("Use a configured Win64 Clang Ninja build")
    return "--target=" + flags


def definitions(unit, names):
    source = (ENGINE / unit).read_text(encoding="utf-8")
    for name in names.split():
        starts = list(re.finditer(r"^[a-z][^\n{;()=]*\b" + re.escape(name) + r"\(", source, re.M))
        if len(starts) != 1:
            raise ValueError(f"Expected one definition for {name} in {unit}")
        start = starts[0].start()
        yield source[start:source.index("\n}", start) + 2]


def run(build, tmp):
    access = (ENGINE / "tag_resource_cache_external_access.cpp").read_text(encoding="utf-8")
    views = access[access.index("class c_tag_resource_cache_external_access_block_allocator {"):
                   access.index('#include "cache/tag_resource_external_access_calls.h"')]
    start = access.index("void tag_resource_cache_free_block(s_cache_file_tag_resource_slots")
    release = access[start:access.index("\n}", start) + 2]
    methods = definitions("cache_file_tag_resource_runtime.cpp", """
        s_cache_file_tag_resource_slots::set_mode s_cache_file_tag_resource_slots::reset
        s_cache_file_tag_resource_slots::game_state_proc_handler_allocate
        s_cache_file_tag_resource_slots::game_state_proc_handler_release
        cache_file_tag_resource_runtime_prepare cache_file_tag_resource_runtime_bit_vector_clear
        s_cache_file_tag_resource_slots::try_and_get s_cache_file_tag_resource_slots::try_and_load
        cache_file_tag_resource_requests_try_and_load
    """)
    (tmp / "cache_slots.inl").write_text("\n".join([views, release, *methods]), encoding="utf-8")
    font = definitions("font_cache.cpp", "font_cache_initialize_pixels font_cache_pixels_delete")
    (tmp / "font_pixels.inl").write_text("\n".join(font), encoding="utf-8")
    rsp = tmp / "game.rsp"
    rsp.write_text(game_flags(build), encoding="utf-8")
    obj = tmp / "ownership.obj"
    test = Path(__file__).resolve().with_suffix(".cpp")
    subprocess.run(["clang++", "-I", ROOT / "include", "@" + str(rsp), "-I", tmp, "-g0",
                    "-c", test, "-o", obj], cwd=build, check=True)
    exe = tmp / "ownership.exe"
    subprocess.run(["clang++", "-fuse-ld=lld", obj, "-Wl,/defaultlib:legacy_stdio_definitions.lib",
                    "-Wl,/opt:ref,/threads:1", "-o", exe], cwd=tmp, check=True)
    subprocess.run([exe], cwd=tmp, timeout=5, check=True)

    cleanup = [
        *definitions("cache_files_windows.cpp", """
            cache_files_windows_file_handle_valid cache_files_windows_map_file_get
            cached_map_file_close cache_files_windows_dispose_files
        """),
        *definitions("cache_files.cpp", """
            cache_files_release_tag_storage scenario_tags_unload
            cache_files_has_definition cache_files_has_scenario_globals
        """),
        *definitions("shell_xenon.cpp", "shell_dispose_font_cache"),
        *definitions("sound_manager.cpp", "sound_dispose"),
        *definitions("main.cpp", "main_loop_exit"),
        *definitions("scenario.cpp", "scenario_try_commit_zone_resources scenario_commit_zone_resources"),
    ]
    (tmp / "cleanup.inl").write_text("\n".join(cleanup), encoding="utf-8")
    lifetime = tmp / "lifetime.exe"
    subprocess.run(["clang++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-DHALO3_64BIT=1", "-I", tmp, "-fuse-ld=lld", "-Wl,/threads:1",
                    test.with_name("cache_lifetime.cpp"), test.with_name("cache_teardown.cpp"),
                    ROOT / "port/data/resource_swap.cpp", ROOT / "port/data/geometry_swap.cpp",
                    "-o", lifetime], cwd=tmp, check=True)
    subprocess.run([lifetime], cwd=tmp, timeout=8, check=True)

    order = tmp / "animation_page_order.exe"
    subprocess.run(["clang++", "-std=c++17", "-O0", "-Wall", "-Wextra", "-Werror",
                    "-DHALO3_64BIT=1", "-fuse-ld=lld", "-Wl,/threads:1",
                    test.with_name("animation_page_order.cpp"), ROOT / "port/data/cache_swap.cpp",
                    ROOT / "port/data/resource_swap.cpp", ROOT / "port/data/geometry_swap.cpp",
                    "-o", order], cwd=tmp, check=True)
    subprocess.run([order], cwd=tmp, timeout=8, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured Win64 Ninja directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="cache-ownership-") as directory:
        run(args.build.resolve(), Path(directory))
