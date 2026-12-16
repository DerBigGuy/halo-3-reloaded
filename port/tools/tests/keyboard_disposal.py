"""Exercise the PC shutdown path without linking or starting the game."""
from pathlib import Path
import subprocess
import tempfile

from cache_ownership import definitions


def main():
    functions = definitions("async_xoverlapped.cpp", """
        virtual_keyboard_dispose_instance overlapped_memory_dispose overlapped_dispose
    """)
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "keyboard_disposal.inl").write_text("\n".join(functions), encoding="utf-8")
        test = Path(__file__).resolve().with_suffix(".cpp")
        exe = tmp / "keyboard_disposal.exe"
        subprocess.run(["clang++", "-std=c++17", "-fms-extensions", "-Wall", "-Wextra",
                        "-Werror", "-I", tmp, test, "-o", exe], cwd=tmp, check=True)
        subprocess.run([exe], cwd=tmp, timeout=5, check=True)


if __name__ == "__main__":
    main()
