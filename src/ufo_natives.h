// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "phone.h"

// Iteration 12: prop_am_light_ufo_01a (the story's Scene 16 template, ufo_ship_mission_proxy's
// layout), not the proxy (re-codex-hurricane REPORT.md 4.1, ship.txt, lights.tsv). Both carry the
// same 57 lights (46 cyan spots, 8 red, the centre disc, the blue downlight, the hull's white point),
// but every one of the proxy's has the extra flag A+1F4 bit 2 (-> S+F0 & 4), and that bit multiplies
// the light by the timecycle's light_override_tc_synced_intensity (G00E25FE7, G061C484D, G00357DBA,
// G063C05BA), which MODULE_FireControl_Wetness (common.rpf, auto-applied) drives to 0 as the ground
// gets wet: in heavy rain the whole proxy went dark but its grey hull. prop_am_light_ufo_01a's lights
// have the bit clear (0/57 in both sets): the rest of each record is byte for byte the proxy's.
// The 64-bit key keeps its leading zero (U_STREAM, OP_SPAWN, U_MODEL and U_CLOSEST compare all 64 bits).
#define UFO_MODEL32 0xB724BA3Bu
#define UFO_MODEL64 UINT64_C(0x0FE0916FD0A26A71)
// Its light sets (levels.rpf am_lights_misc_metadata): 77A8F225 (6), 7A2508D1 (48, all power 0),
// A8E6A681 (57, the blue downlight's range 60 m), and the base set (57, the downlight's 200 m).
// U_LIGHT_GRP -> G063B5550 stores the hash at +4C and returns early when it is already there (or
// is 0 on a fresh entity: why 0 cannot be asked for); G063B93DB then walks the extension's sets
// (0x18 apart) for it and, on a miss, G063B5A9F builds the base set. 9D07EF94 is the proxy's
// 57-light set and not one of this model's, so it always lands on the base set: 200 m.
#define UFO_LIGHT_BASE 0x9D07EF94u
// Particle assets / effects (lowercase JOAAT, present in the base particle lists).
// Sizes are the unscaled fxlist values (Xbox data.rpf; the same path hashes are registered in
// the PS5 ptfxassetinfo, 147/147: re-codex-iter8 fx/layers.txt). None of these effect rules
// enables a data volume (re-codex-iter8 fx/notes.md 2): particles only.
// anm_css_ufo / anm_css_ufoara_ig3_bad_end_disinte: the story's own disintegration (ash
// embers, ash mesh, smoke; one-shot), from the failure scene scn72 (registered on PS5).
#define FX_CSS_UFO      0x55942387u
#define FX_DISINTEGRATE 0x4068272Fu
#define FX_EXP_CORE     0x4F527C3Cu   // exp_core
#define FX_BREACH       0x693011F8u   // exp_grd_breach (one-shot flash: light 2500, core emissive 2500)
#define FX_AIR          0x0C005975u   // exp_air_generic_sm (airborne burst with a shockwave, light 2500)
// anm_puzz_substn (iteration 8, fx/notes.md 1): portal_lightning, a 9-key ring of blue-violet arcs
// (E 303-500, 0.1 s period, radius 2.5 in its XZ plane) whose evolution "merge" pulls in two
// extra arc events; lightning_arc, a local 2x3..3x5 m discharge (E 200, no long trail);
// sp_lightning_sparks, four white spark events (E 200, at most 2 s).
#define FX_PUZZ         0x0F7F0725u   // anm_puzz_substn
#define FX_PORTAL       0x9CEAD385u   // anm_puzz_substn_portal_lightning (belly vortex, looped)
#define FX_ARC          0x1CE3145Du   // anm_puzz_substn_lightning_arc (emitter discharge, looped)
#define FX_SPARKS       0x788B6B5Eu   // sp_lightning_sparks (secondary impacts)
#define FX_MERGE        0x5EDDCFEAu   // portal_lightning evolution "merge"
// EXP_TAG_BIRD_CRAP: explosion table damage 0/0, force 0, no vehicle or object damage, not
// continuous, end radius 1 m; vfx EXP_VFXTAG_GENERIC_TRIGGERED -> exp_grd_grenade. A visual
// blast only (re-opus-3\explode\REPORT.md).
#define UFO_EXP_VISUAL  20u
// GET_VEHICLE_CLASS (G06D947E0): modelinfo +0x3DA & 0x1F; 18 = emergency (police, fire, EMS),
// 15 = helicopters (PS5 enum table G09DA0A40, re-codex-iter6\REPORT.md 2).
#define UFO_CLASS_EMERGENCY 18u
#define UFO_CLASS_HELI 15u
#define UFO_LIMIT 32
// Script-managed persistent lights (iteration 8: re-codex-iter8\REPORT.md 2, re-opus-8\verify8.txt).
// The manager H is the pointer at UFO_VL_MGR (G053A201D publishes it, G053A1F99 clears it; every
// managed-light handler dereferences it unchecked). H+0 a state other systems compare with 2
// (photo mode), +10 the preset array (0x2C0 each, flags at +0x150), +18 u16 preset count,
// +20 capacity, +24 rows allocated, +28 the rows (0x90 each; a create that grows the array moves
// them), +48 the carrier entity's handle. A row M: +10 position, +20 direction, +30 tangent,
// +40 visible, +43 managed type (1 spot -> render type 2, 2 capsule -> render type 4: table
// G09C7E264 01 02 04 20), +44 preset (>= the count: none), +48 intensity, +4C range, +58 emitter
// width, +5C capsule length, +60/+64 inner/outer angle in degrees (the setters take radians and
// scale by 57.2957764), +78 RGBA, +7F deleted, +80/+81 dirty, +88 its source light S (0x130 B).
// G06785190 runs G053A13A0 on each dirty row and clears both bytes; G053A13A0 rebuilds S from M
// every time (S+98 = 02004000h | the preset's flags, and the volumetric fields from the preset or
// the defaults: G025832D0 1.0 each), S+2C = M+48 only for a visible row not deleted (else 0: a
// released row goes dark at the next rebuild). S fields: +2C intensity, +98 flags (1000h
// volumetric), +AC volOuterExponent, +C8 volIntensity, +CC volSizeScale, +D4 volOuterIntensity,
// +11D render type.
#define UFO_VL_MGR UINT64_C(0x0DB000C8)
// G06785190 (VA 06B85190) is a job of the frame task graph (G0425B232, key 734905A8) that does
// not run in free roam: PID 178 19:28-19:37, every row of every volley stayed dirty 1/1 (the
// rows, the carrier 0x482e83 and the creates were all there). Iteration 9 runs it itself, on the
// script thread, once after a volley's setters and once after its release (OP_VL_FLUSH,
// ufo_vmthunk.S): no argument (only globals), returns a bool, never checks H itself (the op
// does: H != 0 and H+0 != 2, photo mode's own job never doubled). It refreshes the carrier where
// it already is (0678535B-0678540B re-encodes its own position), never moves it. It also walks
// H+3C entries at H+40 (0x90 each: lights attached to an entity, G053A18F0, refcounted with lock
// inc/dec; dropped once their entity is gone); the manager log shows that count. Verified at run
// time: these 16 bytes, and +0x11 `mov r13,[rip+...]` resolving to UFO_VL_MGR.
#define UFO_VL_FLUSH UINT32_C(0x06b85190)
#define UFO_VL_FLUSH_SITE 0x11
// Iteration 11: the carrier H+48 follows the player. G06785190 takes the S origin from the carrier
// itself while its handle is live (+25..+A2: the pool [0DCEBCB0] = {+0 base, +8 u32 stride, +20 the
// u32 flags, +28 u32 mask}; live when every mask bit is set in flags[h & 1FFFF] and flags & 7FE0000
// == h & FFFE0000; the entity base + index * stride; the origin its +70 decoded), and the engine
// makes the carrier only where the first light of a session was made (the light create G06C92710
// -> G053A24B0 -> G063AC850 at the focus entity, only while the handle is dead; only photo mode's
// exit G06C92AE0 ever destroys it, G02B080E0). PID 222 22:53: carrier 0x100ad1 stayed downtown while the
// player drove kilometres to a stash house, every S was rebuilt kilometres from its beam and no
// beam rendered there. The same task, only for a live carrier and once a rebuilt row had +80 == 1
// (the position and direction setters set it: every volley's rows), then re-encodes that origin
// into +70 and calls the entity's world update [vtbl+1A8] (G00362840: queued while off the main
// thread), G0017F8A0, [vtbl+1C8] and G0017CAD0 (+1AC..+23A): the write-then-update order of the
// engine's own moves (SetMatrix G03719821 and 7 other sites write +70, then call [vtbl+1A8]).
// OP_VL_MOVE stores +70 in that encoding (+70/+74 the x/y remainders, +78 z, +7C/+7E the int16
// sectors x/32 and y/32 truncated toward zero; decoded sector * 32 + remainder) right before the
// task, in the same script-thread call: the task itself rebuilds each S around the new origin and
// re-registers the carrier. No entity made or destroyed, no handle changed, no S re-parented.
// Verified at run time: both blocks of the task and the four constants they name (rodata).
#define UFO_VL_POOL UINT64_C(0x0E0EBCB0)
#define UFO_VL_CARRIER_AT 0x25
#define UFO_VL_CARRIER_LEN 125
#define UFO_VL_REFRESH_AT 0x1AC
#define UFO_VL_REFRESH_LEN 142
#define UFO_VL_QMASK UINT64_C(0x09EAAED0)    // the decode's vpshufb mask (the int16 sectors at +7C/+7E)
#define UFO_VL_QSCALE UINT64_C(0x09EABB80)   // its scale {32, 32, 0, 0}
#define UFO_VL_Q32 UINT64_C(0x0A07E004)      // the encode's 32.0 (rcpps + one Newton step, truncated)
#define UFO_VL_Q1 UINT64_C(0x0A07A2DC)       // its 1.0
#define UFO_VL_SECTOR 32.0f
enum { VL_POOL_BASE=0x00, VL_POOL_STRIDE=0x08, VL_POOL_FLAGS=0x20, VL_POOL_MASK=0x28, VL_POOL_BYTES=0x30,
       VL_CARRIER_POS=0x70 };
