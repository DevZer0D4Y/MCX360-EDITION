# MCX360 Edition: Minecraft: Xbox 360 Edition for PC, Mac, Linux and iPhone

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/1733-minecraft-xbox-360-edition/)

A native port of **Minecraft: Xbox 360 Edition (Title Update 9)**, built with the [ReXGlue](https://github.com/rexglue/rexglue-sdk) static recompilation SDK. The Xbox 360 code is recompiled ahead of time to run natively on **Windows, macOS, Linux and iOS**. Graphics run through Vulkan (on Metal via MoltenVK on Apple devices).

> [!IMPORTANT]
> **You need your own copy of the game.** This project does not include the game's data files (textures, sounds, worlds, the original `default.xex`). You provide them from a disc and title update you own. This project is not affiliated with Mojang, Microsoft, or 4J Studios.

If you want to support me and remain up-to-date about this and other projects, you can in different ways:

Ko-Fi: https://ko-fi.com/dev_zer0

Discord: https://discord.gg/uFChheZEWX

YouTube: https://www.youtube.com/@develop_erZ

---

## Requirements

| | |
|---|---|
| **Windows** | Windows 10 or 11, 64-bit, a GPU with Vulkan 1.2 |
| **macOS** | macOS 13 or later, Apple Silicon |
| **Linux** | x86-64, glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36 and newer), Vulkan 1.2 drivers |
| **iPhone** | iOS 16 or later |
| **Controls** | Keyboard and mouse, or a controller (Xbox, PlayStation, MFi). iPhone also has touch controls. |
| **Game files** | Minecraft: Xbox 360 Edition, **disc version** |
| **Title update** | **TU9** for that disc |

### Your files must match exactly

The app was recompiled from one specific build of the game, so it only runs with that build:

| Field | Required value |
|---

## Step 1: Extract the game files

1. Make an ISO of your disc with the dumping method you normally use.
2. Extract the ISO's contents with a tool such as [`extract-xiso`](https://github.com/XboxDev/extract-xiso):
   ```sh
   extract-xiso -x Minecraft.iso -d game
   ```
3. You should end up with a `game` folder containing, among other things:
   ```
   game/
   ├── default.xex        (about 20 MB)
   ├── ArcadeInfo.xml
   ├── nuisp1031 … nuisp3084
   ├── res/
   └── Tutorial/
   ```

Keep the whole folder. Don't pick out individual files.

## Step 2: Extract Title Update 9

TU9 comes as an Xbox 360 content package. Open it with a package tool such as **Velocity** and extract its contents. You should get:

```
tu/
├── default.xexp
└── res/
```

The title update is required. It supplies the game's updated textures, items, fonts and audio, and without it the game falls back to broken content.

## Step 3: Install and add your game

Download the build for your system from the Releases page.

Every version uses the same folder layout inside its data folder (listed for each system below):

```
game/          ← everything from Step 1 (default.xex directly inside)
tu/            ← everything from Step 2 (default.xexp directly inside)
mc360.toml     ← settings (created automatically)
```

### Windows

1. Unzip **`MCX360-Windows.zip`** anywhere you can write to (not `Program Files`).
2. Copy your files into the `game` and `tu` folders next to `MCX360 Edition.exe`. That folder is the data folder.
3. Run **`MCX360 Edition.exe`**.

### macOS

1. Unzip **`MCX360-Mac.zip`** and move **MCX360.app** to Applications.
2. The app is not notarized. The first time, right-click it and choose **Open**, or allow it under **System Settings → Privacy & Security**.
3. The data folder is **`Documents/MCX360`** in your home folder. Launching the app once creates it; copy your `game` and `tu` folders into it.

### Linux

1. Extract **`MCX360-Linux-x86_64.tar.gz`**.
2. Run **`./mcx360`** once. It creates the data folder **`~/MCX360`**.
3. Copy your `game` and `tu` folders into `~/MCX360` and run `./mcx360` again.

