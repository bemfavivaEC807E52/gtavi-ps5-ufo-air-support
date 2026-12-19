# UFO 空援 — iFruit app UI design

Owner: `seat-arch`. Files: `layout.py` (the screens), `scripts/make_icon.py` → `icon.png` (the icon), this note.
The UI ↔ C contract is frozen in [SPEC.md §3](SPEC.md). This note explains how the layout presents it and what
`src/app.c` can rely on.

## 1. Design intent

The app should feel like it shipped with GTA VI's iFruit: FruitBasket's own look (`phonekit.look`: a pure-black page, near-black
grouped cells, hairlines, a nav bar with the page title, blue links), not a debug panel. One idea per row, no decoration
that doesn't carry state:

- **One glance answers "can I call it?"**: a status light and the readiness line (`env_status`) sit at the top, next
  to the app's own icon.
- **One button does the job.** Focus lands on **呼叫 UFO 空中支援** when the app opens. Indoors it turns gray but stays
  pressable, so `app.c` can say why the call is refused.
- **The emergency control is one press away.** **紧急召回 UFO** sits directly under the call button and turns red
  only while a sortie is under way.
- **Telemetry is quiet:** the phase line with a segmented meter, then the radar card. No numbers are repeated.

## 2. Screen map

Canvas 864 × 1536 units. Side inset `X = pt(15) = 40`. Text sizes in `pt()` (×2.7 units). The y values come from
`render.py --tree` (top of element).

### Home (`@app.screen`, page 0)

```
┌────────────────────── UFO 空援 ──────────────────────┐  nav bar (title only)
│                                                      │
│ ┌──────┐  空援状态                                    │  GRP_Status  y=158  h=379
│ │ icon │  ● 露天室外 · 就绪            ← env_status   │   light: red / green / blue
│ └──────┘                                             │
│ ──────────────────────────────────────────────────── │
│ 待命中 · 仅限室外露天呼叫              ← phase        │
│ ▬▬▬▬▬▬▬▬▬ ▬▬▬▬▬▬▬▬▬ ▬▬▬▬▬▬▬▬▬ ▬▬▬▬▬▬▬▬▬  ← progress   │   meter cut in 4 segments
│                                                      │
│ (   呼叫 UFO 空中支援   )   EV_UFO_CALL               │  GRP_Sortie  y=537  (nav column)
│ (     紧急召回 UFO      )   EV_UFO_ABORT              │
│                                                      │
│ 战术雷达                                              │  section
│ 80m 威胁车辆: 2 辆 · 通缉 3 星          ← radar       │  GRP_Radar   y=960
│ 保护: 主角/同伴/个人车/任务目标          ← detail      │
│                                                      │
│ 立即扫描环境                            EV_UFO_SCAN   │  GRP_Actions y=1182
│ 行动设置                   实弹打击 ›   EV_UFO_SETTINGS│   (value ← mode)
└──────────────────────────────────────────────────────┘  content ends y=1426 (list ends 1536: no scrolling)
```

### Settings (`@app.page('settings')` → `PAGE_SETTINGS`)

```
┌ ‹ 主页 (EV_UFO_BACK) ──────── 行动设置 ──────────────┐
│ 打击参数                                              │
│ 打击模式                    实弹打击 ›  EV_UFO_MODE    │  ← mode            ROW_Mode   y=238 h=100
│ 特效模式                        随机 ›  EV_UFO_EFFECT  │  ← INT_EFFECT (5 labels, one shown)  ⇆ adjustable
│ 锁定半径                       80 米 ›  EV_UFO_RADIUS  │  ← radius          ⇆ adjustable
│ 齐射波次                    清完再走 ›  EV_UFO_ROUNDS  │  ← rounds          ⇆ adjustable
│ 游戏内提示                      开启 ›  EV_UFO_TOAST   │  ← toast
│ 打开即呼叫                      关闭 ›  EV_UFO_AUTO    │  ← autocall        ROW_Auto   y=738 h=100
│ 按下即可切换，自动保存。每波最多打击 16 个目标。       │  TXT_Tip1 y=855
│ 声光演习：照常抵近锁定，但不引爆车辆。                 │  TXT_Tip2 y=899
│ 安全守则                                              │  information only (not focusable)
│ 呼叫条件                         仅限室外露天          │  GRP_Rules y=1041 h=264
│ 安全半径                        12 米内不开火          │
│ 保护对象                  主角 · 同伴 · 座驾 · 任务     │
│          基于 FruitBasket SDK v0.3.3 · GPL-3.0        │  GPL attribution (SPEC §5)
│               @Nicks_Works · hadobedo                │  STACK_Credit y=1305 h=92: ends y=1397 (limit 1410)
└──────────────────────────────────────────────────────┘
```

