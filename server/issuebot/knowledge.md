# Halo 3 Reloaded: help bot knowledge

Last updated: 2026-12-09.

## 0. Quick facts

- **Current stable version: v0.20.2**, released 2026-12-09. If someone is on an older version, the first step is usually to update. Many old problems are fixed in newer versions. Section 5 says which.
- **Current beta: v0.21.0-beta.5**, released 2026-12-09. It is invite-only, Windows only, and includes Title Update 2. Beta players only play online with other beta players.
- **Halo 3 Reloaded** is the game and its launcher. **Halo 3 Online** is its online service (accounts, matchmaking, friends, stats). **halo3online.net** is the website (news, service records, leaderboard, how to play).
- Older installs may show the old name "Halo 3 (Native PC Port)". The repo used to be `madebyjordan/halo-3`, and old links still redirect. Since v0.19.0 it is called Halo 3 Reloaded. Install folders, shortcuts, saves and settings did not move when the name changed.
- **Sister project: ODST Reloaded** (Halo 3: ODST). It has its own releases at https://github.com/madebyjordan/odst-reloaded/releases/latest. It shares Halo 3 Online sign-ins with Halo 3 Reloaded on the same PC.
- Releases page: https://github.com/madebyjordan/halo-3-reloaded/releases/latest
- Setup guide: https://github.com/madebyjordan/halo-3-reloaded#get-playing
- Website: https://halo3online.net

---

## 1. What the game is and what players need

Halo 3 Reloaded plays the original Halo 3 (2007, the Xbox 360 game) natively on PC. It includes online matchmaking on Halo 3 Online. It is a free fan project and is not affiliated with Microsoft, Xbox Game Studios, Halo Studios, 343 Industries or Bungie.

### What you need

- **Your own copy of Halo 3 for Xbox 360, as a disc image.** No game files are included in the download.
  - This is a `.iso` file of the retail Halo 3 disc, or a folder with the disc's files in it.
  - A folder only counts if it has `default.xex` and `maps\mainmenu.map` in it.
  - The ISO must be a full image copied from your own disc, not a partial download.
- **Optional: the Halo 3: ODST Disc 2 `.iso`** (the multiplayer disc, also called Halo 3: Mythic).
  - It adds the 13 extra multiplayer maps (the DLC maps).
  - Many online playlists need these maps.
- **Windows 10 or 11 (64-bit), or 64-bit Linux.**
  - Linux needs glibc 2.31 or newer, for example Ubuntu 20.04, Debian 11, Fedora 32 or later.
- **A graphics card that supports Vulkan 1.3.** Most cards from the last several years do. Update the graphics drivers first.
- **About 12 GB of free disk space.**

Never help anyone get game files they don't own. The bot must not point to ISO downloads.

### Mac, Xbox and other platforms

- **Mac:** there is no Mac version. No release has a Mac download.
- **Xbox 360:** you cannot play with people on Xbox 360. Halo 3 Online is for PC players only.
- **Other PC ports of Halo 3** can join Halo 3 Online by changing one setting. See section 4.

### Which download to pick

Every release on GitHub has these files. Each also has a matching `.sha256` checksum file, which is only for checking the download isn't damaged.

| File | Who it's for |
|---|---|
| `Halo3-Windows-Portable.zip` | **Windows, easiest.** Unzip it and open `Halo3.exe`. |
| `Halo3-Setup.exe` | Windows, if you prefer a normal installer with a Start menu shortcut. |
| `Halo3-x86_64.AppImage` | **Linux, easiest.** Make it executable and open it. |
| `Halo3-x86_64.flatpak` | Linux, Flatpak format. |
| `Halo3-v<version>-Linux-x86_64.tar.gz` | Linux, plain archive, for example for systems without FUSE. |

- Direct links to the newest release:
  - https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Windows-Portable.zip
  - https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-Setup.exe
  - https://github.com/madebyjordan/halo-3-reloaded/releases/latest/download/Halo3-x86_64.AppImage