You need working Vulkan drivers (Mesa for AMD and Intel, or NVIDIA's driver).

### iPhone

Download **`MCX360Edition.ipa`** from the Releases page and sideload it with any of these:

- **[AltStore](https://altstore.io) / [SideStore](https://sidestore.io)**
- **[Sideloadly](https://sideloadly.io)** (enable File Sharing trough Advanced Options)
- **TrollStore**, if your iOS version supports it

The IPA is unsigned; your sideloading tool signs it with your own Apple ID.

> [!NOTE]
> With a free Apple ID, sideloaded apps stop launching after **7 days**. Refresh it in AltStore/SideStore, or reinstall. Your worlds and settings stay on the phone.

#### Copy the game onto your phone

1. **Launch the app once** and close it. This creates its folders.
2. Connect the iPhone to your computer. On a Mac, select it in Finder and open the **Files** tab; on Windows, use iTunes' File Sharing.
   *Alternatively:* copy the folders onto the iPhone some other way (iCloud Drive, AirDrop), then use the **Files** app to move them.
3. Open the **MCX360 Edition** folder under *On My iPhone* and arrange it exactly like this:
   ```
   MCX360 Edition/
   ├── game/          ← everything from Step 1
   │   ├── default.xex
   │   ├── res/
   │   └── …
   ├── tu/            ← everything from Step 2 (create this folder)
   │   ├── default.xexp
   │   └── res/
   └── mc360.toml     ← settings (created automatically)
   ```

`game/` must contain `default.xex` directly, not inside another subfolder. The same applies to `default.xexp` in `tu/`.

## Step 4: Play

Plug in or pair a controller, or use the keyboard and mouse, and launch the app. The first launch can take a little longer while the game loads.

**Achievements:** open the pause menu and select **Achievements** to see what you've unlocked and what's still locked.

### Keyboard and mouse (Windows, macOS, Linux)

| Key | Action |
|---|---|
| W A S D | Move |
| Mouse | Look around |
| Left / right click | Mine and attack / use and place |
| Space | Jump |
| Shift | Sneak |
| Ctrl | Sprint |
| E | Inventory |
| C or R | Crafting |
| Q | Drop item |
| 1-9, mouse wheel | Hotbar |
| Escape | Pause / back |
| F4 | Change controls and mouse speed |
| F10 | All settings |
| F11 | Fullscreen |

In menus the mouse works as a pointer, and the mouse wheel scrolls lists and steps through skins.

---

## Settings

`mc360.toml` sits in the data folder, next to your game folders. Changes take effect the next time you launch the app. On the desktop versions, F4 and F10 change most of them in-game.

| Setting | Default | What it does |
|---|---|---|
| `present_letterbox` | `false` | `false` stretches the 16:9 image to fill the screen; `true` keeps the aspect ratio with black bars on the sides |
| `mnk_sensitivity` | `1.0` | Mouse look speed (desktop) |

The performance settings are already tuned and built in. You don't need to add anything.

---

## Building from source

The repository holds the port's own code. The recompiled game code is generated from **your** `default.xex` and is never committed.

| Folder | Contents |
|---|---|
| `app/` | The game project: CMake files, `src/` (input, menus, platform glue), `platform/` (iOS, Android, Windows resources) |
| `app/game/` | Put your game files here before generating code |
| `sdk/rexglue-sdk.patch` | Changes to ReXGlue SDK v0.10.0 (desktop input, Linux, Android, iOS and fixes) |
| `scripts/` | iOS packaging helpers |

1. Clone [ReXGlue](https://github.com/rexglue/rexglue-sdk) at `v0.10.0` and apply the patch: `git apply sdk/rexglue-sdk.patch`.
2. Build and install the SDK with its CMake preset for your platform.
3. Run the ReXGlue codegen on your `default.xex` (see `app/mc360_manifest.toml`) to fill `app/generated/`.
4. Configure `app/` with `REXGLUE_SDK_DIR` set to the SDK checkout and build.

---

## Troubleshooting

**Black screen, or the game closes right away**
- Check that `game/default.xex` sits directly inside `game/`.
- Check that your disc matches the Title ID and Media ID above.
- Linux: run `vulkaninfo` to make sure Vulkan works.

**Textures, items or fonts look wrong**
- The title update is missing or in the wrong place. Check that `tu/default.xexp` exists.

**Stuck on the loading screen when opening a world**
- Close the game and launch it again.
- If it keeps happening, open an issue and attach the newest log (see below).

### Reporting a bug

Logs are saved in a `logs` folder next to the program: next to `MCX360 Edition.exe` on Windows, next to `mcx360` on Linux, and inside the app on macOS (right-click MCX360.app → Show Package Contents → `Contents/MacOS/logs`). On iPhone they are in `MCX360 Edition/userdata/logs/` in the Files app. If the game crashes on Windows, a `crash.dmp` is saved there too. When you open an issue, please include:
- the newest `mc360_*.log` file (and `crash.dmp` if there is one)
- your device or PC, and OS version
- what you were doing when it happened

---

## Credits

- **[ReXGlue](https://github.com/rexglue/rexglue-sdk)**: Xbox 360 static recompilation toolkit
- **[Xenia](https://xenia.jp)**: the Xbox 360 GPU and kernel emulation work ReXGlue builds on
- **[MoltenVK](https://github.com/KhronosGroup/MoltenVK)**: Vulkan on Metal
- **[SDL](https://libsdl.org)**: windows, input and audio

Minecraft is a trademark of Mojang Synergies AB. This project is not affiliated with or endorsed by Mojang, Microsoft, or 4J Studios.