Six strike rows at pt(37), rule rows at pt(32) and tighter note / credit gaps keep the page inside the phone's
visible area: PID 178 showed the credit cut in half at about 1453 units with five rows, so the credit's bottom must
stay at or above 1410 (`render.py --live --state settings --tree`). 特效模式 values: `随机` / `激光天雷` / `反重力` /
`双满贯` / `剧情光束`. They are an int, not a text: the SDK's 10 text slots are all taken, so `INT_EFFECT` (int 5)
picks one of five labels by `bind_if('Visible', effect, i)`.

## 3. How the ints drive the screen

| `INT_CAN_CALL` | `INT_ACTIVE` | status light | call button | recall button |
|---|---|---|---|---|
| 1 | 0 | green | blue pill, white text | gray, Cross does nothing |
| 0 | 0 | red | gray, **Cross still posts `EV_UFO_CALL`** | gray, Cross does nothing |
| 0 | 1 | blue | gray, reads **空援行动中**, Cross still posts | **red**, Cross posts `EV_UFO_ABORT` |

- Call: `pill('UFO_CALL', …, enabled=can_call, off_selectable=True, busy=(active, '空援行动中'))`. With
  `off_selectable=True` no `selectable.Enabled` binding is added, so the button never goes dead. 待机受限时，按下会通过
  `TXT_PHASE`（及开启弹窗时的提示条）说明原因；行动中重复呼叫保持当前阶段，不再次出击。
- Recall: `pill('UFO_ABORT', …, enabled=active)`, which adds the SDK's `enabled_if`. While idle, Cross does nothing
  and its hint leaves the prompt bar.
- The light is three stacked dots with a soft halo each (`bind_alpha`): red while `can_call == 0`, green while it's 1,
  and blue on top of both while `active == 1`. So "cooldown", "waiting for 1.2.1", "indoors" and "roof" all read red,
  and the line beside it says which one it is.
- Meter: `meter(…, binding=bind_meter(progress, progress_max))`, which shows `progress` out of `progress_max`.
  **`app.c` sets `INT_PROGRESS_MAX` to 100 at init** (SPEC §3.2); the layout has no fixed maximum. Three notches in
  the cell color cut the bar into four segments.

## 4. Contract coverage

`app_gen.h` from `python layout.py <out>` (the IDs follow declaration order; C uses only the names):

