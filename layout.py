#!/usr/bin/env python3
"""UFO 空援 (ufoairsupport): the iFruit phone app's screens, in FruitBasket's own look (phonekit.look: black page,
grouped cells, hairlines, a nav bar). Build: python layout.py <out dir> (build.sh: python layout.py build).

Two pages, one screen (single=True, a page change is a value write):
  Home (@app.screen, page 0): the status card (icon, readiness dot + env_status, phase, a segmented progress meter),
      the call button (gray while can_call is 0 but Cross still posts UFO_CALL, so app.c can say why), the emergency
      recall (live only while active is 1), the radar card (radar + detail), then Scan and Settings.
  Settings (@app.page('settings')): strike mode, effect mode, radius, volleys, toasts and auto call (Cross on a row
      posts its event; app.c cycles the value and saves it), a short note, the safety rules, and the SDK's credit.

The UI <-> C contract (app_gen.h) is in docs/SPEC.md section 3: slot, event and page names here must not change; new
entries are appended (iteration 3: text autocall, event UFO_AUTO; iteration 6: int effect, event UFO_EFFECT).
Design notes: docs/UI_DESIGN.md. The icon: scripts/make_icon.py -> icon.png."""
import builtins
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _sdk_layout():
    """FruitBasket's sdk/layout: $FRUITBASKET_SDK (the sdk/ folder or the checkout above it, as build.sh takes it),
    else the study checkout next to this repo."""
    env = os.environ.get('FRUITBASKET_SDK')
    roots = [env] if env else [
        os.path.join(HERE, '..', 'ps5-veyra-study', 'scratch-tmp', 'FruitBasket', 'sdk'),
        os.path.join(HERE, '..', '..', 'ps5-veyra-study', 'scratch-tmp', 'FruitBasket', 'sdk'),
    ]
    for root in roots:
        for d in (os.path.join(root, 'layout'), os.path.join(root, 'sdk', 'layout')):
            if os.path.isfile(os.path.join(d, 'phonekit', '__init__.py')):
                return os.path.normpath(d)
    sys.exit('layout.py: no FruitBasket SDK at %s (set FRUITBASKET_SDK to FruitBasket/sdk)' % os.path.normpath(roots[0]))


sys.path.insert(0, _sdk_layout())
from phonekit import App, look, picture, ui                                    # noqa: E402
from phonekit import app as _phonekit_app                                      # noqa: E402
from phonekit.look import pt                                                   # noqa: E402
from phonekit.ui import (LP, CENTER, FILL, adjustable, bind_alpha, bind_if, bind_meter, bind_text, enabled_if,  # noqa: E402
                         event, focus_binding, focusable, image, label, meter, nav, panel, rect, row_nav, selectable,
                         shown_if, stack)


def _utf8_open(file, mode='r', *args, **kw):
    """phonekit writes app_gen.h with open(path, 'w'): the locale's encoding (cp936 here) unless Python runs in UTF-8
    mode, which put GBK bytes into APP_NAME ("UFO 空援"). Text files it opens are UTF-8 instead."""
    if 'b' not in mode and not args and 'encoding' not in kw:
        kw['encoding'] = 'utf-8'
    return builtins.open(file, mode, *args, **kw)


_phonekit_app.open = _utf8_open   # (a module global: phonekit.app's own open() calls only)

ICON = os.path.join(HERE, 'icon.png')   # scripts/make_icon.py

app = App(name='UFO 空援', slug='ufoairsupport', glyph='APP_ICON_AI_ASSISTANT_SMALL', icon=ICON, version='1.0.2',
          game='01.002.001', close_on_exit=False, author='bemfavivaEC807E52',
          description='仅限室外：一键呼叫 UFO 空中支援，真体积红光束、天雷与反重力清除追捕警车、直升机与敌对目标',
          depiction='在露天室外打开 iFruit 的 UFO 空援，按 × 即可呼叫并自动收起手机。\n'
                    '飞碟悬停于高楼上方，支持 5 种特效模式（随机 / 激光天雷 / 反重力 / 双满贯 / 剧情光束），'
                    '采用 GTA VI 原生 RAGE 9 体积激光束、胶囊亮芯、船腹电弧漩涡与白天自动阴天压迫氛围，'
                    '每波锁定最多 16 个敌对目标（含空中警用直升机与徒步敌人）。\n'
                    '主角、同伴、个人座驾与任务目标始终受保护，车辆目标保持 12 米水平安全距离，徒步目标保持 4 米安全距离。',
          changes='修复「行动设置」中锁定半径与齐射波次数值不显示的问题，精简设置页冗余文字并放宽行距；保留原生体积激光、5 种特效、白天阴天、据点交火追踪与 512 KiB 线程栈',
          **look.app_args())

