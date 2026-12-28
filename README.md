# MCX360 Edition: Minecraft: Xbox 360 Edition for PC, Mac, Linux, Android and iPhone

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/1733-minecraft-xbox-360-edition/)

A native port of **Minecraft: Xbox 360 Edition (Title Update 9)**, built with the [ReXGlue](https://github.com/rexglue/rexglue-sdk) static recompilation SDK. The Xbox 360 code is recompiled ahead of time to run natively on **Windows, macOS, Linux, Android and iOS**. Graphics run through Vulkan (on Metal via MoltenVK on Apple devices).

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
| **Android** | Android 10 or later, 64-bit (arm64), Vulkan graphics. Phones and gaming handhelds. |
| **iPhone** | iOS 16 or later |
| **Controls** | Keyboard and mouse, or a controller (Xbox, PlayStation, MFi). Android and iPhone also have touch controls. |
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

## Step 3: Install on your system

Download the build for your system from the [Releases](../../releases) page, then follow its section below. Every version uses the same layout inside its **data folder**:

```
game/          ← everything from Step 1 (default.xex directly inside)
tu/            ← everything from Step 2 (default.xexp directly inside)
mc360.toml     ← settings (created automatically)
```

`game/` must contain `default.xex` directly, not inside another subfolder. The same applies to `default.xexp` in `tu/`.

---

### Windows

**Needs:** Windows 10 or 11 (64-bit) and a graphics card with Vulkan 1.2 drivers (any NVIDIA, AMD or Intel GPU from the last several years with up-to-date drivers).

#### 1. Install

1. Download **`MCX360-Windows.zip`**.
2. Right-click it → **Extract All…** and pick a folder you can write to, for example `Documents\MCX360` or `D:\Games\MCX360`. Don't use `Program Files`: the game saves next to itself and Windows blocks that there.
3. You now have a folder like this:
   ```
   MCX360-Windows/
   ├── MCX360 Edition.exe
   ├── rexruntime.dll
   ├── rexgpu-xenos.dll
   ├── README.txt
   ├── game/          ← empty, your disc files go here
   └── tu/            ← empty, Title Update 9 goes here
   ```

#### 2. Add your game

1. Copy everything from Step 1 into the **`game`** folder (so `game\default.xex` exists).
2. Copy everything from Step 2 into the **`tu`** folder (so `tu\default.xexp` exists).

On Windows the data folder is **the folder the `.exe` is in**, so the game, your saves (`userdata`) and `mc360.toml` all live there. Moving the whole folder moves everything.

#### 3. Play

1. Double-click **`MCX360 Edition.exe`**.
2. If **Windows protected your PC** appears, click **More info → Run anyway**. The game isn't signed with a paid certificate, so SmartScreen warns the first time.
3. The first launch takes a little longer while shaders are prepared.

Press **F11** for fullscreen, **F4** to change controls, **F10** for all settings.

#### Windows troubleshooting

- **"VCRUNTIME140.dll" or "MSVCP140.dll was not found":** install the [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe) and launch again.
- **The window opens and closes, or an error mentions Vulkan:** update your graphics driver from NVIDIA, AMD or Intel's website.
- **A laptop with two GPUs runs slowly:** in **Settings → System → Display → Graphics**, add `MCX360 Edition.exe` and set it to **High performance**.
- **Logs and crash reports:** the `logs` folder next to the `.exe`. After a crash it also contains `crash.dmp`.

---

### macOS

**Needs:** a Mac with Apple Silicon (M1 or newer) and macOS 13 or later.

#### 1. Install

1. Download **`MCX360-Mac.zip`** and double-click it to unzip.
2. Drag **MCX360.app** into your **Applications** folder.
3. The app isn't notarized by Apple, so the first time you open it:
   - right-click (or Control-click) **MCX360.app** → **Open** → **Open**, or
   - try to open it once, then go to **System Settings → Privacy & Security** and click **Open Anyway**.
4. If macOS says the app **"is damaged and can't be opened"**, open Terminal and run:
   ```sh
   xattr -dr com.apple.quarantine /Applications/MCX360.app
   ```
   then open it again.

#### 2. Add your game

1. Launch the app once. It creates the data folder **`MCX360`** inside your **Documents** folder (`~/Documents/MCX360`). If macOS asks whether MCX360 may access your Documents folder, click **Allow**.
2. Quit the app.
3. Open **Finder → Documents → MCX360** and copy in your folders:
   ```
   Documents/MCX360/
   ├── game/          ← everything from Step 1
   ├── tu/            ← everything from Step 2
   └── mc360.toml
   ```

#### 3. Play

Open **MCX360** from Applications or Launchpad. Press **F11** (or **fn + F11**) for fullscreen, **F4** to change controls, **F10** for all settings.

Your saves are in `Documents/MCX360/userdata`.

#### macOS troubleshooting

- **Nothing happens or the app closes right away:** check that `Documents/MCX360/game/default.xex` exists.
- **F-keys change brightness or volume instead:** hold **fn**, or turn on **System Settings → Keyboard → Keyboard Shortcuts → Function Keys → Use F1, F2, etc. keys as standard function keys**.
- **Logs:** right-click **MCX360.app → Show Package Contents → Contents → MacOS → logs**.

---

### Linux

**Needs:** a 64-bit x86 PC, a distribution with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36, Linux Mint 21, Arch and newer), and working Vulkan drivers. X11 and Wayland both work.

