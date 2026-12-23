# UFO Air Support (`UFO 空援`) — GTA VI PS5 iFruit Phone App

Native iFruit phone app for GTA VI on PS5 (`PPSA38500 v01.002.001`), built on [FruitBasket SDK v0.3.3](https://github.com/hadobedo/FruitBasket) (GPL-3.0).

## Description

Open **UFO 空援** on your in-game iFruit phone outdoors and press Cross to call a private UFO overhead. Pick from 5 effect styles — native volumetric red lasers, lightning, anti-gravity lift, double purge, or Story Beam — to clear pursuing police vehicles, helicopters, and hostile NPCs while protecting the player, partner, personal vehicles, and mission entities (12 m vehicle / 4 m foot safety radius).

露天室外打开手机「UFO 空援」，按 × 呼叫飞碟；支持 5 种特效模式（原生体积激光、天雷、反重力、双满贯、剧情光束）与白天自动阴天薄雾，清除周边追捕警车、直升机与敌对目标，始终保护主角、同伴、个人座驾与任务目标（车辆 12 米 / 徒步 4 米安全距离）。

## Screenshots

![UFO Orbital Beam Strike on Police Cruiser](docs/images/ufo-orbital-beam-strike.jpg)

| Night Hover & Police Helicopter Lock-On (`夜间悬停锁定警用直升机`) | Daytime Dark Overcast & 57-Light Hull (`白天阴天薄雾与 57 灯外壳`) |
| :---: | :---: |
| ![Night Hover Over Police Helicopter](docs/images/ufo-night-hover-heli.jpg) | ![Daytime Overcast UFO Hover](docs/images/ufo-daytime-overcast.jpg) |
| **Intersection Orbital Strike (`路口追捕警车实时打击`)** | **Cleared Perimeter & Player Safety (`清场完成与安全距离保护`)** |
| ![Orbital Strike Impact](docs/images/ufo-strike-blast.jpg) | ![Cleared Police Blockade Aftermath](docs/images/ufo-aftermath-safety.jpg) |

## Features

- **In-Game iFruit Phone App (`UFO 空援`)**: Runs in the background after you put the phone away; automatically closes the phone on call acceptance unless busy. Sorties run until the area stays clear, the sortie reaches its limit (5-minute cap for Clear All, up to 4 volleys in Demo mode), or you reopen the app to recall the saucer.
- **Native RAGE 9 Volumetric Lasers & Alien VFX**: Fires up to 8 simultaneous managed volumetric spotlights with a bright capsule core on the primary target, paired with an under-hull crackling energy vortex (`portal_lightning`), mode-matched audio, and ground/airborne impact bursts.
- **5 Selectable Effect Modes**: Switch in Settings between *Random (随机)* (picks among the three non-story styles each wave), *Laser & Lightning (激光天雷)*, *Anti-Gravity (反重力)* (no lasers or vortex), *Double Purge (双满贯)*, and *Story Beam (剧情光束)*.
- **Daytime Dark Overcast & Mist Atmosphere**: During daytime (`06:00–19:59`), smoothly transitions into `AM_Overcast` (dry thick overcast clouds, falling back to `overcast`) paired with `W_MOD_atmos_midLowPressure` (strong sky absorption + light mist, zero rain/wind debris) so hull glow and volumetric beams stand out in daylight; on departure the weather returns to the forecast and the modifier fades out in 3 s with strength restored. Night skies are untouched, and weather/timecycle changes are skipped (never overwritten) when another system owns or freezes the sky or holds the modifier slot.
- **Rain-Proof Hull Lights**: The saucer is `prop_am_light_ufo_01a` lit with its base 57-light set (including the 200 m blue downlight); unlike the story proxy, none of its lights are dimmed by rain wetness.
- **Full-Spectrum Threat Tracking**: Locks up to 16 targets per volley within 60 / 80 / 100 m — pursuing police vehicles, flying police helicopters, abandoned cop cars, and actively hostile NPCs on foot (including Stash House / stronghold gunmen actively in combat).
- **Anti-Clipping Flight & Safety Rules**: Probes rooftops and skyscrapers below the hull to clear tall buildings. Never targets the player, partner, personal/current vehicle, mission entities, or non-hostile civilians. Vehicle targets keep at least 12 m horizontal separation from protected entities; foot targets keep at least 4 m separation from the player and partner.

## Requirements

- **Console & Game**: PlayStation 5 running GTA VI `PPSA38500` version `01.002.001` (v1.2.1).
- **Host Runtime**: [FruitBasket v0.3.3](https://github.com/hadobedo/FruitBasket/releases) required for this release, running on PS5 **before** launching GTA VI.
- **UI Language**: The in-game phone UI is currently in Simplified Chinese (`UFO 空援`).

## Installation

### Option 1: FruitBasket Store (Once Listed)

Install **UFO 空援** directly inside the in-game **FruitBasket** app on your PS5 phone.

### Option 2: Single-File Offline Installer (`install-ufoairsupport.elf`)

1. Download `install-ufoairsupport.elf` from the [latest GitHub Release](https://github.com/bemfavivaEC807E52/gtavi-ps5-ufo-air-support/releases/latest).
2. Send `install-ufoairsupport.elf` to your PS5 ELF loader (port `9021`, or via Payload Manager).
3. Launch GTA VI with FruitBasket v0.3.3 running, open the in-game iFruit phone, and select **UFO 空援**.

### Option 3: Scripted Deploy & One-Click Rollback (Development)

Requires a completed local build (`build/`), a PS5 HTTP file manager (`:8888`), and an active ELF loader (`:9021`):

```powershell
# Preview deployment plan (--host can be omitted for --dry-run)
python scripts/deploy_ufo_airsupport.py --dry-run

# Deploy app (writes SHA-256 backup manifest before uploading)
python scripts/deploy_ufo_airsupport.py --host <PS5_IP>

# Roll back using the generated backup manifest
python scripts/rollback_ufo_airsupport.py --manifest "<backup_dir>\manifest.json" --host <PS5_IP>
```

## In-App Controls & Settings (`行动设置`)

- **Home Screen**: Displays live outdoors/sky readiness, active sortie status, tactical radar summary, **呼叫 UFO 空中支援** (Call Air Support), **紧急召回 UFO** (Emergency Recall), **立即扫描环境** (Scan Now), and **行动设置** (Settings).
- **Settings (`行动设置`)** — saved automatically to `/data/fruitbasket/apps/ufoairsupport/settings.txt`:
  - **打击模式 (`live_strike`)**: `实弹打击` (Live Strike, default) / `声光演习` (VFX & Audio Demo without explosions)
  - **特效模式 (`effect_mode`)**: `随机` (Random, default) / `激光天雷` (Laser & Lightning) / `反重力` (Anti-Gravity) / `双满贯` (Double Purge) / `剧情光束` (Story Scene 16 Beam)
  - **锁定半径 (`radius_m`)**: `60 米` / `80 米` (default) / `100 米`
  - **齐射波次 (`max_rounds`)**: `清完再走` (Clear All, default) / `4 波` / `8 波`
  - **游戏内提示 (`toasts`)**: `开启` (On, default) / `关闭` (Off)
  - **打开即呼叫 (`auto_call`)**: `关闭` (Off, default) / `开启` (Auto-Call on app open)

## Technical Highlights & Safety

- **Zero `eboot.bin` Hooks**: Installs no code hooks or patches into GTA VI's executable. All **122 native handlers** (including 30 optional handlers) run through FruitBasket's `phone_native()` bridge and an execute-only VM thunk (`src/ufo_vmthunk.S`, zero RIP-relative data references), with runtime first-16-byte + embedded hash verification on optional feature groups.
- **4 KiB Page-Split Memory Safety**: Splits all cross-process game memory reads/writes on 4 KiB page boundaries to avoid the PS5 Payload SDK `crt1.o` page-crossing copy overrun bug.
- **No Direct Save or Mission-Progression Calls**: Never invokes story mission progression, challenge scoring, clock writes, relationship changes, or save routines.
- **Reaper Cleanup**: Stranded saucer entities, lifted vehicles, managed lights, looped PTFX, looping hover audio, daytime weather overrides, and the daytime fog modifier are tracked and retried automatically if a transient queue stall occurs during departure or teardown.
- **Photo Mode Respect**: Detects active Photo Mode or existing managed lights and skips managed volumetric beams without disturbing user lights.
- **Coexistence**: Designed for FruitBasket v0.3.3 alongside common GTA VI PS5 payloads (do not mix older FruitBasket `<= 0.2.5` hosts that hook `PLAYER_PED_ID`).

## Building from Source

### Prerequisites

- **MSYS2** (`clang64` with `clang`, `lld`, `llvm-objcopy`, `llvm-objdump`)
- **PS5 Payload SDK** (`prospero-clang`, set `PS5_PAYLOAD_SDK`)
- **FruitBasket SDK v0.3.3** (clone [hadobedo/FruitBasket](https://github.com/hadobedo/FruitBasket), set `FRUITBASKET_SDK` to its `sdk/` directory)
- **Python 3** with `Pillow` and `numpy` (set `UFO_PYTHON` if not auto-detected)

### Build & Run Desktop Verification Suite

```powershell
# Windows (PowerShell)
$env:FRUITBASKET_SDK = "<path-to-FruitBasket>\sdk"
$env:PS5_PAYLOAD_SDK = "<path-to-ps5-payload-sdk>"
.\build.ps1 -Test

# Desktop unit tests only (no PS5 SDK required)
.\build.ps1 -HostOnly
```

```bash
# MSYS2 / Bash
FRUITBASKET_SDK=/path/to/FruitBasket/sdk PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk ./build.sh --test
```

Outputs in `build/`:
- `build/install-ufoairsupport.elf` — single-file PS5 installer (also used by FruitBasket Store)
- `build/ufoairsupport.elf` — standalone FruitBasket phone app binary
- `build/app.json`, `build/icon.bc7`, `build/SHA256SUMS`

## Development & Test Tools

- **Compilers & SDKs**: MSYS2 `clang` / `lld` / `llvm-objcopy`, PS5 Payload SDK (`prospero-clang`), FruitBasket SDK v0.3.3 (`phonekit` UI layout compiler & `desktop/phone.c` mock host), Python 3 + Pillow + NumPy (`layout.py`, `scripts/make_icon.py`).
- **Automated Test Suite**: Custom C host test harness (`tests/test_ufo_core.c`) covering **34 test groups** (target filtering, active world-activity combatant detection, helicopter driver discovery, 12 m vehicle / 4 m foot safety bubbles, 4 KiB page-split memory safety, anti-building-clipping probes, volumetric managed-light lifecycle / flush / long-distance carrier relocation, PTFX ordering, 3-band day/dusk/night exposure, weather overcast & restore reaper, and hover-audio reaper), plus `sha256sum -c build/SHA256SUMS` integrity verification.

## License & Attribution

- Licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE).
- Built on **FruitBasket + FruitBasket SDK v0.3.3** by **Nick's Works (`hadobedo`)** ([github.com/hadobedo/FruitBasket](https://github.com/hadobedo/FruitBasket)), licensed under GPL-3.0.
- Not affiliated with Rockstar Games, Take-Two Interactive, or Sony Interactive Entertainment.