# ---- the frozen contract (docs/SPEC.md 3.2 - 3.4), in its order ----
can_call = app.int('can_call', max=1)          # INT_CAN_CALL: 1 = outdoors, open sky, idle, game ready
active = app.int('active', max=1)              # INT_ACTIVE: 1 = a sortie is under way
progress = app.int('progress', max=100)        # INT_PROGRESS
progress_max = app.int('progress_max', max=100)  # INT_PROGRESS_MAX (app.c sets 100)
env_status = app.text('env_status')            # TXT_ENV_STATUS: the readiness line
phase = app.text('phase')                      # TXT_PHASE: what is happening / why it can't
radar = app.text('radar')                      # TXT_RADAR: the scan summary
detail = app.text('detail')                    # TXT_DETAIL: protections or the strike tally
mode = app.text('mode')                        # TXT_MODE: 实弹打击 / 声光演习
radius = app.text('radius')                    # TXT_RADIUS: 60 / 80 / 100 米
rounds = app.text('rounds')                    # TXT_ROUNDS: 清完再走 / 4 / 8 波 (volleys of up to 16 targets)
toast = app.text('toast')                      # TXT_TOAST: 开启 / 关闭
autocall = app.text('autocall')                # TXT_AUTOCALL: 开启 / 关闭 (opening the app calls the saucer)
# INT_EFFECT 0-4 (特效模式): an int, not a text: the SDK has 10 text slots (ui.NTEXTS) and all are taken above.
effect = app.int('effect', max=4)
# INT_RANGE_PACK 0-8 (radius_idx * 3 + rounds_idx): drives ROW_Radius & ROW_Rounds via PhoneExt2._widgetSubheaderText
# (matching ROW_Effect's static-label pattern on adjustable rows without depending on PhoneExt RawText).
range_pack = app.int('range_pack', max=8)
EFFECTS = ('随机', '激光天雷', '反重力', '双满贯', '剧情光束')   # its values, in app.c's and ufo_core.h's order
RADII = (('60 米', (0, 1, 2)), ('80 米', (3, 4, 5)), ('100 米', (6, 7, 8)))
ROUNDS = (('清完再走', (0, 3, 6)), ('4 波', (1, 4, 7)), ('8 波', (2, 5, 8)))
EVENTS = ('UFO_CALL', 'UFO_ABORT', 'UFO_SCAN', 'UFO_SETTINGS', 'UFO_MODE', 'UFO_RADIUS', 'UFO_ROUNDS', 'UFO_TOAST',
          'UFO_BACK', 'UFO_AUTO', 'UFO_EFFECT')

# ---- the look ----
W = look.W                      # 864
X = pt(15)                      # the look's side inset (40)
INK, GRAY, LINK, RED = look.INK, look.GRAY, look.LINK, look.RED
CELL, HILITE, HAIR = look.CELL, look.HILITE, look.HAIR
GREEN = 'COLOR_VALUE_POSITIVE'  # (the game's; FruitBasket's own "Running")
DIM = 'COLOR_GRAY_MID'          # text of a control that is off
BODY = pt(17)                   # cell text (46)


def text_width(s, size):
    """Width of s in units at point size `size`, a little generous: phonekit's text_w with CJK (and full-width
    punctuation) at a full em, which it counts as a lowercase letter."""
    em = 0.0
    for ch in s:
        o = ord(ch)
        if 0x2E80 <= o <= 0x9FFF or 0xF900 <= o <= 0xFAFF or 0xFF00 <= o <= 0xFFEF: em += 1.0
        elif ch in ' .,:;!|il\'\u00b7': em += 0.3
        elif ch.isupper() or ch.isdigit() or ch in '@_mwMW': em += 0.68
        else: em += 0.56
    return int(em * size * 1.08) + 1


