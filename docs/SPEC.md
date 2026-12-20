# GTA VI PS5 `ufo-airsupport` Explicit Specification (v1.0.3)

## 1. Objective & Scope
Build a native GTA VI in-game **iFruit Phone App** (`UFO 空援`, slug `ufoairsupport`) for **PS5 `PPSA38500 v01.002.001`** built on the open-source **FruitBasket SDK v0.3.3 (GPL-3.0)** (`https://github.com/hadobedo/FruitBasket`).

Core gameplay requirement:
- Player opens the protagonist's in-game iFruit phone, selects **`UFO 空援`**, and taps **呼叫 UFO 空中支援**.
- **Outdoors-only enforcement**: Can ONLY be activated outdoors with open sky clearance. Indoors (`IS_VALID_INTERIOR(GET_INTERIOR_FROM_ENTITY(player))`) OR overhead obstruction (roof/tunnel/garage/underpass verified via skyward probe) MUST refuse activation with clear UI & toast feedback.
- **Dynamic 80 m hostile/police vehicle lock-on**: Scans within configurable radius (default **80 m**, options `60m / 80m / 100m`) for vehicles occupied by **pursuing police** (when player wanted level > 0) or **actively combating hostile NPCs**, locks on with GTA VI's authentic UFO assets, and neutralizes up to **4 targets** per sortie (configurable `2 / 4` rounds).
- **Strict safety & zero save/challenge corruption**:
  - NEVER runs the original `ufoabductionretrievealien` mission script; NEVER calls `CHAL_ADD_GOAL_PROGRESS_INT_BY_SCORE_ID`; NEVER touches clock, relationship groups, or save state.
  - Strictly excludes player ped, player's current vehicle, player's last/personal vehicle, partner ped (`_GET_PARTNER_PED`) and partner's vehicle, mission entities (`IS_ENTITY_A_MISSION_ENTITY`), non-hostile civilians, already-struck vehicles, and any target within **12.0 m** blast safety radius of player, partner, or player's current/last vehicle.
  - Hard-locks Scene 16 `s_target = vehicle` (`0xDD245B9C`) — NEVER permits `s_target = player` (`0x6F0783F5`).
- **Zero conflict with existing 6 PS5 payloads + PC Veyra**:
  - Installs **zero** new `eboot.bin` hooks or code caves of its own; runs all game calls exclusively through FruitBasket v0.3.3 `phone_native()` (`NCREQ 4`, `GET_ENTITY_COORDS` `0x6f5d2e0` PP cave in `libSceNpCppWebApi.prx`) and `phone_data_alloc()` / `phone_game_read()` / `phone_game_write()`.
  - Verified zero byte overlap with `mandy-face-only v1.2.0`, `gtavi-subs v1.0.1`, `ps5-mvexport`, `gfx-unlock`, `anywhere-outfit`, and `VI-Patch` (`g7`/`g8`).

## 2. Primary Evidence Sources
- RE Report: `docs\UFO_AIRSUPPORT_RE.md`
- Retained RE Artifacts: `<local-re-work>` (`ufo.cs`, `ufo.asm`, `full.tsv`, `nh_handlers.tsv`, `nh_scene.tsv`)
- PS5 `01.002.001` Binary Reference: `<local-device-facts>`
- FruitBasket SDK (GPL-3.0, v0.3.3): `<local-re-work>` (`sdk/runtime/phone.h`, `sdk/runtime/proto.h`, `sdk/runtime/pp.asm`, `sdk/desktop/phone_desktop.h`, `sdk/layout/phonekit/`, `sdk/app.mk`)

## 3. Frozen UI <-> Backend Contract (`app_gen.h` Symbols)
Both `layout.py` (owned by `seat-arch`) and `src/app.c` / `src/ufo_core.*` (owned by `seat-core`) MUST adhere strictly to these exact generated names:

### 3.1 App Identity
- `name`: `"UFO 空援"` (10 UTF-8 bytes, <= 47 byte limit)
- `slug`: `"ufoairsupport"` (`[a-z0-9_]`, 13 chars <= 23)
- `version`: `"1.0.3"`
- `game`: `"01.002.001"`
- `glyph`: `"APP_ICON_AI_ASSISTANT_SMALL"` (fallback while custom `icon.bc7` loads)
- `icon`: `icon.png` (256x256 custom UFO/orbital lock artwork -> `icon.bc7`)
- `close_on_exit`: `False` (MUST stay running after player puts phone away so background sortie continues via `PHONE_NATIVE_ANY_TIME`!)
- `author`: `"ACC / FruitBasket SDK"`

### 3.2 Named Int Slots (6 of 6 available; Int 3 reserved by SDK)
| `layout.py` declaration | C macro (`app_gen.h`) | Meaning & Range |
|---|---|---|
| `app.int('can_call', max=1)` | `INT_CAN_CALL` | `1` = outdoors + open sky + idle + game ready; `0` = blocked (button grayed with `off_selectable=True`) |
| `app.int('active', max=1)` | `INT_ACTIVE` | `1` = UFO sortie in progress (enables Abort button); `0` = idle |
| `app.int('progress', max=100)` | `INT_PROGRESS` | `0..100` sortie progress meter |
| `app.int('progress_max', max=100)` | `INT_PROGRESS_MAX` | Always set to `100` on init |
| `app.int('effect', max=4)` | `INT_EFFECT` | Settings row 特效模式 (iteration 6): `0` 随机 / `1` 激光天雷 / `2` 反重力 / `3` 双满贯 / `4` 剧情光束, drawn as five labels each shown for its value. An int, not a text: all 10 SDK text slots are taken (`PHONE_TEXTS 10`) |
| `app.int('range_pack', max=8)` | `INT_RANGE_PACK` | Settings rows 锁定半径 & 齐射波次 (v1.0.2): packed `radius_idx * 3 + rounds_idx` (`0..8`) on `PhoneExt2._widgetSubheaderText` driving static `bind_alpha` labels so adjustable rows render reliably on PS5 without depending on `PhoneExt` RawText |

### 3.3 Named Text Slots (9 of 9 available; Text 3 reserved for card)
| `layout.py` declaration | C macro (`app_gen.h`) | Meaning (UTF-8, <= 511 bytes) |
|---|---|---|
| `app.text('env_status')` | `TXT_ENV_STATUS` | Live readiness pill (`露天室外 · 就绪` / `室内受限 · 仅限室外` / `头顶遮挡 · 请移至室外` / `空援行动中` / `冷却中 (Ns)` / `等待 GTA VI 1.2.1`) |
| `app.text('phase')` | `TXT_PHASE` | Current phase / feedback line (e.g. `待命中 · 仅限室外露天呼叫`, `飞碟抵近上空...`, `激光锁定警车 (2/4)`, `无法呼叫：请前往室外空旷处`) |
| `app.text('radar')` | `TXT_RADAR` | 80 m scan summary (e.g. `80m 威胁车辆: 2 辆 · 通缉 3 星` / `80m 内无追捕或交火车辆`) |
| `app.text('detail')` | `TXT_DETAIL` | Safety & sortie detail (e.g. `保护: 主角/同伴/个人车/任务目标` or strike tally `本轮命中 3/4 · 零误伤`) |
| `app.text('mode')` | `TXT_MODE` | Settings row: `实弹打击` or `声光演习` |
| `app.text('radius')` | `TXT_RADIUS` | Settings row: `60 米` / `80 米` / `100 米` |
| `app.text('rounds')` | `TXT_ROUNDS` | Settings row 齐射波次: `清完再走` / `4 波` / `8 波` (iteration 4: 清完再走; iteration 5 on: volleys of up to 16 targets) |
| `app.text('toast')` | `TXT_TOAST` | Settings row: `开启` / `关闭` |
| `app.text('autocall')` | `TXT_AUTOCALL` | Settings row 打开即呼叫: `开启` / `关闭` (appended in iteration 3, text index 9) |

