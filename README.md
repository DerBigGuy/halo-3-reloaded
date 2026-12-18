# Halo 3 Reloaded

Play the original **Halo 3 (2007)** natively on your PC, with online matchmaking on **Halo 3 Online**.

News, the leaderboard and service records are on **[haloreloaded.net](https://haloreloaded.net)**.
Chat with other players, find games and get help on our **[Discord](https://discord.gg/DdydM9xSZB)**.

<p align="center">
  <a href="https://discord.gg/DdydM9xSZB"><img src="https://img.shields.io/discord/1576359673190154441?label=Discord&amp;logo=discord&amp;logoColor=white&amp;color=5865F2" alt="Discord: people online"></a>
  <a href="https://haloreloaded.net"><img src="https://img.shields.io/badge/website-haloreloaded.net-608cac" alt="Website: haloreloaded.net"></a>
</p>

<p align="center">
  <a href="https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Windows-Portable.zip"><b>⬇ Download for Windows</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-x86_64.AppImage"><b>⬇ Download for Linux</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/madebyjordan/halo-3-reloaded/releases/latest">Release notes</a>
</p>

> You need your own copy of Halo 3 for Xbox 360 (as a disc image). No game files are included here.

---

## Get playing

### What you need

- **Windows 10 or 11** (64-bit), or **64-bit Linux**
- **A graphics card that supports Vulkan 1.3**. Most cards from the last several years do. Update your graphics drivers first.
- **Your Halo 3 disc image**: a `.iso` file, or a folder with the disc's files in it
- **About 12 GB** of free space
- *Optional:* the **Halo 3: ODST Disc 2** `.iso`. It adds the 13 extra multiplayer maps, which many online playlists need.

### Install on Windows

1. **[Download the game](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Windows-Portable.zip)** (`Halo3-Windows-Portable.zip`).
2. **Unzip it** somewhere you'll find it again, for example `Documents\Halo 3`.
3. **Open `Halo3.exe`.**
   If Windows shows a blue "Windows protected your PC" box, click **More info → Run anyway**. This appears because the game isn't signed by a paid certificate.
4. **Click "Add Halo 3 iso"** and choose your Halo 3 `.iso`.
   For the extra maps, click **"Add DLC"** and choose the ODST Disc 2 `.iso`. You can do that now or any time later.
5. **Wait for the one-time setup** (a few minutes), then click **Play**.
   Your gamertag is at the top left: click **Change** to pick another name. Turn on **Skip this screen** if you want the game to start straight away next time.

When a new version is out, an **Update available** button appears under the version number. Click it and the game downloads the update and restarts itself; **What's new** shows what changed. With "Skip this screen" on, updates install themselves when you start the game.

Prefer a normal installer with a Start menu shortcut? Download **[Halo3-Setup.exe](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Setup.exe)** instead and run it.

### Install on Linux

1. **[Download the AppImage](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-x86_64.AppImage)** (`Halo3-x86_64.AppImage`).
2. Make it runnable: right-click it → **Properties → Allow executing as program**, or run `chmod +x Halo3-x86_64.AppImage`.
3. Open it and choose your Halo 3 `.iso`, the same as on Windows.

The AppImage updates itself too. A Flatpak and a plain `.tar.gz` are also on the [release page](https://github.com/madebyjordan/halo-3-reloaded/releases/latest). Linux needs glibc 2.31 or newer (Ubuntu 20.04, Debian 11, Fedora 32 or later).

### Play online

1. Open the **Guide**: the Guide button on your controller, or the **Home** key on the keyboard.
2. Choose **Sign in to Halo 3 Online** and pick a gamertag.
3. Go to **Matchmaking** and pick a playlist, just like on Xbox Live.

You can invite friends into your party too. You don't need to set up your router.

### Controls and settings

- **Controllers** work out of the box. Up to 4 players can play split-screen on one PC.
- **Keyboard and mouse** are fully supported, and every key can be changed.
- **Settings:** press **F1** (or Start) and open **Settings** for graphics, controls and audio.

### Help

| Problem | What to try |
| --- | --- |
| The game won't start or shows a graphics error | Update your graphics drivers. Your card must support Vulkan 1.3. |
| It says the disc is bad or not found | Make sure it's a full Halo 3 `.iso` copied from your own disc, not a partial download. |
| Matchmaking doesn't find a game | Try a busier playlist, or invite a friend. Some playlists need the ODST extra maps. |
| Where are my saves? | Zip download: in the `data` folder next to `Halo3.exe`. Installer: `%LOCALAPPDATA%\halo3`. Linux: `~/.local/share/halo3`. |
| How do I uninstall? | Zip download: delete the folder (this deletes your saves too). Installer: Windows Settings → Apps → "Halo 3 Reloaded". |

**Can I play with people on Xbox 360?** No. Halo 3 Online is only for PC players.

**Can I play with people on other PC ports of Halo 3?** Yes. They can join Halo 3 Online by changing one setting in their game: see [haloreloaded.net/connect](https://haloreloaded.net/connect).

---

## About this project

This is a native 64-bit PC port of retail Halo 3, built from a 100% byte-matching decompilation of the original game (`default.xex`, Title ID `4D5307E6`). It doesn't use any SDKs, MCC files or bundled game assets. Everything comes from this repository plus your own disc.

It began as a fork of [summers-aaron/halo-3](https://github.com/summers-aaron/halo-3) and is now developed on its own, with its own online service.

### Features

- **Native 64-bit PC runtime:** pure `x86_64` Windows and Linux (Wayland/X11, `GLIBC 2.31+`) executables with zero function stubs and no third-party DLLs.
- **Vulkan 1.3 renderer:** ahead-of-time shader compilation (`xenos_spirv` / `shaderpack`), `VK_EXT_graphics_pipeline_library`, persistent pipeline caches, 4K and ultrawide resolutions, 240+ Hz or uncapped frame interpolation, cleanroom HD fonts, shadows up to 2048, draw distance up to 4×, and 16× anisotropic filtering.
- **PC settings and input:** settings built into the in-game Start Menu (`F1` / Start → Settings), fully rebindable keyboard and mouse with matching on-screen prompts and raw mouse-look, plus 1–4 gamepads with rumble.
- **Audio and voice:** WASAPI (Windows) and PulseAudio/ALSA (Linux) stereo or 5.1 output, XMA2 decoding, reverb/EQ/limiter DSP, and microphone voice chat.
- **Co-op and multiplayer:** 1–4 player split-screen, 4-player Campaign co-op, System Link LAN over UDP, and online matchmaking on **Halo 3 Online** with NAT hole-punching, relay fallback and host migration.
- **Retail assets and DLC:** unmodified retail `.map` files and STFS DLC packages are converted at load time.

### Building from source

You need an extracted retail Halo 3 disc (`default.xex`, `maps/`, `bink/`). No copyrighted assets, maps, shaders or binaries are stored in this repository.

Build inside the pinned container image (Debian 11 + LLVM 22 + MinGW-w64 + Odin) using `podman` or `docker`:

```bash
HALO3_DISC=/path/to/halo3-disc ./port/build/container/build.sh linux
HALO3_DISC=/path/to/halo3-disc ./port/build/container/build.sh windows
HALO3_DISC=/path/to/halo3-disc ./port/build/container/build.sh release
```

Individual package targets: `appimage`, `flatpak`, `windows-exe`, `windows-zip`. Pass `CLEAN=1` for a full rebuild.

**Running the Linux packages from the command line:**

```bash
# AppImage
chmod +x Halo3-x86_64.AppImage
./Halo3-x86_64.AppImage [/path/to/Halo3.iso]

# Flatpak
flatpak install --user Halo3-x86_64.flatpak
flatpak run io.github.summers_aaron.Halo3
```

### Launch options

Most settings are in-game under **Start Menu → Settings** and saved to `halo3.ini`. Run with `--help` for the full list of flags.

| Flag | What it does |
| --- | --- |
| `--iso PATH` / `--disc PATH` | Retail `.iso` (XGD2/Redump, XGD3, raw XISO) or extracted disc folder (`HALO3_DISC`) |
| `--data PATH` | Saves, profiles, `dlc/` and caches (`%LOCALAPPDATA%\halo3` on Windows, `~/.local/share/halo3` on Linux) |
| `--res WxH`, `--window-mode windowed\|borderless\|fullscreen`, `--fps N` | Display |
| `--players 1..4`, `--coop-4p` | Local split-screen and 4-player Campaign co-op |
| `--live URL`, `--lan` | Online server address, or System Link LAN |

### Running your own server

The Halo 3 Online server is in [`server/`](server/). It's a single Node.js file with no dependencies and runs on a free cloud VM. See [`server/README.md`](server/README.md) for setup.

### Repository layout

```text
halo-3/
├── tu/               # Decompiled Halo 3 C++ translation units
├── include/          # Game C++ headers
├── metadata/         # Link-time symbol and data-owner tables
├── server/           # Halo 3 Online server (accounts, matchmaking, relay, playlists)
└── port/
    ├── build/        # CMake build, toolchains, link scripts, container build
    ├── probe/        # PC port runtime hooks and UI/input extensions
    ├── sdk/          # Native PC platform layer (Vulkan 1.3, audio, input, networking, Guide)
    ├── data/         # Load-time .map byte-swapper, texture converter, cleanroom HD fonts
    ├── shaders/      # Shader pack loader and HLSL sources
    ├── packaging/    # Linux/Windows GUI launchers, AppImage, Flatpak, NSIS installer
    └── tools/        # Build and asset tools (xiso, xex2pe, shaderpack, xenos_spirv, stubgen, datagen)
```

### License

Halo 3 Reloaded builds on [Aaron Summers's Halo 3 port](https://github.com/summers-aaron/halo-3). The upstream code keeps its original amended MIT licence.

You're welcome to reuse our fixes. If you redistribute all or a substantial part of any Reloaded contribution covered by [LICENSE](LICENSE), keep the applicable notices and include this credit with your distribution.

> [Halo 3 Reloaded by Jordan (@madebyjordan)](https://github.com/madebyjordan/halo-3-reloaded)

For a source repository, put the credit in the root README, CREDITS or NOTICE file. For a standalone patch, include it in the patch or commit message. For a binary, use the accompanying documentation, licence file or in-app credits.

This is a fan project and isn't affiliated with or endorsed by Microsoft, Xbox Game Studios, Bungie or 343 Industries. Halo is a trademark of Microsoft.