enum {
    VL_H_STATE=0x00, VL_H_PRESETS=0x10, VL_H_NPRESETS=0x18, VL_H_CAP=0x20, VL_H_LEN=0x24, VL_H_ROWS=0x28,
    VL_H_DEFERRED=0x3C, VL_H_CARRIER=0x48, VL_H_BYTES=0x50, VL_PRESET_SIZE=0x2C0, VL_PRESET_FLAGS=0x150,
    VL_ROW=0x90, VL_M_POS=0x10, VL_M_VISIBLE=0x40, VL_M_TYPE=0x43, VL_M_PRESET=0x44, VL_M_DELETED=0x7F,
    VL_M_DIRTY=0x80, VL_M_SOURCE=0x88,
    VL_S_BYTES=0x130, VL_S_FLAGS=0x98, VL_S_OUTER_EXP=0xAC, VL_S_VOL=0xC8, VL_S_VOL_SIZE=0xCC,
    VL_S_OUTER=0xD4, VL_S_RTYPE=0x11D
};
#define VL_FLAG_VOLUME 0x1000u
#define VL_NO_PRESET 0xFFu   // apply-preset G06C93AA0 stores it unchecked; G053A1290 then copies nothing

// Weather (iteration 10, re-opus-10\verify10.txt). The state at RVA 0D796A00: +00 the type count,
// +38 the types (0x38 each, the JOAAT at +0; +54/+58 the remap pairs every setter applies first),
// +310 the previous and +314 the next type index (GET_NEXT_WEATHER_TYPE_HASH_NAME returns the next
// one's hash), +330 a transition's target index (-1: none), +334 its total and +338 its remaining
// ms, +340 the seconds of the return that follows it, +345 "persist at the end", +346 "return
// after it", +34C the persisted index (-1: none, the forecast cycle runs), +350 frozen. The updater
// G014EA190 counts the transition down; at its end the type is applied and, with +345 set, kept
// (+34C = it), else G014F29F0 applies it with +34C and +330 cleared (the cycle runs again). With
// +346 set it then starts a second transition, +340 s long and with +345 clear, to the type the
// forecast gives once it is over (G014E72A0). So:
// SET_WEATHER_TYPE_NOW_PERSIST(type, 0, 0, 1, s, 0, 0): a transition of s seconds that persists;
// SET_WEATHER_TYPE_OVERTIME_PERSIST(type, s, r): to type in s, then back to the forecast in r
// seconds and the cycle resumes (the engine finishes it on its own);
// SET_WEATHER_TYPE_NOW_PERSIST(type, 1, 0, 0, 0, 0, 0): type at once, persist cleared (G014F29F0).
// A type the table does not hold changes nothing. The arrival's sky: AM_Overcast (common.rpf:
// CLOUDSCAPE_THICKLAYER, W_MOD_precip_0, dry thick overcast) paired with W_MOD_atmos_midLowPressure
// (sky_new_mie_absorption_intensity=14, cirrostratus=1, fog_density=0.0003, localApplyIndex=21
// overriding Clear=20) for dark dry storm clouds + mist with zero rain/wind debris, else legacy
// overcast. The story UFO mission calls no weather native: it sets the clock to 00:00:00 and
// pauses it (ufo_x324.dis).
#define UFO_WX_DARK     0x5EBC0DF0u   // AM_Overcast
#define UFO_WX_OVERCAST 0xBB898D2Du   // overcast

