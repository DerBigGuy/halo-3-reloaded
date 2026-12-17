"""Exercise PC map selection against synthetic files, with no disc or game process."""
from pathlib import Path
import subprocess
import tempfile

from cache_ownership import ENGINE, definitions


def main():
    # This retail function also has unindented braces inside its body.
    unit = (ENGINE / "cache_files_windows.cpp").read_text(encoding="utf-8")
    start = unit.index("void cached_map_files_delete(")
    functions = [
        unit[start:unit.index("\n}\n\n", start) + 2],
        *definitions("cache_files.cpp", "cache_file_get_max_file_size"),
        *definitions("game_state_xenon.cpp", "game_state_read_from_file"),
        *definitions("cache_files_windows.cpp", """
            cache_files_windows_override_enabled
            cache_files_windows_is_caching_enabled cache_files_windows_scan_cached_maps
            cache_files_windows_initialize cache_files_windows_set_active_map cache_files_windows_idle
        """),
    ]
    tests = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "map_sources.inl").write_text("\n".join(functions), encoding="utf-8")
        for compiler, flags, source in [
            ("clang++", ["-std=c++17", "-fms-extensions"], "map_sources.cpp"),
            ("clang", [], "modded_storage.c"),
        ]:
            exe = tmp / (source + ".exe")
            subprocess.run([compiler, *flags, "-O1", "-Wall", "-Wextra", "-Werror",
                            "-I", tmp, tests / source, "-o", exe], cwd=tmp, check=True)
            subprocess.run([exe], cwd=tmp, timeout=5, check=True)


if __name__ == "__main__":
    main()
