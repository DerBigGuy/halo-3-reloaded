# Halo 3 Reloaded

Play the original **Halo 3 (2007)** natively on your PC, with online matchmaking on **Halo 3 Online**.

News, the leaderboard and service records are on **[halo3online.net](https://halo3online.net)**.
Chat with other players, find games and get help on our **[Discord](https://discord.gg/DdydM9xSZB)**.

<p align="center">
  <a href="https://discord.gg/DdydM9xSZB"><img src="https://img.shields.io/discord/1576359673190154441?label=Discord&amp;logo=discord&amp;logoColor=white&amp;color=5865F2" alt="Discord: people online"></a>
  <a href="https://halo3online.net"><img src="https://img.shields.io/badge/website-halo3online.net-608cac" alt="Website: halo3online.net"></a>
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

Use [Halo Reloaded](https://github.com/madebyjordan/halo-reloaded-launcher) to install Halo 3 or link an existing game on Windows, Linux or Mac. Windows and Linux also support the ODST campaign. In standalone releases with **Upgrade to Halo Reloaded**, select it and confirm to keep your profiles, settings and saves.

Once setup is complete, opening the copy listed in Halo Reloaded starts the game with your selected profile. You can close Halo Reloaded first. Switch profiles there before your next launch. To reopen game setup, hold **Shift** on Windows or **Option** on Mac, or pass `--setup` on Linux.

Choose **Menu → Profiles → Repair profile** and select your gamertag. Halo Reloaded [finds your local profiles and restores missing progress](https://github.com/madebyjordan/halo-reloaded-launcher#recover-a-profile).

### What you need

- **Windows 10 or 11** (64-bit), **64-bit Linux**, or **macOS 14.4 or later**
- **Graphics:** Linux requires Vulkan 1.3. Vulkan 1.3 is recommended on Windows, where Direct3D 11 and 12 are also available for testing. The Mac app includes MoltenVK for rendering through Metal.
- **Your Halo 3 disc image**: a `.iso` file, or a folder with the disc's files in it
- **About 12 GB** of free space
- *Optional:* the **Halo 3: ODST Disc 2** `.iso`. It adds the 13 extra multiplayer maps, which many online playlists need.

### Install on Windows

1. **[Download the game](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Windows-Portable.zip)** (`Halo3-Windows-Portable.zip`).
2. **Unzip it** somewhere you'll find it again, for example `Documents\Halo 3`.
3. **Open `Halo3.exe`.**
   If Windows shows a blue "Windows protected your PC" box, click **More info → Run anyway**. This appears because the game isn't signed by a paid certificate.
4. **Click "Add Halo 3 iso"** and choose your Halo 3 `.iso`.
   For the extra maps, choose **Add DLC → Choose ODST Disc 2** and select the `.iso`.
   For individual Halo 3 Marketplace packs, choose **Add DLC → Open Marketplace DLC folder**
   and copy the original STFS files directly into that folder. Restart the game after copying.
   The Disc 2 indicator only tracks the ODST installation.
5. **Wait for the one-time setup** (a few minutes), then click **Play**.
   Your gamertag is at the top left: click **Change** to pick another name. Turn on **Skip this screen** if you want the game to start straight away next time.

When a new version is out, an **Update available** button appears under the version number. Click it and the game downloads the update and restarts itself; **What's new** shows what changed. With "Skip this screen" on, updates install themselves when you start the game.

Prefer a normal installer with a Start menu shortcut? Download **[Halo3-Setup.exe](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Setup.exe)** instead and run it.

On a new Windows setup, the launcher extracts your ISO to `data\disc` beside `Halo3.exe`. The installer version keeps using an existing `%LOCALAPPDATA%\halo3\disc` folder and falls back to that location if it can't extract beside the launcher. Installed saves, profiles and settings stay in AppData. Updating or uninstalling the installed app leaves your extracted disc and user files in place.

**DualSense on Windows** works through Windows Raw Input over USB or Bluetooth. Cross, Circle, Square and Triangle correspond to A, B, X and Y in the game. Options opens the pause menu, Create acts as Back, and the PS button opens the Guide. Native input doesn't provide vibration. If Steam Input or another mapper supplies an Xbox controller, the game uses XInput first for that player slot.

### Install on Linux

1. **[Download the AppImage](https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-x86_64.AppImage)** (`Halo3-x86_64.AppImage`).
2. Make it runnable: right-click it → **Properties → Allow executing as program**, or run `chmod +x Halo3-x86_64.AppImage`.
3. Open it and choose your Halo 3 `.iso`, the same as on Windows.

The AppImage updates itself too. A Flatpak and a plain `.tar.gz` are also on the [release page](https://github.com/madebyjordan/halo-3-reloaded/releases/latest). Linux needs glibc 2.31 or newer (Ubuntu 20.04, Debian 11, Fedora 32 or later).

### Install on macOS

Look for `HaloReloaded.dmg` in [launcher releases](https://github.com/madebyjordan/halo-reloaded-launcher/releases). Open the disk image and drag **Halo Reloaded** into Applications. The same launcher works on Apple silicon and Intel. Open the installed app, select **Install Halo 3** and choose your own ISO or extracted disc folder. If only a beta is available, the launcher asks before installing it.

For a standalone install, use `Halo3-macos-arm64.dmg` on Apple silicon or `Halo3-macos-x86_64.dmg` on Intel. Open the disk image, drag **Halo 3** into Applications and choose **Set Up and Play**. ODST Disc 2 can add Halo 3 multiplayer maps. The ODST campaign and Firefight are unavailable on Mac.

If a release has no Mac downloads yet, see the [local build instructions](port/build/macos/README-macos.md#release-packages).
Your saves and prepared game data are in `~/Library/Application Support/Halo 3 macOS`.

### Check for updates

Windows and the Linux AppImage follow the channel shown at the top of the launcher. **Release** gets stable versions. A version tagged `-beta.` on [GitHub Releases](https://github.com/madebyjordan/halo-3-reloaded/releases) belongs to **Beta**.

Use **Check for update** on Windows or **Check for updates** in the AppImage. If your stable release is current, the launcher also tells you when a newer beta is available. Choose **Beta** to install it and follow future betas. Choose **Release** to return to the latest stable version, which can be older.

### Play online

1. Open the **Guide**: the Guide button on your controller, or the **Home** key on the keyboard.
2. Choose **Sign in to Halo 3 Online** and pick a gamertag.
3. Go to **Matchmaking** and pick a playlist, just like on Xbox Live.

You can invite friends into your party too. You don't need to set up your router.

**Windows beta** — If sign-in fails, try **Settings → Network → HTTPS Provider (Beta) → OpenSSL** and restart
the game. Both options use Windows certificate checks. To switch back, select **Windows (Schannel)** and restart.
When reporting a problem, include your Windows version, beta build, which option worked and the relevant
`live: HTTPS` lines from `halo3.log` before relaunching. Leave out account details and tokens.

### Controls and settings

- **Controllers** work out of the box. Up to 4 players can play split-screen on one PC.
- **Steam Deck and other controllers** can use **Settings → Controls → Guide Shortcut** if the system takes the Guide button. Turn on **Back + Start**, then hold Back and press Start to open the in-game Guide. The shortcut is off by default. Select **Quit to Desktop** in the Guide to exit using only the controller.
- **Keyboard and mouse** are fully supported, and every key can be changed.
- **Settings:** press **F1** (or Start) and open **Settings** for graphics, controls and audio.
**Bot Training Telemetry** defaults to **Match Summary** from beta.9. To opt out, select **Settings > Privacy > Bot Training Telemetry > Off** before playing. Existing saved choices are respected.

After eligible signed-in matches, summaries include match details, combat statistics, map positions and routes. Hosts also report bot navigation outcomes, including failed crossings, landing times and recovery attempts. The server links reports using a stable player hash and adds skill information. These reports help improve bot behaviour. **Full Recording** also shares match playback and requires a separate selection. High-resolution local diagnostic files stay on your PC.

- **Windows renderer:** In the launcher, open **Display** and select **Renderer**. **Auto** tries Vulkan first. Direct3D 12 and Direct3D 11 are experimental. Allow several minutes for shader setup on first use, especially on Direct3D 11. Both may stutter when you first encounter an effect or load a map. Return to Vulkan if performance is worse.
- **Frame pacing** can be adjusted under **Settings → Display**. VSync Auto waits for the display only at 30 FPS. On Windows, choose **VSync On** and match **FPS Cap** to your monitor's refresh rate to let the display pace the game. A 60 FPS cap also matches a 59.94 Hz display. With VSync Off the game uses its own timer.

### Multiplayer colours

With Extended Colors enabled, Black and Zombie are shared with updated players in lobbies and games. Older players and compact session previews use Jet Black and White as fallbacks. A player can see the new colours without turning on the extended picker.

### Graphics and crash logs

On Windows and Linux, if a graphical launch fails, check `halo3.log` in your data folder. The launcher also saves up to the last 256 KiB as `last-failed-halo3.log` when it can, so a successful restart won't erase the previous failure. Exit 88 means graphics could not start. Exit 89 means the graphics device was lost during play.

### Compatible shaders

On Windows and Linux, some Vulkan devices have fewer sampler slots than the standard shader pack needs. If the selected device supports the alternate format, the bundled launcher prepares compatible shaders from your installed maps and retries once. Keep the disc folder connected during preparation. If it fails, check the game data folder’s `setup.log`. The previous pack stays in place. Custom shader packs are managed separately.

### Controls and PC settings

To share a key or mouse button, open **Start Menu → Settings → Game Controls → Keyboard & Mouse** and assign the same input to **Zoom** and **Vehicle Boost**. It zooms on foot or when using a passenger weapon and boosts when driving. The default bindings stay the same.

Select **Reset PC Defaults** twice to confirm, or move off the row to cancel. This keeps your keyboard and mouse bindings and any Bot Training Telemetry opt-out.

### Xbox 360 saves

With the game closed and setup complete, choose **Import 360 content** on Windows or **Import 360** on Linux. Select the folder containing your original Halo 3 saves. You can also copy the packages into **`import/` inside your Halo 3 data folder**.

Start the game and sign in to import Forge maps, game variants and screenshots. Xbox 360 films and clips can be copied but may appear damaged in Theater and cannot be played. See [Xbox 360 save imports](MODDING.md#xbox-360-save-imports) for supported files and profile behaviour.

### Xbox 360 Forge maps

Put an original Xbox 360 Halo 3 `usermap…` save or a plain Forge `.blf` in **`forge/` inside your Halo 3 data folder**, then restart and choose the variant in Forge or Custom Games. The game extracts a `.blf` beside the original save automatically. Install its base map first. **Save As** creates a single big-endian `.blf` you can share. See [Forge map locations and formats](MODDING.md#xbox-360-forge-maps).

### Offline map mods

Open **Start Menu → Settings → Network → Modded Maps**, turn it on, then restart the game. You can also set `HALO3_MODDED_MAPS=1` for a single launch. Halo 3 Online and System Link stay disabled for that session.

Put trusted Xbox 360 Halo 3 maps in **`mods/maps/` inside your data folder**. A file with the same name as a disc map replaces it for that session. New levels also need a matching Xbox 360 `.mapinfo` in `mods/maps/info/`. See the [offline map modding guide](MODDING.md) for folder locations, supported formats and troubleshooting.

Turn off **Modded Maps** and restart to play online again. If you edited the disc folder directly, restore the originals first. **Repair game files** can replace edits there.

### Help

Choose **Repair game files** on Windows or **Repair Files** on Linux at the bottom of the launcher if the game won't start or a map won't load. On Windows, hold **Shift** while opening Halo 3 if you normally skip the launcher.

Repair checks the game maps, installed ODST maps, and generated game data. It asks for your own Halo 3 or ODST Disc 2 ISO if it needs to replace disc files. The first check on an older install can take a few minutes while it rebuilds shaders. Your saves, profiles and settings stay in place.

On Windows, **Repair game files** also checks the launcher, updater and setup tools. It can restore the updater and version file offline when they match the launcher's built-in copies. Other damaged program files need a verified download of the same release. Repair checks the selected update channel separately. A failed update check won't stop the game data scan. You choose whether to install an offered update.

If you still need help, select **Repair report** below the version number in the same window. Review the results and choose **Yes** to copy them for support. The report includes the build, update channel, folder permissions, available space and any signs of a second installation or interrupted update. It leaves out personal paths and profile names. Nothing is sent automatically.

On Linux, reinstall the AppImage or Flatpak if the application itself is damaged.

| Problem | What to try |
| --- | --- |
| The game won't start or shows a graphics error | Update your graphics drivers. On Windows, try another renderer in the launcher. Linux requires Vulkan 1.3. |
| It says the disc is bad or not found | Make sure it's a full Halo 3 `.iso` copied from your own disc, not a partial download. |
| Matchmaking doesn't find a game | Try a busier playlist, or invite a friend. Some playlists need the ODST extra maps. |
| Where are my saves? | Zip download: in the `data` folder next to `Halo3.exe`. Installer: `%LOCALAPPDATA%\halo3`. Linux: `~/.local/share/halo3`. |
| How do I uninstall? | Zip download: delete the folder (this deletes your saves too). Installer: Windows Settings → Apps → "Halo 3 Reloaded". |

**Can I play with people on Xbox 360?** No. Halo 3 Online is only for PC players.

**Can I play with people on other PC ports of Halo 3?** Yes. They can join Halo 3 Online by changing one setting in their game: see [halo3online.net/connect](https://halo3online.net/connect).

---

## Verify a Windows download

For releases with a verification report, open **Halo Reloaded → Menu → Help → About & verification**
to check installed Halo 3 files against the local manifest. To compare against the public release,
download `Halo3-Windows-files.sha256` from the same tag and follow the
[verification instructions](port/build/container/VERIFICATION.md). The report lists the source
commit, package hashes, build inventory and checks performed.

## About this project

This is a native 64-bit PC port of retail Halo 3, built from a 100% byte-matching decompilation of the original game (`default.xex`, Title ID `4D5307E6`). It doesn't use any SDKs, MCC files or bundled game assets. Everything comes from this repository plus your own disc.

It began as a fork of [summers-aaron/halo-3](https://github.com/summers-aaron/halo-3) and is now developed on its own, with its own online service.

### Features

- **Native 64-bit PC runtime:** pure `x86_64` Windows and Linux (Wayland/X11, `GLIBC 2.31+`) executables with zero function stubs and no third-party DLLs.
- **Vulkan 1.3 renderer:** ahead-of-time shader compilation (`xenos_spirv` / `shaderpack`), `VK_EXT_graphics_pipeline_library`, persistent pipeline caches, 4K and ultrawide resolutions, 240+ Hz or uncapped frame interpolation, cleanroom HD fonts, shadows up to 2048, draw distance up to 4×, and 16× anisotropic filtering.
- **PC settings and input:** settings built into the in-game Start Menu (`F1` / Start → Settings), fully rebindable keyboard and mouse with matching on-screen prompts and raw mouse-look, plus 1–4 gamepads with rumble.
- **Audio and voice:** WASAPI (Windows) and PulseAudio/ALSA (Linux) stereo or 5.1 output, XMA2 decoding, reverb/EQ/limiter DSP, and microphone voice chat.
- **Bot voice commands (opt-in):** in team games you host, say "follow me", "cover me", "hold there", "get on the gun", "let me drive" or "get out" to direct your team's bots. Look at a bot to talk to just that one, or say "everyone". Recognition runs offline against a fixed list of phrases, with no AI service. Put the Vosk library (`libvosk.dll` / `libvosk.so` / `libvosk.dylib`) and an English Vosk model folder named `voice-model` beside `halo3.ini`, then turn on Start Menu → Settings → Audio → Bot Voice Commands.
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
| `--renderer auto\|vulkan\|d3d12\|d3d11` | Renderer (Windows) |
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
