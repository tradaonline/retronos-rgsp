<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="res/web/retronos-mark.svg">
    <img src="res/web/retronos-mark-light.svg" width="260" alt="Retronos">
  </picture>
</p>

<h3 align="center">A fast, lightweight retro gaming firmware based on ZyperOS, ported and tuned for the TrimUI Smart Pro S (TG5050).</h3>

<p align="center">
  <b>Boots to the UI in ~5–6 seconds from microSD. Leaves stock internal storage untouched.</b><br>
  Forty-five systems with box art, PortMaster ports, RetroAchievements, music &amp; video playback, smart power/fan control, and Wi-Fi OTA updates. Free and open source under GPL-3.0.
</p>

<p align="center">
  <a href="https://github.com/tradaonline/retronos/releases/latest"><b>Releases</b></a> &nbsp;·&nbsp;
  <a href="#features">Features</a> &nbsp;·&nbsp;
  <a href="#supported-systems">Systems</a> &nbsp;·&nbsp;
  <a href="#retronos-enhancements--tg5050-port">TG5050 Enhancements</a> &nbsp;·&nbsp;
  <a href="#install--build-tg5050">Install &amp; Build</a> &nbsp;·&nbsp;
  <a href="README.vi.md">Tiếng Việt</a>
</p>

---