- **Recomp Launcher:** the game is also listed on Recomp Launcher (https://recomplauncher.com). A copy run by Recomp Launcher keeps its own data folder and does not update itself.

---

## 2. Installing, updating and where files are kept

### Install on Windows (zip)

1. Download `Halo3-Windows-Portable.zip`.
2. Unzip it somewhere you'll find it again, for example `Documents\Halo 3`.
3. Open `Halo3.exe`.
   - If Windows shows a blue "Windows protected your PC" box, click **More info**, then **Run anyway**.
   - The box appears because the game isn't signed with a paid certificate.
4. Click **Add Halo 3 iso** and choose your Halo 3 `.iso`. You can also drop the `.iso`, or a disc folder, onto the launcher window.
5. Optional: click **Add DLC** and choose the ODST Disc 2 `.iso`. You can do this now or any time later.
6. Wait for the one-time setup. It takes a few minutes. Then click **Play**.

Your gamertag is at the top left of the launcher. Click **Change** to pick another name.

### Install on Windows (installer)

- Run `Halo3-Setup.exe`. It installs for your user only and needs no admin rights.
- Default install folder: `%LOCALAPPDATA%\Programs\Halo 3`.
- It adds a Start menu folder **Halo 3** with:
  - **Halo 3**
  - **Halo 3 Setup** (opens the launcher's setup screen)
  - **Uninstall Halo 3**
- It can add an optional desktop shortcut.

### Install on Linux

1. Download `Halo3-x86_64.AppImage`.
2. Make it runnable: right-click it, then **Properties**, then **Allow executing as program**. Or run `chmod +x Halo3-x86_64.AppImage`.
3. Open it and choose your Halo 3 `.iso`.

Flatpak:

```
flatpak install --user Halo3-x86_64.flatpak
flatpak run io.github.summers_aaron.Halo3
```

### Portable mode (Windows zip) vs installed

- The zip contains a file called `portable.txt`. When `portable.txt` is next to `Halo3.exe`, the game is in **portable mode**: it keeps everything in a `data` folder next to `Halo3.exe`. That includes saves, profiles, sign-ins, settings and logs.
- **Without `portable.txt`** (for example the installer), data goes in `%LOCALAPPDATA%\halo3`, and settings go in `%APPDATA%\Halo3\halo3.ini`.
- **The zip and the installer are two separate copies with separate data.** A player who has both can see different profiles and settings depending on which one they start. That looks like profiles "disappearing".
- **Uninstalling:**
  - Zip: delete the folder. This deletes your saves too, because they are inside it.
  - Installer: Windows Settings, then Apps, then "Halo 3 Reloaded". Older installs may show the name "Halo 3 (Native PC Port)". The uninstaller keeps `%LOCALAPPDATA%\halo3` and `%APPDATA%\Halo3\halo3.ini`.

### Updating

- **The game updates itself.**
  - When the launcher window opens, it checks for a new version.
  - If one exists, an orange **Update available** button appears under the version number at the top right.
  - Click it and the launcher downloads the update, installs it and restarts itself.
  - **What's new** (under the button) shows what changed.
- **With "Skip this screen" on**, updates install by themselves when you start the game.
- **Check for update** (under the version number) checks by hand.
- **On Linux,** the AppImage updates itself when it starts. It needs `curl`, `python3`, `sha256sum` and `flock`, plus a writable AppImage file and folder. Otherwise it quietly skips the update. Flatpak and tar.gz do not update themselves: download the new release.
- **Manual update:** download the newest release and use it in place of the old one.
  - For the zip, unzip the new files over the old folder, keeping the `data` folder.
  - For the installer, run the new `Halo3-Setup.exe`.
- **The updater picks the right file:** `Halo3-Setup.exe` for installed copies and the zip for zip copies. It checks the download, and if anything fails it rolls back. "Nothing was changed" means the old version is still intact.
- **Test or dev builds never update themselves.** The message is "This is a test build, so it does not update itself."
- **Everyone in a lobby should be on the same version.** Some features only work when everyone has the newest version, for example the DLC maps in playlists and friends features.

### The beta

- **Anyone can try the beta.** No access code is needed any more.
- **Windows:** open the **Version box** (the small dropdown next to **Check for update**) and choose **Beta**. The launcher downloads and installs the newest beta build straight away. It then stays up to date by itself.
- **Linux (AppImage):** click **Beta** in the **Release | Beta** switch at the top right of the launcher window. It downloads the beta, then the launcher opens again on it. The AppImage file and its folder must be writable, as for normal updates.
- To go back, choose **Release** the same way. Switching back is safe; your profile, rank and saved files carry over.
- The beta builds are also on the GitHub Releases page, marked **Pre-release**. A copy installed from one of them follows the beta by itself.
- **Older launchers (v0.20.3 and before)** have no Beta choice (on Windows they show **Have an access code?**, which is no longer used). Update to v0.20.4 or later, or download the newest Pre-release from GitHub.
- **What the current beta (v0.21.0) changes:**
  - It has Title Update 2: Bungie's last gameplay fixes, ranks per playlist and the Mythic playlists set up Bungie's way.
  - **While on the beta you only play online with other beta players.** People on the normal release can't join your games, and you can't join theirs.
  - Films saved before this update still open in Theater, but might not play back exactly right.
- The Flatpak and the Linux .tar.gz can't follow the beta (they never update themselves). Use the AppImage, or download the beta's .tar.gz from the Pre-release by hand.
- A PC on a beta moves back to the release automatically when a release catches up with the beta.

### Where the game keeps its files

**Windows data folder.** The launcher's **Open data folder** link opens it.

- Portable zip: `<game folder>\data`, for example `Halo3-Windows-Portable\data`.
- Installer: `%LOCALAPPDATA%\halo3`. This folder is hidden. Paste `%LOCALAPPDATA%\halo3` into the File Explorer address bar, or press Win+R and paste it. It is Local, not Roaming.
- Recomp Launcher: in Recomp Launcher click "Player profiles", then go up one folder.

What's in the data folder:

| File or folder | What it is |
|---|---|
| `halo3.log` | The game's log. Replaced every time the game starts. |
| `setup.log` | Log of the launcher's setup (disc copy, unpacking, shader build). Replaced on each setup. |
| `import.log` | Log of **Import saves** (beta launcher only). |
| `profiles\` | Your game profiles: settings, controls, achievements, campaign progress. |
| `live_account.<gamertag>.<code>.json` | Your Halo 3 Online sign-in. **This file is your online account.** Older builds may also have `live_account.json`. |
| `launcher.ini` | Launcher choices: gamertag, skip screen, disc path, Release or Beta. |
| `disc\` | The game copied from your disc. |
| `dlc\odst_mythic\` | The extra maps. |
| `shaders\` | The built shaders. |
| `default.pe` | The game's unpacked program. |
| `pipeline_cache.bin` | Graphics cache. |
| `halo3.ini` | Settings, in portable copies only. |

**Settings file `halo3.ini`:**

- Installed copy: `%APPDATA%\Halo3\halo3.ini` (Roaming).
- Portable zip: `<game folder>\data\halo3.ini`.
- Recomp Launcher: in its own data folder.
- Linux: `~/.config/halo3/halo3.ini`.
- Flatpak: `~/.var/app/io.github.summers_aaron.Halo3/config/halo3/halo3.ini`.
- Sections: `[display]`, `[audio]`, `[network]`, `[paths]`, `[input]`, `[bindings]`.
- Most settings can be changed in game, so players rarely need to edit the file. If someone does edit it, they should close the game first.

**Shared folder for both games:**

- `%LOCALAPPDATA%\halo3online\accounts` holds copies of your Halo 3 Online sign-ins, shared between Halo 3 Reloaded and ODST Reloaded (v0.20.0 and later).
- Linux: `~/.local/share/halo3online/accounts`.
- `%LOCALAPPDATA%\halo3online\installs.txt` lists this PC's copies of the game.

**Linux data folder:**

- `~/.local/share/halo3`, or `$XDG_DATA_HOME/halo3` if that is set.
- Flatpak: `~/.var/app/io.github.summers_aaron.Halo3/data/halo3`.
- `halo3.log` is only written there when the game is started without a terminal. From a terminal, the log prints in the terminal.

**Crash information:**

- There are no separate crash dump files.
- When the game crashes, the crash is written at the end of `halo3.log`, as a line starting `port: exception 0x` followed by a stack trace.
- `halo3.log` is only written when the game is started through the launcher (`Halo3.exe` or its shortcut).

---

## 3. The launcher and the in-game settings

### Windows launcher (Halo3.exe)

**Top row (every screen):**

- **Left: your gamertag**, with **Change** under it. Click **Change** to type another gamertag.
  - If more than one gamertag is saved on the PC, **Change** opens a list of them, plus **New gamertag...**.
  - The gamertag picks which profile the game opens. On the stable launcher it shows "Player 1" when none is chosen.
  - A gamertag starts with a letter and has up to 15 letters, numbers and single spaces.
- **Middle:** the title "HALO 3 RELOADED".
- **Right:** the version number, with **Check for update** or **Update available** and **What's new** under it, and the **Version box** (Release or Beta).

**Start screen (no game set up yet):**

- **Add Halo 3 iso:** choose your Halo 3 `.iso`.
- **Add DLC:** choose the ODST Disc 2 `.iso`. It shows "DLC added" when done.
- **Finish setting up:** appears when a disc is already copied but setup didn't finish.
- **Open data folder:** appears after an error. `setup.log` in that folder says what went wrong.

**Work screen (setup or update running):**

- A progress bar with steps:
  1. "Copying Halo 3 from your disc image"
  2. "Preparing the game"
  3. "Building shaders"
  4. "Adding the extra maps"
- **Cancel** stops it. A cancelled or failed setup keeps the previous working setup.

**Ready screen:**

- **Play.**
- **Add DLC** / **DLC added.**
- **Change disc image:** choose a different Halo 3 `.iso`. The game is copied from it again.
- **Rebuild shaders:** "Try this if the picture looks wrong after a graphics driver update. It takes a few minutes."
- **Open data folder:** where saves, settings and logs are.
- **Skip this screen** (checkbox): starts the game straight away next time.
  - To see the launcher again, **hold Shift while starting the game**.
  - The installer's **Halo 3 Setup** Start menu shortcut also opens it.
- **Import saves** (beta launcher, v0.21.0-beta.4 and later only):
  - Brings in your profile, sign-in and settings from another copy of the game or a backup folder.
  - Files it replaces are kept in `import-backup-<time>` in the data folder.
  - The beta launcher also fills a brand-new copy automatically from the copy you used last.

**Keys in the launcher:** Tab and the arrow keys move around, Enter presses Play, and Esc backs out or closes.

### Linux launcher

It is a simpler setup window with these buttons:

- **Select .ISO...** / **Change .ISO...**
- **Disc Folder...**
- **Play Halo 3**
- **Rebuild Shaders**
- **Open Data Folder**
- **Add ODST Disc 2 DLC**
- A **Gamertag** box
- **Skip launcher (run with --setup to re-open)**

The Linux launcher has no update button, What's new or Import saves. The AppImage still updates itself at start. Its **Release | Beta** switch (top right, AppImage only) picks what it follows.

### Launch options (for advanced players)

Run `Halo3.exe --help` for the full list. Useful ones:

| Option | What it does |
|---|---|
| `--setup` | Open the launcher screen (same as holding Shift). |
| `--res WxH` | Display resolution. |
| `--window-mode windowed`, `borderless` or `fullscreen` | Display mode. |
| `--fps N` | Frame rate cap. |
| `--rebuild-shaders` | Rebuild the shaders. |
| `--reextract` | Copy the disc again. |
| `--no-update` | Skip the update check. |
| `--data PATH` | Use a different data folder. |
| `--gamertag NAME` | Play as this gamertag. |

- A launch option wins over the in-game setting. The setting then shows as locked: "Set for this launch by HALO3_...: a launch option wins over the settings."
- Environment variables starting `HALO3_` do the same. For example, `HALO3_NO_UPDATE=1` turns updates off.

### Controls

- **Controllers** work out of the box. Up to 4 players can play split-screen on one PC.
- **Keyboard and mouse** are fully supported, and every key can be changed.
- **Keys that matter:**
  - **F1** works as the Start button and opens the Start menu, with Settings.
  - **Home** or the **` (backtick/tilde)** key opens the **Guide**. On a controller, use the Guide button.
  - **Esc** is the pause menu in game.
  - **Tab** is the scoreboard.
- **The Guide** has these things:
  - **Sign in to Halo 3 Online**
  - **Friends**
  - **Party**, **Messages**, **Recent Players** and **Help** in the updated Guide
  - **Quit Game**
  - profiles (**Create Profile**, **Sign in as Guest**, **Sign Out**)
- **Main menu:** there is also a **Guide** shortcut next to Settings. On a controller, press B. It has **Quit Game**, so controller players can quit without a keyboard (since v0.16.0).
- **In the beta (not in a release yet):**
  - The main menu has a **Quit** item below Theater that closes the game.
  - **Lower your weapon** in any game, online too: press **D-pad down** (or the **Down arrow** key). Press it again, or fire, to raise it. D-pad down no longer starts team voice chat; D-pad up, left and right still do.
  - F1, Home and ` can be changed like any other key, on Game Controls' keyboard map.
  - **Game Controls** has two views, **Controller** and **Keyboard & Mouse** (switch with LB / RB, Q / E or the arrows). The keyboard view is a clickable keyboard map: click a key, then press the key you want the action on.
- **Default keyboard keys (Modern preset):**

| Action | Key |
|---|---|
| Move | W A S D |
| Jump | Space |
| Crouch | Left Ctrl |
| Fire | Left mouse |
| Zoom | Right mouse |
| Melee | F |
| Grenade | G |
| Reload | R |
| Action / enter vehicle | E |
| Equipment | Q |
| Switch weapon | 1 or mouse wheel |
| Switch grenade | 2 |
| Flashlight | V |
| Vehicle boost | Left Shift |
| Scoreboard | Tab |
| Pause | Esc |

- **Classic preset:** grenade is on the right mouse button and zoom on the middle button.

### In-game settings

Open them with **F1** (or Start), then **Settings**. Every setting shows a hint ending in one of these:

- "Applies now."
- "Applies when Halo 3 starts."
- "Restart Halo 3 to apply the change."

Defaults are listed first. The `halo3.ini` key is given in brackets.

**Display**

- **Window Mode:** Fullscreen (default), Borderless, Windowed. [`window_mode`]
- **Resolution** controls the size the game renders at. [`resolution`]
  - **Original (1152x640)** is the default. **Native Display** uses the monitor's own resolution.
  - 21:9 widens the view; menus and the HUD stay 16:9.
- **Resolution Scale** offers 1x, 2x and 3x when Resolution is set to **Original (1152x640)**. Restart the game to apply it. Older builds list this under Graphics. [`res_scale`]
- **Brightness** has five levels, with Default in the middle. **Subtitles** offers Auto, On and Off. Auto shows subtitles when the cinematic audio language differs from the game language.
  - Older builds keep both under **Screen Settings**. These use the game's own preferences and are unaffected by **Reset PC Defaults**.
- **FPS Cap:** 60 (default), 30, 120, 144, 240, Uncapped. Above 30, the frames between the game's ticks are blended. [`fps_cap`]
- **VSync:** Auto (default; on at 30 FPS, off above), On, Off. [`vsync`]
- **In the beta (not in a release yet):**
  - **Aspect Ratio:** Auto (Display) (default), 16:9, 16:10, 21:9 (Ultrawide). It picks the shape of the Resolution presets; the game draws at whatever resolution is set. [`aspect_ratio`]
  - **Resolution** then lists Original (1152x640), 540p to 4K in that shape, and Native Display (your screen's own size).

**Graphics**

- **Anti-Aliasing** offers Off (Original), FXAA and SMAA on Vulkan. It smooths jagged 3D edges while keeping the HUD and text sharp. [`antialiasing`]
- Menus, the HUD and the Guide use native-resolution text automatically. Older `hd_text` settings are ignored.
- **Draw Distance:** High (2x) (default), Original, Ultra (4x). [`draw_distance`]
- **Anisotropic Filtering:** 16x (default), Original, 4x, 8x. [`anisotropy`]
- **Shadow Resolution:** High (1024) (default), Original (512), Ultra (2048). Takes effect when Halo 3 starts. [`shadow_resolution`]
- **Split-Screen Quality:** Full (default) or Original. [`splitscreen_quality`]

**Gameplay / HUD**

- **Field of View:** 70 (Halo 3's own, the default) to 90, one degree at a time. [`field_of_view`]
- **Crosshair Position:** Lowered (Original) (default) or Centered. [`crosshair_position`]
- **Split-Screen HUD Margins:** Symmetric (default) or Retail TV.

**Game Controls → Controller**

- Switch between Controller and Keyboard & Mouse with LB / RB or Q / E. Older builds have the following two settings in Gameplay / HUD.
- **Controller Aiming:** Original (default) or Modern. [`controller_aiming`, in `[input]`]
  - Modern has a smaller dead zone, smooth diagonals and steadier turning.
  - Aim assist is the same in both.
- **Controller Vibration:** 100% (default), 75%, 50%, 25%, Off. [`vibration`]

**Lobby options**

- In the **Campaign lobby**, the host can toggle **4-Player Campaign Co-op** above Start. It defaults to On for local and System Link co-op. Older builds have this in Gameplay / HUD.
- In the **Matchmaking lobby**, the party leader can select **Bot Backfill** above Start to cycle through Normal (default), Delay 45s and Humans Only. Older builds have this in Settings → Network.
  - Normal fills empty matchmaking slots with bots after a short search.
  - Delay 45s waits 45 seconds for humans first.
  - Humans Only means no bots.

**Audio**

- **Volume sliders**, in steps of 10%, all 100% by default: **Master Volume**, **Music**, **Dialogue**, **Sound Effects**, **Menu Sounds**, **Voice Chat**.
- **Microphone:** **Off by default.** Choices: Off, System Default, or a named microphone. This is the voice chat input. [`microphone`]
  - Voice chat needs the microphone turned on here.

**Network**

- **System Link (LAN):** On (default) or Off. Games with other PCs on the same network.
- **Custom Game Bots** on older builds offers Off, 1, 3, 5, 7, 11 or 15. On builds with **Bot Count**, use **Edit Game Options** in the Custom Games lobby instead.
- **Automatic Port Forwarding:** On (default) or Off. It asks your router (UPnP / NAT-PMP) to open the game's UDP port so other players connect to you directly.
- **Friends in Lobbies:** Off (default) or On. It lists your online friends under the players in a lobby, with what they are doing and an **Invite** button.

**Privacy**

- **Bot Training Telemetry** defaults to **Match Summary** from beta.9. To opt out, select **Settings > Privacy > Bot Training Telemetry > Off** before playing. Existing saved choices are respected.
  - After eligible signed-in matches, summaries include match details, combat statistics, map positions and routes. Hosts also report bot navigation outcomes, including failed crossings, landing times and recovery attempts. The server links reports using a stable player hash and adds skill information. These reports help improve bot behaviour. **Full Recording** also shares match playback and requires a separate selection. High-resolution local diagnostic files stay on your PC.

**Keyboard & Mouse**

- **Preset:** Modern (default) or Classic. Changing it sets every binding.
- **Mouse Sensitivity:** 0.1 to 10.0, default 1.0.
- **Mouse Acceleration:** Off (0.0, the default) to 2.0.
- **Zoom Sensitivity:** 0.1x to 3.0x, default 1.0x.
- **Vehicle Sensitivity:** 0.1x to 3.0x, default 1.0x.
- **Raw Mouse:** On (default). On means no acceleration or dead zone. Off makes the mouse act like a right stick.
- **Invert Mouse Y:** Off (default). A controller keeps its profile's own invert setting.
- **Crouch Mode:** Hold (default) or Toggle.
- **Key bindings:**
  - Select an action, then press a key or mouse button.
  - **Delete** clears a binding and **Esc** cancels.
  - Each action has a primary and an alternate key.
  - **Reset KBM Defaults** restores the mouse settings and all bindings for the chosen preset.

---

## 4. Playing online (Halo 3 Online)

### Accounts and signing in

- **How to sign in:**
  1. Open the **Guide** (Home key or the controller's Guide button).
  2. Choose **Sign in to Halo 3 Online**.
  3. Pick a gamertag. Your account is made the first time.
- **Then:** go to **Matchmaking** and pick a playlist, just like on Xbox Live.
- **There is no password and no email.**
  - The server gives your PC a secret sign-in key once, and the game saves it in `live_account.<gamertag>.<code>.json` in the data folder.
  - **That file is the account.**
  - There is no password reset. Nobody can recover the account if that file is lost and no backup exists.
- **Back it up.** Players should back up the `profiles` folder and all `live_account*.json` files before reinstalling, moving PCs or deleting the data folder.
- **The online account is tied to the game profile it was made with.** Making a new profile with the same name does not give you the account back.
- **Gamertag rules:**
  - 1 to 15 letters, numbers or single spaces, starting with a letter.
  - Offensive names are refused.
  - Names are unique, and upper and lower case count as the same name.
- **Players cannot rename their own account.**
  - Making a new gamertag with **Change** in the launcher makes a new profile and a new account with fresh stats.
  - If an account was renamed by the server owner, the game says "Connected as <new> (<old> was taken)."
- **Halo 3 and ODST share sign-ins** (v0.20.0 and later). Sign in once in either game and the same gamertag works in the other on the same PC, even with the portable downloads. Start the game you made your gamertag in once after updating.
- **Offline:** you can create a profile with **Offline Only** and play campaign, split-screen, System Link and custom games without an account.

### What is stored where

- **Rank, EXP, skill and stats live on the server** and follow the gamertag.
- **The local profile** holds settings, controls, achievements and campaign progress.

### Friends

- **Guide, then Friends:**
  - **Add Friend** by gamertag.
  - Accept or decline requests.
  - See who is Online, In a Match or Offline.
  - **Invite to Game.**
  - You can also choose a player in a lobby and use **Send Friend Request**.
- **Friendships always go both ways.**
- **Limits:**
  - 100 friends.
  - 20 waiting requests per player.
  - 20 requests sent per hour.
- **Friend request pop-up:** "<name> wants to be your friend", with the hint "Guide > Friends".

### Game invites, messages and party chat

- **Invites:**
  - Invites only go to friends.
  - An invite lasts 10 minutes.
  - Invites are lost if the server restarts.
  - A received invite shows a "Game Invite" pop-up: "<name> invited you to play".
- **Updated Guide** (requires a compatible client and server)
  - Choose **Friends**, select a friend, then **Invite to Game**. Open **Messages** to accept game invites or send a private text message.
  - Choose **Party**, then **Start a Party** and **Invite Friends**. Friends accept from **Party**. Joining voice leaves everyone in their current games.
  - Switch between party and game chat from **Party**. Select a member to mute them. Choose your microphone in **Settings**, **Audio**.
  - If a party ends unexpectedly, use **Resume Game Mic** in **Party** to speak in game chat again.
  - **Recent Players** saves up to 32 people per profile across restarts. Bots and local players are excluded. Select someone to send a friend request.
  - Without a compatible service, **Start a Party** creates a local party. Online invites and party voice remain unavailable.
- **Friends in Lobbies setting:** shows your online friends under the lobby roster with an Invite button. It is off by default (Settings, Network).
  - Known issue since v0.18.0: that list works with the mouse only. A controller can't move into it yet.

### Matchmaking and playlists

- **Playlists:** the playlist list matches Bungie's final 31 playlists (since v0.18.0). They include:
  - Ranked: Lone Wolves, Team Slayer, Team Doubles, Team Swat, MLG, Team Snipers, Mythic Brawl, Team Throwback, Ranked Grifball.
  - Social: Rumble Pit, Social Slayer, Social Skirmish, Multi Team, Social Doubles, Social Big Team, Team Mythic, Action Sack, Social Swat.
  - Others: Living Dead, Rocket Race, Grifball, Fiesta, 3 Ball, Team Flag, Team Control, Prepare to Drop, Maption Sack, Quick Match, Head to Head, Fusion, 7 on the 7th.
- **The extra (DLC) maps:**
  - Since v0.13.0, the extra maps come up in every playlist when everyone in the match has them.
  - A playlist played only on the extra maps (for example Grifball, Team Mythic, Maption Sack) tells you that maps are missing instead of searching forever.
  - Add them with **Add DLC** in the launcher.
- **EXP and rank** are earned in matchmaking. A result is not lost if the host leaves first.
- **Quitting a ranked match counts as a loss.**
- **Skill (1 to 50)** is worked out per playlist by the server with TrueSkill, the way Xbox Live did it (since 2026-12-06).
  - Before that, skill could not go above 5. A player stuck at 5 from before should rise as they play.
- **Bots:**
  - When a search can't find enough players, bots fill the empty slots. Change this with **Bot Backfill**.
  - A bot leaves when a real player joins.
  - A bot is never the host. Bots run on the host's PC.
  - Bots have normal-looking made-up gamertags with no "[BOT]" tag (since v0.14.0).
  - **How to tell bots from people:** real players have the Bungie.net mark next to their name in the lobby and on the scoreboard. Bots don't.
  - Bots keep their own stats and rank.
  - Bots play the objective, use grav lifts, man cannons and teleporters, fly Banshees and Hornets, and use equipment.
  - Since v0.20.0 each bot has its own play style, and their accuracy is held to what real players manage.
- **Custom Games with bots:**
  1. Host a Custom Games lobby and open **Edit Game Options**.
  2. Select **Bot Count** and choose **Off** or any number from 1 to 15. On older builds, use **Settings → Network → Custom Game Bots**.
  - The host's preference is remembered separately from the game type. Human players have priority within the 16-player limit. **Bot Backfill** controls matchmaking only.
  - There is no bot difficulty setting.
- **Matchmaking presets in Custom Games** are listed under **Game** by game type. For example, look under **Slayer** for Team SWAT and Team Snipers, **Assault** for Grifball, and **VIP** for Rocket Race. Choose a compatible map variant separately for modes that need one.

### How connections work

- **You don't need to set up your router.**
- The server introduces players' PCs so they can connect directly (NAT hole-punching).
- When two PCs can't connect directly, the server relays the traffic.
- **Automatic Port Forwarding** (on by default) asks the router to open the game's port with UPnP or NAT-PMP. With it off, or with a router that refuses, you are a worse host and more of your traffic goes through the relay.
- **Ports:**
  - The game uses UDP port **3074** on your PC (the `lan_port` setting in `[network]`).
  - It talks out to the Halo 3 Online server on HTTPS (port 443), UDP 3075 (relay) and TCP 8000 (playlists, File Share, end-of-game stats).
  - A firewall or network that blocks these outgoing connections can stop online play.
- **The server address** is built in: `https://34-68-131-83.sslip.io`. It is the `live_server` setting in `[network]` of `halo3.ini`.
  - Old settings files that still name the old server (SlopBox Live) are switched over automatically.
  - If `live_server` is empty, online is off.
- **Host advantage:** bots run on the host's PC. When someone else is hosting and their connection is far from yours, shots at bots can feel late.
- **System Link (LAN):**
  - Works with other PCs on the same network.
  - Needs **System Link (LAN)** On.
  - For PCs on a VPN where broadcasts don't reach, the `lan_peer` setting in `[network]` can list the other PCs' addresses.

### Cross-play with other ports

- **Other PC ports of Halo 3** can join Halo 3 Online by setting `live_server = https://34-68-131-83.sslip.io` under `[network]` in their `halo3.ini`. Full steps: https://halo3online.net/connect
- **A lobby with a player from another port has no bots.** It needs enough real players to start.
- **Games only meet when they can play a match together.** When a new version changes how games talk to each other in a match, those players are kept apart until both sides match again.
- **ODST players** (any ODST port) share accounts, friends and the relay with Halo 3, but have their own lobbies. ODST games don't change your Halo 3 rank or service record.

### Service records and the website

- **On halo3online.net,** the Service records page shows any player's record:
  - EXP and highest skill
  - games played per playlist
  - achievements
  - kills, deaths, assists, medals and weapons
  - the last 10 games
- There is also a leaderboard and an ODST tab.
- **Achievements** only show from v0.14.0 or later, and only those earned while signed in to Halo 3 Online.
- **For a game to count toward the record:** the players need accounts and the host's game must send the end-of-game report.

### File Share

- Open it from your **Service Record** in game, then **File Share**.
- You can share Forge maps, game types and screenshots.
- **Each player has 6 slots and 25 MB.**
- **Films and clips can't be shared.**
- Uploads are checked on the server. A bad or oversized file is refused.
- You need to be signed in to Halo 3 Online. Guests can't use it, and it is Halo 3 only (not ODST).

### Server maintenance

- Before a server restart, signed-in players get pop-ups 15, 5 and 2 minutes ahead: "The server restarts in N minutes for an update."
- Players are back online about a minute after.
- Waiting invites are lost in a restart. Results already reported still count.

---

## 5. Common problems and how to fix them

First steps that fix a lot:

1. **Update to the newest version (v0.20.2).** Open the launcher and click **Update available**, or download from the releases page. Many problems below were fixed in a specific version.
2. **Update the graphics drivers.** The game needs Vulkan 1.3.
3. **Start the game with `Halo3.exe`** (or its shortcut), never `bin\halo3.exe`.
4. **Check that you aren't mixing two copies** (the zip and the installer). They have separate profiles and settings.
5. **Get `halo3.log`** from the data folder, after closing the game (section 6).

### Install and launcher

**"Windows protected your PC" when opening Halo3.exe**
- Cause: Windows SmartScreen. The game isn't signed with a paid certificate.
- Fix:
  1. Click **More info**.
  2. Click **Run anyway**.

**Antivirus (Windows Defender) deletes or quarantines `halo3.exe` or `Halo3.exe`, or the game suddenly closes mid-match**
- Cause: a false positive. The exe is new and unsigned, and every release is a new file. Defender has removed the exe even while the game was running, which looks like a crash to desktop.
- v0.14.1 added name, publisher and version details to the exe to make this less likely. Players have reported it going away after updating.
- Fix:
  1. Open **Windows Security**, then **Virus & threat protection**, then **Protection history**.
  2. Find the `halo3.exe` or `Halo3.exe` entry and choose **Restore**.
  3. If it keeps happening, add the Halo 3 game folder under **Exclusions** in the same place.
  4. Update to the newest version.
- If the launcher says "bin\halo3.exe was not found next to Halo3.exe.", the antivirus probably removed it, or the zip wasn't fully unzipped. Restore it, or unzip the download again.

**"That disc image could not be used" / "Choose the .iso of a retail Halo 3 disc for Xbox 360."**
- Cause: the file isn't a full retail Halo 3 Xbox 360 ISO.
  - Messages like "is not a valid Xbox 360 ISO (MICROSOFT*XBOX*MEDIA header not found)" mean the file isn't an Xbox 360 disc image.
  - "truncated read" means it is incomplete or damaged.
- Fix:
  1. Make sure it's a full `.iso` of the Halo 3 disc copied from your own disc, not a partial download, and not ODST or another game.
  2. Copy or dump it again if it might be damaged.
  3. Or choose a folder with the disc's files. It must contain `default.xex` and `maps\mainmenu.map`.
- **"That is not a Halo 3 disc folder" / "The folder must contain default.xex and maps\mainmenu.map."** means the same thing for a dropped folder.
- **"The extra maps are added. Now add your Halo 3 disc image."** means the ODST Disc 2 ISO was given first. Now add the Halo 3 ISO.

**"Setup could not save its files" / "Check there is free disk space and that the data folder can be written to, then try again."** (Also "xiso: write error" or "cannot create" in `setup.log`.)
- Cause: not enough disk space, or no permission to write the data folder.
- Fix:
  1. Free up space. The game needs about 12 GB.
  2. Don't put the zip in a protected folder like `C:\Program Files`. Use a normal folder such as `Documents\Halo 3`.
  3. Click **Add Halo 3 iso** again. A failed setup keeps the previous working setup.

**"Halo 3 - Path Error"** ("The game data or shader pack path is too long or uses characters outside the Windows system code page.") or "Choose a shorter disc path with characters supported by the Windows system code page."
- Cause: a folder path that is too long, or that has characters Windows' language settings can't handle (for example in the Windows user name or a folder name).
- Fix:
  1. Move the ISO, or the zip copy of the game, to a short simple path with plain letters, for example `C:\Games\Halo 3`.
  2. Try again.

**"Setup is already running" / "Another Halo 3 window is preparing the game. Close this one."**
- Cause: two launcher windows are open.
- Fix: close the extra one and let the first finish.

**"Building shaders" stuck at 79% (or one shader short of the end)**
- Cause: on PCs with the Vulkan SDK installed, one shader step could freeze. Fixed in v0.20.1: a stuck step is stopped after 2 minutes and tried again.
- Fix:
  1. Close the launcher and open it again. It updates itself and the shaders build.
  2. If the update doesn't come, download v0.20.1 or newer from the releases page.

**"The shaders could not be built" or "The game could not be prepared"**
- Fix:
  1. Click **Open data folder** and check `setup.log`. It says what went wrong.
  2. Try **Rebuild shaders**, or **Change disc image** and choose the ISO again.
  3. If it still fails, report it with `setup.log` attached.

**The picture looks wrong (glitched, missing or corrupt graphics), especially after a graphics driver update**
- Fix:
  1. Click **Rebuild shaders** on the launcher's ready screen. Hold Shift while starting if the launcher is skipped. It takes a few minutes.
  2. Update the graphics drivers.

**"Halo 3 exited immediately (code N). If this is your first launch, ensure your GPU drivers support Vulkan 1.3."** Or the game won't start, or shows a graphics error.
- Cause: usually the graphics card or driver doesn't support Vulkan 1.3, or the drivers are old.
- Fix:
  1. Update the graphics drivers from NVIDIA, AMD or Intel.
  2. Check the graphics card supports Vulkan 1.3. Very old cards don't.
  3. Look at the end of `halo3.log` in the data folder (the popup shows its path) and attach it to a report.

**`bin\halo3.exe` opens and closes immediately, or says the game data could not be read**
- Cause: the game was started by opening `bin\halo3.exe` directly.
- Fix: always start `Halo3.exe` (the launcher, in the main folder) or its shortcut. To skip the launcher screen, tick **Skip this screen**.

**The launcher doesn't show any more and I need it (to update, rebuild shaders, add DLC, change disc)**
- Fix:
  1. Hold **Shift** while starting the game.
  2. Or run `Halo3.exe --setup`.
  3. Or, for the installer, use the **Halo 3 Setup** Start menu shortcut.

**"Could not check for an update. Is this PC connected to the internet?" or the launcher says there's no update when there is one**
- Cause: GitHub limits how often one internet address can check. This hits shared connections like a household, a campus or a VPN. Fixed in v0.18.2: the check now falls back to the releases web page.
- Fix:
  1. Try again in an hour.
  2. Or download the newest release by hand from the releases page.

**"The update could not be downloaded." / "The update could not be installed. Nothing was changed."**
- Fix:
  1. Check the internet connection and try again later. Nothing was changed, so the old version still works.
  2. Make sure antivirus isn't blocking the files.
  3. Download the newest release by hand.

**After updating, my profile and settings are gone (I'm "Player 1" with default settings)**
- Cause: a bug in updates before v0.20.2. If the game folder had no `portable.txt`, the updater added one. That switched the game to keeping everything in its own folder, so it started fresh. The old profile was never deleted.
- Fix (from the v0.20.2 notes):
  1. Close the game.
  2. Move `portable.txt` and the `data` folder out of the game folder. Keep them somewhere in case.
  3. Start the game again. Your old profile and settings come back.
  4. Only do this if your profile was there before the update.

**The game shows "Player 1" instead of my gamertag, or my profile is missing**
- Causes:
  - On the stable launcher, the gamertag at the top left picks which profile opens, and it must match your gamertag.
  - Or you are running a different copy (zip vs installer, or Recomp Launcher) that has its own data folder.
- Fix:
  1. In the launcher, click **Change** and pick or type your exact gamertag.
  2. Make sure you start the same copy you played before. Its data folder has your `profiles` folder and `live_account` files.
  3. To use another copy, close the game and copy the `profiles` folder and all `live_account*.json` files from the old copy's data folder into the new copy's data folder.
  4. The beta launcher (v0.21.0-beta.4+) has **Import saves** and does this automatically for a new copy. It also matches gamertags whatever the capital letters.

**My settings (FOV, sensitivity, key bindings) reset after moving to Recomp Launcher or another copy**
- Cause: each copy has its own `halo3.ini`.
- Fix:
  1. With the game closed, copy the old `halo3.ini` into the new copy's settings location (section 2).
     - Installed copy: `%APPDATA%\Halo3\halo3.ini`.
     - Portable: the `data` folder.
     - Recomp Launcher: its data folder.
  2. Recomp Launcher's own settings page may override some settings.

**Alt+F4 restarts the game, the launcher shows even with "Skip this screen", or profiles seem to vanish**
- Not reproduced by the devs. The usual causes:
  - two copies installed (zip and installer, or another Halo 3 port)
  - Steam relaunching a non-Steam shortcut
  - a leftover `halo3.exe` still running
- Fix:
  1. Use one copy only.
  2. After closing, check Task Manager for a leftover `halo3.exe` and end it.
  3. Use **Quit Game** in the Guide to exit cleanly.
  4. If it continues, report how you start the game and which download you used.

### Online and accounts

**"That gamertag is taken. If it's yours, start the game you made it in once on this PC, then try again."** In game this can also read "That gamertag is already taken. Choose another name."
- Cause: someone already has that name, or it is your name but this game, profile or PC doesn't have your sign-in file (`live_account.*.json`). There is no password, so the file is the only proof.
- Fix if it's your name **on the same PC with ODST Reloaded or another copy**:
  1. Update both games (Halo 3 Reloaded v0.20.0+ shares sign-ins).
  2. Start the game you made the gamertag in once, and sign in there.
  3. Then try again in the other game.
- Fix if it's your name **on a new PC or a fresh install**:
  1. On the old PC, open the data folder: paste `%LOCALAPPDATA%\halo3` into File Explorer's address bar (Local, not Roaming). For the zip, it's the `data` folder next to `Halo3.exe`.
  2. Copy the `profiles` folder and all the `live_account*.json` files.
  3. Put them in the same place on the new PC or copy, with the game closed.
  4. Start the game, pick the same profile and gamertag, and sign in.
- **Don't make a new lookalike account to get around it.** It will have separate stats and friends.
- If the old files are truly lost, the account can't be recovered by the player. Say a dev will take a look.
- **Ended up on a different name after an update** (e.g. their name with spaces was taken, so they made one without): their old sign-in was lost, so the game made a second account and the old name is still on the first one. Look both names up. A dev can move the name to the account they play on now: say a dev will take a look and tell them not to make any more accounts meanwhile.

**"This profile already has a saved Live account. Use its gamertag or choose another profile."**
- Cause: this game profile is already linked to a different online gamertag.
- Fix: sign in with that profile's own gamertag, or create or choose another profile for a different name.

**"Enter a Halo 3 Online gamertag with 1 to 15 letters, digits or spaces."** (or "Gamertags are 1-15 letters, digits or spaces.")
- Cause: the name breaks the rules, or it was refused as offensive. The game shows the same message for both.
- Fix: pick a name that starts with a letter and has 1 to 15 letters, numbers and single spaces, and isn't offensive.

**"Too many new accounts from this address. Try again later." or "Rate limited. Wait a moment and try again."**
- Cause: more than 10 new accounts were made from one internet address in an hour. Common on shared connections.
- Fix: wait up to an hour, then try again.

**"The saved Live token was rejected. Retry or choose another profile." / "Your sign-in was not recognised." / "The saved Live token is invalid."**
- Cause: the saved sign-in file doesn't match an account, or is damaged.
- Fix:
  1. Retry once.
  2. If you have a backup of your `live_account*.json` files, put it back with the game closed.
  3. Otherwise ask in the Discord; a dev will take a look. Don't delete files you might need.

**"Could not reach Halo 3 Online. Check your connection and try again."** (or "Could not reach the Halo 3 Online server.")
- Cause: no internet, a firewall blocking the game, or the server restarting or down.
- Fix:
  1. Check the internet connection.
  2. Wait a minute. A server restart takes about a minute, and there are pop-up warnings before restarts.
  3. Allow `halo3.exe` through the firewall or antivirus. It needs outgoing HTTPS (443), UDP 3075 and TCP 8000 to the server.
  4. If you edited `halo3.ini`, check `live_server` under `[network]` is `https://34-68-131-83.sslip.io`, or remove the line.
  5. You can still play offline with **Offline Only**.

**"An update is required to play online. Restart the launcher to update." or "This server is older than your game."**
- Fix: restart the launcher so it updates, or download the newest release.

**Matchmaking never finds a game, or a playlist says maps are missing**
- Fixes:
  1. Try a busier playlist, or invite friends.
  2. Check **Bot Backfill** in the Matchmaking lobby isn't set to **Humans Only**. Normal fills empty slots with bots after a short search.
  3. Playlists on the extra maps (Grifball, Ranked Grifball, Team Mythic, Maption Sack, 7 on the 7th, and others marked "All DLC Required") need the ODST Disc 2 maps. Use **Add DLC** in the launcher.
  4. A lobby with a player from another port gets no bots and needs enough real players.
  5. Everyone should be on the same, newest version. Beta players and release players never meet.

**"Players are set and ready to play", then "Restarting search", over and over**
- Fixed in v0.11.1 (bots topping up a search) and v0.13.0 (Grifball and map-pack playlists).
- Fix:
  1. Update to the newest version.
  2. If it still happens, `halo3.log` records the reason. Attach it to a report.

**The game crashes when joining someone else's match** (especially on The Pit, Snowbound or High Ground)
- Fixed in v0.13.0. Update.
- If it still happens, attach `halo3.log`. The crash is at the end.

**Mythic or DLC playlist match loads, then everyone is sent back to searching**
- One known case: DLC was removed or re-added while the game was open.
- Fix:
  1. Leave the DLC in place.
  2. Fully restart the game after adding or removing DLC.
  3. If it happens again, close the game and send `halo3.log` before starting the game again.

**Pressing Esc or B to leave a Custom Games lobby with bots doesn't work or hangs**
- Fixed in v0.16.0. Update.

**Bots don't show up in my Custom Games lobby when I have no internet**
- Known issue in v0.20.2. Bots should work offline, but without an internet connection the lobby waits forever and never adds them. A fix is being worked on.
- Workaround:
  1. Start the game with the internet connected.
  2. Make sure **Settings, Network, Custom Game Bots** is set to a number.
  3. Host Custom Games.

**Bots in Custom Games: how do I add them?**
- As the host, open **Custom Games → Edit Game Options → Bot Count** and choose 1 to 15. If that row is missing on an older build, look under **Settings → Network → Custom Game Bots**.

**Shots at bots feel late, or hit registration feels off**
- Cause: bots run on the host's PC. When someone else is hosting and their connection is far from you, there is delay.
- Fix: there is nothing to fix on your side. Hosting yourself (with **Automatic Port Forwarding** on) helps.

**Bots behave oddly** (for example stuck in tight spots, or can't reach the bomb on Sandtrap's Elephant top deck)
- These are known rough edges. Bots are still being improved.
- Report the map, mode and what happened. **Settings → Privacy → Bot Training Telemetry** lets you change what you share.

**Is that player a bot?**
- Real players have the Bungie.net mark next to their name in the lobby and on the scoreboard. Bots don't. Bots have no "[BOT]" tag.

**Game invite fails: "The invite could not be sent: the Live server could not be reached."**
- Cause: this message also appears when the invite was refused, most often because **the other player isn't your friend**. Invites only go to friends.
- Fix:
  1. Add each other as friends first (Guide, Friends, **Add Friend**). Both sides must accept.
  2. Select the friend in the Guide and choose **Invite to Game**. They accept from **Messages**.
  3. Invites last 10 minutes and are lost if the server restarts. Send a new one.

**Friend request errors**
- "No player has that gamertag." Check the spelling.
- "Your friends list is full." / "<tag>'s friends list is full." The limit is 100 friends.
- "<tag> has too many friend requests waiting." They have 20 unanswered requests.
- "Too many friend requests. Try again later." You sent more than 20 in an hour.
- Friends need both players on v0.12.0 or later. Friends on old versions show a grey plate until they update.

**Lobby code errors (older clients only)**
- "A lobby code starts with H3-." / "That code is damaged: check that it was copied whole." / "That code is too short: part of it is missing." Copy the whole code again.
- "That code was made by a newer version of the game." Update.
- "That is a Live lobby: sign in to Live to join it." Sign in to Halo 3 Online first.
- "That is a System Link lobby, and System Link is off on this PC." Turn on **System Link (LAN)** in Settings, Network.

**The friends list in the lobby disappears when pointing at my own nameplate**
- Fixed in v0.18.1. Update.

**I can't reach the lobby friends list with a controller**
- Known issue since v0.18.0: the list is mouse only for now.

**My skill or rank is stuck at 5**
- Before 2026-12-06, wins alone could only take skill to 5. The server now rates matches with TrueSkill, so skill can go to 50.
- Play matchmaking games and it will rise if you win.
- Quitting a ranked match counts as a loss.

**My stats, achievements or games aren't on halo3online.net**
- Achievements only show from v0.14.0 or later, earned while signed in. Update and sign in, and new ones will appear.
- Stats come from matchmaking with an account. Guests keep nothing.
- A game counts when the host's game sends the end-of-game report.

**File Share upload fails**
- Check you're signed in (not a guest).
- You have 6 slots and 25 MB in total.
- Films and clips can't be shared.
- A file the server can't load is refused.

**Beta problems** (Windows launcher, **Version box**)
- "The new version could not be reached. Is this PC connected to the internet?" Check the connection; it is tried again the next time the launcher opens.
- "This PC follows the beta now. It gets the next beta build as soon as there is one." There was no beta build newer than the release at that moment. Nothing is wrong.
- Access codes are no longer used. If an older launcher asks for one, see "The beta" above.
- Linux: "This copy cannot update itself" means the AppImage file or its folder isn't writable. Move the AppImage somewhere in your home folder and try again.

**I'm on the beta and can't find or join my friends**
- Beta players only play online with other beta players.
- To play with friends on the release, choose **Release** in the launcher's Version box. It is safe; your profile and rank carry over.

### Controls, display and audio

**The mouse pointer stays on screen while using a controller**
- Fixed in v0.14.1. Update.

**Controller aim assist feels weak or off**
- Before v0.13.0, any mouse movement switched aim assist off briefly. A bumped mouse could cancel it. Fixed in v0.13.0.
- Things to check:
  1. Update.
  2. Try **Settings → Game Controls → Controller → Controller Aiming**. Original is Halo 3's own feel. Modern has a smaller dead zone. Aim assist is the same in both.
  3. Steam Input or DS4Windows remapping can change the feel. Try without them.
  4. Ultrawide or a wider FOV changes how aiming feels compared with other versions.

**Controller doesn't work, or works strangely**
- Things to check:
  1. Check whether Steam Input or DS4Windows is running and remapping it.
  2. Report the controller type if it still fails.

**How to change FOV**
- Settings, **Gameplay / HUD**, **Field of View**: 70 (original) to 90.
- Or `field_of_view` under `[display]` in `halo3.ini`.

**How to center the crosshair**
- Settings, **Gameplay / HUD**, **Crosshair Position**, **Centered** (since v0.16.0).
- v0.16.1 fixed weapons not pointing at the centered crosshair. Update if shots seem off-center.

**Resolution or ultrawide**
- Settings, **Display**, **Resolution**. It includes 21:9 options.
- Menus and HUD stay 16:9 on ultrawide.
- To use **Resolution Scale**, select **Original (1152x640)** in **Resolution**.
- For a resolution not in the list, set `resolution = WxH` in `halo3.ini` with both numbers even. For example `resolution = 2560x1600`. The limit is about 5120x2160 worth of pixels.

**A setting is greyed out**
- If the hint says "Set for this launch by HALO3_...: a launch option wins over the settings", a launch option or environment variable is setting it. Remove that option from the shortcut or launcher.
- **Resolution Scale** is greyed out for custom resolutions and Native Display. Choose **Original (1152x640)** to enable it.

**A setting doesn't change anything**
- Read the hint. Some settings say "Applies when Halo 3 starts." or "Restart Halo 3 to apply the change." Restart the game.

**Low FPS or stutter**
- Things to try:
  1. Update the graphics drivers.
  2. Lower **Resolution** or **Resolution Scale**, **Shadow Resolution**, **Draw Distance** and **Anisotropic Filtering**.
  3. Set **FPS Cap** to 60 and **VSync** to Auto.

**Screen tearing**
- Set **VSync** to On (Settings, Display).

**No sound, or sound too quiet**
- Things to check:
  1. Check the volume sliders in Settings, **Audio**. **Master Volume** controls all of them.
  2. Check the Windows sound output device.
  3. In `halo3.ini`, `[audio] backend` should be `auto` (the default). `null` means no sound.

**Voice chat doesn't work, or others can't hear me**
- Fix:
  1. The microphone is **Off by default**. Go to Settings, **Audio**, **Microphone**, and choose **System Default** or your microphone.
  2. Check the **Voice Chat** volume for hearing others.
  3. If Microphone is greyed out saying "Disabled for this launch by HALO3_VOICE=0", remove the `--no-voice` launch option.

**Can't quit with a controller**
- Use the **Guide** shortcut next to Settings on the main menu (B on a controller), then **Quit Game**. Since v0.16.0.

### Linux

**"Halo 3 - Vulkan Not Found" / "64-bit Vulkan loader (libvulkan.so.1) was not found."**
- Install your distro's Vulkan loader and GPU driver:
  - Ubuntu/Debian: `sudo apt update && sudo apt install libvulkan1 mesa-vulkan-drivers`
  - Fedora/RHEL: `sudo dnf install vulkan-loader mesa-vulkan-drivers`
  - Arch Linux: `sudo pacman -S vulkan-icd-loader vulkan-radeon` (or `vulkan-intel` / `nvidia-utils`)
  - openSUSE: `sudo zypper install libvulkan1 Mesa-vulkan-device-select`

**The AppImage won't open**
- Fix:
  1. Make it executable: `chmod +x Halo3-x86_64.AppImage`, or Properties, **Allow executing as program**.
  2. If the system has no FUSE, use the `.tar.gz` instead.
  3. The system needs glibc 2.31 or newer.

**"No File Picker Found"**
- Drop the `.iso` onto the launcher window, or pass its path: `./Halo3-x86_64.AppImage /path/to/Halo3.iso`.

**"Halo 3 exited immediately (exit code N). Ensure your GPU supports Vulkan 1.3..."**
- Update the Mesa or NVIDIA driver and check `halo3.log` in `~/.local/share/halo3`.

**The AppImage doesn't update**
- It needs `curl`, `python3`, `sha256sum` and `flock`, and write access to the AppImage file and its folder.
- Otherwise download the new AppImage by hand.
- Flatpak and tar.gz never update themselves.

**Linux players and the beta**
- The AppImage can: **Release | Beta** switch at the top right of the launcher window (v0.20.4 or later).
- The Flatpak can't. The .tar.gz can only be swapped by hand.

### DLC

**"Add DLC" doesn't accept my Xbox 360 Marketplace map packs**
- **Add DLC** expects the Halo 3: ODST Disc 2 (multiplayer) `.iso`, which contains all 13 extra maps.
- Individual Marketplace map-pack files aren't supported yet. This is an open issue.

**Did the DLC install properly?**
- The launcher shows **DLC added**.
- The data folder has `dlc\odst_mythic\` with map files such as `armory.map`, `bunkerworld.map`, `descent.map`, `sandbox.map`, `spacecamp.map` and `sidewinder.map`.
- Restart the game after adding DLC.

---

## 6. Reporting a bug

A good bug report has:

1. **The version.** It's at the top right of the launcher, and on the main menu above Settings.
2. **How it's installed:** the zip, `Halo3-Setup.exe`, the Linux AppImage, Flatpak or tar.gz, or Recomp Launcher. Say if more than one copy is installed.
3. **How the game is started:** `Halo3.exe`, a shortcut, Steam, or Recomp Launcher.
4. **Windows or Linux version, and the graphics card** (and driver version if known).
5. **What happened, and the steps to make it happen again.** For online problems, include the playlist, map and mode.
6. **The log file, `halo3.log`:**
   - **Where it is:**
     - Installer: `%LOCALAPPDATA%\halo3\halo3.log`. Paste `%LOCALAPPDATA%\halo3` into File Explorer's address bar.
     - Zip: `data\halo3.log` next to `Halo3.exe`.
     - Linux: `~/.local/share/halo3/halo3.log`.
     - Recomp Launcher: "Player profiles", then up one folder.
   - **Close the game first.** While it runs the file can show 0 KB.
   - **Copy it before starting the game again.** Each start replaces it.
   - Crashes are written at the end of it.
   - Windows shows `.log` files as "halo3" with type "Text Document". Players may call it "the halo3 text file".
7. **For setup problems,** attach `setup.log` from the same data folder.
8. **A screenshot** of any error message.

**Where to report:**

- The Discord server.
- GitHub issues on the project: https://github.com/madebyjordan/halo-3-reloaded (the Issues tab).

The bot can read attached `.log`, `.txt` and `.ini` files and screenshots.

---

## 7. Things that don't exist (don't suggest them)

- No Mac version, and no Xbox 360 cross-play.
- No password, email or password reset for Halo 3 Online accounts. The `live_account*.json` file is the account.
- Players can't rename their own account.
- No film or clip sharing in File Share.
- No bot difficulty setting.
- No beta under Recomp Launcher or in the Flatpak.
- The download includes no game files. Players need their own Halo 3 disc image.
- Don't tell players to change the `renderer` setting. The game uses Vulkan.

---

## 8. Release history (what changed and what was fixed)

Use this to tell players which version fixes their problem.

- **Beta (next release), being tested now** (players get it by choosing Beta in the launcher's Version box)
  - Weapon lowering on D-pad down / Down arrow, a Quit item on the main menu, Game Controls' Controller and Keyboard & Mouse views.
  - Anti-Aliasing and Aspect Ratio settings (Display).
  - From Summer's port: no white flash when the window opens, no bloom flashes in level loads, sharper main menu logos, cutscene cuts clean at high refresh rates, rumble on its own thread (Bluetooth and 4-player stutter), smoother online co-op at high FPS, a graphics memory leak fixed, and a Linux bug after 25 days of uptime (false "controller disconnected", blank names) fixed.

- **v0.20.2 (2026-12-09)**
  - Fixed: updating could reset your profile and settings. The updater added `portable.txt`. See section 5 for how to get the old profile back.
- **v0.20.1 (2026-12-09)**
  - Fixed: "Building shaders" stuck at 79% on PCs with the Vulkan SDK installed.
- **v0.20.0 (2026-12-09)**
  - Bots have personalities and react like people, with accuracy held to real players' level.
  - Halo 3 Reloaded and ODST Reloaded share sign-ins.
  - Listed on Recomp Launcher, and sign-ins are kept in its save backups.
- **v0.19.0 (2026-12-08)**
  - Renamed to Halo 3 Reloaded. Nothing moved on players' PCs.
  - Version box and access codes added (Windows launcher).
- **v0.18.2**
  - Fixed: update check failing on shared connections (GitHub turning the connection away).
- **v0.18.1**
  - Fixed: the lobby friends list disappearing when pointing at your own nameplate.
- **v0.18.0**
  - **Friends in Lobbies** setting (off by default).
  - File Share works again (6 slots, 25 MB, no films).
  - Playlists now match Bungie's final 31.
- **v0.17.1**
  - In-game pop-ups for server maintenance.
  - Quitting ranked counts as a loss.
- **v0.17.0**
  - Fixed: high-skill players stranded in ranked.
  - **Bot Training Telemetry** setting.
- **v0.16.1**
  - Fixed: centered crosshair alignment.
- **v0.16.0**
  - **Crosshair Position** setting.
  - **Guide** shortcut on the main menu, with Quit Game.
  - Fixed: leaving a Custom Games lobby with bots.
  - Bots fly Banshees and Hornets.
- **v0.15.0**
  - Bots on every map, using lifts, man cannons and teleporters.
  - Combat stats on the website.
- **v0.14.1**
  - Volume sliders. The microphone setting moved to Audio, and "Audio & Network" became "Network".
  - Fixed: mouse pointer showing while using a controller.
  - Exe details added to reduce antivirus false alarms.
- **v0.14.0**
  - **Field of View** setting.
  - Cross-play with other ports.
  - Bots look like players (no [BOT] tag; real players have the Bungie.net mark).
  - Website and achievements on service records.
- **v0.13.0**
  - Fixed: Grifball and map-pack playlists restarting the search.
  - Fixed: crash joining matches on The Pit, Snowbound and High Ground.
  - Fixed: a bumped mouse turning off controller aim assist.
  - **Controller Aiming** setting.
- **v0.12.0**
  - New Windows launcher (Update available, What's new, Add DLC, Skip this screen).
  - Friends and invites.
  - EXP and rank kept.
- **v0.11.1**
  - Fixed: "Restarting search" loop with bots.
  - Fixed: nameless bots.
  - **Controller Vibration** setting.
- **v0.11.0**
  - **Custom Game Bots** and **Bot Backfill**.
- **v0.10.1**
  - Linux builds and the Windows installer.
  - The zip keeps saves in a `data` folder.
- **v0.10.0 (2026-12-04)**
  - First release with Halo 3 Online.
  - Automatic Port Forwarding.

**Beta (Windows, invite only):**

- **v0.21.0-beta.3 to beta.5 (2026-12-09)**
  - Title Update 2. Beta players only play with beta players. Old films might not play back exactly right.
  - beta.4 added **Import saves**, automatic carry-over of profile, sign-in and settings into a new copy, and gamertag matching that ignores capital letters.
  - beta.5 has the v0.20.2 portable-mode fix.