### 3.4 Events (`EV_*` in `app_gen.h`)
| Event Name | C macro | Page | Action |
|---|---|---|---|
| `UFO_CALL` | `EV_UFO_CALL` | 0 (Home) | Request UFO Air Support sortie (if `INT_CAN_CALL==0`, still fires via `off_selectable=True` and updates `TXT_PHASE` + optional toast explaining block reason) |
| `UFO_ABORT` | `EV_UFO_ABORT` | 0 (Home) | Emergency abort / recall active UFO sortie immediately (`enabled=INT_ACTIVE`) |
| `UFO_SCAN` | `EV_UFO_SCAN` | 0 (Home) | Trigger immediate environment + 80 m threat scan |
| `UFO_SETTINGS` | `EV_UFO_SETTINGS` | 0 (Home) | Navigate to `PAGE_SETTINGS` |
| `UFO_MODE` | `EV_UFO_MODE` | Settings | Toggle strike mode (`实弹打击` <-> `声光演习`), save via `phone_pref_set_int("live_strike", ...)` |
| `UFO_RADIUS` | `EV_UFO_RADIUS` | Settings | Cycle radius `60 -> 80 -> 100 -> 60`, save via `phone_pref_set_int("radius_m", ...)` |
| `UFO_ROUNDS` | `EV_UFO_ROUNDS` | Settings | Cycle volleys `0 (清完再走) -> 4 -> 8 -> 0` (Left reverses), save via `phone_pref_set_int("max_rounds", ...)` |
| `UFO_TOAST` | `EV_UFO_TOAST` | Settings | Toggle in-game toast notifications (`1` <-> `0`), save via `phone_pref_set_int("toasts", ...)` |
| `UFO_BACK` | `EV_UFO_BACK` | Settings | Return to page `0` |
| `UFO_AUTO` | `EV_UFO_AUTO` | Settings | Toggle auto call on opening (`1` <-> `0`), save via `phone_pref_set_int("auto_call", ...)` (appended in iteration 3) |
| `UFO_EFFECT` | `EV_UFO_EFFECT` | Settings | Cycle effect mode `随机 -> 激光天雷 -> 反重力 -> 双满贯 -> 剧情光束 -> 随机` (Cross / Right forward, Left back), save via `phone_pref_set_int("effect_mode", ...)`; an active sortie takes the new mode from its next volley (appended in iteration 6) |

The effect, radius and rounds rows are `adjustable` (iteration 6): D-pad Right posts the event like Cross, Left posts `PHONE_EV_LEFT | ev` and `app.c` steps back.

Opening the app (`PHONE_EV_SHOWN`) shows page `0` with the call button focused (`phone_page(0)`, again 0.3 s later), and only with `auto_call` on (default off since iteration 4) calls an idle saucer at once (`CMD_AUTO`: IDLE only; ignored in a sortie or cooldown, refused with its reason indoors).

### 3.5 Pages
- Page `0` (`@app.screen`): 主页 (`UFO 空援`)
- Page `PAGE_SETTINGS` (`@app.page('settings')`): 行动设置

### 3.6 Preferences (persisted via `phone_pref_*`)
- `live_strike`: int (`1` = `实弹打击` default, `0` = `声光演习`)
- `radius_m`: int (`80` default; valid `{60, 80, 100}`)
- `max_rounds`: int, volleys per sortie (`0` default = 清完再走: volleys until the radius stays clear 10 s after the last strike, at most 300 s; valid `{0, 4, 8}`)
- `toasts`: int (`1` default; `0` or `1`)
- `auto_call`: int (`0` default; `0` or `1`)
- `scene7`: int (`0` default): play the story fly-in first
- `effect_mode`: int (`0` default = 随机; valid `0..4`, anything else reads as `0`): `1` bolt, `2` lift, `3` purge (both), `4` Scene 16 story beam