**Retronos** is an open-source fork of **[ZyperOS](https://github.com/tarikbc/ZyperOS)** (originally created by **Tarik Caramanico**), maintained here to support and optimize the **TrimUI Smart Pro S (`TG5050`)**. It runs 100% from a microSD card and never writes to the handheld's internal eMMC: remove the card and the device boots its stock firmware normally.

## Features

Inherited from the ZyperOS base (see [the guide](docs/guide.md) for general usage):

- **Forty-five systems,** from Atari 2600 and SG-1000 to PlayStation, PSP, Dreamcast, Saturn, Arcade, MAME, Doom, ScummVM, PICO-8, and OpenBOR ([the list](#supported-systems)).
- **Ports:** one-press [PortMaster](https://portmaster.games) setup and in-game menu integration over ports.
- **Bring your own PICO-8:** drop your official Raspberry Pi PICO-8 files onto the card for native carts and Splore; without it, FAKE-08 runs carts automatically.
- **Nintendo DS:** [DSperate](https://github.com/beebono/DSperate) with multiple screen layouts, d-pad stylus, and per-game language selection.
- **Zipped ROMs:** supports Stored, Deflate, and LZMA archives directly.
- **Pixel-art home:** Spotlight, Gallery, and Grid home styles with Favorites, Recents (including last played timestamps & screenshots), Collections, Search Games, and Random Game.
- **9 languages:** English, Chinese (Simplified), Spanish, Portuguese (Brazil), French, German, Japanese, Italian, and **Vietnamese** (`vi`, 2,189 translated strings), configurable on first start or in **MENU > Language**.
- **Display & shaders:** Light and Dark themes with 10 accent colors, Night Mode, screen color/gamma calibration, Sharp-Shimmerless, CRT, Scanlines, and LCD Grid shaders, plus handheld borders.
- **Built-in Scraper & Downloads:** fetches covers, video snaps, cheats, and RetroAchievements directly on-device from libretro, ScreenScraper, and SteamGridDB, with offline-queued RetroAchievements support.
- **Wi-Fi File Transfer & Media Player:** manage ROMs, BIOS, music, and saves from any browser behind a 4-digit PIN, plus an MP3/MP4 (`mp4d`) player with background playback and a 5-band equalizer.
- **Autosave, save slots & hotkeys:** six save slots, quick save/load, per-game/per-system button remapping, core options, cheats, rumble, and screenshots (`MENU + L1`).

## Supported systems

| | |
|---|---|
| **Nintendo** | NES, SNES, Nintendo 64, Game Boy, Game Boy Color, Game Boy Advance, Nintendo DS, Virtual Boy, Pokémon Mini, Game & Watch |
| **Sega** | SG-1000, Master System, Genesis, Game Gear, Sega CD, 32X, Saturn, Dreamcast |
| **Sony** | PlayStation, PSP |
| **Atari** | Atari 2600, Atari 5200, Atari 7800, Atari Lynx |
| **Others** | TurboGrafx-16 and CD, Neo Geo, Neo Geo CD, Neo Geo Pocket and Color, WonderSwan and Color, ColecoVision, Vectrex, MSX2, 3DO |
| **Arcade and more** | Arcade, MAME, NAOMI, Atomiswave, Doom, ScummVM, PICO-8, TIC-80, OpenBOR, J2ME, and PortMaster's ports |

Place games under `Roms/<system>/` (both ZyperOS and EmulationStation folder names such as `nds`, `gba`, `psx`, and `megadrive` work out of the box) and BIOS files loose in `Bios/`.

---

## Retronos Enhancements & TG5050 Port

These additions and optimizations are implemented specifically for the **TrimUI Smart Pro S (`TG5050` — Allwinner A523/T527 + Mali-G57 MC1)**:

### Highlights

- **~5–6s cold boot:** trimmed U-Boot `p2` bootargs (`loglevel=1 quiet`, disabling `slub_debug=UFPZ` & `earlycon`), DWARF-stripped `mali_kbase.ko` (30 MB → 1.1 MB), block-sorted SquashFS (`squashfs-sort`), boot-time `performance` clocks + `rcu_expedited=1`, seamless `RETRONOS` U-Boot `bootlogo.bmp` → DRM `splash` handoff, and deferred Wi-Fi/BT/SSH initialization after the first UI frame via `/tmp/zyperos_ready`.
- **~807 MB free RAM & zero-fork hardware daemon:** native C `tg5050-fand` daemon (`< 300 KiB` RSS, zero steady-state forks), lazy-loaded `aic8800_*` Wi-Fi/Bluetooth kernel modules with 10-minute idle auto-unmount when SSH is inactive, and tuned VM cache settings.
- **Quick Controls Overlay (`HOME` button — works anywhere, even in-game):** 6-tile instant overlay for **Performance**, **Fan Speed**, **Wi-Fi**, **Bluetooth**, **Stick LEDs**, and **Rumble**. Press `A` to toggle radios asynchronously; hold `A` (`~0.65s`) on Wi-Fi or Bluetooth to jump straight to network scan / pairing.
- **3 real hardware power profiles + Smart Balanced + physical `FN` lock:**
  - **Quiet:** CPU `schedutil` capped at `1.032 / 1.200 GHz`, GPU `simple_ondemand` capped at `400 MHz`.
  - **Balanced (Smart):** automatically boosts to full clocks for 3D systems (PS1, PSP, Dreamcast, N64, Saturn, NAOMI, Atomiswave, 3DO, NDS) while keeping 2D consoles cool and efficient.
  - **Performance (or `FN` switch ON):** locks CPU (`1.416 / 2.160 GHz`) and Mali-G57 GPU (`888 MHz`). When `FN` locks Performance or Mute, manual UI overrides explain why and stay synchronized.
- **Full Vietnamese localization (`vi`):** 2,189 strings across the launcher UI, Quick Controls overlay, and Web File Transfer with full diacritic support in Lexend.
- **Shared ALSA `dmix` audio & Bluetooth audio:** 48 kHz `dmix` mixing across UI sounds, `mp4d`, and emulators plus seamless speaker / 3.5 mm / Bluetooth switching (`bt-alsa`).
- **Native Wi-Fi OTA updater (`zyperos-update`):** downloads SquashFS `p5` and optional `p4` updates directly on-device, verifies `hsqs`/`ext4` headers and SHA-256 checksums, stages atomically to `.dev/`, and flashes safely on reboot with orange LED feedback and logging to `BOOTP4.LOG`.

### Comparison with Stock TG5050 Firmware

| Item | Stock Firmware | Retronos (TG5050) |
|---|---|---|
| **Install & eMMC safety** | Modifies internal eMMC | Runs 100% from microSD, eMMC untouched |
| **Cold boot time** | ~25–35 s | **~5–6 s** with unified Retronos boot splash |
| **Available free RAM** | ~650 MB | **~807 MB / 960 MB** |
| **Launcher & UX** | Basic stock frontend | 60 fps UI (Light/Dark, box art + video, in-game `HOME` overlay) |
| **Vietnamese UI** | Partial / broken accents | **100% complete (`vi`)** |
| **Power & thermal control** | Limited | Real CPU/GPU scaling, Smart Balanced, 6-level PWM fan, `FN` sync |
| **Transfers & updates** | Card removal required | Browser File Transfer + **Wi-Fi OTA** to `p5` |

### TG5050 Hardware Support

| Subsystem | Support Details |
|---|---|
| **SoC & GPU** | Allwinner A523/T527 (4× A55 `1.416 GHz` + 4× A55 `2.160 GHz`) + Mali-G57 MC1 (`888 MHz`, KMSDRM/GBM/EGL/GLES2) |
| **Display & Backlight** | 1280×720 IPS 60 Hz VSync; early brightness restore in `p4 /init`; screen lock via `MENU + L2` |
| **Active Cooling Fan** | PWM `/sys/class/hwmon/hwmon0/pwm1` curve across `thermal_zone0..2` or manual levels `0..4` |
| **Wi-Fi 6 & Bluetooth 5.4** | AIC8800 (`aic8800_bsp` / `aic8800_fdrv` / BlueSleep LPM) with rfkill & BT game audio |
| **Audio** | Stereo speakers, 3.5 mm jack auto-switch, Bluetooth audio, 48 kHz ALSA `dmix` + 5-band EQ |
| **Rumble** | `pwm-vibrator` (`/dev/input/event1`) in-game & Quick Controls haptic feedback |
| **Stick RGB LEDs** | Kernel `/sys/class/led_anim/` driver synced with accent theme and instant on/off toggle |
| **Physical `FN` Switch** | `GPIO 363` (active-LOW): **Mute / High Performance / Wi-Fi Off / Disabled** with OSD notifications |
| **Controls** | D-Pad, dual calibrated analog sticks, `A/B/X/Y`, `L1/L2/R1/R2`, `SELECT`, `START`, `MENU`, `HOME`, `VOL+/-`, `POWER` |

---

## Install & Build (TG5050)

### 1. First-time microSD install

1. Download `retronos-tg5050.img.xz` from **[Releases](https://github.com/tradaonline/retronos/releases/latest)** (or build it locally to `plastron/out/retronos-tg5050.img.xz`) and verify against `SHA256SUMS`.
2. Flash directly to a microSD card (>= 8 GB) using **BalenaEtcher**, **Rufus**, **Raspberry Pi Imager**, or Linux CLI:
   ```sh
   xzcat retronos-tg5050.img.xz | sudo dd of=/dev/sdX bs=4M status=progress conv=fsync
   ```
3. Boot the TrimUI Smart Pro S from the card. Folders (`Roms/`, `Bios/`, `Saves/`, `Music/`, `.userdata/tg5050/`) are initialized automatically.

#### GPT 5-partition layout
| Partition | Size | Format | Role |
|---|---|---|---|
| `p1` | 5 GiB | FAT32 (`RETRONOS`) | `RETROLOG.ID`, `bootlogo.bmp`, ROMs, BIOS, Saves, Music, `.userdata/`, `.dev/` |
| `p2` | 16 MiB | Raw | U-Boot environment |
| `p3` | 96 MiB | Android boot.img | Linux 5.15.147 kernel + DTB |
| `p4` | 8 MiB | ext4 | Stage-1 `/init` (early backlight restore + atomic OTA flasher) |
| `p5` | 512 MiB | SquashFS (LZ4) | Read-only Retronos rootfs (`tg5050-ui-rootfs.squashfs`) |

### 2. Building from source

Requires Docker on Linux and the vendor BSP/blobs directory (`../retrox/tg5050-blobs`):

```sh
make -C plastron tg5050-ui       # builds plastron/out/tg5050-ui-rootfs.squashfs
make -C plastron tg5050-image    # packs retronos-tg5050.img.xz + OTA manifests + SHA256SUMS
```

Host checks:

```sh
python3 tools/i18n.py
make check-rumble check-sidelights check-config
```

### 3. Updating via Wi-Fi OTA

- **On the handheld:** enable Wi-Fi and open **MENU → System Update** (checks `https://github.com/tradaonline/retronos/releases/latest/download/retronos-tg5050-update.txt` by default; place a custom URL in `.userdata/tg5050/update/source` for local LAN testing).
- **Direct push from PC during development:**
  ```sh
  make -C plastron tg5050-ota HOST=retronos.local
  ```
- **Manual staging:** copy `tg5050-ui-rootfs.squashfs` to `RETRONOS/.dev/root-update.squashfs` and reboot. `p4 /init` verifies the `hsqs` magic, flashes `p5` atomically (amber LED for ~12–15 s), logs to `BOOTP4.LOG`, and boots the updated OS without touching ROMs or saves.

---

## Credits

Retronos is built on the work of the upstream ZyperOS author and community:

- **Tarik Caramanico**, creator of **[ZyperOS](https://github.com/tarikbc/ZyperOS)**, which provides the core launcher, UI design system, scraping/downloads, Diatom integrations, and Plastron build infrastructure.
- **Eric Reinsmidt**, for [TortOS](https://github.com/ericreinsmidt/TortOS), [TortOS Installer](https://github.com/ericreinsmidt/TortOS-Installer), [plastron](https://github.com/ericreinsmidt/plastron), and [Diatom](https://github.com/ericreinsmidt/diatom). His code retains his original notices ([LICENSES/](LICENSES/)).
- **[ROCKNIX](https://github.com/ROCKNIX/distribution)**, **[PortMaster](https://portmaster.games)**, **[plorpOS](https://github.com/thwonp/plorpOS)**, **OpenBOR**, **libretro** core authors, **OpenGameArt** CC0 composers, **Lexend**, **zadpos**, and **Timothy Lottes** (see [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)).

## License & Trademarks

- Source code is licensed under the **[GNU General Public License v3.0](LICENSE)** (`GPL-3.0-only`), with [NOTICE](NOTICE) preserving upstream copyright and section 7 terms.
- [`diatom/`](diatom/) is under the Mozilla Public License 2.0 ([diatom/LICENSE](diatom/LICENSE)); [`plastron/`](plastron/) is under GNU GPL v3 ([plastron/LICENSE](plastron/LICENSE)); third-party assets and cores keep their respective licenses ([THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)).
- Per [TRADEMARK.md](TRADEMARK.md) and [NOTICE](NOTICE) section 7(e), the **ZyperOS** name, **Zyper** mascot/dog artwork, logos, and `zyperos.com` marks belong exclusively to Tarik Caramanico. **Retronos** is an independent community fork/port and is not an official ZyperOS release.
