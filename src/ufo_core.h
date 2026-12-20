// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ufo_natives.h"
#include "ufo_beam.h"

// scene7: play the story fly-in (Scene 7) before the procedural approach (pref "scene7",
// default 0). rounds: 4 or 8 volleys per sortie, each striking up to UFO_VOLLEY targets at
// once, or 0 (清完再走, the default): volleys until the radius has stayed clear for
// UFO_CLEAR_AFTER s after the last strike, at most UFO_CLEAR_CEILING s.
// autocall: opening the app while idle calls the saucer (pref "auto_call", default 0).
// effect (特效模式, pref "effect_mode", default 0): 0 随机 (a random style per wave), 1 激光天雷,
// 2 反重力, 3 双满贯 and 4 剧情光束 force one style (ufo_core.c STYLE_*), so each can be judged.
typedef struct { int live, radius, rounds, toasts, scene7, autocall, effect; } UfoPrefs;
#define UFO_EFFECTS 5
#define UFO_VOLLEY 16
#define UFO_QUEUE 20
#define UFO_CLEAR_AFTER 10.0
#define UFO_CLEAR_CEILING 300.0
// Targets already struck this sortie, a ring: an entry is overwritten only after 64 later
// strikes, long after its wreck stopped qualifying (dead, undriveable).
#define UFO_STRUCK_MAX 64
// One cached target: score 6/5 occupied vehicle (fighting/cop crew), 4 abandoned emergency
// vehicle while wanted, 2/1 ped on foot (fighting/wanted cop).
// lift_z: the position's z when a lift started (lifted: gravity switched off by this volley).
// airborne: a helicopter (class 15) or a vehicle in the air: judged by horizontal range, never
// lifted.
// crew: a ped seen riding this vehicle in the nearby ped list (checked with its occupants).
typedef struct { Guid id, crew; Vec pos; float d2; int score; bool ped, lifted, airborne; float lift_z; } UfoTarget;
// The protected set of one check: player, partner, their current, last and personal vehicles.
typedef struct {
    Guid ids[9], partner;
    Vec pos[9];
    int count, wanted;
    uint32_t first_call;
} Guard;
typedef struct {
    int can_call, active, progress;
    char env[96], phase[128], radar[128], detail[128];
} UfoView;
typedef enum {
    UFO_ENV_WAIT, UFO_ENV_INDOORS, UFO_ENV_ROOF_BLOCKED, UFO_ENV_DEAD,
    UFO_ENV_UNKNOWN, UFO_ENV_TASK, UFO_ENV_OPEN
} UfoEnv;
typedef enum {
    IDLE, REQUEST, SPAWNING, APPROACH, SEEK, CHARGE, DEPART, COOLDOWN
} UfoPhase;
// CMD_AUTO: the app was opened with auto call on; it calls only from IDLE, never shows an
// error for a cooldown or a sortie in progress.
enum { CMD_CALL=1, CMD_ABORT=2, CMD_SCAN=4, CMD_RESET=8, CMD_STOP=16, CMD_AUTO=32 };
typedef struct Ufo Ufo;
struct Ufo {
    UfoNative n;
    // Called from the worker thread once the call button state is known, before the
    // idle radar scan (app.c copies the view out).
    void (*publish)(Ufo *u);
    const atomic_bool *disarmed;
    const atomic_bool *call_pending;
    UfoView view;
    UfoEnv env;
    UfoPrefs cfg;
    UfoPhase phase;
    double since, next_scan, next_guard, started, until, motion, scene_start;
    double next_type, next_scan_log, scan_seconds;
    double next_roof, next_env_log, next_memo_log, next_seek, arrived, last_strike, queue_t;
    UfoTarget queue[UFO_QUEUE];
    // The volley being charged: up to UFO_VOLLEY targets, locked by one full check (lock_g
    // is its guard set), then struck together VOLLEY_CHARGE s later.
    UfoTarget volley[UFO_VOLLEY];
    int queued, env_fails, volley_n, volleys, misses;
    int style, last_style, bolt_k;   // this wave's strike style (random per wave)
    double locked;                   // when the volley was locked (0: not yet)
    Guard lock_g;
    uint32_t rng;
    // Left by a volley until its strike or cleanup, retried by the reaper when that fails:
    // vehicles whose gravity is off, the volley's managed lights (vl_*), its looped effects (fx_loop).
    Guid floating[UFO_VOLLEY];
    int floating_n;
    // The volumetric laser (ufo_core.c vl_*): the managed-light rows this volley created in the
    // manager vl_mgr, by index (-1 none: 0 is a valid index), kind (1 spot, 2 capsule) and the
    // position written to each (its ownership check before a hide and release); vl_spots: the
    // spots configured, the volley's active beam count (laser sounds, hull hold). vl_vol: the
    // source light took the volumetric patch; bit k of vl_set: row k fully configured. vl_t: the
    // setters went out; vl_done: the patch was tried. vl_logged: the manager logged this sortie,
    // vl_why: the last skip reason logged.
    #define UFO_VLIGHTS (BEAM_MAX+1)
    uint64_t vl_mgr;
    int32_t vl_idx[UFO_VLIGHTS];
    uint8_t vl_kind[UFO_VLIGHTS];
    bool vl_vol[UFO_VLIGHTS];
    Vec vl_pos[UFO_VLIGHTS];
    int vl_n, vl_set, vl_spots, vl_dirty_ok, vl_svol, vl_tries;
    bool vl_done, vl_logged;
    const char *vl_why;
    double vl_t;
    // Iteration 9: the engine task run after the setters (vl_flush: its OP_VL_FLUSH status, 0 none
    // yet, -1 failed); the clock's hour (0..23, 12 without the clock) and its exposure band
    // (ufo_core.c bands), read with the hull glow; vl_band: the band this volley's rows were set in.
    int vl_flush, hour, band, vl_band;
    bool vl_flush_due;   // a release whose flush did not run (vl_dark asks again)
    // Iteration 11 (ufo_core.c vl_lock_flush): the lock moved the managed lights' carrier to the
    // player (vl_moved), the carrier's distance from the player after the task (-1: unknown).
    int vl_moved;
    float vl_carrier_d;
    bool glow_logged, bolt_held;
    bool hour_known;     // the hour came from the clock: only then is the sky touched (wx_arrive)
    // The primary beam (the capsule's and the emitter arc's): from, direction, length.
    Vec beam_a, beam_d;
    float beam_dist;
    bool beam_ok;
    // Looped particle effects (handles > 0, 0 none): the belly vortex, the emitter arc; fx_pulsed:
    // the vortex's merge pulse sent this volley.
    int32_t fx_loop[2];
    bool fx_pulsed;
    // The hull's 8 red laser lamps in world space (bit j of emit_ok: emit[j] read this charge) and
    // the vortex point under its belly (belly_ok: read with them).
    Vec emit[8], belly;
    int emit_ok;
    bool belly_ok;
    // A sortie whose owner stopped answering (a paused game) waits here for it. hold_gone: probe
    // rounds in a row where another script answered and the owner, asked again, did not.
    double held, next_hold;
    int hold_tries, hold_gone;
    // Scene 16 (剧情光束) on this volley's primary vehicle (s16_target): its stage (ufo_core.c
    // S16_*), stage and b_fire times, the last logged state bits; vseen: its vehicle beam
    // section was entered. s16_load: when Load went out (load_ms), s16_t0: the lock (lock_ms).
    uint64_t scene16;
    int s16, s16_bits;
    Guid s16_target;
    double s16_since, s16_fire, s16_t0, s16_load;
    bool s16_vseen;
    // next_heli_log: helicopter candidates logged.
    double next_heli_log;
    // laser_sfx: this volley's laser charge sound played (ufo_core.c laser_charge).
    bool laser_sfx;
    // The flight's clearance (ufo_core.c clearance): the floor clear_z (world z, valid once
    // clear_ok), when the last probe ran and the next is due, the cruise distance ahead (pulled
    // in until pull_until while a tower stands at the forward goal), the last logged state.
    bool clear_ok, clear_tall;
    float clear_z, ahead, clear_logged;
    double clear_t, next_clear, pull_until, clear_log_t;
    // A ship that could not be deleted at the end of its sortie: taken over and deleted
    // again every 2 s (ufo_step) until DOES_ENTITY_EXIST says it is gone.
    Guid stranded;
    double next_reap;
    int reap_tries, reap_fails;
    // Idle checks in a row that the game did not answer (paused): then every 10 s.
    int stalls;
    bool ship_seen, phone_closed, phone_latched;
    uint64_t phone_pc;          // the controller whose close latch was set (followed for 2 s)
    double phone_set, phone_next;
    bool relocated;
    float yaw;
    // struck: live strikes this sortie (a ring, struck_n written so far); drills record nothing.
    Guid player, ship, struck[UFO_STRUCK_MAX];
    int struck_n;
    Vec anchor, pos, start_pos;
    // Procedural flight: commanded position and velocity, smoothed toward a goal in
    // front of the gameplay camera (view = unit camera -> player direction).
    Vec fly, fly_v, ppos, rot;
    double fly_t, fly_epoch, next_glow, next_fx, fx_since, next_stats_log;
    double spin_t;      // the hull's spin clock: it stops while a locked volley fires
    float view_x, view_y;
    bool ppos_ok, fx_requested, fx_logged;
    int fx_ready;        // bit i: particle asset i (ufo_core.c fx_assets) resident