## 4. Backend Technical Requirements (`seat-core`)
1. **PS5 `01.002.001` Native Table Verification**:
   - Loaded VA = `0x400000 + G` (RVA in `eboot-analysis.elf`).
   - Verify EVERY native handler VA, argument/return slot layout, and 16-byte entry prologue directly against `eboot-analysis.elf` and `UFO_AIRSUPPORT_RE.md` / `nh_handlers.tsv` / `nh_scene.tsv`.
   - At runtime (once per game PID), read and verify the prologue bytes of every required native via `phone_game_read()` (allowing FruitBasket's own `jmp rel32` on `GET_ENTITY_COORDS` `0x6f5d2e0`). Refuse to execute unverified handlers.
2. **Thread & Script Pinning Discipline**:
   - NEVER call `phone_native()` or `phone_toast()` from `app_tick()` or `app_event()`. All native calls run on a dedicated single worker thread (or `phone_job` worker) so the phone UI stays 100% responsive.
   - Pin all stateful/entity-owning calls (`CREATE_OBJECT_NO_OFFSET`, `CREATE_ANIM_SCENE`, `AnimScene::*`, `DELETE_OBJECT`) to ONE long-lived script ID via `PHONE_NATIVE_ANY_TIME | PHONE_NATIVE_SCRIPT(sid)` discovered from `FB_NC_SEEN` (falling back gracefully with explicit logging if script ID discovery needs a fallback).
   - Use `phone_data_alloc("ufo.scratch", 4096)` for out-parameter buffers (`GET_PED_NEARBY_VEHICLES`, `GET_PED_NEARBY_PEDS`, audio structs, shapetest results) — NEVER write to hardcoded `.bss` addresses.
3. **Outdoors + Overhead Clearance Verification**:
   - Check 1: `GET_INTERIOR_FROM_ENTITY(player)` + `IS_VALID_INTERIOR(interior)` -> if nonzero/valid, return `UFO_ENV_INDOORS`.
   - Check 2: Overhead sky probe straight upward from player `(x, y, z + 1.5)` to `(x, y, z + 60.0)` using verified PS5 `01.002.001` shapetest/LOS or ground-above probe -> if obstructed, return `UFO_ENV_ROOF_BLOCKED`.
   - Check 3: Player alive (`!IS_ENTITY_DEAD(player)`), not in invalid state.
4. **Target Scanner (80 m Dynamic Pursuing Police & Combating Hostiles)**:
   - Enumerate nearby vehicles with `GET_PED_NEARBY_VEHICLES` (capped cleanly inside scratch buffer), filter to `dist3d(player, veh) <= radius_m`.
   - Collect protected entity GUIDs: `player_ped`, `partner_ped` (`_GET_PARTNER_PED`), `player_veh` (`GET_VEHICLE_PED_IS_IN`), `last_veh` (`GET_PLAYERS_LAST_VEHICLE`), `partner_veh`.
   - Reject vehicle if: does not exist, dead/wrecked, matches any protected vehicle, `IS_ENTITY_A_MISSION_ENTITY(veh)`, already struck in this sortie, OR `dist3d(veh, protected_entity) < 12.0f` for player, partner, or player's current/last vehicle.
   - Check occupants (driver + passengers via verified seat native, or nearby peds inside vehicle via `GET_VEHICLE_PED_IS_IN`): qualify ONLY if:
     - `(wanted_level > 0 && _IS_PED_A_COP(ped))` OR `IS_PED_IN_COMBAT(ped, player_ped)` OR (partner valid && `IS_PED_IN_COMBAT(ped, partner_ped)`).
   - Rank qualified targets by immediate threat (actively in combat > pursuing cop) then closest safe distance.
5. **UFO Execution Engine (Route C Hybrid + Procedural Fallback)**:
   - Request model `0xB724BA3B` (`prop_am_light_ufo_01a`, 64-bit key `0x0FE0916FD0A26A71`; until iteration 11 `0x760AD746` `ufo_ship_mission_proxy`), poll `HAS_MODEL_LOADED` (timeout 5 s), spawn private UFO object via `CREATE_OBJECT_NO_OFFSET` above player `(px, py, pz + 38.0f)`.
   - Attempt Scene 7 (`0xB07131C5`) creation + `Load` + `SetOrigin` (rigid transform Δ mapping `B7 (-2657.3, -4151.2, 2.8)` to player anchor `(px, py, pz)`) + `SetEntity("ufo" 0x18EAD869, ufo_obj)` + `SetString(s_trigger 0x4BAE1903, action 0xFA84C3FC)` + `Start`. Verify UFO world coordinates actually moved near player (not stuck near base `(-2657, -4151)`); if Scene 7 relocation fails or doesn't move near anchor, abort Scene 7 and switch smoothly to **Procedural Hover Fallback** (`SET_ENTITY_COORDS` + `SET_ENTITY_ROTATION` smooth descent -> slow overhead hover/orbit -> ascent, preserving the prop's 57 built-in lights).
   - **Iteration 12 (current):** as iteration 11, plus (Scheme 1: `re-codex-hurricane` REPORT.md 4-8, re-opus-12 `verify12.txt`):
     - **The saucer is `prop_am_light_ufo_01a`, lit with its base light set.**
       - **Why.** In heavy rain (PID 222, `AM_Hurricane`, 21:07) the whole ship went dark but its grey hull. Each of the proxy's 57 lights carries the extra flag `A+1F4` bit 2 (`S+F0 & 4`), and the light paths multiply such a light by the timecycle's `light_override_tc_synced_intensity` (`G00E25FE7`, `G061C484D`, `G00357DBA`, `G063C05BA`; evaluated at `0DB99A58`). `MODULE_FireControl_Wetness` (common.rpf, auto-applied) takes it from 1 to 0 as `temporal_wetness` goes from 0 to 1. `_SET_ENTITY_LIGHTS` and the power rewrite cannot undo a 0 factor.
       - **The model.** `prop_am_light_ufo_01a` (`UFO_MODEL32 0xB724BA3B`, `UFO_MODEL64 0x0FE0916FD0A26A71`, leading zero kept) has the same 57 records with that bit clear (0/57). Its base set and the proxy's base set differ only in that flag and the light hash. All call sites use the two constants: REQUEST/LOADED/RELEASE, STREAM/STREAMED/UNSTREAM, `OP_SPAWN` and its result check, and `adopt_ship` (`U_CLOSEST`, `U_OWNED`, `U_EXISTS`, `U_MODEL`, 8 m). No `0x760AD746` or `0x1A467930F5EBCBA0` is left in `src/` or `tests/`. Scenes 7 and 16 bind the ship by GUID, so their fallbacks are unchanged.
       - **The light set.** The model's sets are `77A8F225` (6 lights), `7A2508D1` (48, power 0) and `A8E6A681` (57, blue downlight 60 m), plus the base set (57, blue downlight 200 m). `UFO_LIGHT_BASE` is `0x9D07EF94`, the proxy's 57-light set, which is absent here. `G063B5550` stores the hash at `+4C` and returns early when it is already there (or is 0, as on a fresh entity). `G063B93DB` then walks the sets 0x18 apart, and a miss jumps to `G063B5A9F`, the base extension (`G0C14F9AC`). Asked once in `await_ship`'s batch (group, lights on, power, show, FX requests); `hover()` still only rewrites the power.
     - **The daytime sky is `AM_Overcast` (`0x5EBC0DF0`).** It is `CLOUDSCAPE_THICKLAYER` with `W_MOD_atmos_Clear` and `W_MOD_precip_0`: dry, thick overcast. Legacy `overcast` (`0xBB898D2D`, an alias of `AM_Overcast`) is the fallback. `overcastdark` was an alias of `AM_Mixed_Heavy`, which left a blue sky. The hours stay 06:00-19:59; night and an unknown clock are never touched.
     - **Weather ownership (REPORT.md 8).** Every path that may write first reads held, target and frozen in one round trip (`wx_query`, with next on arrival), and writes nothing if that read fails.
       - **Arrival.** A previous claim still counts only if the sky is not frozen, held is ours or none, and target is ours, none, or (in `WX_BACK`) the saved forecast type. The read-back target must be `AM_Overcast` or `overcast`; any other type is never claimed (`UFO: weather overcast not taken`). A SET without an answer is claimed as asked, so the retry, DEPART, teardown or the reaper reads the sky before writing.
       - **Leave.** `U_WX_BACK` is sent only if the sky is not frozen, held and target are each ours or none, and at least one is ours. Otherwise the sky is dropped without a write.
       - **Settle.** A frozen sky, a foreign hold, or a target that is neither ours nor the saved type means `taken over ... ours dropped`, with no write. Both empty means `restored`. A return that never started (ours held, nothing on its way, not frozen, 6 s) logs `retry` and is asked again; after 3 tries the saved type is applied at once, only under that same check.
     - **Daytime dark low-pressure atmosphere & mist: `W_MOD_atmos_midLowPressure` (`0x995B6359`, strength `1.00`), in the shared timecycle modifier slot.** Overrides `AM_Overcast`'s `W_MOD_atmos_Clear` (`localApplyIndex=21 > 20`) with `sky_new_mie_absorption_intensity=14.0`, `local_atmosphere_cloud_cirrostratus_density=1.0`, `local_atmosphere_fog_density=0.0003`, and `local_atmosphere_fog_diffusion_intensity_scale=0.10` for dark dry overcast + mist with zero rain/wind debris.
       - **The natives** (optional group `n->tc_ok`, `U_TC_FIRST..U_TC_LAST`). A change to any of them turns off only the fog. All five run under the lock `0E6B6F10`:

         | Native | VA | Hash | Use |
         |---|---|---|---|
         | `U_TC_GET` (`GET_TIMECYCLE_MODIFIER_INDEX`) | `06F85DF0` | `6C1D4C2C58FAC6BD` | 0 in, 1 out: current, sign-extended |
         | `U_TC_SET` | `06F87970` | `DF6B189FEBC2F881` | the key's low 32 bits; an unknown key gives index -1 |
         | `U_TC_STRENGTH` | `06F88150` | `3AB3C0C80248B363` | f32, unclamped |
         | `U_TC_OUT` (`SET_TRANSITION_OUT_OF_TIMECYCLE_MODIFIER`) | `06F8B680` | `DF26AA2B44938F80` | f32 seconds: out = 1, weight = strength, step = strength / s |
         | `U_TC_CLEAR` | `06F84040` | `29CB6E04F1C0B50D` | no argument: current = target = -1, strength 1.0, out 0 |
       - **The slot** (VA `0DB9C344`, RVA `0D79C344`): `+00` current (i32), `+04` strength (f32), `+08` target (i32), `+0C` weight, `+10` step, `+14` out (u8); see `UfoTc`. It is read directly (`tc_read`). That read is verified at run time: GET `+0x1F` must read `+00`, and CLEAR `+0x1B..+0x4A` must write `+00`/`+04` (one qword), `+08` and `+14`. Any mismatch logs `timecycle slot reads ... changed`, and there is no fog. The updater looks at target first (`G00A70B10`). A running out counts down (`G00A732D4`). At its end (`G00A732FD..330E`) it clears out, weight and current, and **leaves the strength**.
       - **Apply** (`tc_arrive`, with `wx_arrive`, 06:00-19:59 with a known clock).
         - **Fresh.** The slot must be free (current = target = -1, out = 0) with a finite strength in [0, 1]; that strength is saved.
         - **Back-to-back.** Our own fog (our index, no target) is kept, and so is the saved strength. This holds even when our fade has ended and left 0.20, before the reaper put the saved strength back.
         - **The batch.** One batch: [`CLEAR` if our fade is running, since SET keeps out] `SET(0x995B6359)`, `STRENGTH(1.00)`, `GET`. An index below 0 means the modifier is missing; the saved strength is written back at once. No answer claims `TC_ON` only when `u->tc_idx` was already verified in this game process; otherwise `TC_OFF` is kept so an unrelated modifier is never adopted.
         - **Busy, odd or unreadable.** Skipped, logged once (`UFO: fog skipped (slot busy ...)` / `(slot unreadable)`); the overcast goes on.
       - **Leave** (`tc_leave`: DEPART, else teardown, else the reaper). Ours (our index, target -1) gets `OUT(3.0)` (`UFO: fog fading out`). Anything else is given up, never faded or cleared.
       - **Settle** (`tc_settle`, from the reaper).
         - **The slot is free.** The saved strength goes back in one call (`UFO: fog restored`).
         - **Not ours.** Given up; nothing is written.
         - **Still ours with no fade running after 6 s.** `CLEAR` and the saved strength.
       - **Quit** (`/stop`, a game event): ours is cleared at once (`CLEAR`, strength), because a finished fade would leave its strength and no reaper follows. Outside a sortie this goes through the last owner (no full re-pin). A process change resets `u->tc` with `u->wx`.
     - **Tests.** 35 desktop groups.
       - **`weather`** adds the 3 counterexamples of REPORT.md 8: a frozen sky or a foreign target at DEPART, a foreign target in `WX_BACK`, and a frozen sky or foreign hold in the settle, none overwritten. It also covers a remapped read-back, a lost SET answer and a refused SET.
       - **`fog`** covers the hours, no clock, the group off (prologue or slot checks), a busy slot or odd strength, a non-1 strength put back, a takeover while on or fading (never faded, cleared or re-strengthened), back-to-back while fading or after the fade, `/stop` on, fading and taken over, a fade that never ran, a busy fade reaped, a missing modifier, a lost answer adopted, and an unreadable slot.
     - **Preserved.** The iteration 11 carrier move and the stash-house active-combatant fix. Version bumped to 1.0.3.
     - **Totals.** 122 handlers (30 optional), 30 hash sites, 2 runtime-checked task blocks plus the 2 timecycle slot reads. See `docs/NATIVES_VERIFIED.md` "第十二轮".
   - **Iteration 11:** as iteration 10, plus:
     - **The beams follow the player across the map: the managed lights' carrier is moved (`OP_VL_MOVE`).**
       - **Why.** PID 222, 22:48-22:53, at a stash house kilometres from downtown: the active-combatant fix already in this tree worked (`threats=7` at 22:48:29, `hits=7` at 22:48:34), but the user saw no laser beam ("激光束怎么没了"). Every bolt and purge volley still logged `vlights=9 dirty_ok=9 s_vol=9` and `flags 0x2004000->0x2005000`, so the source lights were rebuilt and patched. Yet every manager line (21:26:58, 22:03:00, 22:49:57, 22:53:08) showed `carrier=0x100ad1`, the carrier made by the session's first light at 20:43-20:45 downtown. Iteration 9 had named this risk.
       - **What the engine does** (`G06785190`, VA `06B85190`).
         - **The S origin is the carrier.** While its handle `H+48` is live, the task takes the S origin from the carrier itself (`+0x25..+0xA2`). It looks the handle up in the pool `[0DCEBCB0]` = {`+0` base, `+8` u32 stride, `+20` the u32 flags, `+28` u32 mask}: live when every mask bit is set in `flags[h & 1FFFF]` and `flags & 7FE0000 == h & FFFE0000`. The origin is the entity's `+70` decoded. `G053A13A0` then stores `S+10 = M+10 - origin` (`053A14A7`).
         - **Where the carrier comes from.** Only a dead handle makes one: the light create `G06C92710` -> `G053A24B0` -> `G063AC850`, at the focus entity (`0D820370`/`0D820374`, else the handle `0A8BCE28`, else `0D820380`). Only photo mode's exit native `G06C92AE0` destroys it (`G02B080E0(entity, 0)`; the stale generation then fails the lookup). The manager shutdown `G053A1E30` never touches it. Outside photo mode nothing moves it, so a carrier made downtown stays downtown for the whole session.
         - **The refresh** (`+0x1AC..+0x23A`). It runs only for a live carrier, once a rebuilt row had `+80 == 1`; the position and direction setters (`G06C93570`, `G06C93950`) set that byte, so every volley's rows do. The task re-encodes the origin into `+70`, then calls:
           - `[vtbl+1A8]`, devirtualised `G00362840`: the entity's world update. Called off the main thread, it queues the entity at `0B171D58` instead.
           - `G0017F8A0([+9C])`, `[vtbl+1C8](entity, 0, 1)` and `G0017CAD0([+9C])`, which sets `+75 = 1`.
           - With `+EE & 0x40` set, it also writes the origin to `G0017CB30([+9C])+90`.

           Writing `+70` and then calling `[vtbl+1A8]` is how the engine moves an entity: 8 sites do it, among them the SetMatrix `G03719821` (it writes `+40/+50/+60/+70`, then calls `[vtbl+1A8]`). Our own flush has run this refresh on every lock since iteration 9; until now it always wrote back the same position.
         - **The encoding.** `+70`/`+74` hold the x/y remainders, `+78` holds z, and `+7C`/`+7E` hold the int16 sectors.
           - Decode: sector x 32 + remainder. The constants are the mask `09AAAED0` and the scale `09AABB80` {32, 32, 0, 0}.
           - Encode: x/32 and y/32 truncated toward zero. The constants are `09C7E004` (32.0, through rcpps and one Newton step) and `09C7A2DC` (1.0).
       - **Rejected.** Destroying and recreating the carrier, either by photo mode's `G02B080E0` or by killing `H+48` and letting `G053A24B0` make a new one, destroys the entity that holds the rows' S list. That relies on the S reference counts (a dangling S risk) and changes the handle. `SET_ENTITY_COORDS` needs a script GUID, and a pool handle has none.
       - **The move.** `OP_VL_MOVE` is thunk op 10 (tag `ufo.vmthunk.v8`, 2557 B, 0 RIP-relative references). Ops 9 and 10 share one path. In one script-thread call, it re-checks:
         - the flush's checks: the manager, and not photo mode (`0x200`, `0x202`);
         - the carrier: `H+48` equals the handle the payload read and is live in its pool exactly as the task looks it up, else `0x203`;
         - the rows: `H+3C == 0`, at most 64 rows, and exactly the payload's count of rows not deleted, else `0x205`;
         - the dirty bytes: every live row dirty and at least one with `+80 == 1`, else `0x206`. This guarantees the task rebuilds every S around the new origin and runs the refresh.

         Only then does it store the 16 bytes at `entity+70` in one `movdqu` (the task's own store) and run the task. The task decodes the new origin, rebuilds each S around it and re-registers the carrier through its own refresh. No entity is made or destroyed, no handle changes, no S changes owner, and no eboot code is written.
       - **When.** At the lock only (`vl_adopt` -> `vl_lock_flush`), when the carrier is more than 60 m from the player (`ppos`, else the lock's player position). It never runs in photo mode, with a deferred entry, or with a live row that is not this volley's; the payload checks this, then the thunk checks it again.
         - **A refusal** (`0x203`/`0x205`/`0x206`) falls back to the plain flush, so the beams come out as in iteration 10, at the old carrier: `UFO: vlight carrier kept reason=foreign|deferred|carrier|rows|clean carrier=0x%x d=%.0f`.
         - **A move** logs `UFO: vlight carrier move carrier=0x%x from=x,y,z d=%.0f rows=%d status=%d`.
         - **The lock line** gains `carrier_d=%.0f moved=%d`: the carrier's distance from the player after the task (`-1` if unknown), and whether the lock moved it.
       - **Verified at run time (`n->move_ok`, on top of `flush_ok`).** Checked: the task's 125-byte carrier block at `+0x25` and its 142-byte refresh block at `+0x1AC`; the decode mask and scale (16 B each); the 32.0 and 1.0 the blocks name. Any mismatch logs `UFO: managed-light carrier blocks at 06b85190 changed, carrier move off`, and the beams behave as in iteration 10.
       - **Tests.** 34 desktop groups. The fake models the carrier pool, the S origin, the task's refresh and a "registered where it is" invariant, now part of `clean()`. The new `carrier` group covers:
         - a 2.5 km drive: the carrier is stored in the engine's encoding of the player's negative, fractional position before any S is rebuilt (one task run, no plain flush first), each S sits on its beam, and the beams are drawn at the strike;
         - the move off: the same drive draws nothing, as in the live failure;
         - the 40 m and 61 m cases, and a dead carrier made again at the player;
         - photo mode at the start, before the lock, and inside the op;
         - lights not ours: in use at the start, made before the lock, or appearing inside the op;
         - a deferred entry, a replaced carrier and clean rows.

         All 10 mutants were caught.
       - **Residual risk.** The engine's world update has moved this carrier only in the desktop fake, so the console must confirm it. The payload only strikes outdoors, so the carrier's interior membership was not looked at. Released rows keep dark S at their old offsets.
     - **Preserved.** The stash-house active-combatant fix already in this tree (`occupant_ex`: mission peds in combat qualify; `UFO: peds raw=...`), unchanged.
     - **Totals.** 117 handlers (25 optional), 25 hash sites, 2 runtime-checked task blocks. See `docs/NATIVES_VERIFIED.md` "第十一轮".
   - **Iteration 10:** as iteration 9, plus:
     - **The daytime sky goes overcast while the saucer is out** (PID 178 20:52: "白天还是不够亮…白天飞船出现时，调成阴天？"). At hour 13 the hull at 3.5M / 8M and the beams at vol 15000 still washed out under a clear noon sky with near-zero fog. The live log confirmed iteration 9's flush (`dirty_ok=N s_vol=N`, `flags 0x2004000->0x2005000`, `tries=1`, 25-56 ms, `left=0`) and the hum fix.
       - **The story mission never shows its saucer by day.** `ufoabductionretrievealien` (Xbox `ufo_x324.dis`) calls no weather native. It calls `SET_CLOCK_TIME(0, 0, 0)` at all 5 sites, each followed by `PAUSE_CLOCK(1, 0)`.
       - **Five optional natives (`n->wx_ok`).** Each is checked at run time on its 16-byte prologue and on the movabs of its own hash. A mismatch turns off only the sky; the PID is kept.

         | Id | Native | VA | Hash | Site |
         |---|---|---|---|---|
         | `U_WX_NEXT` | `GET_NEXT_WEATHER_TYPE_HASH_NAME` | `06FC7EA0` | `09D5557CAEFDE2C9` | `+0x4A` |
         | `U_WX_HELD` | `_GET_WEATHER_PERSIST_AND_OVERRIDE` | `06FC9A80` | `0A2C87B322A9F541` | `+0x7C` |
         | `U_WX_FROZEN` | `_GET_WEATHER_FLAG` | `06FC6450` | `538F38AD956F1774` | `+0x3C` |
         | `U_WX_SET` | `SET_WEATHER_TYPE_NOW_PERSIST` | `06FC52E0` | `01F6A4A5A6E8B0E5` | `+0x1AA` |
         | `U_WX_BACK` | `SET_WEATHER_TYPE_OVERTIME_PERSIST` | `06FCE180` | `B271E5BC174BBA1F` | `+0xBD` |

       - **What the natives do.** The updater `G014EA190` runs each transition to its end. There it applies the type and either keeps it (`+345` set, persisted index `+34C` = the type) or applies it through `G014F29F0`, which clears the persisted index and the target so the forecast cycle runs again.
         - `SET_WEATHER_TYPE_NOW_PERSIST(type, 0, 0, 1, s, 0, 0)` is a transition of s seconds that persists.
         - `SET_WEATHER_TYPE_OVERTIME_PERSIST(type, s, r)` also sets `+346`. After its end, a second transition runs back to the type the forecast gives (`G014E72A0`), r seconds long, with `+345` clear: the engine finishes the return on its own.
         - `SET_WEATHER_TYPE_NOW_PERSIST(type, 1, 0, 0, 0, 0, 0)` sets a type at once and clears the persisted index.
         - A type that is not in the table changes nothing.
       - **The type.** The game's `overcastdark` (`0x19D4F1D9`) is used; if the table lacks it (read back as no target), `overcast` (`0xBB898D2D`) is used. PS5 `data.rpf` holds both in its forecast day templates: `overcastdark` 9 times, in runs like clouds → overcastdark → clouds, and `overcast` 28 times. Whether `overcastdark` rains could not be read (its type definition sits in a resource not decoded here): check on the console.
       - **Arrival** (after the spawn batch, once a sortie, retried each second while it does not get through). Only in daylight: 6-19 h by the clock. The night, and any hour the clock did not give, is never touched.
         - It reads the persisted type, the target, the next type and the frozen flag in one batch. A sky someone else holds (persisted type, transition, frozen: a mission's or another mod's weather) is left alone: `UFO: weather held elsewhere (...), sky left alone`.
         - Otherwise `wx_saved` = the next type, then `U_WX_SET(type, 0, 0, 1, 2.5 s, 0, 0)` with the target read back in the same batch: `UFO: weather overcast set target=0x%08x prev=0x%08x hour=%d in 2.5 s`.
         - **Back-to-back.** A sky still ours from the sortie before (our type held or on its way, or the return to the forecast under way) keeps its `wx_saved`: `... overcast kept ...`. Our overcast is never saved as the player's weather.
       - **Leaving** (DEPART, else teardown: recall, cancel, `/stop`).
         - Only if our type is still held or on its way: `U_WX_BACK(ours, 0.05 s, 3.0 s)`. Ours is already in place, then the engine returns to its forecast in 3 s and clears the persisted index itself, so the cycle runs again even if the payload stops right after: `UFO: weather back to the forecast prev=0x%08x in 3.0 s (try %d)`.
         - A sky changed in the meantime is left as it is: `... changed by the game ..., not restored`.
       - **Reaper.** While `u->wx` is not off, the reaper (every 2 s, any responsive script) asks for a return that did not get through and confirms its end: nothing persisted, no target, `UFO: weather restored prev=0x%08x after %.1f s`.
         - A return that never started (ours still held, no target, 6 s on) is asked again. After 3 tries the saved type goes in at once with the persisted index cleared: `UFO: weather put back at once ...`.
         - A new game process drops the state.
     - **Day band, stronger** (7-17 h; night and twilight unchanged):
       - **Hull.** 4,500,000 / 10,000,000.
       - **Spot.** Power 2,000,000, vol 24000, vol size 2.2, cone 0.7° / 2.6°.
       - **Core.** Power 900,000, vol 34000, vol size 1.6, radius 1.4, width 0.10.
       - **Limits.** Every volumetric value stays under half precision's 65504.
       - **Not patched: the hull's own volIntensity (`S+C8`).** It lives in the entity's private light copies, which only `SET_ENTITY_LIGHTS_INTENSITY` (`S+2C`) reaches. Finding them otherwise means walking the entity's light extension, which is unverified, with the shared prototypes one mistake away.
     - **Tests.** 33 desktop groups. The new one covers:
       - noon arrival and restore at DEPART, with the hour boundaries 6 / 19 / 20 / 5 / 1 / 23;
       - back-to-back sorties keeping the saved type, and a busy return at teardown that the reaper retries;
       - a held or frozen sky left alone, and no `overcastdark` (plain `overcast` used);
       - a sky the game changed in the meantime, and a return that never started (put back at once);
       - the weather group turned off, and `/stop`.

       Nine weather mutants, each caught (`re-opus-10\mut10.txt`).
     - **Totals.** 117 handlers, 25 of them optional, and 25 hash sites. See `docs/NATIVES_VERIFIED.md` "第十轮" and `re-opus-10\verify10.txt`.
   - **Iteration 9:** as iteration 8, plus:
     - **The managed lights' engine task, run by the payload (`OP_VL_FLUSH`).**
       - **Why.** PID 178 19:28-19:37: every volley logged `dirty=1/1 dirty_ok=0 s_vol=0`, even though the creates, the carrier `0x482e83` and `rows=9/9` were all there. `G06785190` (VA `06B85190`) is a job of the frame task graph (`G0425B232`, key `734905A8`), and it does not run in free roam.
       - **The op.** `ufo_vmthunk.S` op 9 (`OP_VL_FLUSH`, thunk tag `ufo.vmthunk.v7`) calls it on the script thread. It takes no argument and returns a bool. It never null-checks H itself, so the op does: it reads `H=[0x0DB000C8]`, requires an aligned user pointer, and refuses when `H+0 == 2` (photo mode runs its own job; ret 0x202).
       - **Runtime check.** The task's first 16 bytes and the `+0x11` `mov r13,[rip+disp]`, which must resolve to `0x0DB000C8`. On a mismatch only the flush turns off (`n->flush_ok`); the beams then wait as in iteration 8. No byte of `.text` is changed.
       - **At the lock.** Right after the setters batch: one flush, then `vl_settle` at once. The rows come back clean and are made volumetric in the same tick.
       - **At every release** (strike, cancel, recall, teardown, reaper): right after the hide, release and count batch, one flush. `G053A13A0` gives a deleted or hidden row intensity 0, so no beam stays lit.
       - **Failed release flush.** If that flush's round trip fails (owner lost), `vl_flush_due` keeps it for the next release or the reaper, on any responsive script.
       - **The carrier.** The flush re-encodes the carrier where it already is (`0678535B-0678540B`) and never moves it. Its rendering path has no `H+0` test: `006A6DA0`'s carrier-owner lookup and the entity-light collection `G0622F7F0..G062302F7` both read the manager with no state compare. Of the 163 loads of H, 80 compare `H+0` with 2.
       - **Logs.** `UFO: vlight mgr= ... deferred=%u flush=on|off`, `UFO: vlight lock ... flush=%d hour=%d band=%s`, and `UFO: vlight release ... flush=%d`. The first row's S pointer is now logged even while the row is dirty.
     - **Exposure bands** from the game clock's hour (`U_CLOCK` = `G06B14800`, VA `06F14800`, hash `3D4E6E6637D30DF7`):
       - **The native.** It takes no argument and reads `0x0DCEC6E0` (game clock `+0x10`, written by the clock setter `G0537AFD0`). It is optional, with a hash site at `+0x3C`. Without it, or for an hour outside 0..23, the payload uses hour 12 (the day band).
       - **When it is read.** Once before the spawn glow, then with every hull glow (every 0.4 s). Each glow uses the band of the last reading.

       | Band | Hours | Hull cruise / charge | Spot power / vol / vol size / inner / outer | Core power / vol / vol size / radius / width |
       |---|---|---|---|---|
       | night | 21-4 | 140000 / 280000 | 150000 / 1800 / 1.8 / 0.6° / 2.4° | 60000 / 2500 / 1.4 / 1.3 / 0.08 |
       | twilight | 5-6, 18-20 | 900000 / 2000000 | 550000 / 6500 / 1.8 / 0.6° / 2.4° | 240000 / 9000 / 1.4 / 1.3 / 0.08 |
       | day | 7-17 | 3500000 / 8000000 | 1500000 / 15000 / 2.0 / 0.7° / 2.6° | 650000 / 22000 / 1.5 / 1.4 / 0.10 |

       - **Hull.** `SET_ENTITY_LIGHTS_INTENSITY` (`G06B86F00`) writes each light's private copy's `S+2C` exactly as given. There is no clamp and no other field is touched: not `+C8` volIntensity, not `+9C` hours. The hull's night-only lamp stays off by day, and its volumetric fields are not patched. The cruise and charge levels are the whole hull change.
       - **Limits.** Every volumetric value stays below half precision's 65504. The main intensity stays float on the GPU path.
       - **Logs.** Once at the spawn: `UFO: hull glow hour=%d band=%s cruise=%.0f charge=%.0f`, plus ` clock=off` without the clock.
     - **Belly vortex.** 3.2 m under the hull origin (`VORTEX_DROP = BELLY_DROP + 1.2`), ×1.8.
     - **Sky bolt guard.**
       - The charge-tick bolt no longer rides in the hover batch. That batch now also reads every protected entity (player, partner, their current, last, previous and personal vehicles).
       - After it returns, the bolt goes in its own round trip, only on a vehicle target still ≥ 12 m horizontally from all of them at those positions, so the data is at most a frame old.
       - A target that came within 12 m is skipped (`UFO: bolt held, target %d within 12 m of a protected entity`, once a volley). The strike's recheck drops it.
     - **The hull's hum never outlives its ship** (PID 178: "飞船飞走了，飞船嗡嗡声还在播").
       - **What stops a sound.** `STOP_SOUND` (`G06AD88E0`) asks the sound object to stop (`+619 |= 0x400`, release time arg 2 into `+5C0`, 0 = at once). `RELEASE_SOUND_ID` (`G06AD8290`) and the bank release (`G06ADB1D0`) only drop a script reference (`G04358310`: `--[slot+0x20]`) and never stop anything.
       - **Evidence.** STOP went busy at teardown at 15:32:59 and timed out at 03:07:33, and the old code released the id regardless.
       - **Release only after a confirmed stop.** An id is now released only after `STOP_SOUND(id, 0)` succeeds. Otherwise it stays held (`UFO: sound stop failed slot=%d h=%d, kept for the reaper`), together with the bank, and the reaper asks again every 2 s.
       - **No repeated releases.** A release that fails after a stop is never repeated, since it may have run.
       - **Next call.** A kept bank is reused by the next call, and a new sound never starts over an unstopped one.
       - **Leaving.** The hum stops as the ship leaves (`DEPART`).
     - **Tests.** 32 desktop groups. New: the flush at the lock and the release (with no ghost source lights), flush off, the three bands with clock off or out of range, the 12 m bolt recheck (target or partner closing in), and a busy `STOP_SOUND` at teardown with the reaper.
     - **Totals.** 112 handlers, 20 of them optional, and 20 hash sites. See `docs/NATIVES_VERIFIED.md` "第九轮" and `re-opus-9\verify9.txt`.
   - **Iteration 8:** as iteration 7, with the marker beams replaced by a 3-layer laser:
     - **No markers.** Removed:
       - `_CREATE_MARKER` / `REMOVE_MARKER`.
       - The marker gate, pool and registry reads.
       - The `ufo.marks` area.
       - The marker probe (`ufo_probe.h`).
       - Audio, the hull hold and cleanup now use the managed-light counts (`vl_spots`, `vl_n`).
     - **Optional handlers.** 19 new handlers: 3 for looped particle effects and 16 for managed lights. Each one's 16-byte prologue and embedded native hash are checked at runtime. A mismatch turns off only that group.
     - **Layer 1: volumetric beams (script-managed lights, manager `[0x0DB000C8]`).**
       - **Styles.** Only 激光天雷, 双满贯 and 剧情光束 get beams.
       - **Skips.** The volley creates no lights, and logs `UFO: vlight skip reason=`, when there is no manager, the game is in photo mode (`H+0 == 2`), any row is already active, the manager pointer cannot be read, or the handlers are off.
       - **Spots.** One per target, for the top 8 targets. Each starts at the nearest free hull lamp, 0.15 m out, and the lamp assignment is uncrossed. Type 1, RGB (1, 0.06, 0), intensity 100000, range `clamp(1.15 d + 4, 45, 140)`, cone 0.6°/2° (passed in radians).
       - **Capsule.** One, on the primary target's beam: type 2, centred on the beam, length `d`, radius 1.1, width 0.08, RGB (1, 0.32, 0.12), intensity 45000.
       - **No preset.** Every row uses preset 0xFF.
       - **Volumetric patch.** After the engine task has rebuilt a row (both dirty bytes clear, render type 2 or 4), the payload writes its source light S page by page, reading each write back: `+AC=1`, `+C8=1500/2000`, `+CC=1.6/1.2`, `+D4=1`, then `+98 |= 0x1000` last.
       - **Ownership.** Indices are int32 and start at -1 (0 is a valid index). The rows pointer is re-read on every access. Release (hide, release, count) touches only rows that are still ours, in the same manager.
     - **Layer 2: belly vortex.**
       - From the lock, a looped `anm_puzz_substn` `portal_lightning` runs 0.35 m under the belly (Rx +π/2, ×0.85).
       - 0.12 s before the strike, its merge evolution goes to 1.0 and a `lightning_arc` (×0.6) starts on the primary lamp.
       - Both stop at the strike or a cancel. At recall and teardown they are stopped and removed.
     - **Layer 3: impact.**
       - One flash per strike: `exp_grd_breach` (×1.0 on a vehicle, ×0.75 on a ped), or `exp_air_generic_sm` (×0.85) when the primary target is airborne.
       - `sp_lightning_sparks` (×0.85) on up to 3 more targets.
       - `USE_PARTICLE_FX_ASSET` comes right before every start.
     - **Scene 16.** Logs the full vehicle GUID (hi:lo), and `load_ms` and `lock_ms` separately. Its fallback uses only managed lights and particles.
     - See docs/NATIVES_VERIFIED.md "第八轮".
   - **Iteration 7:** as iteration 6, plus:
     - **Page-bounded game memory.** Every game read and write is split at 4 KiB game pages. The PS5 SDK's `kernel_proc_copyin` / `copyout` DMAP fallback copies `len` bytes from every page after the first. On PID 178 that let a 48-record batch overwrite the marker descriptor, giving `payload=0` on all 11 sorties, and let the read-back overrun the local record buffer.
     - **Marker writes are verified.** The marker descriptor is rewritten and read back before every set of beams, each marker struct is read back after it is written, and a failure logs `UFO: mk dump va first d2 s0 s1 s5 s11`.
     - **Thicker beams on every target.** Beams are 0.75 m wide. Scene 16's vehicle gets marker beams on top of the story laser. The charge (lock to strike) takes 0.45 s.
     - **Laser sounds follow what is on screen:**
       - 激光天雷: the charge and the impact, only with beams.
       - 反重力: neither.
       - 双满贯: the impact only, only with beams.
       - 剧情光束: the charge at a lock with beams, otherwise at b_fire; the impact at the strike.
     - **Higher, anti-clipping flight.**
       - Cruise is 44 m above the player; the ship spawns 46 m up.
       - Every 0.45 s, 5 static-geometry rays (flags 1) run down from 135 m to 2 m above the player: one at the full 28 m forward goal, four 13 m around the current goal.
       - The flight floor stays 15 m above the highest hit: it rises at once, sinks at 4 m/s, and stays within 44–105 m above the player. Below the floor, the ship climbs before moving across.
       - A forward hit more than 65 m above the player pulls the goal in to 6 m. The goal goes back out 2.5 s after the last such hit.
       - Results go to a new 320-byte data space, `ufo.clear`.
     - **Scene 16 origin.** It is placed at the vehicle, raised to at least 30 m below the flight floor.
     - See docs/NATIVES_VERIFIED.md "第七轮".
   - **Iteration 6:** as iteration 5, plus: Settings 特效模式 (`effect_mode`) fixes the wave style or keeps it random. 剧情光束 plays the story Scene 16 (`0x142F661F`) on the volley's primary vehicle: created in the private wrapper `S_SCENE16`, origin at the car, ship (`0xE5F6D891`) and car (`0xAE8A1BF4`) bound, Load, Start, `SetString(0x71522EEC, 0xDD245B9C)` (re-prepared once on rc 2), `SetBool(b_fire 0x4429867D, 1)`; the strike waits for the vehicle section `0x7DEF5749` to end (fallback 2.5 s after b_fire, cap 6 s), and the scene is closed on strike, cancel, abort, owner loss and teardown. The other targets keep the red marker beams; if the scene cannot load or start, the car gets markers too. The first lock with `beams==0` in a sortie runs a read-only marker probe (gate, pools, manager, registry; fit/write failures, first return, up to 16 registry keys). Helicopters: targets are found two ways (nearby vehicles, and nearby peds riding a vehicle), deduplicated by full GUID; the driver is read with `GET_DRIVER_OF_VEHICLE` before a vehicle counts as empty; airborne targets (class 15 or `IS_ENTITY_IN_AIR`) are in range by horizontal distance with `|dz| <= 120 m`, are never lifted, and still need the 12 m horizontal bubble. A paused owner counts as gone only after three confirmed misses. Dry runs record nothing in `struck[]` and stop 清完再走 after 4 waves. See docs/NATIVES_VERIFIED.md "第六轮".
   - **Iteration 5:** volleys of up to 16 targets (`UFO_VOLLEY`), locked 0.3 s before the strike, the next lock 0.35 s after it. The beam is the story's Scene 16 laser: red `markertype_cylinder` classic markers (`_CREATE_MARKER`, `color_red`, radians) from the hull's 8 front red lamps (world positions via `GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS`) to each target, the hull held still while they are out; marker module gate at VA `0x0B2748B8`. Each wave picks a style at random: `bolt` (`_FORCE_LIGHTNING_FLASH_AT_COORDS` on vehicle targets), `lift` (vehicle targets weightless via `SET_ENTITY_HAS_GRAVITY` + `SET_VEHICLE_GRAVITY`, hoisted up and away from the player with `SET_ENTITY_VELOCITY`, detonated in mid-air, gravity restored in the strike batch or by any cleanup), `purge` (both). Camera shakes `GRENADE_EXPLOSION_SHAKE` / `GAMEPLAY_EXPLOSION_SHAKE`. Peds get the story disintegration effect, no explosion event. The phone closes on the controller fields alone; the pin prefers a fast story000-rooted thread; a pause holds the sortie, and idle/reaper checks back off to 10 s. No particle beam (`sp_lightning_sparks` removed). See docs/NATIVES_VERIFIED.md "第五轮".
   - **Iteration 4:** as iteration 3, with the beam first: after the 0.6 s charge, 5 beam pulses 90 ms apart (4 `sp_lightning_sparks` per target aimed down the belly -> target line, rotations in radians), then the final recheck and the strike with its visual blast and breach flash. `max_rounds` 0 (清完再走, the default) has no volley limit. A ship whose owner was lost is taken over (`SET_ENTITY_AS_MISSION_ENTITY`) and deleted by a responsive script, and a stranded one is reaped every 2 s. The phone chain is read on the script thread (`OP_CHASE`). See docs/NATIVES_VERIFIED.md "第四轮".
   - **Iteration 3:** Scene 16 is no longer used. Per volley (`1..max_rounds`): pop up to 5 targets from the 16-entry queue, charge 0.6 s, recheck every target in one memo replay plus one live batch, then strike all that pass in one OP_BATCH (`EXPLODE_VEHICLE` for vehicles >= 12 m horizontally from every protected entity, lethal `APPLY_DAMAGE_TO_PED(ped,1000,...)` for peds >= 4 m), draw the beams, wait 0.8 s. Abandoned police vehicles qualify by class 18 or `IS_VEHICLE_SIREN_ON` while wanted. See docs/NATIVES_VERIFIED.md "第三轮".
   - Per round (`1..max_rounds`), iterations 1-2 (historical):
     - Re-scan & re-verify outdoors + target + 12 m safety bubble. If no hostile vehicle remains, hover briefly (or depart cleanly).
     - Attempt Scene 16 (`0x142F661F`) binding `prop_am_light_ufo_01a^0` (`0xE5F6D891`) -> `ufo_obj`, `granger^0` (`0xAE8A1BF4`) -> `target_veh`, **HARD-LOCKED** `SetString(0x71522EEC, 0xDD245B9C /* vehicle */)`, `SetBool(0x4429867D /* b_fire */, 1)`. Never pass `0x6F0783F5` (`player`) anywhere in the codebase.
     - Play authentic audio bank `0xD6DCD5C2` (`ufo_hum 0xB1809F27`, `ufo_laser_charge 0xBFFB41FF`, `ufo_laser 0xE40C3DDA`) when verified audio handles succeed (non-fatal if audio init fails).
     - Wait for laser charge / `IsInSection(0x7DEF5749)` (with bounded timeout fallback).
     - Re-verify target still exists, still hostile, and STILL `>= 12.0 m` from player/partner/personal vehicle.
     - If `live_strike == 1`: invoke `EXPLODE_VEHICLE(target_veh, 1, 0, 0, 0)` (verified PS5 `0x06D92A70 + 0x400000 = 0x07192A70`), record target GUID as struck. If `live_strike == 0`: log dry-run hit without explosion.
   - Clean departure & teardown (idempotent, runs on normal completion, abort, player death, `PHONE_EV_GAME`, and `app_stop()`): abort Scene 16 & Scene 7, `ClearAllScriptCallbacks(1,1,1)` on private scenes only, stop private sounds, `DELETE_OBJECT(ufo_obj)`, `SET_MODEL_AS_NO_LONGER_NEEDED(0xB724BA3B)`, enter 15 s cooldown (0 s on manual abort).
6. **Build, Desktop Verification, Deploy & Rollback**:
   - `build.sh` / `build.ps1` using MSYS2 clang (host tests) + `prospero-clang` (`PS5_PAYLOAD_SDK` env override) + FruitBasket SDK (`FRUITBASKET_SDK` env override) to produce:
     - `build/ufoairsupport.elf` (app payload)
     - `build/install-ufoairsupport.elf` (single-file FruitBasket installer embedding `app.elf`, `app.json`, `icon.bc7`)
   - Desktop test binary (`tests/test_ufo_core.c`) linked with `FruitBasket/sdk/desktop/phone.c` covering all state transitions, safety guards, outdoors-only enforcement, and abort/cleanup paths.
   - `scripts/deploy_ufo_airsupport.py` and `scripts/rollback_ufo_airsupport.py` supporting SHA-256 backup manifest before touching PS5 `/data/pldmgr` or `/data/fruitbasket`.

## 5. Open-Source Attribution & License
- Built on **FruitBasket SDK v0.3.3** by `@Nicks_Works` / `hadobedo` (`https://github.com/hadobedo/FruitBasket`), licensed under **GPL-3.0**.
- Repository includes GPL-3.0 license (`third_party/fruitbasket/LICENSE-GPL3.txt`) and explicit attribution in `README.md`.