# ---- the nav bar: the page's title; Settings adds "< 主页" (UFO_BACK) at the left ----
TITLES = {0: 'UFO 空援', 'settings': '行动设置'}


def nav_back(text_='主页'):
    """look.bar_button's back chevron, sized for CJK (its own width estimate counts a CJK character as a letter)."""
    size = pt(17)
    chev = app.picture(look.icon('back'), 128, fit=True, tex=picture.SHARED['back'])   # (the shared chevron texture)
    k = [rect('RECT_Hilite', color=HILITE, radius=24, lp=FILL(), binding=focus_binding()),
         image('IMG_Back', chev, LP(pt(14), pt(20), ha='HALIGN_LEFT', va='VALIGN_CENTER', m=(pt(6), 0, 0, 0)), color=LINK),
         label('TXT_Back', text_, 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_CENTER', m=(pt(24), 0, 0, 0)),
               color=LINK, size=size)]
    btn = panel('BTN_NavBack', k, LP(pt(24) + text_width(text_, size) + pt(12), 80), [focusable(), selectable(event('UFO_BACK'))])
    return stack('STACK_BarL', [btn], LP(ha='HALIGN_LEFT', va='VALIGN_CENTER', m=(pt(4), 0, 0, 0)), horizontal=True,
                 padding=0, behaviors=[row_nav()])


def nav_items():
    n = app.current_page
    out = [label('TXT_Title', TITLES.get(n, app.name), 'WIDGET_HEADER_TEXT', CENTER(), color=INK, size=44)]
    if n == 'settings': out.append(nav_back())
    return out


app.header_items = nav_items


# ---- building blocks ----
def cell(name, text_, ev=None, value=None, value_binding=None, text_color=INK, chevron=False, sep=True, h=None,
         value_w=pt(170), value_size=BODY, choices=None, alpha_choices=None, adjust=False):
    """A grouped-table row in look.cell's shape: text at the left, a gray value in a fixed box at the right (right
    aligned: no CJK width guess), an optional chevron. ev: focusable, gray while focused, Cross posts it; without
    ev the row is information only (never focusable, so it posts nothing). choices=(int path, labels): the value
    is the label whose index the int holds (one label each, shown only for its value). alpha_choices=(int path,
    [(label, matching_ints), ...]): same via bind_alpha for packed int values. adjust: D-pad Left / Right
    post ev too (Left with PHONE_EV_LEFT: app.c steps back), for rows that cycle through more than two values."""
    k = [rect('RECT_Cell', color=CELL, lp=FILL())]
    if ev: k.append(rect('RECT_Hilite', color=HILITE, lp=FILL(), binding=focus_binding()))
    k.append(label('TXT_Cell', text_, 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_CENTER', m=(X, 0, 0, 0)),
                   color=text_color, size=BODY))
    right = X
    if chevron:
        k.append(label('TXT_Chevron', '\u203a', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, X, pt(2))),
                       color=DIM, size=pt(24)))
        right += pt(18)
    if value or value_binding:
        k.append(label('TXT_Value', value or ' ', 'WIDGET_SUBHEADER_TEXT', LP(value_w, ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, right, 0)),
                       color=GRAY, size=value_size, halign='RIGHT', binding=value_binding, ellipsis=True))
    if choices:
        path, labels = choices
        k += [label('TXT_Value%d' % i, s, 'WIDGET_SUBHEADER_TEXT', LP(value_w, ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, right, 0)),
                    color=GRAY, size=value_size, halign='RIGHT', binding=bind_if('Visible', path, i), ellipsis=True)
              for i, s in enumerate(labels)]
    if alpha_choices:
        path, entries = alpha_choices
        k += [label('TXT_Value%d' % i, s, 'WIDGET_SUBHEADER_TEXT', LP(value_w, ha='HALIGN_RIGHT', va='VALIGN_CENTER', m=(0, 0, right, 0)),
                    color=GRAY, size=value_size, halign='RIGHT',
                    binding=bind_alpha(path, {v: 100 for v in vals}, default=0), ellipsis=True)
              for i, (s, vals) in enumerate(entries)]
    if sep: k.append(look.hair('RECT_Sep', LP(h=3, va='VALIGN_BOTTOM', m=(X, 0, 0, 0))))
    return panel(name, k, LP(h=h or pt(44)), [focusable(), selectable(event(ev))] + ([adjustable(ev)] if adjust else [])
                 if ev else None)