// The timecycle modifier slot (iteration 12, re-codex-hurricane api/tc.asm, tc-cycle.asm, clear.asm;
// re-opus-12 verify12.txt). One shared script slot at RVA 0D79C344: +00 current (i32 index into the
// modifier array G0D797170, -1 none), +04 strength (f32), +08 target (i32, a transition in, -1 none),
// +0C weight, +10 step (f32), +14 out (u8, a transition out running). SET_TIMECYCLE_MODIFIER(key)
// resolves the key (the 4 global remaps, then the sorted key table) to its index (-1 when unknown)
// and writes current and target = -1, keeping strength and out; _STRENGTH writes strength as given;
// SET_TRANSITION_OUT_OF_TIMECYCLE_MODIFIER(s) sets out, weight = strength, step = strength / s;
// CLEAR writes current = target = -1, strength 1.0, out 0. The updater G00A70B10 counts an out down
// (G00A732D4..330E, paused with the game) and at 0 clears current, out and weight but leaves the
// strength. W_MOD_atmos_midLowPressure (Box/21, overrides Clear Box/20) sets Mie absorption 14.0,
// cirrostratus 1.0, fog density 0.0003, and diffusion 0.10 for dark dry overcast + mist.
#define UFO_TC_FOG UINT32_C(0x995B6359)   // W_MOD_atmos_midLowPressure (dry dark low-pressure + mist)
#define UFO_TC_FOG_STRENGTH 1.00f
#define UFO_TC_FOG_OUT 3.0f               // s of fade-out at DEPART
#define UFO_TC_STATE UINT64_C(0x0DB9C344)
// Verified at run time: GET_TIMECYCLE_MODIFIER_INDEX's +0x1F `movsxd rax,[rip+disp]` and CLEAR's
// +0x1B..+0x4A (current+strength as one qword, target, out) name UFO_TC_STATE.
#define UFO_TC_GET_SITE 0x1F
#define UFO_TC_CLEAR_AT 0x1B
#define UFO_TC_CLEAR_LEN 0x2F
typedef struct { int32_t current; float strength; int32_t target; float weight, step; uint8_t out, pad[3]; } UfoTc;
_Static_assert(sizeof(UfoTc)==0x18, "the slot's fields, current to out");

