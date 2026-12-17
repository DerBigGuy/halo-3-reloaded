"""Run the registration and menu code with a fake HTTP endpoint and Guide. No game or GPU required."""
from pathlib import Path
import subprocess
import tempfile

SDK = Path(__file__).resolve().parents[2] / "sdk"


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


def main():
    live = (SDK / "online/live.c").read_text(encoding="utf-8")
    guide = (SDK / "xam/guide.c").read_text(encoding="utf-8")
    # Compile the same bounded JSON reader, player registration and menu hook as the client.
    parts = [
        section(live, "static unsigned int str_len(", "static int hex_nibble("),
        section(live, "static u32 load_u32_le(", "// ---- global Live state"),
        section(live, "static const char *account_json_string(", "\n}") + "\n}",
        section(live, '#include "live_startup_motd.inl"', "static int register_player("),
        section(guide, "PORT_MS_ABI void port_guide_startup_motd_update(", "\n}") + "\n}",
    ]
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "startup_client.inl").write_text("\n".join(parts), encoding="utf-8")
        test = Path(__file__).resolve().with_suffix(".c")
        exe = tmp / "startup_motd.exe"
        subprocess.run(["clang", "-std=c17", "-fms-extensions", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-I", tmp, "-I", SDK / "online", test, "-o", exe],
                       cwd=tmp, check=True)
        for case in ("show", "early-exit", "cancel", "window", "automatic", "legacy", "expiry", "invalid",
                     "text", "other-dialog"):
            subprocess.run([exe, case], cwd=tmp, check=True, timeout=5)
    print("Startup MOTD tests passed")


if __name__ == "__main__":
    main()