def info_group(name, rows):
    """A grouped section of information rows: hairlines round it, no navigation (nothing in it takes focus)."""
    return stack('GRP_' + name, [look.hair('RECT_Top')] + rows + [look.hair('RECT_Bottom')], LP(), padding=0)


def pill(ev, text_, enabled, off_selectable=False, h=pt(50), size=pt(19), on_bg=LINK, on_fg=INK, off_bg=HILITE,
         off_fg=DIM, busy=None, top=pt(14)):
    """A full-width button in the game's own style (ui.button: its focus ring round a filled pill). enabled
    (ui.button's): off, the pill is gray and Cross does nothing, unless off_selectable=True (only gray: Cross still
    posts ev). busy=(int path, text): while that int is 1 the gray pill says text instead."""
    r = h // 2
    off_label = label('TXT_LabelOff', text_, 'WIDGET_HEADER_TEXT', CENTER(), color=off_fg, size=size, binding=shown_if(enabled, off=True))
    face = [rect('RECT_BgOn', color=on_bg, radius=r - 8, lp=FILL(), binding=shown_if(enabled)),
            rect('RECT_BgOff', color=off_bg, radius=r - 8, lp=FILL(), binding=shown_if(enabled, off=True)),
            label('TXT_Label', text_, 'WIDGET_HEADER_TEXT', CENTER(), color=on_fg, size=size, binding=shown_if(enabled))]
    if busy:
        path, busy_text = busy
        face += [panel('PAN_Idle', [off_label], FILL(), binding=bind_if('Visible', path, 0)),
                 label('TXT_LabelBusy', busy_text, 'WIDGET_HEADER_TEXT', CENTER(), color=off_fg, size=size, binding=bind_if('Visible', path, 1))]
    else:
        face.append(off_label)
    ring = rect('RECT_Focus', style='WIDGET_FOCUS_ADORNMENT', radius=r, binding=focus_binding())
    inner = panel('PAN_Inner', face, FILL(m=(8, 8, 8, 8)))
    return panel('BTN_' + ev, [ring, inner], LP(h=h, m=(X - 8, top, X - 8, 0)), [focusable(), selectable(event(ev))],
                 binding=None if off_selectable else enabled_if(enabled))