| Kind | Generated | Bound / used by |
|---|---|---|
| ints | `INT_CAN_CALL 0`, `INT_ACTIVE 1`, `INT_PROGRESS 2`, `INT_PROGRESS_MAX 4`, `INT_EFFECT 5` | light, both buttons, meter, the 特效模式 value |
| texts | `TXT_ENV_STATUS 0`, `TXT_PHASE 1`, `TXT_RADAR 2`, `TXT_DETAIL 4`, `TXT_MODE 5`, `TXT_RADIUS 6`, `TXT_ROUNDS 7`, `TXT_TOAST 8`, `TXT_AUTOCALL 9` | one label each (`mode` twice: Home's Settings row and its own row) |
| events | `EV_UFO_CALL, EV_UFO_ABORT, EV_UFO_SCAN, EV_UFO_SETTINGS, EV_UFO_MODE, EV_UFO_RADIUS, EV_UFO_ROUNDS, EV_UFO_TOAST, EV_UFO_BACK, EV_UFO_AUTO, EV_UFO_EFFECT` (enum 0–10, the order in SPEC §3.4) | exactly these eleven: no `EV_LOOK_NOP` or `EV_LINK*` |
| pages | page 0, `PAGE_SETTINGS 1` | `phone_page(PAGE_SETTINGS)` / `phone_page(0)` |

- Int 3 (navigation) and text 3 (card) stay untouched. Every other text slot is used (text 9 since iteration 3), so
  iteration 6's effect mode takes int 5; int 6 is free.
- Bindings per value on the one screen (limit 32): `INT_ACTIVE` 10, `INT_CAN_CALL` 8, page 6, `INT_EFFECT` 5,
  page focus 2, `TXT_MODE` 2, everything else 1.
- The layout needs FruitBasket ≥ 0.2.0 (ints 4–5, texts 6–9). The build adds that requirement, and 0.3.3 has it.
- `APP_CLOSE_ON_EXIT 0`, `APP_GAME "01.002.001"`, `APP_SINGLE 1`.

## 5. Navigation and input

- **Entry focus:** Home → the call button. Settings → **打击模式**. The nav bar's **‹ 主页** is above, reached with Up.
- **D-pad:** Up / Down steps through each group's rows. Every focusable sits in a navigable group that is a direct
  child of the page's column, which is how the SDK's own apps are built. The status and radar cards, the tips and the
  safety rules are never focusable, so the selector skips them.
- **Settings rows post their event on Cross.** `app.c` cycles forward on each press, as SPEC §3.4 says. The rows with
  more than two values (特效模式, 锁定半径, 齐射波次) are also `adjustable` (iteration 6): Right posts `ev` like Cross,
  Left posts `ev | PHONE_EV_LEFT` and `app.c` steps back. The on/off rows stay Cross only.
- **Circle on Settings** returns to page 0 through the host's own page step. That posts `PHONE_EV_PAGE(0)`, **not**
  `EV_UFO_BACK`. Only the nav bar's **‹ 主页** posts `EV_UFO_BACK`. Circle on Home leaves the app, and the app keeps
  running (`close_on_exit=False`).

## 6. Text budgets (what fits without shrinking)

Status, phase, radar and detail labels (`TXT_ENV_STATUS`, `TXT_PHASE`, `TXT_RADAR`, `TXT_DETAIL`) stretch to their row
and set `fit=True` and `ellipsis=True`: longer text shrinks, then ends in "…", and never spills. The four setting value
slots (`TXT_MODE`, `TXT_RADIUS`, `TXT_ROUNDS`, `TXT_TOAST`) use a fixed 459-unit right-aligned box with `ellipsis=True`
(no `AutoSize`). The table counts a CJK character at a full em as a conservative estimate (phonekit's own estimate
counts it as a letter); whether the tightest line (`头顶遮挡 · 请移至室外` at 546 / 557) shrinks on-console depends on the
in-game CJK font metrics.

| Slot | Room (units) | Size | Fits about |
|---|---|---|---|
| `TXT_ENV_STATUS` | 557 | pt(19) | 10 CJK |
| `TXT_PHASE` | 784 | pt(17) | 15 CJK |
| `TXT_RADAR` | 784 | pt(16) | 16 CJK (`100m 威胁车辆: 12 辆 · 通缉 5 星` = 718) |
| `TXT_DETAIL` | 784 | pt(14) | 19 CJK |
| `TXT_MODE` / `RADIUS` / `ROUNDS` / `TOAST` / `AUTOCALL`, the five 特效模式 labels | 459 (right-aligned box) | pt(17) | 9 CJK |

Each label shows a sensible placeholder until `app.c` writes its slot (`正在检测环境…`, `待命中 · 仅限室外露天呼叫`, …).
Keep `~` out of slot text: the game reads `~` codes, and `~n~` breaks a line even in labels that aren't rich
(MVFG's row texts rely on it).

## 7. Palette and craft notes

| Role | Game color | Why |
|---|---|---|
| page / cells / hairline, focus fill | `COLOR_PURE_BLACK`, `COLOR_BACKGROUND_XDARK`, `COLOR_GRAY_XDARK` | `phonekit.look` tokens (`look.BG`, `CELL`, `HAIR`, `HILITE`) |
| primary text / secondary | `COLOR_PURE_WHITE`, `COLOR_TEXT_LIGHT_EMPHASIS_MEDIUM` | `look.INK`, `look.GRAY` |
| call button, meter, links, "active" light | `COLOR_PHONE_OS_BLUE` | `look.LINK`: the iFruit accent |
| recall button, "blocked" light | `COLOR_VALUE_NEGATIVE` | `look.RED` |
| "ready" light | `COLOR_VALUE_POSITIVE` | the game's green (FruitBasket's "Running") |
| disabled text, chevrons | `COLOR_GRAY_MID` | `ui.button`'s off color |

- Only color names FruitBasket already uses in-game. Unverified palette names (`COLOR_VALUE_WARNING`,
  `COLOR_THEME_ACCENT_SECONDARY`) are left out: an unknown name may not draw at all.
- **No borrowed picture textures.** The status card shows the app's own home icon (`app.icon_texture`, its own
  registry slot). The back chevron is the SDK's shared texture (`picture.SHARED['back']`). So this app can never
  take a pool texture from another running app (MVFG, FruityMusic, …).
