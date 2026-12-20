"""Generate an instrumented source overlay for a separate, disposable game build."""
import argparse
import json
from pathlib import Path

from film import inspect_film, require

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def replace(source, anchor, replacement):
    require(source.count(anchor) == 1, f"review overlay at {anchor!r} for this revision")
    return source.replace(anchor, replacement)


def sources(tu, film):
    def load(name):
        return (tu / name).read_text(encoding="utf-8")

    game = load("game.cpp")
    start = "void game_tick()\n{"
    game = replace(game, start, '#include "observe.inl"\n\n' + start)
    build = "        simulation_build_game_update(1, &update, &metadata);"
    game = replace(game, build, """        unsigned n5_seed = game_globals->options.game_mode == 2 ? *tls_random_seed() : 0;
""" + build)
    # Menu transitions happen outside game_tick, after update cleanup.
    tick = "        game_tick();"
    game = 'extern "C" void n5_menu_tick();\n' + replace(
        game, tick, tick + "\n        if (game_globals->options.game_mode == 3) n5_menu_tick();")
    destroy = "        game_tick_destroy_update(&update);"
    yield "game.cpp", replace(game, destroy, "        n5::observed(update, metadata, time, n5_seed);\n" + destroy)

    frame = "        saved_film_update();"
    yield "main.cpp", 'extern "C" void n5_frame();\n' + replace(load("main.cpp"), frame, frame + "\n        n5_frame();")

    header = f'#define N5_TICKS {film.count}\n#define N5_SEED {film.seed}u\n#define N5_FILM "{film.digest}"\n'
    anchor = "void main_menu_build_game_options(game_options *options)"
    main = replace(load("main_game.cpp"), anchor, header + '#include "driver.inl"\n\n' + anchor)
    end = "\n}\n\nvoid main_menu_launch(void)"
    yield "main_game.cpp", replace(main, end, "\n    n5_options(options);" + end)


def prepare(root, directory, film):
    tu = root / "tu/blamlibxbox"
    files = list(sources(tu, film))
    directory.mkdir(parents=True, exist_ok=False)
    entries = []
    for name, content in files:
        copy = directory / name
        copy.write_text(content, encoding="utf-8")
        entries.append({"type": "file", "name": (tu / name).as_posix(), "external-contents": copy.as_posix()})
    vfs = directory / "overlay.json"
    vfs.write_text(json.dumps({"version": 0, "use-external-names": False, "roots": entries}), encoding="utf-8")
    config = directory / "n5.cmake"
    names = "\n  ".join(f'[[{entry["name"]}]]' for entry in entries)
    config.write_text(f"""# Generated test sources only. Configure an independent build directory.
set_property(SOURCE
  {names}
  APPEND PROPERTY COMPILE_OPTIONS -ivfsoverlay [[{vfs.as_posix()}]] [[-iquote{HERE.as_posix()}]])
""", encoding="utf-8")
    return config


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("film", type=Path)
    parser.add_argument("output", type=Path, help="new scratch directory")
    parser.add_argument("--root", type=Path, default=ROOT, help="source tree to instrument")
    args = parser.parse_args()
    config = prepare(args.root.resolve(), args.output.resolve(), inspect_film(args.film))
    print(f"-DCMAKE_PROJECT_INCLUDE={config.as_posix()}")
