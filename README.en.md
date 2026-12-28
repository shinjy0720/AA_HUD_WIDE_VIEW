[한국어](README.md) · **English**

# AA Wide View (AA HUD Wide View)

The Android Auto edition of [CP Wide View](https://github.com/shinjy0720/Carplay-Hud-Wide-View): Android Auto route guidance on the MINI / BMW NBT Evo HUD with the same picture.
It is a release source in the MINI Custom App Installer app's NBT **Android Auto HUD** tab, chosen instead of the older AA HUD (nbt-aahud)
(same install path, same iDrive menu name **AA HUD advanced settings** — only one of the two is installed).

- **Current version: 1.1.11** (based on CP Wide View `v1.1.38`) · release name `AA Wide View V<version>`, tag `aawide-V<version>`
- Needs: NBT Evo + [NBT-AAD](https://github.com/Sq00ky/Supra-iDrive6-Android-Auto) (installed first from the app's Android Auto tab) + a HUD

## What it shows

The same picture as CP Wide View (its menu is made from CP's, so the same rows appear). Every situation, shot in the CP simulator:

- Arrow glow by the distance left (blue → yellow-green → amber → orange → red), on by default; off gives the plain arrow and the green blink before the turn
- Average-speed zones over the whole top, the lanes in the next-turn row
- Junction pictures (tunnel, underpass, overpass, bridge, toll gate; CP 1.1.26+) and fork arrows (AA's forks and highway splits; CP 1.1.30+)
- Speed cameras and zones **read from the app's screen** (V1.1.2+): `libaahud.so`'s reader (`aa/aa_screen.c`) reads the centre display once a second during an Android Auto session (QNX libscreen) with CP's finder (`v2/screencam.h`); switch `scam_off` turns it off; the installer's AA HUD tab fetches the log pictures (`/dev/shmem/aahud-screen.yuv`)
- Long names sliding at 16 px
- No route: cleared centre, song or car, larger cameras and zones, seasonal themes

![Every situation](https://raw.githubusercontent.com/shinjy0720/Carplay-Hud-Wide-View/main/docs/images/wideview-0.2-situations.png)

Android Auto apps send no lane guidance, so no lanes are drawn with AA.

## What is inside

| File | What it does |
|---|---|
| `libaahud.so` | Loaded into NBT-AAD (`nbt-aad`) with `LD_PRELOAD`. Reads the Android Auto guidance and song messages (channels 10 and 12) and sends Wide View's drawing (junction-view bitmap, lanes, remaining distance and arrival, next turn, climate, cameras, the no-route screen) to the HUD through the clusterhud service. |
| `libclusterhud-svc.so`, `clusterhud.version` | st1ng's clusterhud service (rebuilt with Wide View's fixes, 0.5.20). If the CarPlay side's service already runs it is shared; otherwise it starts from `/var/opt/aahud`. |
| `AaHudMenu/` | iDrive Connected menu **AA HUD advanced settings**: Wide View on/off, vehicle type (MINI 6WA / 6WB + HUD), no-route car paint, USB update and USB logs. Settings live in `rw/aahudmenu` (not shared with CarPlay). |
| `install.sh` | Adds a `# >>> aahud` block (`LD_PRELOAD`, `CLUSTERHUD_HOME`) to NBT-AAD's `nbt-aad.env` and installs the menu, service and camera DB. Also `uninstall`, `status`. |
| `cameras.bin` | Speed-camera database (from the installer repo's `tools/adas/data`). |
| `aatile/` | Home-screen Android Auto tile (deathwalker80/nbt-aa-tile), put on by the installer separately. |

## How it is built

1. CP Wide View is checked out at a fixed tag (`WIDEVIEW_REF` in `release.yml`, now `v1.1.1`) and built with its `v2/build20.py`
   (st1ng nbtevo-carplay-advanced 2.0.0-beta.13 + clusterhud + the Wide View patches).
2. `build/build-aa.sh` makes an Android Auto copy of that build tree.
   - Every CarPlay path and name is renamed (`rw/carplaymenu` → `rw/aahudmenu`, `Plugins/CarPlayMenu` → `Plugins/AaHudMenu`, `/dev/shmem/carplaymenu` → `/dev/shmem/aahud` …) and checked that none is left.
   - `build/patch_aa.py`: HUD-only menu, clusterhud app name `androidauto`, the worker stops when the AA session ends (`rgc_session_end`).
   - `build/menu_aa.py`: removes the CarPlay-only rows and renames the menu.
   - `aa/aaw_shim.c` takes the place of Wide View's `rghook.c`: it reads AA messages with `SSL_read` (`aa/aa_nav.h`, `aa/aa_to_rg.h` — the same parser as nbt-aahud), answers `rg_view_get` / `rg_wide_get`, and starts the worker on the session's first message.
3. Tests: parser (`aa/test_aa_nav.c`), shim conversion (`tests/test_aaw_view.c`), end to end with a host clusterhud service (`tests/test_e2e_aa.py`: no-route picture, a 248 × 116 route picture, clearing and restart after the session ends), install script (`install/test_install_hu.sh`, mksh with only the head unit's commands).
4. `mini-nbt-aahud-payload-V<version>.zip` (an `nbtaahud/` folder, same format as nbt-aahud) + `SHA256SUMS.txt` go to the `aawide-V<version>` release.

Changing `VERSION` on main makes a release (a manual run also works). When CP Wide View is released, `WIDEVIEW_REF` and `VERSION` are bumped here too.

Local build:

```sh
git clone --branch v1.1.1 https://github.com/shinjy0720/carplay-hud-wide-view wv
(cd wv && tools/fetch_fonts.sh)
LLVM_ANY=1 python3 wv/v2/build20.py out/wv 1.1.1 wv/tools/adas/data/cameras.bin
LLVM_ANY=1 KEEP_WORK=1 build/build-aa.sh out/wv/work20/nbtevo-carplay-advanced out/wv/work20/clusterhud out/aa
AAWORK=out/aa/work CLUSTERHUD_SRC=out/wv/work20/clusterhud python3 tests/test_e2e_aa.py
```

## Licence and notices

Not for sale. nbtevo-carplay-advanced and clusterhud (© st1ng), NBT-AAD (© nanaisu / Sq00ky) and nbt-aa-tile (© deathwalker80) are all
PolyForm Noncommercial 1.0.0. Details in the payload's `NOTICE.txt`.
Required Notice: Copyright (c) 2026 nanaisu - NBT-AAD (https://github.com/Sq00ky/Supra-iDrive6-Android-Auto)

Use it on your own car at your own risk. Do not operate it while driving.
