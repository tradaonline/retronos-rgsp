<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="res/web/retronos-mark.svg">
    <img src="res/web/retronos-mark-light.svg" width="260" alt="Retronos">
  </picture>
</p>

<h3 align="center">A fast, lightweight retro gaming firmware based on ZyperOS, ported to the Anbernic RG SP (Allwinner H700).</h3>

<p align="center">
  <b>Runs entirely from the microSD card. The handheld's stock firmware is left as it is.</b><br>
  Box art, Favorites and Recents, Bluetooth audio &amp; controllers, 720p60 HDMI out, USB/Wi-Fi file transfer, and Wi-Fi system updates. Free and open source under GPL-3.0.
</p>

<p align="center">
  <a href="https://github.com/tradaonline/retronos-rgsp/releases/latest"><b>Releases</b></a> &nbsp;·&nbsp;
  <a href="#romm-your-own-game-library-built-in">RomM</a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#rg-sp-port-status">RG SP status</a> &nbsp;·&nbsp;
  <a href="#install--build-rg-sp">Install &amp; Build</a> &nbsp;·&nbsp;
  <a href="README.vi.md">Tiếng Việt</a>
</p>

---

**Retronos** is an open-source fork of **[ZyperOS](https://github.com/tarikbc/ZyperOS)**, created by **Tarik Caramanico**. This repository is the port to the **Anbernic RG SP**. It shares its launcher with [Retronos for the TrimUI Smart Pro S](https://github.com/tradaonline/retronos) and adds its own board support: a Plastron (Buildroot) system for the H700, an SDL2 video driver for the Mali fbdev, and the RG SP device profile.

Retronos is not an official ZyperOS release, and the ZyperOS name and artwork are not used in it (see [License & Trademarks](#license--trademarks)).

## Other Retronos Handhelds

Looking for Retronos on another device? All Retronos ports share the same launcher, built-in RomM client (with cross-device save & resume-point sync), and 9-language UI:

- **TrimUI Smart Pro S (`TG5050`)** — [tradaonline/retronos](https://github.com/tradaonline/retronos): 1280×720 widescreen handheld (Allwinner A523/T527 + Mali-G57 Vulkan for PSP), ~5–6s boot, active PWM fan & `HOME` quick controls, and Wi-Fi OTA updates.
- **Anbernic RG353V (`RK3566`)** — [tradaonline/retronos-rg353v](https://github.com/tradaonline/retronos-rg353v): 640×480 vertical handheld with Mali-G52 Panfrost, dual microSD (`TF1`+`TF2`), touchscreen, Mini-HDMI out, and A/B Wi-Fi OTA updates.

## RomM: your own game library, built in

Retronos has a **[RomM](https://romm.app) client inside the launcher**. RomM is a self-hosted library for your games. With the client you browse that library, download games to the card and keep saves in sync, all from the handheld.

On other handheld firmwares, RomM is a separate app that you open, use and close, such as [Grout](https://github.com/rommapp/grout) or the muOS RomM app. In Retronos it is part of the launcher, and save sync happens on its own around every game you play.

<p align="center">
  <img src="docs/romm/systems.png" width="400" alt="RomM Library: systems on the server and how many are on the card">
  <img src="docs/romm/results.png" width="400" alt="Searching every system on RomM at once">
</p>

- **Pair without a password.** The handheld shows a QR code and an 8-character code, and you approve it on your phone. Only the server's address is typed on the handheld. RomM lists the handheld under its devices and can remove it at any time.
- **Browse and search the whole library.** Games are grouped by system, with how many of each are already on the card. Search covers every system and updates as you type. The catalog is cached on the card, so the library still opens when the server is out of reach.
- **Downloads go to the right folder.** Each game lands in the shelf folder its system uses, with no file moving afterwards. Downloads run one at a time in a queue under **MENU > Downloads**. A partial download continues when Wi-Fi comes back.
- **Saves sync by themselves.** Before a game starts, the newer save on RomM is fetched, waiting at most 3 seconds. After you play, your save is sent back. When both copies changed, you pick which one to keep, and the other is kept as a backup. The last 5 saves of each game are kept on the card.
- **Resume points between your handhelds.** Each RomM game's auto save state is sent after you play and fetched on your other Retronos handheld before the game starts, so it picks up where you stopped. It is light by design: nothing runs during a game or on a timer, one transfer at a time and only after the saves, and while offline it waits and goes when Wi-Fi is back. When both handhelds played, the newer state wins and the replaced one is kept in `.romm-backup`. States stay between Retronos handhelds, because RomM's browser player runs other builds of the cores.
- **Sync your way.** Every Save Sync choice changes on its page: before a game (ask RomM or not), after a game (send or not), what to do when both copies changed (ask, keep this one, or use RomM's), backups (1, 3, 5 or 10), resume points on or off, and what may sync over a phone's mobile data.
- **RetroAchievements from your RomM account.** The library shows each game's progress as RomM keeps it ("8/43 achievements"), with no extra request. Signing in to RetroAchievements fills in the name your RomM account has linked, and after an unlock RomM is asked once to bring the progress again. A handheld paired before v1.0.2 pairs once more for this.
- **The right time for sync.** The clock is set from the network each time Wi-Fi connects, then nothing keeps running.
- **Clear errors, and games never wait.** If something fails, the handheld tells you which step failed: Wi-Fi, DNS, a timeout, TLS, the server, or a removed pairing. Games on the card always start, whether RomM answers or not.

Open it from **MENU > Downloads > RomM Library** and **Save Sync**. It needs a RomM 5 server with device pairing, on your own network or on the Internet.

---

## Features

Inherited from the ZyperOS base (see [the guide](docs/guide.md) for general usage):

- **Pixel-art home:** Spotlight, Gallery and Grid home styles with Favorites, Recents, Collections, Search Games and Random Game.
- **Forty-seven system shelves,** from Atari 2600 and SG-1000 to PlayStation, PSP, Dreamcast, Nintendo 3DS *(optional, via Pocket Native)*, Arcade, MAME, Doom, ScummVM, PICO-8 and OpenBOR. Which of them run well on the H700 is still being measured (see below).
- **Zipped ROMs:** Stored, Deflate and LZMA archives are read directly.
- **9 languages:** English, Chinese (Simplified), Spanish, Portuguese (Brazil), French, German, Japanese, Italian and Vietnamese, chosen on first start or in **MENU > Language**.
- **Display:** Light and Dark themes with accent colors, Night Mode, and the Sharp-Shimmerless, CRT, Scanlines and LCD Grid shaders.
- **Scraper & downloads:** covers, video snaps, cheats and RetroAchievements fetched on the device from libretro, ScreenScraper and SteamGridDB.
- **Bluetooth audio & controllers:** pair and connect **Bluetooth speakers/headsets** (A2DP via BlueZ 5 + `bluez-alsa`) and **Bluetooth gamepads** (Classic HID and BLE HOGP, supporting Switch and Xbox modes with dual analog sticks and analog triggers) simultaneously without disconnecting each other. Under **MENU > Bluetooth**, switch **Controller** between **Player 1** (main control) and **Player 2** (local 2-player alongside the handheld's controls), and switch **Buttons** between **Nintendo** and **Xbox** face layouts.
- **HDMI output:** output **720p60** video and **HDMI audio** (`ahubhdmi`) to a TV or monitor at boot or on hotplug, keeping the launcher's 3:2 aspect ratio centered on 16:9 screens. Closing the RG SP clamshell lid while on HDMI keeps the handheld awake for couch play with a Bluetooth controller.
- **File transfer:** manage ROMs, BIOS, music and saves from any browser over **Wi-Fi File Transfer** (`http://retronosflip.local`, 4-digit PIN) or expose the `RETRONOS` FAT32 partition directly over USB-C via **USB Flash Drive** mode.
- **Saves, hotkeys & performance tuning:** autosave, six save slots, per-game and per-system button remapping, core options, cheats, H700 CPU power profiles (`Full` / `Medium` / `Light`), lazy-loading of heavy cores (`>= 8 MiB`) when opening a system folder, and LZ4-HC SquashFS rootfs.

Place games under `Roms/<system>/` (ZyperOS and EmulationStation folder names such as `gba`, `snes`, `psx` and `megadrive` both work) and BIOS files loose in `Bios/`.

---

## RG SP port status

Hardware: Allwinner **H700** (4× Cortex-A53), **Mali-G31 MP2**, **720×480** panel, Realtek **RTL8821CS** Wi-Fi/Bluetooth, sunxi audio codec, AXP2202 power, rumble motor. The stock Anbernic Linux **4.9.170** kernel and device tree are kept, unchanged.

| Subsystem | Status | How it is driven |
|---|---|---|
| **Boot** | Working | Stock boot0/U-Boot; a small busybox initramfs in `p4` mounts the `p5` SquashFS. `RETRONOS` boot logo from `p2`. |
| **Display & GPU** | Working | SDL2 `malifb` driver + OpenGL ES 2 on Mali-G31 (fbdev, vsync); the 1152×768 canvas is scaled onto 720×480. |
| **Controls & rumble** | Working | evdev (`ANBERNIC-keys`, d-pad from `ABS_HAT0X/Y`) with `EV_FF` rumble. |
| **Wi-Fi** | Working | RTL8821CS (`8821cs`) with `wpa_supplicant`; joins saved networks at boot. |
| **SD card storage** | Working | `p6` grows to fill the card on first boot. |
| **Audio** | Working | sunxi `audiocodec` (speaker + `lineout volume`, event-driven headphone sense on `extcon0`) and Bluetooth A2DP (`bluez-alsa`). |
| **Games & GPU shaders** | Working | libretro cores under Diatom (CPU + Mali-G31 GLES2/GLES3, Sharp-Shimmerless/CRT/Scanlines/LCD shaders, H700 CPU power profiles, lazy-loaded heavy cores). |
| **Bluetooth (audio & controllers)** | Working | RTL8821CS native `aarch64` `rtk-hciattach` + BlueZ 5 + `bluez-alsa`; simultaneous A2DP speakers/headsets and HID/BLE controllers with Player 1/2, dual sticks, and Nintendo/Xbox layout toggles. |
| **Clamshell lid** | Working | Hall sensor locks/unlocks on LCD, and stays awake when closed on HDMI. |
| **USB Flash Drive** | In test | Exposes `p6` FAT32 (`RETRONOS`) over USB-C via configfs `mass_storage` (`5100000.udc-controller`). |
| **HDMI output** | In test | 720p60 via sunxi `dispdbg` (`switch1`) + `ahubhdmi` audio on boot/hotplug, with lid-close sleep suppressed while connected. |

Only what has been seen working on the device is marked as working.

---

## Install & Build (RG SP)

### 1. First-time microSD install

1. Flash `retronos-rgsp-ui.img` to a microSD card (8 GB or more) with **BalenaEtcher**, **Rufus**, **Raspberry Pi Imager**, or on Linux:
   ```sh
   sudo dd if=retronos-rgsp-ui.img of=/dev/sdX bs=4M status=progress conv=fsync
   ```
2. Boot the RG SP from the card. `Roms/`, `Bios/`, `Saves/`, `Music/` and `.userdata/rgsp/` are created on the `RETRONOS` partition.

#### GPT 6-partition layout

| Partition | Size | Format | Role |
|---|---|---|---|
| boot area | 36 MiB | Raw | Stock boot0 and U-Boot package, copied verbatim |
| `p1` | 1 MiB | Raw | Reserved (`special`) |
| `p2` | 32 MiB | FAT32 (`VOLUMN`) | `bootlogo.bmp` (720×480) |
| `p3` | 16 MiB | Raw | Stock U-Boot environment, unchanged |
| `p4` | 64 MiB | Android boot image v2 | Stock 4.9.170 kernel and DTB + Retronos initramfs (mounts `p5`, applies system updates) |
| `p5` | 512 MiB | SquashFS (LZ4-HC) | Read-only Retronos system (`rgsp-ui-rootfs.squashfs`) |
| `p6` | rest of card | FAT32 (`RETRONOS`) | `RETROLOG.ID`, ROMs, BIOS, saves, music, `.userdata/`, `.dev/`, `Developer/` |

### 2. Building from source

Requires Docker on Linux. The image keeps Anbernic's boot chain, kernel and Mali user-space driver, which are not in this repository: they are read from a dump of your own stock card (`../reference/`) and from `../rgsp-blobs/` (`libmali`).

```sh
make -C plastron rgsp-ui DEV=1   # plastron/out/rgsp-ui-rootfs.squashfs
make -C plastron rgsp-stage2     # plastron/out/retronos-rgsp-ui.img
```

SSH is **not** started at boot; enable it in `MENU > Developer Mode` (keys only). It accepts the keys in `plastron/local/authorized_keys` (git-ignored, baked into the image) and any `*.pub` file in the card's `Developer/` folder.

Host checks:

```sh
make check-mdns check-devices
```

### 3. Updating over Wi-Fi

From a computer on the same network, with a development image and your key on the handheld:

```sh
make -C plastron rgsp-ota HOST=retronosflip.local   # or HOST=<the RG SP's IP>
```

`tools/rgsp-wifi-push.sh` checks the SquashFS header and size, uploads to `.dev/root-update.squashfs.part`, compares SHA-256 on both ends, writes `.dev/root-update.squashfs.sha256`, moves the file into place and reboots. When `rgsp-boot.img` is supplied and differs from `p4`, it is also staged and verified in `.dev/boot-update.img` (written safely on next boot by `rgsp-boot-update`, logged in `.dev/boot-update.log`). Nothing is written to a partition over the network. At the next boot the initramfs checks the rootfs file and its SHA-256 again, writes `p5`, reads `p5` back against the same SHA-256, and records the result in `.dev/root-update.log`. A file that fails the check is renamed `root-update.squashfs.bad` and `p5` is left as it was.

---

## Nintendo 3DS via Pocket Native (Optional)

Retronos does not ship Nintendo 3DS emulator binaries or encryption keys, but includes native Home-screen integration for **[Pocket Native](https://github.com/whovian64/pocket-native)** (an open-source static recompiler that translates 3DS games into native ARM64 code, supporting Mali-G31 + `/dev/fb0` on H700). Once installed on your microSD card, a dedicated **Nintendo 3DS** console icon automatically appears on the Home screen, launches Pocket Native directly on `A`, displays your built game count, and hides the duplicate `Pocket Native` entry from `Ports`.

### 1. Install Pocket Native

1. Download the latest `pocket-native-handheld-*-aarch64.zip` from **[whovian64/pocket-native Releases](https://github.com/whovian64/pocket-native/releases)**.
2. Extract both `Pocket Native.sh` and the `Pocket Native/` folder into `Roms/Ports/` on your `RETRONOS` partition (via Wi-Fi File Transfer, USB Flash Drive, or SD card reader):
   ```text
   RETRONOS/
   └── Roms/
       ├── Ports/
       │   ├── Pocket Native.sh
       │   └── Pocket Native/
       │       └── engine/...
       └── 3ds/
           ├── <your-games>.3ds / .cia / .cci
           └── aes_keys.txt          (optional, only for encrypted ROMs)
   ```
3. Reboot or run **Rescan** in Retronos. The **Nintendo 3DS** console icon will appear automatically on the Home screen.

### 2. Add and Build 3DS ROMs

1. Copy `.3ds`, `.cia`, or `.cci` game dumps (plus any update/DLC `.cia` files) into `Roms/3ds/`.
   - **Decrypted ROMs** work right away with no key file needed.
   - **Encrypted ROMs** (including encrypted `.cia` updates/DLC) require your console's `aes_keys.txt` placed at `Roms/3ds/aes_keys.txt`.
2. Open **Nintendo 3DS** from the Home screen.
3. On first launch, open **Settings → ROM folder** inside Pocket Native and set it to `/mnt/SDCARD/Roms/3ds`.
4. Choose **Add games**, mark the games with `A` (or `X` for all), and press `START` to build them directly on the RG SP (direct `aarch64` recompilation takes only a few seconds per game and uses ~50–80 MB RAM).
5. **Recommended single-screen settings (720×480):** open **Settings → Display** (or press `L3 + R2` in-game) and set **Layout** to **Top only** (press `L2` whenever you need to view the bottom screen) or **Overlay**.

> **Important H700 note:** Always build games directly on the RG SP (via **Add games** or **Build again**) rather than copying pre-built `Pocket Native/games/<titleid>/title.so` files from another ARM64 handheld (such as the TrimUI Smart Pro S). On the H700's Linux 4.9 Mali-G31 driver, `mali_kbase` maps its tracking handle inside the low 8 GiB virtual address range, so Pocket Native automatically compiles with `RECOMP_FAR=1` on the RG SP to avoid EGL `0x3001` initialization failures.

---

## Credits

Retronos is built on the work of the upstream ZyperOS author and community:

- **Tarik Caramanico**, creator of **[ZyperOS](https://github.com/tarikbc/ZyperOS)**, which provides the launcher, UI design system, scraping and downloads, Diatom integration and the Plastron build infrastructure.
- **Eric Reinsmidt**, for [TortOS](https://github.com/ericreinsmidt/TortOS), [TortOS Installer](https://github.com/ericreinsmidt/TortOS-Installer), [plastron](https://github.com/ericreinsmidt/plastron) and [Diatom](https://github.com/ericreinsmidt/diatom). His code keeps its original notices ([LICENSES/](LICENSES/)).
- **[ROCKNIX](https://github.com/ROCKNIX/distribution)**, **[PortMaster](https://portmaster.games)**, **[plorpOS](https://github.com/thwonp/plorpOS)**, **OpenBOR**, the **libretro** core authors, **OpenGameArt** CC0 composers, **Lexend**, **zadpos** and **Timothy Lottes** (see [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)).
- **Anbernic**, whose stock boot chain, kernel and GPU driver the RG SP image runs on. They are not part of this repository.

## License & Trademarks

- Source code is licensed under the **[GNU General Public License v3.0](LICENSE)** (`GPL-3.0-only`), with [NOTICE](NOTICE) preserving the upstream copyright and its section 7 terms.
- [`diatom/`](diatom/) is under the Mozilla Public License 2.0 ([diatom/LICENSE](diatom/LICENSE)); [`plastron/`](plastron/) is under GNU GPL v3 ([plastron/LICENSE](plastron/LICENSE)); third-party assets and cores keep their own licenses ([THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)).
- Per [TRADEMARK.md](TRADEMARK.md) and [NOTICE](NOTICE) section 7(e), the **ZyperOS** name, the **Zyper** mascot and artwork, the ZyperOS logos and `zyperos.com` belong to Tarik Caramanico and are not used in Retronos builds. **Retronos** is an independent community fork, not an official ZyperOS release.