def readiness_dot(name, d, x, y):
    """The status light: red while a call is refused, green while it can be made, blue over both during a sortie
    (a soft halo round each)."""
    def dot(tag, color, path, value):
        on = lambda a: bind_alpha(path, {value: a}, default=0)
        return [rect('RECT_%sHalo' % tag, color=color, radius=d, lp=LP(2 * d, 2 * d, ha='HALIGN_LEFT', va='VALIGN_TOP', m=(x - d // 2, y - d // 2, 0, 0)), binding=on(28)),
                rect('RECT_%s' % tag, color=color, radius=d // 2, lp=LP(d, d, ha='HALIGN_LEFT', va='VALIGN_TOP', m=(x, y, 0, 0)), binding=on(100))]
    return panel(name, dot('Blocked', RED, can_call, 0) + dot('Ready', GREEN, can_call, 1) + dot('Active', LINK, active, 1), FILL())


# ---- Home ----
def status_card():
    """Icon, "空援状态" over the readiness line (dot + env_status); a hairline; the phase; the progress meter, cut in
    four by the cell color (a tactical, segmented bar)."""
    top, icon = pt(14), pt(50)
    tx = X + icon + pt(14)
    d = pt(11)
    line_y = top + pt(22)                       # the readiness line (pt(19): the longest, 头顶遮挡 · 请移至室外, fits)
    hair_y = top + icon + pt(13)
    phase_y = hair_y + pt(12)
    meter_y = phase_y + pt(28)
    mw, mh = W - 2 * X, pt(5)
    h = meter_y + mh + pt(16)
    k = [rect('RECT_Cell', color=CELL, lp=FILL()),
         image('IMG_Hero', app.icon_texture or app.glyph, LP(icon, icon, ha='HALIGN_LEFT', va='VALIGN_TOP', m=(X, top, 0, 0))),
         label('TXT_Kicker', '空援状态', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', m=(tx, top + pt(3), X, 0)), color=GRAY, size=pt(13)),
         readiness_dot('PAN_Dot', d, tx, line_y + (pt(25) - d) // 2),
         label('TXT_EnvStatus', '正在检测环境…', 'WIDGET_HEADER_TEXT', LP(ha='HALIGN_LEFT', m=(tx + d + pt(9), line_y, X, 0)),
               color=INK, size=pt(19), binding=bind_text(env_status), ellipsis=True, fit=True),
         look.hair('RECT_Mid', LP(h=3, m=(X, hair_y, 0, 0))),
         label('TXT_Phase', '待命中 · 仅限室外露天呼叫', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', m=(X, phase_y, X, 0)),
               color=INK, size=BODY, binding=bind_text(phase), ellipsis=True, fit=True),
         meter('METER_Progress', mw, mh, color=LINK, binding=bind_meter(progress, progress_max),
               lp=LP(mw, mh, ha='HALIGN_LEFT', m=(X, meter_y, 0, 0)))]
    k += [rect('RECT_Notch%d' % i, color=CELL, lp=LP(6, mh, ha='HALIGN_LEFT', m=(X + i * mw // 4 - 3, meter_y, 0, 0))) for i in (1, 2, 3)]
    return stack('GRP_Status', [look.hair('RECT_Top'), panel('PAN_Status', k, LP(h=h)), look.hair('RECT_Bottom')],
                 LP(m=(0, pt(10), 0, 0)), padding=0)


def radar_card():
    """The scan summary in white over the safety / strike line in gray, under a section title."""
    k = [rect('RECT_Cell', color=CELL, lp=FILL()),
         label('TXT_Radar', '80m 内无追捕或交火车辆', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', m=(X, pt(11), X, 0)),
               color=INK, size=pt(16), binding=bind_text(radar), ellipsis=True, fit=True),
         label('TXT_Detail', '保护: 主角/同伴/个人车/任务目标', 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_LEFT', va='VALIGN_BOTTOM', m=(X, 0, X, pt(11))),
               color=GRAY, size=pt(14), binding=bind_text(detail), ellipsis=True, fit=True)]
    return info_group('Radar', [panel('PAN_Radar', k, LP(h=pt(62)))])


@app.screen
def home():
    for e in EVENTS: event(e)   # app_gen.h lists EV_* in the contract's order (else: the order the pages make them)
    sortie = stack('GRP_Sortie', [
        pill('UFO_CALL', '呼叫 UFO 空中支援', enabled=can_call, off_selectable=True, busy=(active, '空援行动中')),
        pill('UFO_ABORT', '紧急召回 UFO', enabled=active, h=pt(44), size=pt(17), on_bg=RED, top=pt(6))],
        LP(m=(0, 0, 0, pt(4))), padding=0, behaviors=[nav(None)])
    actions = look.group('Actions', [
        cell('ROW_Scan', '立即扫描环境', ev='UFO_SCAN', text_color=LINK),
        cell('ROW_Settings', '行动设置', ev='UFO_SETTINGS', value_binding=bind_text(mode), chevron=True, sep=False)])
    # (each navigable group a direct child of the page's column, as the SDK's apps have them: the column steps between
    # its own children, so the gap above Actions is a spacer, not a stack round the group)
    return stack('STACK_Home', [status_card(), sortie, look.section('TXT_RadarTitle', '战术雷达'), radar_card(),
                                label('TXT_Gap', ' ', lp=LP(h=pt(18))), actions], LP(), padding=0)


# ---- Settings ----
def note(name, text_, top=0, size=pt(13), color=GRAY, center=False):
    return label(name, text_, 'WIDGET_SUBHEADER_TEXT', LP(ha='HALIGN_CENTER' if center else 'HALIGN_LEFT', m=(X, top, X, 0)),
                 color=color, size=size, ellipsis=True, fit=True)


@app.page('settings')
def settings():
    row = pt(42)
    strike = look.group('Strike', [
        cell('ROW_Mode', '打击模式', ev='UFO_MODE', value_binding=bind_text(mode), chevron=True, h=row),
        cell('ROW_Effect', '特效模式', ev='UFO_EFFECT', choices=(effect, EFFECTS), chevron=True, h=row, adjust=True),
        cell('ROW_Radius', '锁定半径', ev='UFO_RADIUS', alpha_choices=(range_pack, RADII), chevron=True, h=row, adjust=True),
        cell('ROW_Rounds', '齐射波次', ev='UFO_ROUNDS', alpha_choices=(range_pack, ROUNDS), chevron=True, h=row, adjust=True),
        cell('ROW_Toast', '游戏内提示', ev='UFO_TOAST', value_binding=bind_text(toast), chevron=True, h=row),
        cell('ROW_Auto', '打开即呼叫', ev='UFO_AUTO', value_binding=bind_text(autocall), chevron=True, sep=False, h=row)])
    rules = info_group('Rules', [
        cell('ROW_RuleSky', '呼叫条件', value='仅限室外露天', h=pt(38), value_w=pt(220), value_size=pt(15)),
        cell('ROW_RuleSafe', '安全半径', value='车辆 12 米 · 徒步 4 米', h=pt(38), value_w=pt(220), value_size=pt(15)),
        cell('ROW_RuleGuard', '保护对象', value='主角 · 同伴 · 座驾 · 任务', h=pt(38), value_w=pt(220), value_size=pt(15), sep=False)])
    return stack('STACK_Settings', [look.section('TXT_StrikeTitle', '打击参数'), strike,
                                    look.section('TXT_RulesTitle', '安全守则'), rules], LP(), padding=0)


# ---- desktop previews: python sdk/tools/render.py --state <name> --rbf <out>/rbf/screen.rbf <this folder> ----
_SETTINGS_TEXTS = {mode: '实弹打击', radius: '80 米', rounds: '清完再走', toast: '开启', autocall: '关闭'}
PREVIEW_STATES = {
    'ready': {'focus': 'BTN_UFO_CALL_P0',
              'ints': {can_call: 1, active: 0, progress: 0, progress_max: 100, range_pack: 3, ui.PAGE(): 0},
              'texts': {env_status: '露天室外 · 就绪', phase: '待命中 · 仅限室外露天呼叫', radar: '80m 威胁车辆: 2 辆 · 通缉 3 星',
                        detail: '保护: 主角/同伴/个人车/任务目标', **_SETTINGS_TEXTS}},
    'indoors': {'focus': 'BTN_UFO_CALL_P0',
                'ints': {can_call: 0, active: 0, progress: 0, progress_max: 100, range_pack: 3, ui.PAGE(): 0},
                'texts': {env_status: '室内受限 · 仅限室外', phase: '无法呼叫：请前往室外空旷处', radar: '80m 内无追捕或交火车辆',
                          detail: '保护: 主角/同伴/个人车/任务目标', **_SETTINGS_TEXTS}},
    'active': {'focus': 'BTN_UFO_ABORT_P0',
               'ints': {can_call: 0, active: 1, progress: 55, progress_max: 100, range_pack: 3, ui.PAGE(): 0},
               'texts': {env_status: '空援行动中', phase: '齐射锁定 16 个目标 (第 2 波)', radar: '80 米 · 威胁 20 个 · 通缉 5 星',
                         detail: '齐射 第 1 波 · 命中 16 · 保护 12 米', **_SETTINGS_TEXTS}},
    'settings': {'focus': 'ROW_Mode_P1',
                 'ints': {can_call: 1, active: 0, progress: 0, progress_max: 100, effect: 0, range_pack: 3, ui.PAGE(): app.page_index('settings')},
                 'texts': {env_status: '露天室外 · 就绪', phase: '待命中 · 仅限室外露天呼叫', **_SETTINGS_TEXTS}},
}

if __name__ == '__main__':
    app.main()