- The pills use the game's own `WIDGET_FOCUS_ADORNMENT` ring (as `ui.button` does) round a filled face, so the
  focused button stays legible whether it's blue, red or gray.
- The nav back button is sized by a CJK-aware width (`text_width`). `look.bar_button` would clip `主页`.

## 8. The icon

`python scripts/make_icon.py` renders `icon.png` (256 × 256 RGBA, opaque, the same bytes every run) with Pillow +
NumPy, drawn at 1024 and scaled down with Lanczos:

- a midnight-navy → deep-teal sky with a teal bloom, darker corners and a few faint stars
- a radar scope: three range rings, bezel ticks every 15°, a faint crosshair and a sweep fading behind its leading
  edge, with a contact blip on it
- a luminous cyan-emerald saucer: a lit hull lens, a glass dome with a specular highlight, seven rim lights, and bloom
- a scan-lined beam cone falling from the underside emitter to a lit ground ellipse
- a red lock-on reticle (four diagonal arcs, four axis ticks, a centre pip) where the beam lands, with a dark halo
  so it stays crisp on the beam

FruitBasket cuts the home icon to a **circle** (`icon_corner=0.5`) and the store's `build/icon.bc7` to a 128 × 128
rounded square (0.22). Everything that matters sits inside the inscribed circle (the reticle's lowest tick at 0.41 of
the size from the centre). The silhouette still reads at 40 px.

## 9. Build and verify

```sh
python scripts/make_icon.py                       # icon.png
python layout.py build                            # build/: app_gen.h, screen.h, pictures.h, app.json, icon.bc7, rbf/
# 以下两条工具命令需将 FRUITBASKET_SDK 指向包含 tools/ 的 sdk 目录：
PYTHONUTF8=1 python "$FRUITBASKET_SDK/tools/render.py" --state ready --rbf build/rbf/screen.rbf --no-png .
                                                  # states: ready, indoors, active, settings (PREVIEW_STATES)
python "$FRUITBASKET_SDK/tools/check_app.py" --no-build --build build .
```

- **SDK location:** `$FRUITBASKET_SDK`, as either the `sdk/` folder or the checkout above it (the same two forms
  `build.sh` takes). A missing or wrong path stops with a message.
- **Encoding:** phonekit writes `app_gen.h` in the locale's encoding, which is cp936 on this PC. That would put
  `APP_NAME "UFO 空援"` into the header as GBK bytes. `layout.py` makes phonekit's text writes UTF-8, so the build is
  byte-identical with or without `PYTHONUTF8=1`. `render.py` still needs `PYTHONUTF8=1` for its HTML.
- In `render.py`, focusable names carry a page suffix (`BTN_UFO_CALL_P0`, `ROW_Mode_P1`) because the pages share one
  screen. Pass `ui.PAGE()` in a state's ints, or the preview draws both pages at once.
