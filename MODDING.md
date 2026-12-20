# Halo 3 maps and Forge variants

## Xbox 360 save imports

1. Close the game and keep a backup of your original Xbox 360 **Halo 3 saved-game packages** (`CON` files). Unzip any archives first. You can leave the files in their original `Content` directory tree.
2. Choose **Import 360 content** on Windows or **Import 360** on Linux and select the source folder. On Windows, **Import saves** is for PC profiles and backups. To import manually on any platform, copy the packages into `import` beside the [shared Forge folder](#xbox-360-forge-maps) below.
3. Start the game and sign in. The game checks the packages when it first lists saves for each profile. Look for the saved title in Forge, Custom Games or Screenshots. Install the base map and any required DLC before loading a map variant.

The folder is shared. Each profile that lists saves gets its own copy. If you only want to import into one profile, move the packages out of `import` after that profile has loaded them. Existing saves are kept. A successful import leaves a `.imported` marker so deleting a save in the game won’t bring it back on the next launch.

The importer supports Forge maps, all nine multiplayer game variant types and screenshots. Films and clips are copied, but their Xbox 360 replay data cannot play on PC and Theater may mark them as damaged. Campaign progress and Xbox profiles are skipped. For loose Forge `.blf` files, use the separate `forge` folder described below.

For a custom source, set `HALO3_IMPORT` to an existing directory before launch. It takes precedence over the launcher's `import` folder. The game looks up to six directories deep. Check `halo3.log` for import results.

## Xbox 360 Forge maps

1. Install the original multiplayer level and any DLC it requires. A Forge variant stores changes to that level.
2. With the game closed, put a copy of the original Xbox 360 `usermap…` file or a plain `.blf` directly in the `forge` folder below. Create the folder if needed.
3. Start Halo 3, sign in to a local profile and choose the map variant in **Forge** or **Custom Games**. Look for the title saved inside the file. The filename can be different.

| Installation | Shared Forge folder |
| --- | --- |
| Halo Reloaded on Windows | `%LOCALAPPDATA%\Halo Reloaded\data\halo3\forge` |
| Halo Reloaded on Linux | `~/.local/share/halo-reloaded/data/halo3/forge` |
| Halo Reloaded on macOS | `~/Library/Application Support/Halo 3 macOS/forge` |
| Standalone Windows portable | `data\forge` beside `Halo3.exe` |
| Standalone Windows installed | `%LOCALAPPDATA%\halo3\forge` |
| Standalone Linux | `~/.local/share/halo3/forge` |
| Custom data directory | `<HALO3_DATA>/forge` |

On Linux, substitute your `XDG_DATA_HOME` for `~/.local/share` if configured. A linked installation may use its original data directory.

**Automatic extraction.** Leave the Xbox save filename as it is. The game checks the shared `forge` folder for Halo 3 saved-game packages (CON, LIVE or PIRS) and extracts a valid `sandbox.map` as `<original filename>.blf` beside the package. This also works if you already renamed the package to end in `.blf`. Unzip ZIP archives first.

The game keeps the original package and never replaces an existing extracted file. After import you can move the package out of `forge` for safekeeping. Do this before deleting the extracted map, or the game will import it again. To import a different package with the same name, give the new package a unique filename.

**Sharing a map.** Use **Save As** in Forge. New saves go into `content/<profile XUID>/4D5307E6/00000001/forge/` under the same Halo 3 data directory. Sort by modification time to find the new `usermap….blf`. Send that single file. You can give a copy a descriptive filename. For a private import, put the copy directly in that profile's `forge` folder.

**Keeping originals.** The top-level `forge` folder is shared by local profiles. Overwriting, renaming or deleting a shared map in the game affects that file. Keep a separate original and use **Save As** for edits. Existing PC saves in `usermap…/sandbox.map` remain readable. Use **Save As** to export one.

**File format.** Use a raw Xbox 360 Halo 3 BLF beginning with `_blf` and containing `chdr`, uncompressed [`mapv` version 12.1](https://github.com/Blam-Network/blf/blob/main/blf_lib/src/blf/chunks/halo3/v12070_08_09_05_2031_halo3_ship/s_blf_chunk_map_variant.rs) and `_eof`. New files are big-endian and end at `_eof` (57,833 bytes). The reader also accepts zero-padded Xbox saves up to 61,440 bytes. Packed `mvar` network files and MCC variants are outside this format.

The **Modded Maps** setting applies to the level cache files described below. Leave it off for ordinary Forge variants.

## Offline Xbox 360 map mods

Use a build that includes the local mods directory. Earlier builds with the Modded Maps switch still checked the header digest and did not scan this directory. This feature handles Xbox 360 Halo 3 cache files. Forge variants use the game's saved-content system.

## Find the map the game uses

The PC loader reads the selected disc's `maps` directory directly. A level supplied by DLC can use its mounted package. Look for `port: map path` in `halo3.log` to see the resolved path. A path in the log records a lookup and does not guarantee that the file passed validation.

With **Modded Maps** enabled, an edited file in `mods/maps` takes priority over a disc map with the same name. Look for `modded maps: selected` and the full replacement path. Put only the maps you change there. Other levels keep using the disc or their own content packages. Restart the game after editing a map because it can keep the file open during a session.

Earlier PC builds reserved up to 3,305 MiB per data folder for numbered Xbox cache files. The direct loader ignores those files and leaves them in place. After switching builds, close the game and back up any personal edits before removing only the old numbered slots if you need the space.

- `cache0/cache000.map` through `cache0/cache009.map`
- `cache1/cache010.map` through `cache1/cache014.map`

Keep both folders and all other files. They can contain preferences, autosaves and film data. Older builds can recreate the numbered slots.

## Try a replacement first

1. Make a copy of a map from your own extracted disc and edit the copy. Keep the original filename.
2. Put the edited file in the folder for your installation. Create the folders if needed.

   | Installation | Map directory |
   | --- | --- |
   | Windows portable | `data\mods\maps` beside `Halo3.exe` |
   | Windows installed | `%LOCALAPPDATA%\halo3\mods\maps` |
   | Linux | `~/.local/share/halo3/mods/maps` |
   | Custom data directory | `<HALO3_DATA>/mods/maps` |

3. Turn on **Start Menu → Settings → Network → Modded Maps** and restart. For a single launch, set `HALO3_MODDED_MAPS=1`. Check startup output for `port: modded maps enabled for offline play` and the printed metadata directory.
4. Select the original level. Look for `modded maps: selected` followed by the edited file's path. Quit before replacing it with another revision. The game keeps open map handles during a session.

Use trusted maps only. Local edits run through native game code with relaxed authentication. Online play and System Link are disabled for the session. Turn the switch off, clear any environment override and restart to return to retail play. The game ignores the mods directory in retail mode. Disc files changed in place must be restored separately.

## Add a level

For example, a new multiplayer level named `harbor` needs both of these files under the data directory.

```text
mods/
  maps/
    harbor.map
    info/
      harbor.mapinfo
    images/
      harbor.png
```

- Use big-endian Xbox 360 BLF metadata with a version 1 start chunk, a version 3 level chunk and a complete version 1 end chunk. A local file may have an unsigned footer or a stale signature. Keep the footer's data length correct. Downloaded packages still use their own verification.
- Set the scenario filename field to `harbor`, without a path or extension. The scenario and image stems allow up to 95 ASCII letters, digits, spaces, underscores and hyphens. Omit the image stem if unused.
- To supply a custom preview image (or override a disc map's preview image), put `<image stem>.png`, `.jpg`, `.jpeg` or `.blf` in `mods/maps/images/`. Plain `.png`, `.jpg` and `.jpeg` images are checked before `.blf` and require **Modded Maps** to be enabled. Optional suffixed files (`_sm`, `_variant`, `_film`, `_clip`) are also supported and fall back to the base `.png`/`.jpg`/`.jpeg` image when omitted.
  - Images are stretched to fit the UI banner if their shape does not match (original retail banners are `463x152`).
  - Raw PNG/JPEG images are capped at `1920x1080` and `16 MiB` (checked before decoding). Signed `.blf` files keep the original retail 48 KB limit and signature checks, and terminal images (`term_1` to `term_8`) are not overridden.
  - Check `halo3.log` for `modded maps: map image` messages if a PNG or JPEG fails to load.
- Use a unique map ID matching the scenario and set one level type, multiplayer or campaign. Avoid IDs used by disc levels, DLC and other mods. Duplicate IDs already in the catalog are skipped. A replacement uses the original metadata and needs no new entry.
- For a new campaign, put a `.campaign` BLF with a version 1 campaign chunk in the same info folder. Use a distinct campaign ID, list the correct level IDs, and supply the campaign insertion records in each level's metadata. The original limits of 4 campaigns, 64 campaign maps and 50 multiplayer maps still apply, including installed content.

## What the loader accepts

The offline loader opens maps directly, with session-local handles. It leaves retail map copies alone. It accepts edited body checksums, stale header digests and missing retail RSA signatures. Saves and films still use hashes computed from the loaded sections. Keep the matching map revision for playback.

The loader still requires cache version 11, XDK field `0x17F4`, a tracked Halo 3 build string (11855, 11902, 12065 or 12070), matching shared file timestamps, and a complete file. Expanded tag sections must end at `0xBFC00000`, have a 4 KiB aligned total size, and describe six ranges whose nonempty entries cover the section in order. Tag addresses must remain valid after injection. Unknown tag layouts, new shader programs, other games and MCC caches are outside this compatibility target.

For an override in `mods/maps`, a resource page stored in the active map can have a stale hash. Shared and external pages retain their checks. Imported resources still need valid offsets, compression, sizes and supported data layouts. Language tables have separate digests. A package path may select DLC instead of a disc map. Check the logged path before debugging an import.

## Diagnose a failure

| Symptom | Check first |
| --- | --- |
| No startup message | Confirm the build, environment override, setting and restart. |
| Original map loads | Check the selected path and filename. Confirm the launcher uses the expected data folder. |
| New level missing | Check metadata size (maximum 0x5300 bytes), chunk versions, filename stem, duplicate ID and catalog capacity. |
| Load fails before the match | Look for `modded maps:` messages about the declared file length, header, build, dependencies or tag table. |
| Only a particular asset fails | Compare against a tag-only edit. Check where the page is stored, its format and shared data dependencies. |

For a bug report, include the build, OS, editor version, original level, replacement or new ID, smallest edit that fails, and relevant log lines. Remove personal paths. Keep retail files, extracted assets and proprietary headers out of issues and commits.

## Contributor checks

Run `python port/tools/tests/forge_maps.py` with Clang available. You can pass additional paths to loose Xbox Forge BLFs. The test uses temporary data directories and checks automatic Xbox package extraction, byte-for-byte conversion, discovery, saving, metadata edits, invalid inputs and legacy PC imports. The [Xbox Chaos custom games archive](https://xboxchaos.haloman30.com/topic/4365-old-custom-games-wdownload-links/index.html) lists **Jenga Tower X** on Standoff, an example used for compatibility testing. Keep downloaded files outside source control.

On a machine suitable for gameplay testing, open a Forge variant on its base map, move an object, use **Save As**, restart and load the saved copy in both Forge and Custom Games. Verify that the change persisted and that the original remains available.

The synthetic tests in [modded_maps.cpp](port/tools/tests/modded_maps.cpp), [modded_storage.c](port/tools/tests/modded_storage.c) and [custom_map_image.c](port/tools/tests/custom_map_image.c) exercise layout bounds, BLF framing, filename validation, offline selection, map image candidate resolution/validation and retail fallback. Use the game target's C++ flags for the first and a host C compiler for the C tests. Each returns zero on success or the failing line number.

On a suitable test machine, compare a stock level, an unchanged editor resave, a single tag change, an expanded tag section, an imported resource, a new multiplayer ID and a campaign entry. Change maps repeatedly and restart with mods disabled to check retail isolation. Verify saves and films with the exact edited map and confirm both network modes remain unavailable while mods are active.