typedef struct { uint64_t lo, hi; } Guid;
typedef struct { float x, y, z, pad; } Vec;
_Static_assert(sizeof(Guid)==16 && sizeof(Vec)==16, "RAGE two-slot ABI");
static inline bool present(Guid g) { return g.lo != 0; }
static inline bool same(Guid a, Guid b) { return a.lo==b.lo && a.hi==b.hi; }
static inline uint32_t fbits(float f) { uint32_t x; memcpy(&x,&f,4); return x; }
static inline uint64_t xy(Vec v) { return (uint64_t)fbits(v.x) | ((uint64_t)fbits(v.y)<<32); }
#define G(g) (g).lo, (g).hi
#define V(v) xy(v), fbits((v).z)

typedef enum {
    U_PLAYER_ID, U_PLAYER, U_EXISTS, U_DEAD, U_MISSION, U_DRIVE,
    U_POS, U_ROT, U_MOVE, U_TURN, U_FREEZE, U_SHOW,
    U_MODEL, U_DELETE, U_EXPLODE, U_DAMAGE, U_REQUEST, U_LOADED, U_RELEASE,
    U_STREAM, U_STREAMED, U_UNSTREAM, U_CREATE, U_NEAR, U_PEDS,
    U_WANTED, U_PROBE, U_RESULT, U_INTERIOR, U_VALID, U_SEAT,
    U_SEATS, U_PASSENGERS, U_RIDING, U_PARTNER, U_LAST, U_PREV, U_COP,
    U_COMBAT, U_PERSIST, U_PERSONAL, U_SCENE, U_BANK, U_BANK_LOAD,
    U_BANK_READY, U_BANK_FREE, U_SOUND, U_PLAY, U_STOP, U_SOUND_FREE,
    U_LOAD, U_READY, U_CLEAR, U_START, U_ABORT, U_RUNNING,
    U_FINISHED, U_SECTION, U_ORIGIN, U_BIND, U_BOOL, U_STRING,
    U_LIGHT_GRP, U_CAM, U_ENT_LIGHTS, U_LIGHT_POWER,
    U_FX_REQUEST, U_FX_LOADED, U_FX_REMOVE, U_FX_USE, U_FX_AT, U_FX_ON, U_FX_STOP,
    U_VCLASS, U_CLOSEST, U_OWNED, U_SIREN, U_PHONE_ACTIVE, U_LAW, U_EXPLOSION,
    U_GRAB, U_VELOCITY, U_SPIN, U_WORLD_OFFSET, U_GRAVITY, U_VEH_GRAVITY, U_SHAKE, U_BOLT,
    U_DRIVER, U_DRIVER_SEAT, U_IS_HELI, U_IN_AIR,
    // Iteration 8, optional: a changed one turns its own path off (n->fxl_ok / n->vl_ok), not the PID.
    U_FX_LOOP, U_FX_EVOLVE, U_FX_KILL,
    U_VL_CREATE, U_VL_RELEASE, U_VL_COUNT, U_VL_PRESET, U_VL_TYPE, U_VL_POS, U_VL_DIR, U_VL_TAN,
    U_VL_RGB, U_VL_POWER, U_VL_RANGE, U_VL_INNER, U_VL_OUTER, U_VL_WIDTH, U_VL_LENGTH, U_VL_SHOW,
    // Iteration 9, optional: the game clock's hour (n->clock_ok; without it the day band).
    U_CLOCK,
    // Iteration 10, optional: the weather (n->wx_ok; without it the sky is left alone).
    U_WX_NEXT, U_WX_HELD, U_WX_FROZEN, U_WX_SET, U_WX_BACK,
    // Iteration 12, optional: the timecycle modifier slot (n->tc_ok; without it no fog).
    U_TC_GET, U_TC_SET, U_TC_STRENGTH, U_TC_OUT, U_TC_CLEAR,
    U_COUNT
} UfoId;
#define U_FXL_FIRST U_FX_LOOP
#define U_FXL_LAST U_FX_KILL
#define U_VL_FIRST U_VL_CREATE
#define U_VL_LAST U_VL_SHOW
#define U_WX_FIRST U_WX_NEXT
#define U_WX_LAST U_WX_BACK
#define U_TC_FIRST U_TC_GET
#define U_TC_LAST U_TC_CLEAR