#### 1. Install Vulkan drivers (if you don't have them)

Check with `vulkaninfo --summary`. If that command is missing or shows no GPU, install the drivers:

| Distribution | AMD and Intel | NVIDIA |
|---|---|---|
| Ubuntu, Debian, Mint | `sudo apt install mesa-vulkan-drivers vulkan-tools` | the proprietary driver (Additional Drivers / `ubuntu-drivers`) |
| Fedora | `sudo dnf install mesa-vulkan-drivers vulkan-tools` | the RPM Fusion `akmod-nvidia` driver |
| Arch, Manjaro | `sudo pacman -S vulkan-radeon` (AMD) or `vulkan-intel` (Intel), plus `vulkan-tools` | `sudo pacman -S nvidia-utils` |

#### 2. Install

```sh
tar -xzf MCX360-Linux-x86_64.tar.gz
cd MCX360-Linux-x86_64
chmod +x mcx360
```

The folder contains `mcx360`, `librexruntime.so`, `librexgpu-xenos.so` and `README.txt`. Keep them together; the game loads its libraries from its own folder.

#### 3. Add your game

1. Run `./mcx360` once. It creates the data folder **`~/MCX360`** and closes because the game isn't there yet.
2. Copy your folders into it:
   ```
   ~/MCX360/
   ├── game/          ← everything from Step 1
   ├── tu/            ← everything from Step 2
   └── mc360.toml
   ```

#### 4. Play

```sh
cd MCX360-Linux-x86_64
./mcx360
```

Press **F11** for fullscreen, **F4** to change controls, **F10** for all settings. Your saves are in `~/MCX360/userdata`.

#### Linux troubleshooting

- **"cannot open shared object file":** run `./mcx360` from inside its folder, with the two `.so` files next to it.
- **"version `GLIBC_2.35' not found":** your distribution is too old; use one from the list above.
- **Black window or a Vulkan error:** check `vulkaninfo --summary` and install the drivers from step 1.
- **No sound:** the game plays silently if no sound device is available. Make sure PipeWire or PulseAudio is running.
- **Logs:** the `logs` folder next to `mcx360`.

---

### Android

**Needs:** a 64-bit phone or gaming handheld with Android 10 or later and Vulkan graphics.

#### 1. Install

1. Download **`MCX360-Android.apk`** on the device and open it.
2. If Android asks, allow your browser or file manager to install unknown apps.
3. Open **MCX360 Edition**. When it asks for **All files access**, turn it on. The game needs it to read your game folder, and it restarts by itself afterwards.

#### 2. Add your game

The app creates a folder named **`MCX360`** in the internal storage. Copy your folders into it, over USB or with a file manager:

```
Internal storage/MCX360/
├── game/          ← everything from Step 1
├── tu/            ← everything from Step 2
└── mc360.toml
```

#### 3. Play

Open the app again. Touch controls appear on the screen, hide when a controller is connected and come back when it's disconnected. The controls built into a handheld count as a controller.

**Two screens (AYN Thor and similar):** the same APK uses the second screen by itself. It shows your health, hunger, hotbar, coordinates and a live map, with buttons for the inventory, crafting and pause. Press a button again to close its screen. On a device with one screen the game simply runs as usual.

Your saves are in `MCX360/userdata`. Copy that folder somewhere safe before moving to a new device.

#### Android troubleshooting

- **The game doesn't find your files:** check that `MCX360/game/default.xex` exists and that **All files access** is on (Settings → Apps → MCX360 Edition → Permissions).
- **Black bars or a stretched picture:** the picture fills the screen by default. Set `present_letterbox = true` in `mc360.toml` to keep its original shape.
- **Logs:** `MCX360/logs`.

---

### iPhone

**Needs:** iOS 16 or later.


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
