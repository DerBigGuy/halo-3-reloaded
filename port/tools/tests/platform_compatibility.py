"""Check the PC game, saved rules and film layouts without loading the game."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from cache_ownership import ENGINE, ROOT, definitions, game_flags


def run(build, tmp):
    source = (ENGINE / "game_options.cpp").read_text(encoding="utf-8")
    includes = source[source.index('#include "cseries/cseries_wrapped.h"'):
                      source.index("template <typename T> struct s_setting_flags")]
    codec = source[source.index("template<typename t_field>\nstatic void game_options_blf_swap"):
                   source.index("\n#endif\n\nbool s_blffile_game_variant::copy_to_and_validate")]
    methods = definitions("game_options.cpp", """
        game_variant_get_size c_game_variant::encode game_variant_decode game_variant_set_from c_game_variant::is_equal_to game_variant_compute_unique_id
    """)
    types = definitions("saved_game_files.cpp", "game_engine_index_to_saved_game_file_type")
    metadata = definitions("saved_game_files.cpp", """
        saved_game_files_apply_variant_metadata saved_game_files_update_blf_rules
    """)
    bits = definitions("bitstream.cpp", """
        bitstream_state_is_reading c_bitstream::begin_writing c_bitstream::finish_writing
        c_bitstream::reset c_bitstream::read_value_internal
    """)
    stream = (ENGINE / "bitstream.cpp").read_text(encoding="utf-8")
    start = stream.index("void c_bitstream::write_value_internal(unsigned long ")
    write = stream[start:stream.index("\n}", start) + 2]
    (tmp / "variant.inl").write_text("\n".join([includes, *types, *methods, codec, *metadata, *bits, write]), encoding="utf-8")
    film = (ENGINE / "saved_film.cpp").read_text(encoding="utf-8")
    markers = [
        film[film.index("static __forceinline int saved_film_work_entry_find_free("):
             film.index('extern "C" s_saved_film_work_entry *saved_film_new_work_entry(')],
        *definitions("saved_film.cpp", "saved_film_find_evictable_work_entry saved_film_new_work_entry"),
    ]
    (tmp / "markers.inl").write_text("\n".join(markers), encoding="utf-8")
    rsp = tmp / "game.rsp"
    rsp.write_text(game_flags(build), encoding="utf-8")
    test = Path(__file__).resolve().with_suffix(".cpp")
    flags = ["clang++", "-I", ROOT / "include", "@" + str(rsp), "-I", tmp, "-g0"]
    subprocess.run([*flags, "--target=i686-pc-windows-msvc", "-UHALO3_64BIT", "-fsyntax-only", test],
                   cwd=build, check=True, timeout=20)
    obj = tmp / "variants.obj"
    exe = tmp / "variants.exe"
    # Keep the production accessor in a separate unit, as it is in the game.
    # A local substitute would hide a missing external definition at link time.
    writer = tmp / "variant_writer.cpp"
    writer_obj = tmp / "variant_writer.obj"
    accessor, = definitions("game_options.cpp", "c_game_variant::get_active_variant_writeable")
    writer.write_text('#include <xtl.h>\n' + includes + '\n' + accessor + '\n', encoding="utf-8")
    subprocess.run([*flags, "-ffunction-sections", "-O1", "-c", writer, "-o", writer_obj],
                   cwd=build, check=True, timeout=20)
    subprocess.run([*flags, "-ffunction-sections", "-O1", "-c", test, "-o", obj],
                   cwd=build, check=True, timeout=20)
    subprocess.run(["clang++", "-fuse-ld=lld", obj, writer_obj, "-Wl,/defaultlib:legacy_stdio_definitions.lib",
                    "-Wl,/opt:ref,/threads:1", "-o", exe], cwd=tmp, check=True, timeout=15)
    subprocess.run([exe], cwd=tmp, check=True, timeout=5)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured Win64 Ninja directory")
    with tempfile.TemporaryDirectory(prefix="platform-compatibility-") as directory:
        run(parser.parse_args().build.resolve(), Path(directory))