enum {
    UFO_OP_NEARBY = 1,
    UFO_OP_SPAWN = 2,
    UFO_OP_READ_VM = 3,
    UFO_OP_CREATE_SCENE = 4,
    UFO_OP_BATCH = 5,
    UFO_OP_PHONE_LATCH = 7,
    UFO_OP_CHASE = 8,
    UFO_OP_VL_FLUSH = 9,
    UFO_OP_VL_MOVE = 10
};
// OP_VL_FLUSH ret[1]: 1 ran (ret[0] its bool), else why not. OP_VL_MOVE: the same, 1 once the
// carrier was moved and the task ran; else nothing written: 0x203 the carrier is not the one read
// (or dead), 0x205 a deferred entry or a live row count other than ours, 0x206 a live row the task
// would not rebuild (both bytes clear) or none with +80 == 1 (no re-registration would follow).
enum { VL_FLUSH_RAN=1, VL_FLUSH_NO_MANAGER=0x200, VL_FLUSH_PHOTO=0x202,
       VL_MOVE_CARRIER=0x203, VL_MOVE_ROWS=0x205, VL_MOVE_CLEAN=0x206 };

// OP_CHASE: up to UFO_CHASE_MAX 16-byte records at scratch+S_CHASE, run in order on the
// script thread in one round trip. Each copies len (1..256) bytes from base+add to
// scratch+dst, or stores the address itself (len 0). base: 0 (CHASE_ABS), the thread's VM
// context (CHASE_CTX), or the 8-byte value at scratch+from, which must be an aligned user
// address. len CHASE_EQ compares the value at scratch+from with add instead. The list stops
// at the first record that fails a check: ret[0] = records run, ret[1] = 1 if all ran.
#define UFO_CHASE_MAX 20
enum { CHASE_ABS=0xFFFF, CHASE_CTX=0xFFFE, CHASE_EQ=0xFFFF };
typedef struct { uint64_t add; uint16_t from, len, dst, pad; } UfoChase;
_Static_assert(sizeof(UfoChase)==16, "ufo_vmthunk.S .op_chase record layout");