    uint64_t task, scene7;
    // sounds: the handles we hold a reference on (-1 none). One whose stop is unconfirmed stays
    // here past the sortie for the reaper (a stop request is the only thing that silences it:
    // releasing the id never does), and so does the bank until no sound is held.
    int hits, attempts, bank, sounds[3], threats, wanted;
    int sound_warned;    // bit i: slot i's failed stop logged
    bool requested, streamed, running, bank_ready, hum, blocked;
    // The daytime sky (iteration 10, ufo_core.c wx_arrive): wx WX_OFF, WX_ON (our overcast asked
    // for and held) or WX_BACK (the return to the forecast asked for, its end not yet seen). It
    // outlives the sortie for the reaper. wx_type: the type the game took (its hash, read back);
    // wx_saved: the forecast's next type when the first of back-to-back sorties set it (never one of
    // ours); wx_at: the return asked for, wx_tries: returns asked; wx_due: the arrival's attempt did
    // not get through (asked again at wx_next); wx_left: the sky was someone else's (logged once).
    int wx, wx_tries;
    uint32_t wx_type, wx_saved;
    double wx_at, wx_next;
    bool wx_due, wx_left;
    // The daytime dark low-pressure atmosphere & mist (iteration 12, ufo_core.c tc_arrive): tc
    // TC_OFF, TC_ON (W_MOD_atmos_midLowPressure in the timecycle slot at UFO_TC_FOG_STRENGTH) or
    // TC_BACK (fade-out asked for; the engine leaves strength at ours, restored once the slot is
    // free). It outlives the sortie for the reaper. tc_idx: verified modifier index (-1 until read
    // back); tc_saved: strength found in a free slot; tc_at: fade-out timestamp; tc_left: busy log.
    int tc, tc_idx;
    float tc_saved;
    double tc_at;
    bool tc_left;
};
UfoPrefs ufo_prefs(UfoPrefs prefs);
void ufo_init(Ufo *u, const atomic_bool *cancel);
void ufo_step(Ufo *u, UfoPrefs prefs, int commands, bool shown);