// SET_ANIM_SCENE_ENTITY / SET_ANIM_SCENE_STRING (G0317D9F0 / G02D68040) return 1 only on
// failure. Success returns (scene+0x48 >> 25) & 2: bit 26 is the scene's re-prepare flag
// that HAS_ANIM_SCENE_LOADED tests at state 5 (G06B00D99). 0 and 2 both mean "accepted".
static inline bool scene_rc_ok(uint64_t rc) { return ((uint32_t)rc & ~2u)==0; }

// One OP_BATCH record list: up to UFO_BATCH_MAX verified handlers in one script-thread
// round trip. The records live in their own 8 KiB data allocation ("ufo.batch"); without
// it they fall back to the scratch page (UFO_BATCH_SCRATCH records).
#define UFO_BATCH_MAX 48
#define UFO_BATCH_SCRATCH 17
#define UFO_BATCH_ARGS 14
#define UFO_BATCH_BYTES 0x2000u
// chain: args[0] takes the previous record's ret[0] on the script thread (same frame),
// e.g. GET_SHAPE_TEST_RESULT on the handle START_..._LOS_PROBE has just returned.
typedef struct { UfoId id; int argc; uint64_t args[UFO_BATCH_ARGS]; int chain; } UfoCall;

typedef struct {
    uint32_t va;
    uint8_t in, out;
    const char *name;
    uint8_t code[16];
} UfoHandler;
extern const UfoHandler ufo_handlers[U_COUNT];
// The optional handlers' own hash: the movabs of the native hash inside the body, va+off
// (re-opus-8\verify8.txt). The managed-light create's 16-byte prologue recurs 177 times in .text,
// so the prologue alone does not name it.
typedef struct { UfoId id; uint16_t off; uint8_t code[10]; } UfoHashSite;
#define UFO_HASH_SITES (U_COUNT-U_FXL_FIRST)
extern const UfoHashSite ufo_hash_sites[UFO_HASH_SITES];
// The engine task UFO_VL_FLUSH runs (OP_VL_FLUSH): its first 16 bytes and, at +UFO_VL_FLUSH_SITE,
// `mov r13,[rip+disp]` naming UFO_VL_MGR.
extern const uint8_t ufo_vl_flush_code[16], ufo_vl_flush_site[7];
// OP_VL_MOVE (iteration 11): the task's carrier lookup and decode (+UFO_VL_CARRIER_AT), its refresh
// (+UFO_VL_REFRESH_AT), the decode's mask and scale.
extern const uint8_t ufo_vl_task_carrier[UFO_VL_CARRIER_LEN], ufo_vl_task_refresh[UFO_VL_REFRESH_LEN];
extern const uint8_t ufo_vl_qmask[16], ufo_vl_qscale[16];
// The timecycle slot's two runtime checks (iteration 12): U_TC_GET+UFO_TC_GET_SITE and
// U_TC_CLEAR+UFO_TC_CLEAR_AT.
extern const uint8_t ufo_tc_get_site[7], ufo_tc_clear_code[UFO_TC_CLEAR_LEN];

typedef struct {
    int pid;
    uint32_t sid, task_id, calls;
    uint32_t last_sid;   // the owner of the last pin, kept across sorties (n->sid is cleared)
    uint64_t scratch, ctl, thunk_va, task_desc;
    bool verified, rejected, cleanup, owner_lost, audio_timeout, pin_slow;
    // The optional handler groups verified (prologue and hash site): looped particle effects,
    // managed lights, the clock's hour, the weather; flush_ok: the managed lights' engine task
    // (UFO_VL_FLUSH); move_ok: its carrier blocks and encoding as OP_VL_MOVE expects (iteration 11);
    // tc_ok: the timecycle slot's natives and their two reads of UFO_TC_STATE (iteration 12).
    bool fxl_ok, vl_ok, clock_ok, wx_ok, flush_ok, move_ok, tc_ok;
    const atomic_bool *cancel;
    bool task_reported;
    const char *guard_role, *guard_step, *near_step;
    double next_guard_log, next_near_log;
    // Scan memo: while set, read-only queries are served from a per-scan cache and
    // misses are queued for one OP_BATCH round trip (ufo_memo_flush).
    bool memo, memo_missed;
    int memo_hold;
    uint32_t batches, busy_retries;
    uint64_t batch_va;   // OP_BATCH records: "ufo.batch", else scratch+S_BATCH
    int batch_cap;
    uint64_t clear_va;   // "ufo.clear": the flight's clearance probe results (0: none)
    // The phone controller found by the last full walk, for that thread's global block.
    uint64_t ph_pc, ph_gblk, ph_root;
    uint32_t ph_sid;
} UfoNative;

// Offsets in our 4 KiB data allocation. Native output pointers are game VAs.
enum {
    S_HIT=0x00, S_END=0x10, S_NORMAL=0x20, S_ENTITY=0x30,
    S_ARRAY=0x40, S_DELETE=0x50, S_SCENE7=0x60, S_PHONE=0x80,
    S_CREATE_SOUND=0xa0, S_PLAY=0xc0,
    S_VM_AUX=0x110, S_SCENE16=0x120, S_VM_HDR=0x140, S_VM_DATA=0x180, S_VM_COPY=0x380,
    S_CHASE=0x3C0, S_CHASE_OUT=0x500,
    S_BATCH=0x500, S_BATCH_REC=0xA0,
    S_WX=0xFA0   // _GET_WEATHER_PERSIST_AND_OVERRIDE's two u32 outputs: persisted, transition target
};
// Scene wrappers (24 B each, ufo_create_scene) live as long as their scene: Scene 16 has its own
// slot between the spawn's 16-byte aux record and the VM array header, never S_PHONE.
_Static_assert(S_SCENE7+24<=S_PHONE && S_PLAY+80<=S_VM_AUX, "scene 7 wrapper, sound blocks");
_Static_assert(S_VM_AUX+16<=S_SCENE16 && S_SCENE16+24<=S_VM_HDR, "scene 16 wrapper");
// The chase output shares the fallback batch records: both run on this worker, never at once.
_Static_assert(S_VM_COPY+56<=S_CHASE && S_CHASE+UFO_CHASE_MAX*16<=S_CHASE_OUT, "chase records");
_Static_assert(S_BATCH+UFO_BATCH_SCRATCH*S_BATCH_REC<=S_WX && S_WX+8<=4096, "fallback records, weather outputs");
_Static_assert(UFO_BATCH_MAX*S_BATCH_REC<=UFO_BATCH_BYTES, "batch records fit their allocation");

double ufo_now(void);
bool ufo_ready(UfoNative *n);
bool ufo_pin(UfoNative *n);
bool ufo_current(const UfoNative *n);
bool ufo_read(UfoNative *n, uint64_t addr, void *data, uint32_t size);
bool ufo_write(UfoNative *n, unsigned offset, const void *data, uint32_t size);
// One 4-byte-aligned write of at most 8 bytes into the game (a managed light's own source-light
// fields, ufo_core.c vl_settle), read back: true only if it holds.
bool ufo_poke(UfoNative *n, uint64_t addr, const void *data, uint32_t size);
bool ufo_invoke(UfoNative *n, UfoId id, void *out, const uint64_t *args, int count);
#define CALL(n,id,out,...) ufo_invoke(n,id,out,((const uint64_t[]){0, __VA_ARGS__})+1, \
    (int)(sizeof((uint64_t[]){0, __VA_ARGS__})/sizeof(uint64_t)-1))
bool ufo_vec(UfoNative *n, UfoId id, Guid g, Vec *v);
bool ufo_last_caller(UfoNative *n, uint32_t who[2]);
int ufo_nearby(UfoNative *n, Guid player, Guid vehicles[UFO_LIMIT]);
int ufo_nearby_peds(UfoNative *n, Guid player, Guid peds[UFO_LIMIT]);
bool ufo_resolve_task(UfoNative *n);
bool ufo_spawn(UfoNative *n, Vec at, uint64_t *task);
int ufo_result(UfoNative *n, uint64_t task, Guid *result);
bool ufo_create_scene(UfoNative *n, uint32_t scene_key, unsigned scratch_off, uint64_t *out_handle);
bool ufo_batch(UfoNative *n, const UfoCall *calls, int count, uint64_t ret[][3]);
// The managed lights' engine task, once, on the script thread (OP_VL_FLUSH): VL_FLUSH_RAN, another
// OP_VL_FLUSH status (no manager, photo mode), 0 if not verified (n->flush_ok) or -1 if the round
// trip failed.
int ufo_vl_flush(UfoNative *n);
// The carrier moved, then the task, in one script-thread call (OP_VL_MOVE): carrier the handle read
// from H+48, live the rows not deleted (all ours), at the 16 bytes for its +70. VL_FLUSH_RAN once
// moved, another status (nothing written), 0 if not verified (n->move_ok) or -1 if the round trip
// failed.
int ufo_vl_move(UfoNative *n, uint32_t carrier, uint32_t live, const uint8_t at[16]);
// The clearance probes' result area: UFO_CLEAR_PROBES blocks of 0x40 bytes (hit32 at +0, the
// hit point at +0x10, the normal at +0x20, the entity at +0x30: GET_SHAPE_TEST_RESULT).
#define UFO_CLEAR_PROBES 5
#define UFO_CLEAR_BYTES (UFO_CLEAR_PROBES*0x40u)
bool ufo_clear_reset(UfoNative *n);
int ufo_batch_cap(const UfoNative *n);
#define UCALL(which,...) ((UfoCall){.id=(which),.argc=(int)(sizeof((uint64_t[]){0,##__VA_ARGS__})/sizeof(uint64_t)-1),.args={__VA_ARGS__}})
// The story thread's phone controller (docs/NATIVES_VERIFIED.md "手机收起（第三轮）"): Shared
// Global_5540 (services) -> +0xB8 controller -> +0x60 hand-prop controller -> +0x48 state
// machine, each type-checked. why: the first step that failed, NULL once resolved.
typedef struct {
    uint64_t ctx, root, gblk, svc, pc, eb, sm, pc_desc, sm_desc;
    uint32_t root_hash, sid, base, count;
    int step;            // the chase record that stopped (-1: the round trip failed)
    bool cached;         // the controller came from the previous walk of this thread
    uint8_t state, latch, locked, closing, open_req, suspended, alt, wanted;
    int32_t enabled, mode, period;
    const char *why;
} UfoPhone;
bool ufo_phone_probe(UfoNative *n, UfoPhone *p);
int ufo_phone_latch(UfoNative *n, const UfoPhone *p);     // OP_PHONE_LATCH ret[1]: 2 = set
bool ufo_phone_unlatch(UfoNative *n, const UfoPhone *p);  // clears an unconsumed latch
void ufo_memo_begin(UfoNative *n);
int ufo_memo_flush(UfoNative *n);
void ufo_memo_end(UfoNative *n);
