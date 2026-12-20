// SPDX-License-Identifier: GPL-3.0-only
#include "ufo_core.h"
#include <math.h>
#include <stdio.h>
#include <time.h>

#define SCAN_INTERVAL 2.5
#define SCAN_PASSES 16
#define SCENE7_SHOW 20.0   // scene 7 played this long: its end is the story departure
#define FLY_TAU 0.45f      // s, goal smoothing
#define FLY_SPEED 32.0f    // m/s, procedural flight cap
#define CRUISE_AHEAD 28.0f   // m in front of the gameplay camera
// m above the player: clears highway billboards, streetlights, palms and 5-8 storey roofs (PID
// 178 iteration 6: at 30 m the hull went through a billboard and into apartment balconies).
#define CRUISE_HEIGHT 44.0f
#define SPAWN_HEIGHT 46.0f   // m above the player where the ship is created
// The flight's clearance (clearance): every CLEAR_PERIOD s a static-geometry ray straight down
// from CLEAR_TOP to CLEAR_BOTTOM above the player at the forward goal and at 4 hull-edge points
// CLEAR_EDGE m around where the hull is headed (the hull's radius is about 12.5 m). The floor
// stays CLEAR_MARGIN m above the highest hit (up at once, down CLEAR_DECAY m/s), within
// CRUISE_HEIGHT..CLEAR_CEIL above the player. A forward hit higher than CLEAR_TALL is a tower:
// the goal comes in to PULL_AHEAD (PULL_RATE m/s) over the open street above the player and
// stays there PULL_HOLD s after the last such hit.
#define CLEAR_PERIOD 0.45
#define CLEAR_TOP 135.0f
#define CLEAR_BOTTOM 2.0f
#define CLEAR_EDGE 13.0f
#define CLEAR_MARGIN 15.0f
#define CLEAR_DECAY 4.0f
#define CLEAR_CEIL 105.0f
#define CLEAR_TALL 65.0f
#define PULL_AHEAD 6.0f
#define PULL_RATE 12.0f
#define PULL_HOLD 2.5
#define QUEUE_AGE 6.0        // s a cached target queue stays valid
#define ESCORT_ARRIVAL 17.0  // s of escort after arrival when nothing is found
#define ESCORT_AFTER 8.0     // s of escort after the last strike
#define SEEK_RESCAN 0.6      // s between sortie rescans while nothing is in range
#define VOLLEY_CHARGE 0.15       // s from the lock (beams on) to the strike (non-lifting)
#define VOLLEY_CHARGE_LIFT 0.35  // s for lifting styles (horizontal speed cancelled on lock)
#define VOLLEY_GAP 0.15          // s between one strike and the next lock
#define CLEAR_MISSES 6       // 清完再走: consecutive volleys cancelled by the final check
#define ROOF_PERIOD 2.0      // s between roof probes during a sortie
// Anti-gravity lift (re-opus-5\physics\REPORT.md): SET_ENTITY_VELOCITY replaces the velocity,
// so a lifted car stops closing on the player. 12 m/s up at the lock, then each hover tick
// steers toward LIFT_HEIGHT above the lock position, drifting LIFT_OUT m/s away from the
// player (never toward), spinning LIFT_SPIN rad/s. Gravity is off from the lock to the strike.
#define LIFT_VZ 12.0f
#define LIFT_HEIGHT 4.5f
#define LIFT_OUT 1.5f
#define LIFT_SPIN 1.4f
#define PED_LIFT_VZ 2.5f     // peds of a lifting style: pulled up gently each tick
#define BELLY_DROP 2.0f      // m from the hull origin down to its belly (beam fallback origin)
// The laser (iteration 8, vl_*): per beamed target (BEAM_MAX at most, in priority order) one
// script-managed spot light from its own hull lamp (ufo_beam.h beam_plan) to where the target
// will be: its centre, raised LIFT_AIM (vehicles) / PED_AIM (peds) in a lifting style, so the
// target rises into the beam's end over the charge; on the primary target a capsule light along
// the whole beam, its hot core. The engine draws them every frame (no binary hook: the managed
// rows feed its own light pipeline), each source light patched volumetric (vl_settle). The
// story laser's red (its Scene 16 lights: 255/15/0), cones wider than its 1 deg hairline; the
// lights' own intensities (no preset multiplier: VL_NO_PRESET).
#define LIFT_AIM 3.0f
#define PED_AIM 0.4f
#define DEG(x) ((x)*0.017453292f)
#define VL_SETTLE_MAX 0.12        // s for the engine task (G06785190) to rebuild the dirty rows
static const Vec vl_spot_rgb={1.0f,0.06f,0.0f,0}, vl_core_rgb={1.0f,0.32f,0.12f,0};
// Exposure bands (iteration 9): the same light reads dazzling at night and washes out under the
// day's auto exposure (PID 178 19:55 videos v0 night / v1-v3 day), so every intensity follows the
// game clock's hour (U_CLOCK, read with the hull glow; 12 without it): night 21-4, twilight 5-6
// and 18-20, day 7-17. Hull: SET_ENTITY_LIGHTS_INTENSITY (G06B86F00) writes each light's private
// copy's S+2C as given, no clamp, nothing else (not its volIntensity +C8, not its hours +9C): the
// cruise and charge levels are the whole hull change. Beams: each row's intensity, cone and
// capsule (setters), and the volumetric patch (vl_settle; S+C8 goes to half precision on the GPU
// path: every value < 65504). Cones in degrees. Iteration 10: in daylight the sky also goes overcast
// while the saucer is out (wx_arrive); under it the day band is a little stronger again (PID 178
// 20:52, hour 13: still washed out under a clear noon sky). The hull's volumetric fields stay as
// the model has them: they live in the entity's private light copies, which only
// SET_ENTITY_LIGHTS_INTENSITY reaches (S+2C); finding them otherwise means walking the entity's
// light extension, unverified, with the shared prototypes one mistake away.
typedef struct {
    const char *name;
    float cruise, charge;                                   // hull, cruising / charging
    float spot_power, spot_vol, spot_size, spot_inner, spot_outer;
    float core_power, core_vol, core_size, core_radius, core_width;
} Band;
enum { BAND_NIGHT, BAND_TWILIGHT, BAND_DAY };
static const Band bands[3]={
    {"night",     140000.0f, 280000.0f,  150000.0f, 1800.0f,1.8f,0.6f,2.4f,  60000.0f, 2500.0f,1.4f,1.3f,0.08f},
    {"twilight",  900000.0f,2000000.0f,  550000.0f, 6500.0f,1.8f,0.6f,2.4f, 240000.0f, 9000.0f,1.4f,1.3f,0.08f},
    {"day",      4500000.0f,10000000.0f,2000000.0f,24000.0f,2.2f,0.7f,2.6f, 900000.0f,34000.0f,1.6f,1.4f,0.10f},
};
#define DEFAULT_HOUR 12
static int band_of(int hour) {
    return hour>=21 || hour<=4 ? BAND_NIGHT : hour>=7 && hour<=17 ? BAND_DAY : BAND_TWILIGHT;
}
// The charge-up vortex (anm_puzz_substn_portal_lightning, looped) VORTEX_DROP under the hull
// origin (1.2 m under the belly, clear of the hull from 45-55 m below), its ring turned flat
// (+pi/2 about X); its "merge" pulse MERGE_LEAD s before the strike, when the primary lamp
// discharges (lightning_arc, looped) until the strike stops both.
#define VORTEX_DROP (BELLY_DROP+1.2f)
#define VORTEX_SCALE 1.8f
#define ARC_SCALE 0.6f
#define MERGE_LEAD 0.08
enum { LOOP_VORTEX, LOOP_ARC, LOOPS };
#define HOLD_MAX 600.0       // s a sortie waits for its paused owner
#define STALL_BACKOFF 10.0   // s between retries once the game stopped answering 3 times
// Cam-shake metadata names (u32 joaat; SHAKE_GAMEPLAY_CAM ignores an unknown one). Both are
// named by the PS5 explosion table itself (re-codex-beam cam/shakes.tsv): grenade 0/100/1250
// ms, gameplay (the vehicle explosions' own, at 0.6) 0/300/1550 ms. Neither holds forever.
#define SHAKE_LOCK 0xFC4ADDB2u    // GRENADE_EXPLOSION_SHAKE
#define SHAKE_STRIKE 0x2DD2BA79u  // GAMEPLAY_EXPLOSION_SHAKE
// Scene 16 (剧情光束): the story's own laser on one vehicle (re-codex-beam\REPORT.md 1-2,
// re-codex-iter6\REPORT.md 1). Scene 142F661F, ship role E5F6D891, vehicle role AE8A1BF4,
// s_target 71522EEC = vehicle DD245B9C (never the player branch 47F2E448), b_fire 4429867D, the
// preheat section CEBEB4C4 and the vehicle beam section 7DEF5749.
#define S16_SCENE   0x142F661Fu
#define S16_SHIP    0xE5F6D891u
#define S16_CAR     0xAE8A1BF4u
#define S16_TARGET  0x71522EECu
#define S16_VEHICLE 0xDD245B9Cu
#define S16_FIRE    0x4429867Du
#define S16_PREHEAT 0xCEBEB4C4u
#define S16_BEAM    0x7DEF5749u
#define S16_LOAD_MAX 1.2   // s from Load to HAS_ANIM_SCENE_LOADED
#define S16_RUN_MAX 0.7    // s from Start (or a re-prepare) to IS_RUNNING (and loaded again)
#define S16_FIRE_MAX 0.75  // s after b_fire without the vehicle beam section: strike anyway
#define S16_BEAM_HOLD 0.20 // s after managed beams fire on live positions during Scene 16
#define S16_BEAM_MAX 1.6   // s after b_fire at most, whatever the sections do
enum { S16_OFF, S16_LOADING, S16_STARTING, S16_REPREP, S16_FIRED };
static const char *const s16_names[]={"off","loading","starting","reprepare","fired"};
// Airborne targets (helicopters, class 15, or vehicles in the air): in range by horizontal
// distance with at most AIR_DZ of height either way. A nearby vehicle more than AIR_HINT above
// the player is checked before the ground ones (the scan stops early after 2 s).
#define AIR_DZ 120.0f
#define AIR_HINT 8.0f
#define HELI_LOG 5.0         // s between helicopter candidate logs in a sortie
#define HELI_MAX 8
#define DRILL_WAVES 4        // a drill (live off) in 清完再走 ends after this many waves
#define TASK_POLLS 300
#define TASK_POLL_MS 10
#define TASK_TIMEOUT (TASK_POLLS * TASK_POLL_MS / 1000.0)

#define TEXT(field,...) snprintf(u->view.field,sizeof u->view.field,__VA_ARGS__)
#define NC(id,out,...) CALL(&u->n,id,out,##__VA_ARGS__)

static float distance2(Vec a, Vec b) {
    float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return x*x+y*y+z*z;
}

UfoPrefs ufo_prefs(UfoPrefs p) {
    if (p.radius!=60 && p.radius!=80 && p.radius!=100) p.radius=80;
    if (p.rounds!=0 && p.rounds!=4 && p.rounds!=8) p.rounds=0;
    p.live=p.live==1;
    p.toasts=p.toasts==1;
    p.scene7=p.scene7==1;
    p.autocall=p.autocall!=0;
    if (p.effect<0 || p.effect>=UFO_EFFECTS) p.effect=0;
    return p;
}

static const char *waiting(void) {
    return phone_game_supported()==1 ? "等待游戏脚本就绪" : "等待 GTA VI 1.2.1";
}

void ufo_init(Ufo *u, const atomic_bool *cancel) {
    *u=(Ufo){.n.cancel=cancel,.bank=-1,.sounds={-1,-1,-1},.threats=-1,.vl_idx={-1,-1,-1,-1,-1,-1,-1,-1,-1},
             .hour=DEFAULT_HOUR,.band=BAND_DAY,.vl_band=BAND_DAY,.tc_idx=-1};
    _Static_assert(UFO_VLIGHTS==9 && BEAM_MAX<=UFO_VOLLEY, "vl_idx initialiser: every row untracked");
    TEXT(env,"%s",waiting());
    TEXT(phase,"待命中 · 仅限室外露天呼叫");
    TEXT(radar,"等待扫描");
    TEXT(detail,"保护主角、同伴、个人车和任务目标");
}

// The clock's hour (U_CLOCK's i32, anything outside 0..23 or no reading: DEFAULT_HOUR) and its band.
static void set_hour(Ufo *u, bool ok, uint64_t r) {
    int32_t h=(int32_t)r;
    u->hour_known=ok && h>=0 && h<=23;
    u->hour=u->hour_known ? h : DEFAULT_HOUR;
    u->band=band_of(u->hour);
}

static bool is(Ufo *u, UfoId id, Guid g, bool want) {
    uint64_t b;
    return NC(id,&b,G(g)) && (uint32_t)b==(unsigned)want;
}

static bool hover(Ufo *u);

static int adopt_ship(Ufo *u);
static void put_phone_away(Ufo *u);

static bool flying(const Ufo *u) {
    return u->view.active && present(u->ship) && !u->scene7 &&
           (u->phase==APPROACH || u->phase==SEEK || u->phase==CHARGE || u->phase==DEPART);
}

static bool finite_vec(Vec v) {
    return fabsf(v.x)<100000 && fabsf(v.y)<100000 && fabsf(v.z)<100000;
}

static Vec vec_of(const uint64_t r[3]) {
    Vec v;
    memcpy(&v,r,sizeof v);
    v.pad=0;
    return v;
}

static void env_log(Ufo *u, const char *fmt, int a, int b) {
    double now=ufo_now();
    if (now<u->next_env_log) return;
    u->next_env_log=now+10;
    char text[96];
    snprintf(text,sizeof text,fmt,a,b);
    phone_log("UFO: env %s",text);
}

// The player gate in one batch: PLAYER_PED_ID, then the player's existence, death,
// interior and position (and the saucer's existence once spawned). Only
// GET_INTERIOR_FROM_ENTITY decides "indoors": IS_VALID_INTERIOR tests the same index > 0
// (G06BD779B-77A1), so a zero interior is never a valid one.
static UfoEnv player_gate(Ufo *u, bool lock_player) {
    Guid p=u->player;
    for (int attempt=0;attempt<2;attempt++) {
        if (!present(p) && (!NC(U_PLAYER,&p) || !present(p))) {
            env_log(u,"fail step=player lock=%d attempt=%d",lock_player,attempt);
            return UFO_ENV_UNKNOWN;
        }
        UfoCall calls[6]={
            UCALL(U_PLAYER),
            UCALL(U_EXISTS,G(p)),
            UCALL(U_DEAD,G(p)),
            UCALL(U_INTERIOR,G(p)),
            UCALL(U_POS,G(p),0),
        };
        int count=5;
        if (present(u->ship)) calls[count++]=UCALL(U_EXISTS,G(u->ship));
        uint64_t r[6][3];
        if (!ufo_batch(&u->n,calls,count,r)) {
            env_log(u,"fail step=batch lock=%d n=%d",lock_player,count);
            return UFO_ENV_UNKNOWN;
        }
        Guid now;
        memcpy(&now,r[0],sizeof now);
        if (!present(now) || (lock_player && !same(now,u->player))) {
            env_log(u,"fail step=player lock=%d changed=%d",lock_player,present(now));
            return UFO_ENV_UNKNOWN;
        }
        if (!same(now,p)) { p=now; continue; } // a character switch: sample the new player
        if ((uint32_t)r[1][0]!=1) {
            env_log(u,"fail step=exists lock=%d value=%d",lock_player,(int)r[1][0]);
            return UFO_ENV_UNKNOWN;
        }
        if ((uint32_t)r[2][0]) return UFO_ENV_DEAD;
        u->player=p;
        if ((int32_t)r[3][0]) return UFO_ENV_INDOORS;
        Vec pos=vec_of(r[4]);
        if (!finite_vec(pos)) {
            env_log(u,"fail step=pos lock=%d n=%d",lock_player,count);
            return UFO_ENV_UNKNOWN;
        }
        u->pos=pos;
        u->ship_seen=count<6 || (uint32_t)r[5][0]==1;
        return UFO_ENV_OPEN;
    }
    return UFO_ENV_UNKNOWN;
}

// The roof test: START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE with GET_SHAPE_TEST_RESULT
// chained to the returned handle in the same batch, i.e. the same script frame.
// 1: roof confirmed (hit 1), 0: open sky (hit 0), -1: no answer.
static int roof(Ufo *u) {
    // Once airborne the private prop itself may be directly over the ray.
    Vec from=u->pos,to=u->pos;
    from.z+=1.5f;
    to.z+=60;
    Guid ignore=present(u->ship) ? u->ship : u->player;
    uint64_t s=u->n.scratch;
    int32_t status=-1;
    uint32_t hit=UINT32_MAX;
    for (int attempt=0;attempt<2;attempt++) {
        uint32_t buf[16]={UINT32_MAX};
        // Flags=1 tests static map/building geometry (real roofs, garages, tunnels)
        // without false-blocking on streetlamps, overhead power lines, or palm foliage.
        UfoCall calls[2]={
            UCALL(U_PROBE,V(from),V(to),1,G(ignore),4),
            UCALL(U_RESULT,0,s+S_HIT,s+S_END,s+S_NORMAL,s+S_ENTITY,0),
        };
        calls[1].chain=1;
        uint64_t r[2][3];
        if (!ufo_write(&u->n,S_HIT,buf,sizeof buf) || !ufo_batch(&u->n,calls,2,r) || !(uint32_t)r[0][0])
            return -1;
        uint64_t handle=r[0][0];
        status=(int32_t)r[1][0];
        for (int i=0;i<8 && status==1;i++) {
            // Still running: poll the same handle and keep the saucer moving.
            if (flying(u)) hover(u);
            else {
                struct timespec delay={0,15000000L};
                nanosleep(&delay,NULL);
            }
            uint64_t st;
            if (!NC(U_RESULT,&st,handle,s+S_HIT,s+S_END,s+S_NORMAL,s+S_ENTITY,0)) return -1;
            status=(int32_t)st;
        }
        if (status==2 && ufo_read(&u->n,s+S_HIT,buf,4)) {
            hit=buf[0];
            if (hit==0) return 0;
            if (hit==1) return 1;
        }
        if (status!=0) break; // 0: the handle is gone; one fresh probe
    }
    env_log(u,"roof probe status=%d hit=%d, interior gate only",status,(int)hit);
    return -1;
}

// Indoors and death come from the player gate. A roof blocks only when the probe confirms
// it (hit 1); a probe without an answer leaves the interior test as the outdoor gate.
static UfoEnv environment(Ufo *u, bool lock_player, bool with_roof) {
    UfoEnv env=player_gate(u,lock_player);
    if (env!=UFO_ENV_OPEN || !with_roof) return env;
    int r=roof(u);
    u->next_roof=ufo_now()+ROOF_PERIOD;
    return r==1 ? UFO_ENV_ROOF_BLOCKED : UFO_ENV_OPEN;
}

static const char *reason(Ufo *u) {
    if (u->n.rejected) return "游戏版本校验失败";
    switch (u->env) {
    case UFO_ENV_OPEN: return "露天室外 · 就绪";
    case UFO_ENV_INDOORS: return "室内受限 · 仅限室外";
    case UFO_ENV_ROOF_BLOCKED: return "头顶遮挡 · 请移至室外";
    case UFO_ENV_DEAD: return "主角失去行动能力";
    case UFO_ENV_TASK: return "飞碟任务类型未就绪";
    case UFO_ENV_UNKNOWN: return "无法确认安全 · 请重试";
    default: return waiting();
    }
}

static bool protected_id(const Guard *g, Guid x) {
    for (int i=0;i<g->count;i++) if (same(g->ids[i],x)) return true;
    return false;
}

static bool guard_error(Ufo *u, const Guard *g, const char *role, const char *step,
                        Guid id, int value) {
    UfoNative *n=&u->n;
    if (n->memo && n->memo_missed) return false; // queued for the next batch, not an error
    double now=ufo_now();
    if (!n->guard_step || strcmp(n->guard_step,step) || strcmp(n->guard_role,role) ||
        now>=n->next_guard_log) {
        n->guard_role=role;
        n->guard_step=step;
        n->next_guard_log=now+10;
        phone_log("UFO: guards sid=%u call=%u step=%s.%s guid=%llx/%llx value=%d protected=%d",
                  n->sid,n->calls-g->first_call,role,step,
                  (unsigned long long)id.lo,(unsigned long long)id.hi,value,g->count);
    }
    return false;
}

static bool protect(Ufo *u, Guard *g, Guid x, bool vehicle, const char *role) {
    if (!present(x)) return vehicle || guard_error(u,g,role,"missing",x,0);
    if (protected_id(g,x)) return true;
    uint64_t exists;
    if (!NC(U_EXISTS,&exists,G(x))) return guard_error(u,g,role,"EXISTS.call",x,-1);
    if (!(uint32_t)exists && vehicle) return true; // streamed-out vehicle
    if ((uint32_t)exists!=1) return guard_error(u,g,role,"EXISTS.result",x,(int32_t)exists);
    if (g->count>=9) return guard_error(u,g,role,"capacity",x,g->count);
    if (!ufo_vec(&u->n,U_POS,x,&g->pos[g->count])) return guard_error(u,g,role,"POS",x,-1);
    g->ids[g->count++]=x;
    return true;
}

static bool personal(Ufo *u, Guard *g, Guid p, bool partner) {
    Guid vehicle, owner;
    const char *role=partner ? "partner" : "player";
    if (!NC(U_RIDING,&vehicle,G(p),0)) return guard_error(u,g,role,"RIDING",p,-1);
    if (!protect(u,g,vehicle,true,partner ? "partner.current" : "player.current")) return false;
    if (!NC(U_PERSIST,&owner,G(p))) return guard_error(u,g,role,"PERSIST",p,-1);
    if (!present(owner)) return true;
    if (!NC(U_PERSONAL,&vehicle,G(owner))) return guard_error(u,g,role,"PERSONAL",owner,-1);
    return protect(u,g,vehicle,true,partner ? "partner.personal" : "player.personal");
}

static bool guards(Ufo *u, Guard *g) {
    Guid last;
    uint64_t stars;
    *g=(Guard){.first_call=u->n.calls};
    if (!protect(u,g,u->player,false,"player") || !personal(u,g,u->player,false)) return false;
    if (!NC(U_LAST,&last)) return guard_error(u,g,"player","LAST",u->player,-1);
    if (!protect(u,g,last,true,"player.last")) return false;
    if (!NC(U_PREV,&last,G(u->player))) return guard_error(u,g,"player","PREV",u->player,-1);
    if (!protect(u,g,last,true,"player.prev")) return false;
    if (!NC(U_PARTNER,&g->partner)) return guard_error(u,g,"player","PARTNER",u->player,-1);
    if (present(g->partner) && (!protect(u,g,g->partner,false,"partner") ||
                                !personal(u,g,g->partner,true))) return false;
    if (!NC(U_WANTED,&stars,G(u->player))) return guard_error(u,g,"player","WANTED.call",u->player,-1);
    if ((int32_t)stars<0 || (int32_t)stars>5)
        return guard_error(u,g,"player","WANTED.result",u->player,(int32_t)stars);
    u->wanted=g->wanted=(int32_t)stars;
    return true;
}

// Within the radius of the player: in 3D, or for an airborne target horizontally with at most
// AIR_DZ of height difference (a helicopter 60 m up and 90 m out is inside 100 m).
static bool in_range(const Ufo *u, const Guard *g, Vec pos, bool air) {
    float x=pos.x-g->pos[0].x, y=pos.y-g->pos[0].y, z=pos.z-g->pos[0].z, r2=(float)(u->cfg.radius*u->cfg.radius);
    return air ? x*x+y*y<=r2 && fabsf(z)<=AIR_DZ : x*x+y*y+z*z<=r2;
}

// 12 m from everything protected, measured horizontally (which also covers 12 m in 3D): a
// helicopter right overhead falls where it is struck.
static bool clear_of(const Guard *g, Vec pos) {
    for (int i=0;i<g->count;i++) {
        float x=pos.x-g->pos[i].x, y=pos.y-g->pos[i].y;
        if (!(x*x+y*y>=144.0f)) return false;
    }
    return true;
}

static bool safe_at(const Ufo *u, const Guard *g, Vec pos, bool air) {
    return in_range(u,g,pos,air) && clear_of(g,pos);
}

// A negative hostility test is an early veto. Positive results still need all
// ped and vehicle checks, including every passenger even if the driver qualifies.
// allow_mission_combat: on foot, world-activity enemies (Stash Houses, gang hideouts,
// ambushes) are script-spawned with IS_ENTITY_A_MISSION_ENTITY=1; allow them strictly
// when actively in combat against the player or partner (fighting==1). Non-combatant
// mission NPCs and mission vehicles remain protected.
static int occupant_ex(Ufo *u, const Guard *g, Guid p, bool allow_mission_combat) {
    uint64_t fighting, cop;
    if (same(p,u->player) || same(p,g->partner) ||
        !NC(U_COMBAT,&fighting,G(p),G(u->player))) return 0;
    if (!fighting && present(g->partner) && !NC(U_COMBAT,&fighting,G(p),G(g->partner))) return 0;
    if (!fighting && (!g->wanted || !NC(U_COP,&cop,G(p)) || !cop)) return 0;
    if (!is(u,U_EXISTS,p,true) || !is(u,U_DEAD,p,false)) return 0;
    if (!(allow_mission_combat && fighting) && !is(u,U_MISSION,p,false)) return 0;
    return fighting ? 2 : 1;
}

static int occupant(Ufo *u, const Guard *g, Guid p) {
    return occupant_ex(u,g,p,false);
}

static bool vehicle_available(Ufo *u, Guid v) {
    uint64_t mission;
    return NC(U_MISSION,&mission,G(v)) && !(uint32_t)mission;
}

static bool struck(const Ufo *u, Guid v) {
    int n=u->struck_n<UFO_STRUCK_MAX ? u->struck_n : UFO_STRUCK_MAX;
    for (int i=0;i<n;i++) if (same(v,u->struck[i])) return true;
    return false;
}

// "第 3/8 波", or "第 3 波" in 清完再走 (rounds 0).
static const char *wave(const Ufo *u, int k, char buf[32]) {
    if (u->cfg.rounds) snprintf(buf,32,"第 %d/%d 波",k,u->cfg.rounds);
    else snprintf(buf,32,"第 %d 波",k);
    return buf;
}

static int sortie_progress(const Ufo *u) {
    if (u->cfg.rounds) return 20+70*u->volleys/u->cfg.rounds;
    int p=20+5*u->volleys;
    return p>90 ? 90 : p;
}

// Empty vehicles reached while wanted (scan diagnostics): the GET_VEHICLE_CLASS histogram,
// how many had IS_VEHICLE_SIREN_ON set, and how many qualified as abandoned police.
typedef struct { int empty, police, siren, law, cls[32]; } VehicleStats;

// One helicopter candidate of a scan, for the diagnostic log (scan): where it came from (src 1:
// a nearby ped rides it), what the game reports about it (-1: no answer), and the verdict.
typedef struct {
    Guid id, drv;
    int src, heli, air, dseat, pass, seats, law, siren, drive, dead, mission, rank, score;
    uint64_t model;
    float xy, d3;
    const char *why;
} HeliInfo;

static bool listed(const Guid *list, int n, Guid x) {
    for (int i=0;i<n;i++) if (same(list[i],x)) return true;
    return false;
}

// Score of a vehicle target: 6 occupied with a fighting crew, 5 occupied by wanted-level
// cops, 4 an abandoned emergency vehicle while the player is wanted (cops leave their
// cruisers to fight on foot), 0 not a target. Every occupant must be hostile: the dynamic
// driver (GET_DRIVER_OF_VEHICLE: a helicopter's pilot need not sit in physical seat 0, which is
// what seat -1 reads), seat -1, crew (a ped seen riding it), then every seat. Only a vehicle none
// of these shows anybody in is judged by its passenger count. *air: a helicopter or a vehicle in
// the air (in range horizontally, never lifted). hi: the verdict for the helicopter log.
static int qualify(Ufo *u, const Guard *g, Guid v, Guid crew, Vec *pos, VehicleStats *st, bool *air, HeliInfo *hi) {
#define VETO(why_) do { if (hi) hi->why=(why_); return 0; } while (0)
    if (air) *air=false;
    if (!present(v)) return 0;
    if (protected_id(g,v)) VETO("protected");
    if (struck(u,v)) VETO("struck");
    if (!ufo_vec(&u->n,U_POS,v,pos)) VETO("pos");
    if (!clear_of(g,*pos)) VETO("bubble");
    uint64_t passengers, seats, ok, cls, siren, law, inair;
    bool flying=false;
    if (!in_range(u,g,*pos,false)) {
        // Beyond the radius in 3D but inside it horizontally: only an airborne target.
        if (!in_range(u,g,*pos,true)) VETO("range");
        if (!NC(U_VCLASS,&cls,G(v))) VETO("class");
        if ((uint32_t)cls!=UFO_CLASS_HELI && (!NC(U_IN_AIR,&inair,G(v)) || !(uint32_t)inair)) VETO("range");
        flying=true;
    }
    Guid drv, ped, crew_list[3];
    int rank=0, crew_n=0;
    bool abandoned=false;
    if (!NC(U_DRIVER,&drv,G(v)) || !NC(U_SEAT,&ped,G(v),UINT32_MAX)) VETO("driver");
    if (hi) hi->drv=drv;
    const Guid first[3]={drv,ped,crew};
    for (int i=0;i<3;i++) if (present(first[i]) && !listed(crew_list,crew_n,first[i])) crew_list[crew_n++]=first[i];
    for (int i=0;i<crew_n;i++) {
        int next=occupant(u,g,crew_list[i]);
        if (!next) VETO("crew");
        if (next>rank) rank=next;
    }
    if (!crew_n) {
        // Only use the passenger count to dismiss an empty vehicle. A positive
        // count doesn't identify seat indices or prove there are no civilians.
        if (!NC(U_PASSENGERS,&passengers,G(v))) VETO("passengers");
        if ((int32_t)passengers<=0) {
            // An empty vehicle is a target only while wanted, and only a police or
            // emergency one: class 18 (VC_EMERGENCY), a law enforcement vehicle (GTA VI
            // police cars are regular models with a police recipe) or its siren lights on.
            if (!g->wanted) VETO("empty");
            if (!NC(U_VCLASS,&cls,G(v)) || !NC(U_LAW,&law,G(v)) || !NC(U_SIREN,&siren,G(v))) VETO("police");
            if (st) {
                st->empty++;
                st->cls[(uint32_t)cls&31]++;
                st->siren+=(uint32_t)siren!=0;
                st->law+=(uint32_t)law!=0;
            }
            if ((uint32_t)cls!=UFO_CLASS_EMERGENCY && !(uint32_t)law && !(uint32_t)siren) VETO("empty");
            abandoned=true;
        }
    }
    if (!is(u,U_EXISTS,v,true) || !is(u,U_DEAD,v,false) || !vehicle_available(u,v) ||
        !NC(U_DRIVE,&ok,G(v),0,0) || !ok ||
        !NC(U_SEATS,&seats,G(v)) || (uint32_t)seats>15) VETO("state");
    for (int i=0;i<(int32_t)seats;i++) {
        if (!NC(U_SEAT,&ped,G(v),i)) VETO("seat");
        if (!present(ped) || listed(crew_list,crew_n,ped)) continue;
        int next=occupant(u,g,ped);
        if (!next) VETO("crew");
        if (next>rank) rank=next;
    }
    if (hi) hi->rank=rank;
    if (!rank && !abandoned) VETO("empty");
    if (!flying) {
        if (!NC(U_VCLASS,&cls,G(v)) || !NC(U_IN_AIR,&inair,G(v))) VETO("air");
        flying=(uint32_t)cls==UFO_CLASS_HELI || (uint32_t)inair;
    }
    if (air) *air=flying;
    if (rank) return rank+4;
    if (st) st->police++;
    return 4;
#undef VETO
}

static bool safe_ped(Ufo *u, const Guard *g, Vec pos) {
    if (distance2(pos,g->pos[0])>u->cfg.radius*u->cfg.radius) return false;
    if (distance2(pos,g->pos[0])<16.0f) return false;
    if (present(g->partner)) {
        for (int i=1;i<g->count;i++)
            if (same(g->ids[i],g->partner) && distance2(pos,g->pos[i])<16.0f) return false;
    }
    return true;
}

static int qualify_ped(Ufo *u, const Guard *g, Guid p, Vec *pos) {
    if (!present(p) || same(p,u->player) || same(p,g->partner) || struck(u,p)) return 0;
    if (!ufo_vec(&u->n,U_POS,p,pos) || !safe_ped(u,g,*pos)) return 0;
    int rank=occupant_ex(u,g,p,true);
    if (!rank) return 0;
    Guid riding;
    if (!NC(U_RIDING,&riding,G(p),0) || present(riding)) return 0;
    return rank;
}

static bool scan_preempted(const Ufo *u) {
    return (u->phase==IDLE || u->phase==COOLDOWN) &&
           u->call_pending && atomic_load(u->call_pending);
}

// Memo warm-up for the guard set: guards() stops at its first unanswered query, so queue
// every query whose inputs are already known and resolve one level per pass. Candidate
// loops need none: an unanswered candidate is skipped and the loop goes on, so each pass
// already answers one decision level for every candidate. Nothing is decided here.
static void warm_entity(Ufo *u, Guid x) {
    uint64_t b;
    Vec p;
    if (!present(x)) return;
    NC(U_EXISTS,&b,G(x));
    ufo_vec(&u->n,U_POS,x,&p);
}

static void warm_person(Ufo *u, Guid p) {
    Guid vehicle, owner;
    warm_entity(u,p);
    if (NC(U_RIDING,&vehicle,G(p),0)) warm_entity(u,vehicle);
    if (NC(U_PERSIST,&owner,G(p)) && present(owner) && NC(U_PERSONAL,&vehicle,G(owner)))
        warm_entity(u,vehicle);
}

static void warm_guards(Ufo *u) {
    Guid g, partner;
    uint64_t wanted;
    warm_person(u,u->player);
    if (NC(U_LAST,&g)) warm_entity(u,g);
    if (NC(U_PREV,&g,G(u->player))) warm_entity(u,g);
    if (NC(U_PARTNER,&partner) && present(partner)) warm_person(u,partner);
    NC(U_WANTED,&wanted,G(u->player));
}

// Candidate prefetch: queue every query whose inputs are already answered, so a candidate
// resolves in about four passes (position, vehicle state, seats, occupants) rather than
// one pass per query. Nothing is decided here: qualify() still makes every check in order.
static void warm_occupant(Ufo *u, const Guard *g, Guid p) {
    uint64_t b;
    if (!present(p) || same(p,u->player) || same(p,g->partner)) return;
    NC(U_COMBAT,&b,G(p),G(u->player));
    if (present(g->partner)) NC(U_COMBAT,&b,G(p),G(g->partner));
    if (g->wanted) NC(U_COP,&b,G(p));
    NC(U_EXISTS,&b,G(p));
    NC(U_MISSION,&b,G(p));
    NC(U_DEAD,&b,G(p));
}

static void warm_vehicle(Ufo *u, const Guard *g, Guid v, Guid crew) {
    Vec p;
    Guid ped, drv;
    uint64_t b, seats, cls, siren, law;
    if (!present(v) || protected_id(g,v) || struck(u,v) ||
        !ufo_vec(&u->n,U_POS,v,&p) || !clear_of(g,p)) return;
    bool flying=false;
    if (!in_range(u,g,p,false)) {
        if (!in_range(u,g,p,true)) return;
        bool known=NC(U_VCLASS,&cls,G(v));
        known&=NC(U_IN_AIR,&b,G(v));
        if (!known || ((uint32_t)cls!=UFO_CLASS_HELI && !(uint32_t)b)) return;
        flying=true;
    }
    // Prefetch the vehicle state only once it can still qualify: a driver (dynamic or seat
    // -1) or a known rider, a positive passenger count, or an empty police / emergency vehicle
    // while wanted. Empty traffic costs POS, DRIVER, SEAT -1 and PASSENGERS only.
    warm_occupant(u,g,crew);
    bool d1=NC(U_DRIVER,&drv,G(v)), d2=NC(U_SEAT,&ped,G(v),UINT32_MAX);
    if (d1) warm_occupant(u,g,drv);
    if (d2) warm_occupant(u,g,ped);
    if ((!d1 || !present(drv)) && (!d2 || !present(ped)) && !present(crew)) {
        if (!NC(U_PASSENGERS,&b,G(v))) return;
        if ((int32_t)b<=0) {
            if (!g->wanted) return;
            bool known=NC(U_VCLASS,&cls,G(v));
            known&=NC(U_LAW,&law,G(v));
            known&=NC(U_SIREN,&siren,G(v));
            if (!known || ((uint32_t)cls!=UFO_CLASS_EMERGENCY && !(uint32_t)law && !(uint32_t)siren)) return;
        }
    }
    NC(U_EXISTS,&b,G(v));
    NC(U_DEAD,&b,G(v));
    NC(U_MISSION,&b,G(v));
    NC(U_DRIVE,&b,G(v),0,0);
    if (!flying) {
        NC(U_VCLASS,&cls,G(v));
        NC(U_IN_AIR,&b,G(v));
    }
    if (NC(U_SEATS,&seats,G(v)) && (uint32_t)seats<=15)
        for (int i=0;i<(int32_t)seats;i++) if (NC(U_SEAT,&ped,G(v),i)) warm_occupant(u,g,ped);
}

static void warm_ped(Ufo *u, const Guard *g, Guid p) {
    Vec pos;
    Guid riding;
    if (!present(p) || same(p,u->player) || same(p,g->partner) || struck(u,p) ||
        !ufo_vec(&u->n,U_POS,p,&pos) || !safe_ped(u,g,pos)) return;
    warm_occupant(u,g,p);
    NC(U_RIDING,&riding,G(p),0);
}

static bool better(const UfoTarget *a, const UfoTarget *b) {
    return a->score>b->score || (a->score==b->score && a->d2<b->d2);
}

// Up to UFO_QUEUE targets, best first: occupied hostile vehicles, abandoned emergency
// vehicles, then hostile peds on foot; nearer first within a score.
static void enqueue(UfoTarget *q, int *n, UfoTarget t) {
    int i=*n;
    if (i==UFO_QUEUE) {
        if (!better(&t,&q[UFO_QUEUE-1])) return;
        i=UFO_QUEUE-1;
    } else (*n)++;
    while (i>0 && better(&t,&q[i-1])) {
        q[i]=q[i-1];
        i--;
    }
    q[i]=t;
}

// Memo replay: run fn until a pass needs no new answer. Each pass's misses go out in
// ufo_batch_cap()-sized OP_BATCH round trips and the saucer keeps flying between passes.
// The result of the last pass (made only from memo answers) is returned; -1 on failure.
typedef int (*MemoPass)(Ufo *u, void *ctx);
static int memo_run(Ufo *u, MemoPass fn, void *ctx, int *passes_out) {
    int r=-1, passes=0;
    ufo_memo_begin(&u->n);
    for (;;) {
        passes++;
        r=fn(u,ctx);
        if (r==-2 || !u->n.memo_missed) break;
        if (passes>=SCAN_PASSES || ufo_memo_flush(&u->n)<0) {
            if (ufo_now()>=u->next_memo_log) {
                phone_log("UFO: memo replay stopped after %d passes",passes);
                u->next_memo_log=ufo_now()+10;
            }
            r=-1;
            break;
        }
        if (flying(u)) hover(u);
    }
    ufo_memo_end(&u->n);
    if (passes_out) *passes_out=passes;
    return r;
}

// diag: collect helicopter candidates (heli, at most HELI_MAX) for the log, from the last pass.
typedef struct {
    UfoTarget q[UFO_QUEUE];
    int n, wanted, heli_n;
    int peds_raw, peds_in, peds_combat, peds_mission, peds_dead, peds_ride;
    bool diag;
    VehicleStats stats;
    HeliInfo heli[HELI_MAX];
} TargetList;

// A vehicle to check: from the nearby vehicle list, or (src 1) the vehicle a nearby ped rides,
// with that ped as known crew.
typedef struct { Guid id, crew; int src; } Candidate;

static int add_candidate(Candidate *c, int n, Guid v, Guid crew, int src) {
    if (!present(v)) return n;
    for (int i=0;i<n;i++) if (same(c[i].id,v)) return n;   // the full 128-bit GUID
    c[n]=(Candidate){v,crew,src};
    return n+1;
}

// A class 15 candidate: what the game reports about it, for the helicopter log (read-only, memo).
static bool heli_candidate(Ufo *u, const Guard *g, const Candidate *c, HeliInfo *h) {
    Vec p;
    uint64_t b;
    Guid id=c->id;
    if (!ufo_vec(&u->n,U_POS,id,&p) || !NC(U_VCLASS,&b,G(id)) || (uint32_t)b!=UFO_CLASS_HELI) return false;
    float x=p.x-g->pos[0].x, y=p.y-g->pos[0].y, z=p.z-g->pos[0].z;
    *h=(HeliInfo){.id=id,.src=c->src,.heli=-1,.air=-1,.dseat=-99,.pass=-1,.seats=-1,.law=-1,.siren=-1,
                  .drive=-1,.dead=-1,.mission=-1,.rank=-1,.xy=sqrtf(x*x+y*y),.d3=sqrtf(x*x+y*y+z*z)};
    if (NC(U_MODEL,&h->model,G(id)) && NC(U_IS_HELI,&b,h->model)) h->heli=(uint32_t)b!=0;
    if (NC(U_IN_AIR,&b,G(id))) h->air=(uint32_t)b!=0;
    if (NC(U_DRIVER_SEAT,&b,G(id))) h->dseat=(int32_t)b;
    NC(U_DRIVER,&h->drv,G(id));
    if (NC(U_PASSENGERS,&b,G(id))) h->pass=(int32_t)b;
    if (NC(U_SEATS,&b,G(id))) h->seats=(int32_t)b;
    if (NC(U_LAW,&b,G(id))) h->law=(uint32_t)b!=0;
    if (NC(U_SIREN,&b,G(id))) h->siren=(uint32_t)b!=0;
    if (NC(U_DRIVE,&b,G(id),0,0)) h->drive=(uint32_t)b!=0;
    if (NC(U_DEAD,&b,G(id))) h->dead=(uint32_t)b!=0;
    if (NC(U_MISSION,&b,G(id))) h->mission=(uint32_t)b!=0;
    return true;
}

static int scan_targets(Ufo *u, TargetList *out) {
    Guard g;
    Guid cars[UFO_LIMIT], peds[UFO_LIMIT];
    Candidate cand[2*UFO_LIMIT];
    const double t0=ufo_now();
    double last_hover=t0;
    out->n=0;
    out->wanted=0;
    out->heli_n=0;
    out->peds_raw=out->peds_in=out->peds_combat=out->peds_mission=out->peds_dead=out->peds_ride=0;
    memset(&out->stats,0,sizeof out->stats);
    if (u->n.memo) warm_guards(u);
    if (!guards(u,&g)) return -1;
    out->wanted=g.wanted;
    int count=ufo_nearby(&u->n,u->player,cars), total=0;
    if (count<0) return -1;
    int pcount=ufo_nearby_peds(&u->n,u->player,peds), nc=0;
    // Two lists find vehicles (each a cache of the nearest 24 or so, re-codex-iter6\REPORT.md
    // 2): the vehicles nearby peds ride come first (a police helicopter's crew is listed even
    // when wrecks fill the vehicle list), then nearby vehicles well above the player, then the
    // rest. Each vehicle once, by its full GUID.
    for (int i=0;i<pcount;i++) {
        Guid p=peds[i], v;
        if (!present(p) || same(p,u->player) || same(p,g.partner)) continue;
        if (NC(U_RIDING,&v,G(p),0)) nc=add_candidate(cand,nc,v,p,1);
    }
    for (int high=1;high>=0;high--) for (int i=0;i<count;i++) {
        Vec p;
        bool up=ufo_vec(&u->n,U_POS,cars[i],&p) && p.z-g.pos[0].z>AIR_HINT;   // memo: known from pass 2
        if (up==(high==1)) nc=add_candidate(cand,nc,cars[i],(Guid){0},0);
    }
    // Every candidate (up to 2 x UFO_LIMIT) is considered: a 5-star street parks police
    // cruisers among civilian traffic. Only a scan already 2 s old stops early.
    for (int i=0;i<nc;i++) {
        if (u->n.owner_lost || (u->n.cancel && atomic_load(u->n.cancel))) return -1;
        if (scan_preempted(u)) return -2;
        if (flying(u) && ufo_now()-last_hover>=0.15) {
            hover(u);
            last_hover=ufo_now();
        }
        if (i>=16 && ufo_now()-t0>=2.0) break;
        const Candidate *c=&cand[i];
        if (u->n.memo) warm_vehicle(u,&g,c->id,c->crew);
        HeliInfo info, *hi=NULL;
        if (out->diag && out->heli_n<HELI_MAX && heli_candidate(u,&g,c,&info)) hi=&info;
        Vec p;
        bool air=false;
        int score=qualify(u,&g,c->id,c->crew,&p,&out->stats,&air,hi);
        if (hi) {
            hi->score=score;
            out->heli[out->heli_n++]=*hi;
        }
        if (!score) continue;
        total++;
        enqueue(out->q,&out->n,(UfoTarget){.id=c->id,.crew=c->crew,.pos=p,.d2=distance2(p,g.pos[0]),
                                           .score=score,.airborne=air});
    }
    if (pcount<0) return total ? total : -1;
    out->peds_raw=pcount;
    for (int i=0;i<pcount;i++) {
        if (u->n.owner_lost || (u->n.cancel && atomic_load(u->n.cancel))) return -1;
        if (scan_preempted(u)) return -2;
        if (flying(u) && ufo_now()-last_hover>=0.15) {
            hover(u);
            last_hover=ufo_now();
        }
        if (i>=16 && ufo_now()-t0>=2.4) break;
        int j=0;
        while (j<i && !same(peds[i],peds[j])) j++;
        if (j!=i) continue;
        if (u->n.memo) warm_ped(u,&g,peds[i]);
        Vec p;
        int rank=qualify_ped(u,&g,peds[i],&p);
        if (!rank) {
            if (!u->n.memo_missed && present(peds[i]) && !same(peds[i],u->player) && !same(peds[i],g.partner) &&
                !struck(u,peds[i]) && ufo_vec(&u->n,U_POS,peds[i],&p) && safe_ped(u,&g,p)) {
                uint64_t f=0, m=0, d=0;
                Guid r={0};
                out->peds_in++;
                if (NC(U_COMBAT,&f,G(peds[i]),G(u->player)) && f) out->peds_combat++;
                if (NC(U_MISSION,&m,G(peds[i])) && m) out->peds_mission++;
                if (NC(U_DEAD,&d,G(peds[i])) && d) out->peds_dead++;
                if (NC(U_RIDING,&r,G(peds[i]),0) && present(r)) out->peds_ride++;
            }
            continue;
        }
        total++;
        enqueue(out->q,&out->n,(UfoTarget){.id=peds[i],.pos=p,.d2=distance2(p,g.pos[0]),.score=rank,.ped=true});
    }
    return total;
}

static int scan_pass(Ufo *u, void *ctx) { return scan_targets(u,ctx); }

// Replay the scan against a memo: each pass queues the queries it could not answer and
// one OP_BATCH round trip per UFO_BATCH_MAX answers them, so a scan costs about one round trip per
// decision level instead of one per query. Final pass decisions use only memo answers.
// A full scan fills the target queue (u->queue, best first). Strikes pop it; a fresh scan
// runs only once it is empty or older than QUEUE_AGE.
static int scan(Ufo *u) {
    const double begin=ufo_now();
    uint32_t calls=u->n.calls, batches=u->n.batches;
    int passes=0;
    TargetList list;
    // Helicopter candidates are listed at most every HELI_LOG s of a sortie (each costs a
    // vehicle class query per candidate and a dozen reads per helicopter).
    list.diag=u->view.active && begin>=u->next_heli_log;
    int total=memo_run(u,scan_pass,&list,&passes);
    u->queued=0;
    if (total>0) {
        memcpy(u->queue,list.q,list.n*sizeof list.q[0]);
        u->queued=list.n;
        u->queue_t=ufo_now();
    }
    double end=ufo_now(), elapsed=end-begin;
    if (u->phase==SEEK) u->scan_seconds+=elapsed;
    if (u->phase==SEEK || end>=u->next_scan_log) {
        int vehicles=0;
        for (int i=0;i<u->queued;i++) vehicles+=!u->queue[i].ped;
        phone_log("UFO: scan phase=%d sid=%u calls=%u batches=%u passes=%d ms=%llu threats=%d queued=%d vehicles=%d top=%d",
                  (int)u->phase,u->n.sid,u->n.calls-calls,u->n.batches-batches,passes,
                  (unsigned long long)(elapsed*1000+0.5),total,u->queued,vehicles,
                  u->queued ? u->queue[0].score : 0);
        u->next_scan_log=end+10;
    }
    // Empty vehicles seen while wanted, by GET_VEHICLE_CLASS and IS_VEHICLE_SIREN_ON:
    // the evidence for the police test (PID 111: score 4 matched once in five sorties).
    const VehicleStats *st=&list.stats;
    if (total>=0 && list.wanted && st->empty && end>=u->next_stats_log) {
        char classes[160];
        int at=0;
        classes[0]=0;
        for (int c=0;c<32 && at<(int)sizeof classes-12;c++)
            if (st->cls[c]) at+=snprintf(classes+at,sizeof classes-at,"%s%d:%d",at ? "," : "",c,st->cls[c]);
        phone_log("UFO: empty vehicles wanted=%d n=%d police=%d law=%d siren=%d class=%s",
                  list.wanted,st->empty,st->police,st->law,st->siren,classes);
        u->next_stats_log=end+5;
    } else if (total==0 && u->phase==SEEK && list.peds_raw>0 && end>=u->next_stats_log) {
        phone_log("UFO: peds raw=%d in_range=%d combat=%d mission=%d dead=%d ride=%d",
                  list.peds_raw,list.peds_in,list.peds_combat,list.peds_mission,list.peds_dead,list.peds_ride);
        u->next_stats_log=end+5;
    }
    // Every class 15 candidate of the final pass (re-codex-iter6\REPORT.md 2: PID 178 15:35-36,
    // police helicopters firing next to the hull while the scan found no threat).
    if (list.diag) {
        u->next_heli_log=end+HELI_LOG;
        for (int i=0;total>=0 && i<list.heli_n;i++) {
            const HeliInfo *h=&list.heli[i];
            char verdict[32];
            if (h->score) snprintf(verdict,sizeof verdict,"score=%d",h->score);
            else snprintf(verdict,sizeof verdict,"reject=%s",h->why ? h->why : "?");
            phone_log("UFO: heli %llx/%llx src=%s model=%llx heli=%d xy_m=%.0f d3_m=%.0f air=%d dseat=%d "
                      "drv=%llx pass=%d seats=%d law=%d siren=%d drive=%d dead=%d mission=%d occ_rank=%d %s",
                      (unsigned long long)h->id.lo,(unsigned long long)h->id.hi,h->src ? "ped" : "near",
                      (unsigned long long)h->model,h->heli,h->xy,h->d3,h->air,h->dseat,
                      (unsigned long long)h->drv.lo,h->pass,h->seats,h->law,h->siren,h->drive,h->dead,
                      h->mission,h->rank,verdict);
        }
    }
    return total;
}

static int guard_pass(Ufo *u, void *ctx) {
    if (u->n.memo) warm_guards(u);
    return guards(u,ctx) ? 1 : 0;
}

// A batch longer than ufo_batch_cap() goes out in consecutive OP_BATCH round trips.
static bool batch_all(Ufo *u, const UfoCall *calls, int count, uint64_t (*ret)[3]) {
    int cap=ufo_batch_cap(&u->n);
    for (int at=0;at<count;at+=cap) {
        int n=count-at<cap ? count-at : cap;
        if (!ufo_batch(&u->n,calls+at,n,ret+at)) return false;
    }
    return true;
}

typedef struct { Guard g; bool ok[UFO_VOLLEY], air[UFO_VOLLEY]; } VolleyCheck;

static int volley_pass(Ufo *u, void *ctx) {
    VolleyCheck *c=ctx;
    memset(c->ok,0,sizeof c->ok);
    if (!is(u,U_EXISTS,u->ship,true)) return 0;
    if (u->n.memo) warm_guards(u);
    if (!guards(u,&c->g)) return 0;
    int n=0;
    for (int i=0;i<u->volley_n;i++) {
        const UfoTarget *t=&u->volley[i];
        Vec p;
        if (u->n.memo) {
            if (t->ped) warm_ped(u,&c->g,t->id);
            else warm_vehicle(u,&c->g,t->id,t->crew);
        }
        c->ok[i]=t->ped ? qualify_ped(u,&c->g,t->id,&p)!=0 :
                          qualify(u,&c->g,t->id,t->crew,&p,NULL,&c->air[i],NULL)!=0;
        n+=c->ok[i];
    }
    return n ? 1 : 0;
}

// The lock check of a whole volley: the player gate and roof probe, then the guard set and
// every target's qualification replayed against one memo, then one live batch (split at
// ufo_batch_cap) that samples every protected position and each target's state. ok[i]
// marks the targets that passed; returns their count. *out keeps the guard set for the
// fire-time recheck (recheck).
static int volley_check(Ufo *u, bool ok[UFO_VOLLEY], Guard *out) {
    memset(ok,0,UFO_VOLLEY*sizeof ok[0]);
    u->env=environment(u,true,true);
    if (u->env!=UFO_ENV_OPEN) return 0;
    VolleyCheck c;
    memset(&c,0,sizeof c);
    if (memo_run(u,volley_pass,&c,NULL)!=1) return 0;
    enum { MAX=9+UFO_VOLLEY*5 };
    UfoCall calls[MAX];
    int count=0, at[UFO_VOLLEY];
    for (int i=0;i<c.g.count;i++) calls[count++]=UCALL(U_POS,G(c.g.ids[i]),0);
    for (int i=0;i<u->volley_n;i++) {
        at[i]=count;
        if (!c.ok[i]) continue;
        Guid id=u->volley[i].id;
        calls[count++]=UCALL(U_POS,G(id),0);
        calls[count++]=UCALL(U_EXISTS,G(id));
        calls[count++]=UCALL(U_DEAD,G(id));
        calls[count++]=UCALL(U_MISSION,G(id));
        if (u->volley[i].ped) calls[count++]=UCALL(U_RIDING,G(id),0);
    }
    uint64_t r[MAX][3];
    if (!batch_all(u,calls,count,r)) return 0;
    for (int i=0;i<c.g.count;i++) {
        c.g.pos[i]=vec_of(r[i]);
        if (!finite_vec(c.g.pos[i])) return 0;
    }
    int n=0;
    for (int i=0;i<u->volley_n;i++) {
        if (!c.ok[i]) continue;
        const uint64_t (*s)[3]=r+at[i];
        Vec p=vec_of(s[0]);
        bool allow_mission=u->volley[i].ped && u->volley[i].score>=2;
        if (!finite_vec(p) || (uint32_t)s[1][0]!=1 || (uint32_t)s[2][0] || (!allow_mission && (uint32_t)s[3][0])) continue;
        if (u->volley[i].ped) {
            Guid riding;
            memcpy(&riding,s[4],sizeof riding);
            if (present(riding) || !safe_ped(u,&c.g,p)) continue;
        } else if (!safe_at(u,&c.g,p,c.air[i])) continue;
        else u->volley[i].airborne=c.air[i];
        u->volley[i].pos=p;
        ok[i]=true;
        n++;
    }
    if (out) *out=c.g;
    return n;
}


// STOP_SOUND (G06AD88E0): the id (< 100) names a slot of the script sound table (0C303070, A0h
// each); its sound object is asked to stop (+619 |= 400h) with release time arg 2 (+5C0: 0 = at
// once), and the slot's playing bytes are cleared. RELEASE_SOUND_ID (G06AD8290) and the bank's
// release (G06ADB1D0) only drop a script reference (G04358310: --[slot+20]): neither stops
// anything. So the id is released only after a confirmed stop; a stop that did not go through
// (phoned's queue full, a timeout: PID 178 15:32:59, 03:07:33) keeps the id, which stays ours
// while we hold its reference, so asking again (the next call, the reaper) is safe: a looping hum
// never outlives its sortie. A release that fails after the stop is never repeated (it may have
// run: a second one could drop a reference that is no longer ours). True once nothing is held.
static bool stop_sound(Ufo *u, int slot) {
    int h=u->sounds[slot];
    if (h<0) return true;
    bool old=u->n.cleanup;
    u->n.cleanup=true;
    bool stopped=NC(U_STOP,NULL,h,0);
    if (stopped) {
        if (!NC(U_SOUND_FREE,NULL,h)) phone_log("UFO: sound release unconfirmed slot=%d h=%d (stopped)",slot,h);
        u->sounds[slot]=-1;
        u->sound_warned&=~(1<<slot);
    } else if (!(u->sound_warned>>slot&1)) {
        phone_log("UFO: sound stop failed slot=%d h=%d, kept for the reaper",slot,h);
        u->sound_warned|=1<<slot;
    }
    u->n.cleanup=old;
    return stopped;
}

static bool sounds_held(const Ufo *u) { return u->sounds[0]>=0 || u->sounds[1]>=0 || u->sounds[2]>=0; }

// Every sound stopped and released, then the bank (only once no sound of ours holds it). Each
// release goes once; a bank release that fails is not repeated either. True once nothing is held.
static bool sounds_off(Ufo *u) {
    for (int i=2;i>=0;i--) stop_sound(u,i);
    if (sounds_held(u)) return false;
    if (u->bank>=0) {
        bool old=u->n.cleanup;
        u->n.cleanup=true;
        if (!NC(U_BANK_FREE,NULL,u->bank)) phone_log("UFO: audio bank %d release unconfirmed",u->bank);
        u->n.cleanup=old;
        u->bank=-1;
        u->bank_ready=false;
    }
    return true;
}
static bool sound_leftover(const Ufo *u) { return sounds_held(u) || u->bank>=0; }

// ---- The daytime sky (iteration 10; ufo_natives.h UFO_WX_DARK) ----
// A clear day's sky and its thin fog wash the hull and the beams out (PID 178 20:52, hour 13); the
// story mission shows its saucer only at midnight (ufo_x324.dis). In daylight (6-19 h by the clock;
// the night, and any hour the clock did not give, is never touched) the arrival turns the sky
// overcast in WX_IN s, a transition that persists
// while the saucer is out. Leaving (DEPART, else teardown, else the reaper) asks the game to go
// back to its forecast in WX_OUT s; the engine clears the persisted type at the end of that
// return by itself. Only a sky nobody else holds is borrowed (no persisted type, no transition,
// not frozen: a mission's or another mod's weather is never touched), and it is given back only
// while it is still ours.
enum { WX_OFF, WX_ON, WX_BACK };
#define WX_IN 2.5f       // s to overcast
#define WX_OUT 3.0f      // s back to the forecast
#define WX_SNAP 0.05f    // s to our own type, already in place, before the return
#define WX_CHECK 6.0     // s after a return was asked: one that never started is asked again
#define WX_GIVEUP 3      // returns asked before the saved type is applied at once
static bool wx_day(int hour) { return hour>=6 && hour<=19; }
static bool wx_leftover(const Ufo *u) { return u->wx!=WX_OFF; }

// The persisted type, the transition's target (hashes, 0: none) and the frozen flag as the game has
// them now and, when next is given, the forecast's next type. One round trip; every path that may
// write reads all three first, and writes nothing when this fails.
static bool wx_query(Ufo *u, uint32_t *held, uint32_t *target, bool *frozen, uint32_t *next) {
    UfoNative *n=&u->n;
    uint32_t out[2]={0,0};
    UfoCall q[3]={UCALL(U_WX_HELD,n->scratch+S_WX,n->scratch+S_WX+4),UCALL(U_WX_FROZEN),UCALL(U_WX_NEXT)};
    uint64_t r[3][3];
    if (!ufo_write(n,S_WX,out,8) || !ufo_batch(n,q,next ? 3 : 2,r) || !ufo_read(n,n->scratch+S_WX,out,8))
        return false;
    *held=out[0];
    *target=out[1];
    *frozen=(uint8_t)r[1][0]!=0;
    if (next) *next=(uint32_t)r[2][0];
    return true;
}
// One of the types we ask for, as the game reads it back (legacy overcast reads back as AM_Overcast).
static bool wx_ours(uint32_t h) { return h==UFO_WX_DARK || h==UFO_WX_OVERCAST; }

// The arrival in daylight: AM_Overcast, else overcast when the table lacks it, the type taken read
// back as the transition's target. A sky still ours from the sortie before keeps its saved type:
// back-to-back calls never save our own overcast as the player's weather. Still ours: not frozen,
// nothing but our type held, and nothing on its way but ours or (our return asked for) the
// forecast's type we saved; anything else (a mission's or another mod's) is never overwritten.
static void wx_arrive(Ufo *u) {
    UfoNative *n=&u->n;
    u->wx_due=false;
    if (!n->wx_ok || !u->hour_known || !wx_day(u->hour)) return;   // no clock: maybe night
    uint32_t held, target, next;
    bool frozen, kept=false;
    if (!wx_query(u,&held,&target,&frozen,&next)) {
        u->wx_due=true;
        u->wx_next=ufo_now()+1;
        return;
    }
    if (u->wx!=WX_OFF) {
        kept=!frozen && (!held || held==u->wx_type) &&
             (!target || target==u->wx_type || (u->wx==WX_BACK && target==u->wx_saved));
        if (!kept) {
            phone_log("UFO: weather changed by the game (held=0x%08x target=0x%08x frozen=%d), ours dropped",
                      held,target,frozen);
            u->wx=WX_OFF;
        }
    }
    if (!kept && (held || target || frozen)) {
        if (!u->wx_left) phone_log("UFO: weather held elsewhere (held=0x%08x target=0x%08x frozen=%d), sky left alone",
                                   held,target,frozen);
        u->wx_left=true;
        return;
    }
    if (!kept) u->wx_saved=next;
    static const uint32_t types[2]={UFO_WX_DARK,UFO_WX_OVERCAST};
    for (int i=0;i<2;i++) {
        uint32_t out[2]={0,0};
        UfoCall c[2]={UCALL(U_WX_SET,types[i],0,0,1,fbits(WX_IN),0,0),
                      UCALL(U_WX_HELD,n->scratch+S_WX,n->scratch+S_WX+4)};
        uint64_t r[2][3];
        if (!ufo_write(n,S_WX,out,8) || !ufo_batch(n,c,2,r) || !ufo_read(n,n->scratch+S_WX,out,8)) {
            // No answer: the transition may have landed (or land late). Always claim WX_ON (even
            // on back-to-back calls when u->wx was WX_BACK, keeping u->wx_saved) so DEPART,
            // teardown or the reaper reads the sky before writing anything instead of skipping leave.
            u->wx=WX_ON;
            u->wx_type=types[i];
            u->wx_tries=0;
            u->wx_due=true;
            u->wx_next=ufo_now()+1;
            return;
        }
        if (!out[1]) continue;   // not in the game's table: nothing changed
        if (!wx_ours(out[1])) {
            phone_log("UFO: weather overcast not taken (target=0x%08x), sky left alone",out[1]);
            u->wx=WX_OFF;
            return;
        }
        u->wx=WX_ON;
        u->wx_type=out[1];
        u->wx_tries=0;
        phone_log("UFO: weather overcast %s target=0x%08x prev=0x%08x hour=%d in %.1f s",kept ? "kept" : "set",
                  u->wx_type,u->wx_saved,u->hour,WX_IN);
        return;
    }
    phone_log("UFO: weather overcast unavailable (neither type in the table), sky left alone");
}

// Leaving: SET_WEATHER_TYPE_OVERTIME_PERSIST(ours, WX_SNAP, WX_OUT): ours is in place already, then
// the engine's own return to the forecast, whose end clears the persisted type: the cycle runs
// again even if the payload stops right after. Only a sky still ours is given back: not frozen,
// held and target each ours or none, at least one of them ours; anything else (a mission's or
// another mod's weather, a frozen sky) is left as it is, nothing written. False if the game did
// not answer (asked again by teardown or the reaper).
static bool wx_leave(Ufo *u) {
    if (u->wx!=WX_ON) return true;
    uint32_t held, target;
    bool frozen;
    if (!wx_query(u,&held,&target,&frozen,NULL)) return false;
    if (frozen || (held && held!=u->wx_type) || (target && target!=u->wx_type) || (!held && !target)) {
        phone_log("UFO: weather changed by the game (held=0x%08x target=0x%08x frozen=%d), not restored",
                  held,target,frozen);
        u->wx=WX_OFF;
        return true;
    }
    if (!NC(U_WX_BACK,NULL,u->wx_type,fbits(WX_SNAP),fbits(WX_OUT))) return false;
    u->wx=WX_BACK;
    u->wx_at=ufo_now();
    u->wx_tries++;
    phone_log("UFO: weather back to the forecast prev=0x%08x in %.1f s (try %d)",u->wx_saved,WX_OUT,u->wx_tries);
    return true;
}

// The return's end: nothing persisted and nothing on its way (the forecast's type in place, the
// cycle running). Frozen, or held by anything but ours, or on its way to anything but ours or the
// saved type: taken over, dropped without a write (never the old saved type over a mission's sky).
// A return that never started (ours still held, nothing on its way, not frozen, WX_CHECK s on) is
// asked again; after WX_GIVEUP the saved type goes in at once with the persisted type cleared
// (SET_WEATHER_TYPE_NOW_PERSIST(saved, 1, 0, 0, 0, 0, 0): G014F29F0). True once nothing is left to do.
static bool wx_settle(Ufo *u) {
    if (u->wx==WX_ON) return wx_leave(u) && u->wx==WX_OFF;
    if (u->wx!=WX_BACK) return true;
    double age=ufo_now()-u->wx_at;
    if (age<WX_SNAP+WX_OUT+0.3) return false;
    uint32_t held, target;
    bool frozen;
    if (!wx_query(u,&held,&target,&frozen,NULL)) return false;
    if (frozen || (held && held!=u->wx_type) || (target && target!=u->wx_type && target!=u->wx_saved)) {
        phone_log("UFO: weather taken over (held=0x%08x target=0x%08x frozen=%d), ours dropped",held,target,frozen);
        u->wx=WX_OFF;
        return true;
    }
    if (!held && !target) {
        phone_log("UFO: weather restored prev=0x%08x after %.1f s",u->wx_saved,age);
        u->wx=WX_OFF;
        return true;
    }
    if (target || age<WX_CHECK) return false;   // the return under way
    phone_log("UFO: weather return not started after %.1f s, retry",age);
    if (u->wx_tries<WX_GIVEUP || !u->wx_saved) {
        u->wx=WX_ON;
        wx_leave(u);
        return false;
    }
    if (!NC(U_WX_SET,NULL,u->wx_saved,1,0,0,0,0,0)) return false;
    phone_log("UFO: weather put back at once prev=0x%08x (the return never started)",u->wx_saved);
    u->wx=WX_OFF;
    return true;
}

// ---- The daytime fog (iteration 12; ufo_natives.h UFO_TC_FOG) ----
// With the overcast, a dark low-pressure + mist modifier (W_MOD_atmos_midLowPressure at
// UFO_TC_FOG_STRENGTH) in the shared timecycle modifier slot, under the same clock rule. The slot is borrowed only while nobody has it
// (no modifier, no transition in or out) and only ever touched again while it still holds our index
// with nothing pending: a mission's or another mod's modifier is never faded, cleared or re-strengthened.
// DEPART fades ours out in UFO_TC_FOG_OUT s; the engine's fade end leaves the strength at ours, so
// the reaper puts the saved one back once the slot is free. /stop (no reaper after it) clears ours.
enum { TC_OFF, TC_ON, TC_BACK };
#define TC_CHECK 6.0   // s after the fade-out was asked: one that never ran is cleared
static bool tc_leftover(const Ufo *u) { return u->tc!=TC_OFF; }
static bool tc_read(Ufo *u, UfoTc *s) { return ufo_read(&u->n,UFO_TC_STATE,s,sizeof *s); }
static bool tc_free(const UfoTc *s) { return s->current==-1 && s->target==-1 && !s->out; }
// Ours: strictly our verified modifier index, nothing on its way in. Never guess ownership by
// matching strength alone (a third-party mission modifier could also use 0.20).
static bool tc_mine(const Ufo *u, const UfoTc *s) {
    return u->tc_idx>=0 && s->current==u->tc_idx && s->target==-1;
}
static void tc_lost(Ufo *u, const UfoTc *s, const char *why) {
    phone_log("UFO: fog %s (current=%d target=%d out=%d strength=%.2f idx=%d), left alone",why,s->current,
              s->target,s->out,s->strength,u->tc_idx);
    u->tc=TC_OFF;
}

// The arrival in daylight, with the overcast: SET, STRENGTH and GET in one batch, the index read back.
// A free slot's strength is saved (put back at the end); ours from the sortie before (on or fading)
// keeps the saved one, its fade cut by CLEAR first (SET keeps the out flag).
static void tc_arrive(Ufo *u) {
    UfoNative *n=&u->n;
    if (!n->tc_ok || !u->hour_known || !wx_day(u->hour)) return;
    UfoTc s;
    bool kept=false;
    if (!tc_read(u,&s)) {
        if (!u->tc_left) phone_log("UFO: fog skipped (slot unreadable)");
        u->tc_left=true;
        return;
    }
    if (u->tc!=TC_OFF) {
        kept=tc_mine(u,&s) || tc_free(&s);
        if (!kept) tc_lost(u,&s,"taken over");
    }
    if (!kept) {
        // (a NaN or infinity fails the range: PS5's isfinite warns, a _Generic over qualified types)
        if (!tc_free(&s) || !(s.strength>=0 && s.strength<=1)) {
            if (!u->tc_left) phone_log("UFO: fog skipped (slot busy current=%d target=%d out=%d strength=%.2f)",
                                       s.current,s.target,s.out,s.strength);
            u->tc_left=true;
            return;
        }
        u->tc_saved=s.strength;
    }
    UfoCall c[4];
    int k=0;
    if (s.out) c[k++]=UCALL(U_TC_CLEAR);
    c[k++]=UCALL(U_TC_SET,UFO_TC_FOG);
    c[k++]=UCALL(U_TC_STRENGTH,fbits(UFO_TC_FOG_STRENGTH));
    c[k++]=UCALL(U_TC_GET);
    uint64_t r[4][3];
    if (!ufo_batch(n,c,k,r)) {
        // No answer: only claim TC_ON if we already know UFO_TC_FOG's verified runtime
        // index in this game process; otherwise refuse to guess ownership by strength alone.
        if (u->tc_idx>=0) {
            u->tc=TC_ON;
            phone_log("UFO: fog set unconfirmed (no answer, idx=%d)",u->tc_idx);
        } else {
            u->tc=TC_OFF;
            phone_log("UFO: fog set unconfirmed (no answer, index unknown)");
        }
        return;
    }
    int idx=(int32_t)r[k-1][0];
    if (idx<0) {   // the modifier is not in this game's table: current stays -1, our strength undone
        NC(U_TC_STRENGTH,NULL,fbits(u->tc_saved));
        u->tc=TC_OFF;
        phone_log("UFO: fog unavailable (modifier 0x%08x not in the table)",UFO_TC_FOG);
        return;
    }
    u->tc=TC_ON;
    u->tc_idx=idx;
    phone_log("UFO: fog %s mod=0x%08x idx=%d strength=%.2f",kept ? "kept" : "set",UFO_TC_FOG,idx,UFO_TC_FOG_STRENGTH);
}

// Leaving (DEPART, else teardown, else the reaper): ours fades out in UFO_TC_FOG_OUT s. False if
// the game did not answer.
static bool tc_leave(Ufo *u) {
    if (u->tc!=TC_ON) return true;
    UfoTc s;
    if (!tc_read(u,&s)) return false;
    if (!tc_mine(u,&s)) {
        tc_lost(u,&s,"not ours any more");
        return true;
    }
    if (!NC(U_TC_OUT,NULL,fbits(UFO_TC_FOG_OUT))) return false;
    u->tc=TC_BACK;
    u->tc_at=ufo_now();
    phone_log("UFO: fog fading out idx=%d in %.1f s",u->tc_idx,UFO_TC_FOG_OUT);
    return true;
}

// The fade's end (current -1, nothing pending): the saved strength back in one call. Ours still in
// place with no fade running TC_CHECK s on (or quit: /stop, no reaper after it): CLEAR and the saved
// strength. Anything else in the slot: theirs. True once nothing is left to do.
static bool tc_settle(Ufo *u, bool quit) {
    if (u->tc==TC_OFF) return true;
    if (u->tc==TC_ON && !quit) return tc_leave(u) && u->tc==TC_OFF;
    UfoTc s;
    if (!tc_read(u,&s)) return false;
    if (u->tc==TC_BACK && tc_free(&s)) {
        if (!NC(U_TC_STRENGTH,NULL,fbits(u->tc_saved))) return false;
        phone_log("UFO: fog restored idx=%d strength=%.2f",u->tc_idx,u->tc_saved);
        u->tc=TC_OFF;
        return true;
    }
    if (!tc_mine(u,&s)) {
        tc_lost(u,&s,"taken over");
        return true;
    }
    if (!quit && (s.out || ufo_now()-u->tc_at<TC_CHECK)) return false;   // the fade under way
    UfoCall c[2]={UCALL(U_TC_CLEAR),UCALL(U_TC_STRENGTH,fbits(u->tc_saved))};
    uint64_t r[2][3];
    if (!ufo_batch(&u->n,c,2,r)) return false;
    phone_log("UFO: fog cleared idx=%d strength=%.2f (%s)",u->tc_idx,u->tc_saved,quit ? "stop" : "the fade never ran");
    u->tc=TC_OFF;
    return true;
}
static bool sky_leftover(const Ufo *u) { return wx_leftover(u) || tc_leftover(u); }

static void audio(Ufo *u, int slot) {
    static const uint32_t event[]={0xB1809F27u,0xBFFB41FFu,0xE40C3DDAu};
    if (u->bank<0 || u->n.audio_timeout) return;
    uint64_t h;
    if (!u->bank_ready) {
        if (!NC(U_BANK_READY,&h,u->bank) || !h) return;
        u->bank_ready=true;
    }
    if (!stop_sound(u,slot)) return;   // the last one still sounds: no second on top of it
    uint32_t create[8]={0}, play[20]={0};
    create[6]=2; // allocate an independent sound, never stop a mission's existing instance
    create[7]=1;
    play[17]=slot==1 ? 2 : 1;
    if (slot==2) {
        Vec pos;
        if (!ufo_vec(&u->n,U_POS,u->ship,&pos)) return;
        play[2]=2;
        memcpy(play+10,&pos,16);
    } else {
        play[2]=1;
        memcpy(create+2,&u->ship,16);
        memcpy(play+3,&u->ship,16);
    }
    if (!ufo_write(&u->n,S_CREATE_SOUND,create,sizeof create) ||
        !ufo_write(&u->n,S_PLAY,play,sizeof play) ||
        !NC(U_SOUND,&h,u->bank,event[slot],u->n.scratch+S_CREATE_SOUND) ||
        (uint32_t)h>=100) {
        phone_log("UFO: sound %d unavailable",slot);
        return;
    }
    u->sounds[slot]=(int)h;
    if (!NC(U_PLAY,NULL,h,u->n.scratch+S_PLAY)) stop_sound(u,slot);
}

static void close_scene(Ufo *u, uint64_t *handle) {
    if (!*handle) return;
    bool old=u->n.cleanup;
    u->n.cleanup=true;
    NC(U_ABORT,NULL,*handle,1,0,0);
    NC(U_CLEAR,NULL,*handle,1,1,1);
    u->n.cleanup=old;
    *handle=0;
    if (handle==&u->scene7) u->running=false;
}

// Closes Scene 16 (abort and clear, retried unpinned at cleanup like Scene 7). A scene that was
// started may have placed the hull: outside a cleanup the procedural flight resumes from where
// the hull is, not from where it was held.
static void close_scene16(Ufo *u) {
    if (!u->scene16) return;
    bool played=u->s16>=S16_STARTING;
    close_scene(u,&u->scene16);
    u->s16=S16_OFF;
    u->s16_target=(Guid){0};
    Vec p;
    if (played && !u->n.cleanup && !u->n.owner_lost && ufo_vec(&u->n,U_POS,u->ship,&p) &&
        distance2(p,u->fly)<150.0f*150.0f) {
        u->fly=p;
        u->fly_v=(Vec){0};
    }
}

static bool scene_origin(Ufo *u) {
    Vec rot={0};
    if (NC(U_ORIGIN,NULL,u->scene7,V(u->anchor),V(rot),2)) return true;
    phone_log("UFO: scene7 fail step=origin");
    return false;
}

// Roles are bound before LOAD, in the mission's order (ufo.cs 7336-7353 and 19528-19771:
// create, origin, roles, Load). A role bound to an already loaded scene sets its re-prepare
// flag (rc 2) and HAS_ANIM_SCENE_LOADED drops back to 0 until the engine has resolved it.
static bool bind_roles(Ufo *u) {
    uint64_t rc=1;
    if (!NC(U_BIND,&rc,u->scene7,0x18EAD869u,G(u->ship),0) || !scene_rc_ok(rc)) {
        phone_log("UFO: scene7 fail step=bind_ship rc=%llu",(unsigned long long)rc);
        return false;
    }
    return true;
}

static bool load_scene(Ufo *u) {
    u->running=false;
    if (!ufo_create_scene(&u->n,0xB07131C5u,S_SCENE7,&u->scene7)) return false;
    if (scene_origin(u) && bind_roles(u) && NC(U_LOAD,NULL,u->scene7)) return true;
    close_scene(u,&u->scene7);
    return false;
}

static bool start_scene(Ufo *u) {
    uint64_t rc=1;
    if (!scene_origin(u)) return false;
    if (!NC(U_STRING,&rc,u->scene7,0x4BAE1903u,0xFA84C3FCu,0) || !scene_rc_ok(rc)) {
        phone_log("UFO: scene7 start fail step=string rc=%llu",(unsigned long long)rc);
        return false;
    }
    if (!NC(U_START,NULL,u->scene7)) {
        phone_log("UFO: scene7 start fail step=start");
        return false;
    }
    u->scene_start=ufo_now();
    u->running=true;
    return true;
}

enum SceneState { SCENE_FAILED, SCENE_PLAYING, SCENE_DONE };

static enum SceneState scene_step(Ufo *u) {
    uint64_t h=u->scene7, ok;
    if (!h) return SCENE_FAILED;
    if (!u->running) {
        if (!NC(U_READY,&ok,h,0)) {
            phone_log("UFO: scene7 ready call failed");
            return SCENE_FAILED;
        }
        if (!ok) {
            if (ufo_now()-u->since<2.5) return SCENE_PLAYING;
            phone_log("UFO: scene7 load timeout");
            return SCENE_FAILED;
        }
        if (!start_scene(u)) {
            phone_log("UFO: scene7 start_scene failed");
            return SCENE_FAILED;
        }
    }
    // Position, IsFinished and IsRunning in one round trip.
    UfoCall calls[3]={
        UCALL(U_POS,G(u->ship),0),
        UCALL(U_FINISHED,h,0),
        UCALL(U_RUNNING,h,0),
    };
    uint64_t r[3][3];
    if (!ufo_batch(&u->n,calls,3,r)) return SCENE_FAILED;
    double age=ufo_now()-u->scene_start;
    Vec pos=vec_of(r[0]);
    if (!finite_vec(pos) || distance2(pos,u->anchor)>150*150) return SCENE_FAILED;
    if (distance2(pos,u->start_pos)>0.01f) u->relocated=true;
    if ((uint32_t)r[1][0]) return SCENE_DONE;
    if (!(uint32_t)r[2][0]) {
        // START is a request (G01662E70 sets +494 bit 7; G0172DAD0): allow a few frames.
        if (age<1.0) return SCENE_PLAYING;
        phone_log("UFO: scene7 not running age=%.2f",age);
        return SCENE_FAILED;
    }
    if (age<1.2 || u->relocated) return SCENE_PLAYING;
    phone_log("UFO: scene7 unrelocated age=%.2f",age);
    return SCENE_FAILED;
}

// Leaving (DEPART) silences the hull's hum first: the ship flies off at 45 m/s for 1.6 s and is
// deleted (PID 178: "飞船飞走了，飞船嗡嗡声还在播"); teardown stops whatever is left.
static bool transition(Ufo *u, UfoPhase phase) {
    u->phase=phase;
    u->since=ufo_now();
    if (phase==DEPART) {
        stop_sound(u,0);
        wx_leave(u);   // the sky clears as it leaves (teardown and the reaper ask again)
        tc_leave(u);   // and the fog fades out
    }
    return true;
}

// ---- The volumetric laser: script-managed lights (ufo_natives.h UFO_VL_MGR) ----
// Never a row this volley did not create: the manager is read before anything (photo mode, rows
// in use: skipped), indices are kept as the create returned them (0 is valid), the rows pointer
// is read again for every access (a create can move the array), and a row is hidden and
// released only while the manager is the same and the row is still ours.
typedef struct { uint64_t h, rows, presets; uint32_t state, cap, len, carrier, deferred; uint16_t npresets; } VlMgr;

static bool vl_addr(uint64_t p) { return p>=0x400000 && p<=UINT64_C(0x7fffffffffff) && !(p&7); }

// The manager pointer and its header, read now. h 0: none. False if unreadable.
static bool vl_manager(Ufo *u, VlMgr *m) {
    uint8_t b[VL_H_BYTES];
    memset(m,0,sizeof *m);
    if (!ufo_read(&u->n,UFO_VL_MGR,&m->h,8)) return false;
    if (!m->h) return true;
    if (!vl_addr(m->h) || !ufo_read(&u->n,m->h,b,sizeof b)) return false;
    memcpy(&m->state,b+VL_H_STATE,4);
    memcpy(&m->presets,b+VL_H_PRESETS,8);
    memcpy(&m->npresets,b+VL_H_NPRESETS,2);
    memcpy(&m->cap,b+VL_H_CAP,4);
    memcpy(&m->len,b+VL_H_LEN,4);
    memcpy(&m->rows,b+VL_H_ROWS,8);
    memcpy(&m->carrier,b+VL_H_CARRIER,4);
    memcpy(&m->deferred,b+VL_H_DEFERRED,4);
    return true;
}

// Row i through the rows pointer of m (read now). 1 read, 0 out of range, -1 unreadable.
static int vl_row(Ufo *u, const VlMgr *m, int32_t i, uint8_t row[VL_ROW]) {
    if (i<0 || (uint32_t)i>=m->len || m->len>m->cap) return 0;
    if (!vl_addr(m->rows)) return -1;
    return ufo_read(&u->n,m->rows+(uint64_t)i*VL_ROW,row,VL_ROW) ? 1 : -1;
}

// Rows not deleted, of at most VL_SCAN; -1 if more or unreadable.
#define VL_SCAN 64
static int vl_active(Ufo *u, const VlMgr *m) {
    if (m->len>VL_SCAN || m->len>m->cap) return -1;
    int n=0;
    for (uint32_t i=0;i<m->len;i++) {
        uint8_t row[VL_ROW];
        if (vl_row(u,m,(int32_t)i,row)!=1) return -1;
        n+=!row[VL_M_DELETED];
    }
    return n;
}

static void vl_forget(Ufo *u) {
    for (int k=0;k<UFO_VLIGHTS;k++) {
        u->vl_idx[k]=-1;
        u->vl_vol[k]=false;
    }
    u->vl_n=u->vl_set=u->vl_spots=u->vl_dirty_ok=u->vl_svol=u->vl_tries=0;
    u->vl_mgr=0;
    u->vl_done=false;
}

// Row k is still ours: not deleted, and a configured row still at the position and type written.
static bool vl_mine(const Ufo *u, int k, const uint8_t row[VL_ROW]) {
    if (row[VL_M_DELETED]) return false;
    if (!(u->vl_set>>k&1)) return true;
    Vec p;
    memcpy(&p,row+VL_M_POS,16);
    return row[VL_M_TYPE]==u->vl_kind[k] && fbits(p.x)==fbits(u->vl_pos[k].x) &&
           fbits(p.y)==fbits(u->vl_pos[k].y) && fbits(p.z)==fbits(u->vl_pos[k].z);
}

// Hide and release for each row of this volley still ours, then one count (the active rows left:
// the baseline is 0). Rows no longer ours, or a changed manager, are left alone and forgotten.
// Returns the calls appended, -1 if the manager could not be read (the rows kept for later).
static int vl_release_calls(Ufo *u, UfoCall *calls) {
    if (!u->vl_n) return 0;
    VlMgr m;
    if (!vl_manager(u,&m)) return -1;
    if (m.h!=u->vl_mgr) {
        phone_log("UFO: vlight manager changed (%llx -> %llx), %d rows left alone",
                  (unsigned long long)u->vl_mgr,(unsigned long long)m.h,u->vl_n);
        vl_forget(u);
        return 0;
    }
    int count=0, foreign=0;
    for (int k=0;k<UFO_VLIGHTS;k++) {
        int32_t i=u->vl_idx[k];
        if (i<0) continue;
        uint8_t row[VL_ROW];
        int got=vl_row(u,&m,i,row);
        if (got<0) return -1;
        if (!got || !vl_mine(u,k,row)) {
            foreign++;
            continue;
        }
        calls[count++]=UCALL(U_VL_SHOW,(uint64_t)i,0);
        calls[count++]=UCALL(U_VL_RELEASE,(uint64_t)i);
    }
    if (foreign) phone_log("UFO: vlight %d rows no longer ours, left alone",foreign);
    if (!count) {
        vl_forget(u);
        return 0;
    }
    calls[count++]=UCALL(U_VL_COUNT);
    return count;
}

// After the batch that hid and released the rows: the engine task once more, so each released
// row's S goes dark now (G053A13A0: deleted or hidden -> intensity 0), no beam left lit. A flush
// whose round trip failed (the owner lost) is asked again by the next release and the reaper
// (vl_dark) until it runs on some script.
static void vl_released(Ufo *u, int calls, uint64_t left) {
    int flush=ufo_vl_flush(&u->n);
    u->vl_flush_due=flush<0;
    phone_log("UFO: vlight release n=%d left=%llu flush=%d%s",(calls-1)/2,(unsigned long long)left,flush,
              left ? " (rows of others remain)" : "");
    vl_forget(u);
}
static void vl_dark(Ufo *u) {
    if (!u->vl_flush_due) return;
    int flush=ufo_vl_flush(&u->n);
    if (flush<0) return;
    u->vl_flush_due=false;
    phone_log("UFO: vlight late flush=%d",flush);
}

// Stop calls for this volley's looped effects (kill as well at a cleanup: nothing lingers).
static int loop_stop_calls(const Ufo *u, UfoCall *calls) {
    int count=0;
    for (int i=0;i<LOOPS;i++) {
        if (u->fx_loop[i]<=0) continue;
        calls[count++]=UCALL(U_FX_STOP,(uint64_t)(uint32_t)u->fx_loop[i],0);
        if (u->n.cleanup && u->n.fxl_ok) calls[count++]=UCALL(U_FX_KILL,(uint64_t)(uint32_t)u->fx_loop[i],0);
    }
    return count;
}

static bool leftover(const Ufo *u) {
    return u->floating_n || u->vl_n || u->fx_loop[0]>0 || u->fx_loop[1]>0 || u->vl_flush_due;
}

// Puts back what a volley left in the world: gravity on every lifted vehicle (both
// switches), its managed lights hidden and released, its looped effects stopped. One batch
// (split at the cap); the lists are kept for the reaper until a batch carrying them went
// through. At cleanup with the owner lost, each call goes once unpinned (ufo_invoke's retry
// list), stopping at the first failure so a paused game costs one timeout.
static bool release(Ufo *u) {
    UfoCall calls[2*UFO_VOLLEY+2*UFO_VLIGHTS+1+2*LOOPS];
    int count=0;
    vl_dark(u);
    for (int i=0;i<u->floating_n;i++) {
        calls[count++]=UCALL(U_GRAVITY,G(u->floating[i]),1);
        calls[count++]=UCALL(U_VEH_GRAVITY,G(u->floating[i]),1);
    }
    int vl_at=count, vl=vl_release_calls(u,calls+count);
    if (vl>0) count+=vl;
    count+=loop_stop_calls(u,calls+count);
    if (!count) return vl>=0;
    uint64_t r[2*UFO_VOLLEY+2*UFO_VLIGHTS+1+2*LOOPS][3];
    bool done=!u->n.owner_lost && batch_all(u,calls,count,r);
    if (!done && u->n.cleanup) {
        int i=0;
        for (;i<count;i++) {
            memset(r[i],0,sizeof r[i]);
            if (!ufo_invoke(&u->n,calls[i].id,ufo_handlers[calls[i].id].out ? r[i] : NULL,
                            calls[i].args,calls[i].argc)) break;
        }
        done=i==count;
    }
    if (!done) return false;
    if (vl>0) vl_released(u,vl,r[vl_at+vl-1][0]);
    u->fx_loop[0]=u->fx_loop[1]=0;
    u->floating_n=0;
    for (int i=0;i<u->volley_n;i++) u->volley[i].lifted=false;
    return vl>=0;
}

// Horizontal velocity of the given speed from the player toward p: a lift only ever moves
// a target away from the player.
static Vec away(const Ufo *u, Vec p, float speed) {
    Vec base=u->ppos_ok ? u->ppos : u->lock_g.pos[0];
    float x=p.x-base.x, y=p.y-base.y, d=sqrtf(x*x+y*y);
    if (d<0.5f) return (Vec){0};
    return (Vec){x/d*speed,y/d*speed,0,0};
}

// One strike style per wave, logged as style=: 特效模式 0 (随机) picks one of the first three
// at random, never the same twice in a row; 1-4 force one. The beamed styles (beamed: 激光天雷,
// 双满贯, 剧情光束) light every target with a volumetric managed-light beam and open the belly vortex.
//   bolt    激光天雷: a sky lightning bolt on a vehicle target in every charge tick.
//   lift    反重力: vehicles hoisted, then detonated in mid-air (never an airborne one); no beam,
//           no vortex, no laser sound (its hum, the mid-air blast and the shake carry it).
//   purge   双满贯: both.
//   scene16 剧情光束: the story's Scene 16 laser on the primary vehicle (scene16_open), managed-
//           light beams on every target; a wave of peds gets the managed-light beams only.
// A drill (live off) neither lifts nor calls lightning nor plays Scene 16.
enum { STYLE_BOLT, STYLE_LIFT, STYLE_PURGE, STYLES, STYLE_SCENE16=STYLES };
static const char *const style_names[STYLES+1]={"bolt","lift","purge","scene16"};
_Static_assert(STYLE_SCENE16==UFO_EFFECTS-2, "effect_mode 1..4 maps to STYLE_BOLT..STYLE_SCENE16");
static bool lifting(const Ufo *u) { return u->cfg.live && (u->style==STYLE_LIFT || u->style==STYLE_PURGE); }
static bool bolting(const Ufo *u) { return u->cfg.live && (u->style==STYLE_BOLT || u->style==STYLE_PURGE); }

static int pick_style(Ufo *u) {
    uint32_t x=u->rng ? u->rng : ((uint32_t)(ufo_now()*1000.0)|1u);
    x^=x<<13;
    x^=x>>17;
    x^=x<<5;
    u->rng=x;
    u->last_style=(u->last_style+1+(int)(x%(STYLES-1)))%STYLES;
    return u->last_style;
}

static Vec flight_base(const Ufo *u) { return u->ppos_ok ? u->ppos : u->pos; }

// The clearance floor now: the probed one, else CRUISE_HEIGHT above the player; never above
// CLEAR_CEIL over the player (who may have dropped since the last probe).
static float clear_floor(const Ufo *u) {
    Vec base=flight_base(u);
    return u->clear_ok ? fminf(u->clear_z,base.z+CLEAR_CEIL) : base.z+CRUISE_HEIGHT;
}

// The flight goal, `ahead` m in front of the gameplay camera and CRUISE_HEIGHT up while
// patrolling (an elevation the third-person camera keeps in frame); while charging it leans
// toward the volley's centroid so every beam reaches its target at an angle. Never below the
// clearance floor (clearance), except on the way out.
static Vec goal_at(const Ufo *u, float t, float ahead) {
    Vec base=flight_base(u), want=base;
    float fx=u->view_x, fy=u->view_y, sway=6.0f*sinf(t*0.35f);
    want.x+=fx*ahead-fy*sway;
    want.y+=fy*ahead+fx*sway;
    want.z+=CRUISE_HEIGHT+1.2f*sinf(t*1.7f);
    if (u->phase==CHARGE && u->volley_n>0) {
        // Lean 40% toward the volley's centroid, staying at cruise height above the
        // highest of the player and the centroid: every beam is angled.
        Vec c={0};
        for (int i=0;i<u->volley_n;i++) {
            c.x+=u->volley[i].pos.x;
            c.y+=u->volley[i].pos.y;
            c.z+=u->volley[i].pos.z;
        }
        c.x/=u->volley_n;
        c.y/=u->volley_n;
        c.z/=u->volley_n;
        float floor=(c.z>base.z ? c.z : base.z)+CRUISE_HEIGHT-2.0f;
        want.x+=(c.x-want.x)*0.4f;
        want.y+=(c.y-want.y)*0.4f;
        if (want.z<floor) want.z=floor;
    }
    if (u->phase==DEPART) {
        want=u->fly;
        want.z+=60.0f;
    } else want.z=fmaxf(want.z,clear_floor(u));
    return want;
}

static float cruise_ahead(const Ufo *u) { return u->ahead>0 ? u->ahead : CRUISE_AHEAD; }
static Vec flight_goal(const Ufo *u, float t) { return goal_at(u,t,cruise_ahead(u)); }

// The anti-clipping probe (PID 178 iteration 6: the hull in a highway billboard and in apartment
// balconies). One batch of UFO_CLEAR_PROBES static-geometry rays (flags 1, the roof probe's
// START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE with GET_SHAPE_TEST_RESULT chained in the same
// frame), straight down from CLEAR_TOP to CLEAR_BOTTOM above the player, ignoring the ship: at
// the forward goal (full CRUISE_AHEAD) and at 4 points CLEAR_EDGE m around the goal it flies to
// (pulled in or not). A forward hit above CLEAR_TALL pulls the goal in (PULL_HOLD s); the floor
// rises at once to CLEAR_MARGIN over the highest hit around the hull (the forward one counts
// while the hull is still headed there) and sinks CLEAR_DECAY m/s once clear. Quiet on failure:
// the floor keeps its last value.
static void clearance(Ufo *u, float t) {
    double now=ufo_now();
    u->next_clear=now+CLEAR_PERIOD;
    uint64_t c=u->n.clear_va;
    Vec base=flight_base(u), f=goal_at(u,t,CRUISE_AHEAD), g=goal_at(u,t,cruise_ahead(u));
    Vec at[UFO_CLEAR_PROBES]={f,g,g,g,g};
    at[1].x+=CLEAR_EDGE; at[2].x-=CLEAR_EDGE; at[3].y+=CLEAR_EDGE; at[4].y-=CLEAR_EDGE;
    UfoCall calls[2*UFO_CLEAR_PROBES];
    for (int i=0;i<UFO_CLEAR_PROBES;i++) {
        Vec from={at[i].x,at[i].y,base.z+CLEAR_TOP,0}, to={at[i].x,at[i].y,base.z+CLEAR_BOTTOM,0};
        uint64_t r=c+0x40u*(unsigned)i;
        calls[2*i]=UCALL(U_PROBE,V(from),V(to),1,G(u->ship),4);
        calls[2*i+1]=UCALL(U_RESULT,0,r,r+0x10,r+0x20,r+0x30,0);
        calls[2*i+1].chain=1;
    }
    uint64_t r[2*UFO_CLEAR_PROBES][3];
    uint8_t out[UFO_CLEAR_BYTES];
    if (!ufo_clear_reset(&u->n) || !ufo_batch(&u->n,calls,2*UFO_CLEAR_PROBES,r) ||
        !ufo_read(&u->n,c,out,sizeof out)) return;
    float fx=f.x-g.x, fy=f.y-g.y, top=-INFINITY, fz=-INFINITY;
    bool here=fx*fx+fy*fy<=(CLEAR_EDGE+1.0f)*(CLEAR_EDGE+1.0f);   // the forward point is under the hull
    int hits=0;
    for (int i=0;i<UFO_CLEAR_PROBES;i++) {
        uint32_t hit;
        float z;
        memcpy(&hit,out+0x40*i,4);
        memcpy(&z,out+0x40*i+0x18,4);
        // (a NaN fails the range: PS5's isfinite warns, a _Generic over qualified types)
        if ((int32_t)r[2*i+1][0]!=2 || hit!=1 || !(z>=base.z-50.0f && z<=base.z+CLEAR_TOP+1.0f)) continue;
        hits++;
        if (!i) fz=z;
        if (i || here) top=fmaxf(top,z);
    }
    bool tall=fz>base.z+CLEAR_TALL;
    if (tall) u->pull_until=now+PULL_HOLD;
    float low=base.z+CRUISE_HEIGHT, want=top>-INFINITY ? top+CLEAR_MARGIN : low;
    float z=u->clear_ok ? u->clear_z : low;
    double dt=u->clear_t>0 ? fmin(now-u->clear_t,2.0) : CLEAR_PERIOD;
    z=want>=z ? want : fmaxf(want,z-CLEAR_DECAY*(float)dt);
    u->clear_z=fminf(fmaxf(z,low),base.z+CLEAR_CEIL);
    u->clear_ok=true;
    u->clear_t=now;
    if (tall!=u->clear_tall || (fabsf(u->clear_z-u->clear_logged)>=8.0f && now>=u->clear_log_t+1.0)) {
        phone_log("UFO: clearance floor_dz=%.0f top_dz=%.0f forward_dz=%.0f hits=%d tall=%d ahead=%.0f",
                  u->clear_z-base.z,top>-INFINITY ? top-base.z : -1.0f,fz>-INFINITY ? fz-base.z : -1.0f,
                  hits,tall,cruise_ahead(u));
        u->clear_tall=tall;
        u->clear_logged=u->clear_z;
        u->clear_log_t=now;
    }
}

// The charge tick of a locked volley: each lifted vehicle steered toward LIFT_HEIGHT above
// its lock position (3 m/s per metre short, at most LIFT_VZ, never down), drifting away from
// the player; peds of a lifting style pulled up gently. The sky bolt follows the tick's batch
// (bolt_tick).
static int lift_tick(Ufo *u, UfoCall *calls) {
    int count=0;
    for (int i=0;i<u->volley_n;i++) {
        const UfoTarget *t=&u->volley[i];
        if (t->lifted) {
            Vec v=away(u,t->pos,LIFT_OUT);
            v.z=fminf(LIFT_VZ,fmaxf(0.0f,3.0f*(t->lift_z+LIFT_HEIGHT-t->pos.z)));
            calls[count++]=UCALL(U_VELOCITY,G(t->id),V(v));
        } else if (t->ped && lifting(u)) {
            Vec v={0,0,PED_LIFT_VZ,0};
            calls[count++]=UCALL(U_VELOCITY,G(t->id),V(v));
        }
    }
    return count;
}

// One sky bolt per charge tick in a bolting style, on the next vehicle target that is, at this
// tick's positions (the batch that just returned read the targets and every protected entity),
// still >= 12 m horizontally from all of them: a target that came within 12 m during the charge
// is never struck by lightning (the strike's recheck drops it too). Its own round trip, so its
// positions are at most a frame old. fresh: the protected positions all read this tick.
static void bolt_tick(Ufo *u, bool fresh) {
    if (!fresh || !u->volley_n) return;
    for (int k=0;k<u->volley_n;k++) {
        int i=(u->bolt_k+k)%u->volley_n;
        const UfoTarget *t=&u->volley[i];
        if (t->ped) continue;
        if (!clear_of(&u->lock_g,t->pos)) {
            if (!u->bolt_held) phone_log("UFO: bolt held, target %d within 12 m of a protected entity",i);
            u->bolt_held=true;
            continue;
        }
        UfoCall c=UCALL(U_BOLT,V(t->pos));
        uint64_t r[1][3];
        batch_all(u,&c,1,r);
        u->bolt_k=i+1;
        return;
    }
}

// The story laser (Scene 16, its vehicle section; re-codex-beam\REPORT.md 1): 8 beams, each
// from beside one of the hull's 8 front red lamps (lights 232-239 of the proxy's base light
// set), converging on the target: type 2 scene lights, RGB 255/15/0, intensity 100000,
// volumetric 500, range 40, outer cone 1 deg. These are the 8 beam attachments' hull-local
// positions (re-codex-beam anchors.txt: each within 0.09 m of its lamp).
static const Vec laser_lamps[8]={
    { 4.99f, 7.45f,1.14f,0}, { 4.71f, 6.12f,0.87f,0}, {-4.82f, 7.27f,1.01f,0}, {-4.69f, 5.81f,0.88f,0},
    { 3.00f,11.54f,1.28f,0}, { 4.38f, 9.57f,1.26f,0}, {-3.02f,11.36f,1.24f,0}, {-4.20f, 9.67f,1.21f,0},
};

// Particle assets requested per sortie. USE_PARTICLE_FX_ASSET is one-shot (G06B4F0E0 stores
// it in C31D4CC and every start clears it), so each USE goes in the same batch, right before
// its start. Effects are purely visual: particles only, no data volume, no projectile.
// Bit 0 exp_core (the impact flashes: exp_grd_breach, exp_air_generic_sm), bit 1 anm_css_ufo
// (the story's disintegration on peds), bit 2 anm_puzz_substn (the belly vortex, the emitter
// arc, the secondary sparks). The beam itself is light, not particles (vl_*).
#define FX_ASSETS 3
#define FX_ALL ((1<<FX_ASSETS)-1)
enum { FXA_CORE=1, FXA_CSS=2, FXA_PUZZ=4 };
static const uint32_t fx_assets[FX_ASSETS]={FX_EXP_CORE,FX_CSS_UFO,FX_PUZZ};

static bool beamed(const Ufo *u) {
    return u->style==STYLE_BOLT || u->style==STYLE_PURGE || u->style==STYLE_SCENE16;
}
static bool loops_ready(const Ufo *u) { return u->n.fxl_ok && (u->fx_ready&FXA_PUZZ); }

static double charge_time(const Ufo *u) {
    return lifting(u) ? VOLLEY_CHARGE_LIFT : VOLLEY_CHARGE;
}

// The vortex's merge pulse and the primary lamp's discharge, MERGE_LEAD s before a timed strike
// (not while Scene 16 holds the charge open): at most 3 calls, sent once a volley.
static int pulse_calls(Ufo *u, UfoCall *calls, int *arc) {
    double age=ufo_now()-u->locked, dur=charge_time(u);
    *arc=-1;
    if (u->phase!=CHARGE || !u->locked || u->scene16 || u->fx_pulsed || age<dur-MERGE_LEAD ||
        age>=dur) return 0;
    int count=0;
    if (u->fx_loop[LOOP_VORTEX]>0) calls[count++]=UCALL(U_FX_EVOLVE,(uint64_t)(uint32_t)u->fx_loop[LOOP_VORTEX],FX_MERGE,fbits(1.0f),0);
    if (u->beam_ok && loops_ready(u) && u->fx_loop[LOOP_ARC]<=0) {
        Vec rot=beam_rot(u->beam_d);
        calls[count++]=UCALL(U_FX_USE,FX_PUZZ);
        *arc=count;
        calls[count++]=UCALL(U_FX_LOOP,FX_ARC,V(u->beam_a),V(rot),fbits(ARC_SCALE),0,0,0,0,0);
    }
    return count;
}

// One OP_BATCH per tick (split at the cap): player position, gameplay camera position, then
// the saucer's coordinates and rotation. The camera -> player direction steers the next goal.
// While charging it also samples every target (beam aim, lift control). Before the lock it
// reads the 8 lamps' world positions and the vortex point under the belly right after this
// tick's move (the beams' origins); once locked the hull holds its pose (no move, no spin, so
// every beam stays on its lamp), lift_tick steers the lifted targets and calls the sky bolt,
// and MERGE_LEAD s before the strike the vortex merges and the primary lamp discharges.
static bool hover(Ufo *u) {
    double now=ufo_now();
    if (u->fly_epoch!=u->motion) {
        u->fly=u->start_pos;
        u->fly_v=(Vec){0};
        u->fly_t=now;
        u->fly_epoch=u->motion;
        if (!u->view_x && !u->view_y) u->view_y=1;
    }
    double raw=fmin(fmax(now-u->fly_t,0.0),0.5);
    float dt=(float)fmin(raw,0.25), t=(float)(now-u->started);
    u->fly_t=now;
    bool held=u->phase==CHARGE && (u->locked>0 || u->vl_n>0);   // beams out: keep them on their lamps
    bool placed=u->scene16 && u->s16>=S16_STARTING;                 // the scene holds the hull
    if (!held && !placed && u->phase!=DEPART) {
        float pull=now<u->pull_until ? PULL_AHEAD : CRUISE_AHEAD, ahead=cruise_ahead(u), lim=PULL_RATE*dt;
        u->ahead=ahead+fmaxf(-lim,fminf(lim,pull-ahead));
        if (u->n.clear_va && now>=u->next_clear) clearance(u,t);
    }
    if (held) u->spin_t+=raw;
    else {
        Vec want=flight_goal(u,t), step={want.x-u->fly.x,want.y-u->fly.y,want.z-u->fly.z,0};
        float a=u->phase==DEPART ? 1.0f : 1.0f-expf(-dt/FLY_TAU);
        float cap=(u->phase==DEPART ? 45.0f : FLY_SPEED)*dt;
        step.x*=a; step.y*=a; step.z*=a;
        // Below the floor (a roof or billboard ahead): climb first, a quarter of the way across.
        if (u->phase!=DEPART && u->fly.z<clear_floor(u)-3.0f) { step.x*=0.25f; step.y*=0.25f; }
        float len=sqrtf(step.x*step.x+step.y*step.y+step.z*step.z);
        if (len>cap && len>0) { float k=cap/len; step.x*=k; step.y*=k; step.z*=k; }
        u->fly.x+=step.x; u->fly.y+=step.y; u->fly.z+=step.z;
        if (dt>0) u->fly_v=(Vec){step.x/dt,step.y/dt,step.z/dt,0};
        // Spin about the vertical axis and lean into the horizontal velocity (up to 0.22 rad).
        // The spin clock skips the time the hull held still for a volley.
        float s_t=(float)(t-u->spin_t);
        float yaw=fmodf(u->yaw+s_t*1.1f,6.2831853f); // G04686099 range reduction is in radians.
        float vx=u->fly_v.x, vy=u->fly_v.y, speed=sqrtf(vx*vx+vy*vy);
        float lean=speed>0.1f ? fminf(speed/20.0f,1.0f)*0.22f/speed : 0;
        float ax=-vy*lean, ay=vx*lean, c=cosf(yaw), s=sinf(yaw);
        u->rot=(Vec){0.06f*cosf(s_t)+c*ax+s*ay,-0.06f*sinf(s_t)-s*ax+c*ay,yaw,0};
    }
    enum { MAX=4+2*UFO_VOLLEY+3+2+9 };
    _Static_assert(8+1<=UFO_VOLLEY+3+9, "the lamp and belly reads fit where lift_tick, the pulse and the guards go");
    UfoCall calls[MAX]={
        UCALL(U_POS,G(u->player),0),
        UCALL(U_CAM),
    };
    int count=2, track=-1, lamps=-1, arc=-1, guard=-1, clock=-1;
    bool pulse=false;
    // Once Scene 16 is started the scene places the hull: no move, no turn.
    if (!placed) {
        calls[count++]=UCALL(U_MOVE,G(u->ship),V(u->fly),0,0,0,0,fbits(-1.0f));
        calls[count++]=UCALL(U_TURN,G(u->ship),V(u->rot),2,0);
    }
    if (u->phase==CHARGE && u->volley_n>0) {
        // Follow the volley's targets while charging (their positions aim the beams).
        track=count;
        for (int i=0;i<u->volley_n;i++) calls[count++]=UCALL(U_POS,G(u->volley[i].id),0);
        if (u->locked) {
            count+=lift_tick(u,calls+count);
            if (bolting(u)) {
                // Every protected entity again, for the bolt after this batch.
                guard=count;
                for (int i=0;i<u->lock_g.count;i++) calls[count++]=UCALL(U_POS,G(u->lock_g.ids[i]),0);
            }
            int n=pulse_calls(u,calls+count,&arc);
            if (arc>=0) arc+=count;
            count+=n;
            pulse=n>0;
        } else {
            lamps=count;
            const Vec drop={0,0,-VORTEX_DROP,0};
            for (int j=0;j<8;j++) calls[count++]=UCALL(U_WORLD_OFFSET,G(u->ship),V(laser_lamps[j]));
            calls[count++]=UCALL(U_WORLD_OFFSET,G(u->ship),V(drop));
        }
    }
    if (now>=u->next_glow) {
        // Absolute intensity on every instanced light (G06B86F00 -> +2C of each private copy).
        // Re-applied because a light rebuild (registration, light set change) drops the copies.
        // The level of the hour's band (the hour read here takes effect at the next glow).
        const Band *b=&bands[u->band];
        float level=u->phase==CHARGE && u->locked ? b->charge : b->cruise;
        calls[count++]=UCALL(U_LIGHT_POWER,G(u->ship),fbits(level));
        if (u->n.clock_ok) {
            clock=count;
            calls[count++]=UCALL(U_CLOCK);
        }
        u->next_glow=now+0.4;
    }
    uint64_t ret[MAX][3];
    if (!batch_all(u,calls,count,ret)) return false;
    if (track>=0) {
        for (int i=0;i<u->volley_n;i++) {
            Vec q=vec_of(ret[track+i]);
            if (finite_vec(q)) u->volley[i].pos=q;
        }
    }
    if (lamps>=0) {
        // A lamp counts only where the hull is: a zero vector means the entity was not found.
        u->emit_ok=0;
        for (int j=0;j<9;j++) {
            Vec q=vec_of(ret[lamps+j]);
            bool ok=finite_vec(q) && (q.x || q.y || q.z) && distance2(q,u->fly)<=20.0f*20.0f;
            if (j==8) {
                u->belly=q;
                u->belly_ok=ok;
            } else if (ok) {
                u->emit[j]=q;
                u->emit_ok|=1<<j;
            }
        }
    }
    if (pulse) {
        u->fx_pulsed=true;
        if (arc>=0 && (int32_t)ret[arc][0]>0) u->fx_loop[LOOP_ARC]=(int32_t)ret[arc][0];
    }
    if (clock>=0) set_hour(u,true,ret[clock][0]);
    if (guard>=0) {
        bool fresh=true;
        for (int i=0;i<u->lock_g.count;i++) {
            Vec q=vec_of(ret[guard+i]);
            if (finite_vec(q)) u->lock_g.pos[i]=q; else fresh=false;
        }
        bolt_tick(u,fresh);
    }
    Vec p, cam;
    memcpy(&p,ret[0],sizeof p);
    memcpy(&cam,ret[1],sizeof cam);
    if (fabsf(p.x)<100000 && fabsf(p.y)<100000 && fabsf(p.z)<100000) {
        p.pad=0;
        u->ppos=p;
        u->ppos_ok=true;
        float dx=p.x-cam.x, dy=p.y-cam.y, d=sqrtf(dx*dx+dy*dy);
        if (d>0.75f && d<60.0f) { // first person or a detached camera: keep the last heading
            float b=1.0f-expf(-dt/0.6f), nx=u->view_x+(dx/d-u->view_x)*b, ny=u->view_y+(dy/d-u->view_y)*b;
            float m=sqrtf(nx*nx+ny*ny);
            if (m>0.2f) { u->view_x=nx/m; u->view_y=ny/m; }
        }
    }
    return true;
}

static void fx_poll(Ufo *u) {
    if (!u->fx_requested || u->fx_ready==FX_ALL || ufo_now()<u->next_fx) return;
    UfoCall calls[FX_ASSETS];
    int index[FX_ASSETS], count=0;
    for (int i=0;i<FX_ASSETS;i++) if (!(u->fx_ready>>i&1)) {
        index[count]=i;
        calls[count++]=UCALL(U_FX_LOADED,fx_assets[i]);
    }
    uint64_t ret[FX_ASSETS][3];
    if (count && ufo_batch(&u->n,calls,count,ret))
        for (int i=0;i<count;i++) if ((uint32_t)ret[i][0]) u->fx_ready|=1<<index[i];
    double now=ufo_now();
    if (u->fx_ready!=FX_ALL && !u->fx_logged && now-u->fx_since>=5.0) {
        for (int i=0;i<FX_ASSETS;i++) if (!(u->fx_ready>>i&1))
            phone_log("UFO: particle asset %08x not loaded after %.1f s",fx_assets[i],now-u->fx_since);
        u->fx_logged=true;
    }
    u->next_fx=now+0.5;
}

// The aim point of a target: its centre, raised in a lifting style (it rises into the beam's end).
static Vec aim_point(const Ufo *u, const UfoTarget *t) {
    Vec b=t->pos;
    bool lift=lifting(u);
    b.z+=t->ped ? 0.9f+(lift ? PED_AIM : 0) : 1.0f+(lift && !t->airborne ? LIFT_AIM : 0);
    b.pad=0;
    return b;
}

// The beams of this volley (only: one volley index, else the first BEAM_MAX targets, the
// queue's priority order), from the lamps read before the lock (the belly without them).
static int plan_beams(Ufo *u, int only, UfoBeam plan[BEAM_MAX]) {
    Vec aims[BEAM_MAX], belly=u->fly;
    int targets[BEAM_MAX], n=0;
    belly.z-=BELLY_DROP;
    for (int i=0;i<u->volley_n && n<BEAM_MAX;i++) {
        if (only>=0 && i!=only) continue;
        aims[n]=aim_point(u,&u->volley[i]);
        targets[n++]=i;
    }
    int made=beam_plan(u->emit,u->emit_ok,belly,aims,targets,n,plan);
    u->beam_ok=made>0;
    if (made) {
        u->beam_a=plan[0].a;
        u->beam_d=plan[0].d;
        u->beam_dist=plan[0].dist;
    }
    return made;
}

// Logs whether any built-in preset (H+10, VL_PRESET_SIZE each, flags at +0x150) is volumetric
// by itself (the lights here use none: their own values, patched).
static void vl_presets_log(Ufo *u, const VlMgr *m) {
    int vol=0, first=-1, n=m->npresets<32 ? m->npresets : 32;
    uint32_t flags0=0;
    for (int p=0;p<n && vl_addr(m->presets);p++) {
        uint32_t f;
        if (!ufo_read(&u->n,m->presets+(uint64_t)p*VL_PRESET_SIZE+VL_PRESET_FLAGS,&f,4)) break;
        if (!p) flags0=f;
        if (f&VL_FLAG_VOLUME) { vol++; if (first<0) first=p; }
    }
    phone_log("UFO: vlight presets=%u read=%d volumetric=%d first=%d flags0=0x%x",m->npresets,n,vol,first,flags0);
}

// Whether this volley may create managed lights: its handlers verified, a manager, not in photo
// mode (H+0 == 2) and no row active (photo mode's lights or anyone's: never touched, never
// counted on). The manager is logged once a sortie, a skip whenever its reason changes.
static bool vl_guard(Ufo *u, VlMgr *m) {
    const char *why=NULL;
    int active=-2;
    memset(m,0,sizeof *m);
    if (!u->n.vl_ok) why="handlers";
    else if (!vl_manager(u,m)) why="unreadable";
    else if (!m->h) why="no_manager";
    else if (m->state==2) why="photo_mode";
    else if ((active=vl_active(u,m))<0) why="rows";
    else if (active>0) why="in_use";
    if (m->h && !u->vl_logged) {
        phone_log("UFO: vlight mgr=0x%llx state=%u presets=%u active=%d carrier=0x%x rows=%u/%u deferred=%u flush=%s",
                  (unsigned long long)m->h,m->state,m->npresets,active,m->carrier,m->len,m->cap,m->deferred,
                  u->n.flush_ok ? "on" : "off");
        vl_presets_log(u,m);
        u->vl_logged=true;
    }
    if (why && why!=u->vl_why)
        phone_log("UFO: vlight skip reason=%s mgr=0x%llx state=%u active=%d",why,(unsigned long long)m->h,m->state,active);
    u->vl_why=why;
    return !why;
}

// The setters of one row (hidden first, shown last: a row the engine task picks up between two
// of them stays dark): no preset (its own intensity), type, where, colour, how bright. A spot
// from the lamp end along the beam; the capsule centred on the beam, as long as it.
static int vl_row_calls(UfoCall *c, int32_t i, int kind, const UfoBeam *b, const Band *e, Vec *pos) {
    uint64_t x=(uint64_t)i;
    int n=0;
    *pos=kind==1 ? b->a : (Vec){(b->a.x+b->b.x)*0.5f,(b->a.y+b->b.y)*0.5f,(b->a.z+b->b.z)*0.5f,0};
    c[n++]=UCALL(U_VL_SHOW,x,0);
    c[n++]=UCALL(U_VL_PRESET,x,VL_NO_PRESET);
    c[n++]=UCALL(U_VL_TYPE,x,(uint64_t)kind);
    c[n++]=UCALL(U_VL_POS,x,V(*pos));
    c[n++]=UCALL(U_VL_DIR,x,V(b->d));
    c[n++]=UCALL(U_VL_TAN,x,V(b->t));
    if (kind==1) {
        float range=fminf(140.0f,fmaxf(45.0f,b->dist*1.15f+4.0f));
        c[n++]=UCALL(U_VL_RANGE,x,fbits(range));
        c[n++]=UCALL(U_VL_INNER,x,fbits(DEG(e->spot_inner)));
        c[n++]=UCALL(U_VL_OUTER,x,fbits(DEG(e->spot_outer)));
        c[n++]=UCALL(U_VL_RGB,x,V(vl_spot_rgb));
        c[n++]=UCALL(U_VL_POWER,x,fbits(e->spot_power));
    } else {
        c[n++]=UCALL(U_VL_RANGE,x,fbits(e->core_radius));
        c[n++]=UCALL(U_VL_WIDTH,x,fbits(e->core_width));
        c[n++]=UCALL(U_VL_LENGTH,x,fbits(b->dist));
        c[n++]=UCALL(U_VL_RGB,x,V(vl_core_rgb));
        c[n++]=UCALL(U_VL_POWER,x,fbits(e->core_power));
    }
    c[n++]=UCALL(U_VL_SHOW,x,1);
    return n;
}
#define VL_ROW_CALLS 12

static void vl_settle(Ufo *u);

// ---- Iteration 11: the carrier follows the player (ufo_natives.h UFO_VL_POOL) ----
// Moved only when farther than this from the player: the carrier is made at the player, and nearer
// it stays drawn with the player's own sector.
#define VL_MOVE_DIST 60.0f

// The engine's encoding at carrier+70 (G06785190 0678535B..067853AD): x/32 and y/32 truncated
// toward zero as int16 sectors at +7C/+7E, the remainders at +70/+74, z at +78. Exact both ways
// (vl_decode): sector * 32 is exact and the remainder is a difference of two floats under 32 apart.
static void vl_encode(Vec p, uint8_t at[16]) {
    int16_t sx=(int16_t)truncf(p.x/UFO_VL_SECTOR), sy=(int16_t)truncf(p.y/UFO_VL_SECTOR);
    float fx=p.x-(float)sx*UFO_VL_SECTOR, fy=p.y-(float)sy*UFO_VL_SECTOR;
    memcpy(at,&fx,4);
    memcpy(at+4,&fy,4);
    memcpy(at+8,&p.z,4);
    memcpy(at+12,&sx,2);
    memcpy(at+14,&sy,2);
}
// Its decode (067851FE..0678522D, the S origin): sector * 32 + remainder, z as it is.
static Vec vl_decode(const uint8_t at[16]) {
    float fx, fy, z;
    int16_t sx, sy;
    memcpy(&fx,at,4);
    memcpy(&fy,at+4,4);
    memcpy(&z,at+8,4);
    memcpy(&sx,at+12,2);
    memcpy(&sy,at+14,2);
    return (Vec){(float)sx*UFO_VL_SECTOR+fx,(float)sy*UFO_VL_SECTOR+fy,z,0};
}

// The carrier handle h names, looked up as the task does (pool slot, generation), and where it is.
static bool vl_carrier(Ufo *u, uint32_t h, Vec *pos) {
    uint64_t pool, base, flags_va;
    uint8_t b[VL_POOL_BYTES], at[16];
    uint32_t i=h&0x1ffff, stride, mask, flags;
    if (!u->n.move_ok || i==0x1ffff || !ufo_read(&u->n,UFO_VL_POOL,&pool,8) || !vl_addr(pool) ||
        !ufo_read(&u->n,pool,b,sizeof b)) return false;
    memcpy(&base,b+VL_POOL_BASE,8);
    memcpy(&stride,b+VL_POOL_STRIDE,4);
    memcpy(&flags_va,b+VL_POOL_FLAGS,8);
    memcpy(&mask,b+VL_POOL_MASK,4);
    if (base<0x400000 || flags_va<0x400000 || !ufo_read(&u->n,flags_va+(uint64_t)i*4,&flags,4) ||
        (~flags&mask) || (flags&0x7fe0000u)!=(h&0xfffe0000u) ||
        !ufo_read(&u->n,base+(uint32_t)(i*stride)+VL_CARRIER_POS,at,16)) return false;
    *pos=vl_decode(at);
    return finite_vec(*pos);
}

// The rows not deleted in m, each a configured row of this volley still as written: their count,
// -1 if one is anyone else's (or unreadable).
static int vl_live_ours(Ufo *u, const VlMgr *m) {
    if (m->len>VL_SCAN || m->len>m->cap) return -1;
    int n=0;
    for (uint32_t i=0;i<m->len;i++) {
        uint8_t row[VL_ROW];
        if (vl_row(u,m,(int32_t)i,row)!=1) return -1;
        if (row[VL_M_DELETED]) continue;
        int k=0;
        while (k<UFO_VLIGHTS && u->vl_idx[k]!=(int32_t)i) k++;
        if (k==UFO_VLIGHTS || !(u->vl_set>>k&1) || !vl_mine(u,k,row)) return -1;
        n++;
    }
    return n;
}

// The lock's engine task (vl_adopt). The carrier stays where the session's first light was made
// (ufo_natives.h UFO_VL_POOL): farther than VL_MOVE_DIST from the player it is first moved to the
// player, in the same script-thread call as the task (OP_VL_MOVE), so the task rebuilds every S
// around it and re-registers it there. Never in photo mode, never with a deferred entry or a live
// row that is not this volley's: then the carrier is kept (logged) and the task runs as before.
static int vl_lock_flush(Ufo *u) {
    Vec me=u->ppos_ok ? u->ppos : u->lock_g.pos[0], at;
    VlMgr m;
    int flush=0;
    bool done=false;
    u->vl_moved=0;
    u->vl_carrier_d=-1;
    bool known=u->n.move_ok && finite_vec(me) && vl_manager(u,&m) && m.h==u->vl_mgr && m.state!=2 &&
               vl_carrier(u,m.carrier,&at);
    float d=known ? sqrtf(distance2(at,me)) : 0;
    if (known && d>VL_MOVE_DIST) {
        const char *why=NULL;
        int live=0;
        if (m.deferred) why="deferred";
        else if ((live=vl_live_ours(u,&m))<=0) why="foreign";
        else {
            uint8_t enc[16];
            vl_encode(me,enc);
            flush=ufo_vl_move(&u->n,m.carrier,(uint32_t)live,enc);
            // Moved, or refused as a flush would be (no manager, photo mode, the round trip failed).
            done=flush==VL_FLUSH_RAN || flush==VL_FLUSH_NO_MANAGER || flush==VL_FLUSH_PHOTO || flush<0;
            u->vl_moved=flush==VL_FLUSH_RAN;
            if (!done) why=flush==VL_MOVE_CARRIER ? "carrier" : flush==VL_MOVE_ROWS ? "rows" :
                           flush==VL_MOVE_CLEAN ? "clean" : "off";
        }
        if (why) phone_log("UFO: vlight carrier kept reason=%s carrier=0x%x d=%.0f",why,m.carrier,d);
        else phone_log("UFO: vlight carrier move carrier=0x%x from=%.0f,%.0f,%.0f d=%.0f rows=%d status=%d",
                       m.carrier,at.x,at.y,at.z,d,live,flush);
    }
    if (!done) flush=ufo_vl_flush(&u->n);
    if (u->n.move_ok && finite_vec(me) && vl_manager(u,&m) && m.h==u->vl_mgr && vl_carrier(u,m.carrier,&at))
        u->vl_carrier_d=sqrtf(distance2(at,me));
    return flush;
}

// Takes the indices the creates returned (ret, creates of them: one spot per beam, then the
// primary's capsule) as this volley's rows, once the manager is still m and each index is in
// range, distinct and not deleted; then configures them in the hour's band, runs the engine task
// once (the frame graph does not in free roam: OP_VL_FLUSH) and makes them volumetric right away
// (vl_settle; without the flush the charge ticks keep waiting for the engine). False only if the
// setters' round trip failed (the rows stay listed for the cleanup).
#if defined(__GNUC__) || defined(__clang__)
#define UFO_NOINLINE __attribute__((noinline))
#else
#define UFO_NOINLINE
#endif

static UFO_NOINLINE bool vl_adopt(Ufo *u, const VlMgr *m, const UfoBeam *plan, int nb, const uint64_t (*ret)[3], int creates) {
    VlMgr now;
    if (!vl_manager(u,&now) || now.h!=m->h) {
        phone_log("UFO: vlight manager changed during the create (%llx -> %llx), rows left alone",
                  (unsigned long long)m->h,(unsigned long long)now.h);
        return true;
    }
    vl_forget(u);
    u->vl_mgr=now.h;
    u->vl_band=u->band;
    int bad=0;
    for (int k=0;k<creates && k<UFO_VLIGHTS;k++) {
        uint64_t v=ret[k][0];
        int32_t i=v<now.len ? (int32_t)v : -1;
        uint8_t row[VL_ROW];
        for (int j=0;j<k && i>=0;j++) if (u->vl_idx[j]==i) i=-1;
        if (i>=0 && (vl_row(u,&now,i,row)!=1 || row[VL_M_DELETED])) i=-1;
        if (i<0) { bad++; continue; }
        u->vl_idx[k]=i;
        u->vl_kind[k]=k<nb ? 1 : 2;
        u->vl_n++;
    }
    if (bad) phone_log("UFO: vlight %d of %d creates unusable (rows=%u)",bad,creates,now.len);
    UfoCall calls[UFO_VLIGHTS*VL_ROW_CALLS];
    uint64_t r[UFO_VLIGHTS*VL_ROW_CALLS][3];
    Vec pos[UFO_VLIGHTS];
    int count=0, set=0, spots=0;
    for (int k=0;k<UFO_VLIGHTS;k++) {
        if (u->vl_idx[k]<0) continue;
        const UfoBeam *b=k<nb ? &plan[k] : &plan[0];
        count+=vl_row_calls(calls+count,u->vl_idx[k],u->vl_kind[k],b,&bands[u->vl_band],&pos[k]);
        set|=1<<k;
        spots+=u->vl_kind[k]==1;
    }
    if (!count) return true;
    if (!batch_all(u,calls,count,r)) {
        phone_log("UFO: vlight setters failed n=%d",u->vl_n);
        return false;
    }
    for (int k=0;k<UFO_VLIGHTS;k++) if (set>>k&1) u->vl_pos[k]=pos[k];
    u->vl_set=set;
    u->vl_spots=spots;
    u->vl_t=ufo_now();
    u->vl_done=false;
    u->vl_flush=vl_lock_flush(u);
    if (u->vl_flush==VL_FLUSH_RAN) vl_settle(u);
    return true;
}

// The calls that create this volley's rows (after vl_guard): nb spots, then one capsule.
static int vl_create_calls(int nb, UfoCall *calls) {
    int n=nb>0 ? nb+1 : 0;
    for (int k=0;k<n;k++) calls[k]=UCALL(U_VL_CREATE);
    return n;
}

// The vortex under the belly (2 calls: USE then the looped start, whose handle is kept).
static int vortex_calls(const Ufo *u, UfoCall *calls) {
    if (!loops_ready(u) || u->fx_loop[LOOP_VORTEX]>0) return 0;
    Vec at=u->belly, rot={1.5707963f,0,0,0};
    if (!u->belly_ok) { at=u->fly; at.z-=VORTEX_DROP; }
    at.pad=0;
    calls[0]=UCALL(U_FX_USE,FX_PUZZ);
    calls[1]=UCALL(U_FX_LOOP,FX_PORTAL,V(at),V(rot),fbits(VORTEX_SCALE),0,0,0,0,0);
    return 2;
}

// Once the engine task (G06785190, run by vl_adopt's flush) has rebuilt each configured row (both
// dirty bytes clear) its source light S = [M+88] holds the row as written, rebuilt from scratch:
// the volumetric fields of the volley's band are patched into it then (volOuterExponent,
// volIntensity, volSizeScale, volOuterIntensity, the 1000h flag last), each read back, after
// checking the row is ours and S holds the render type its managed type maps to (2 spot, 4
// capsule). The flags hold until the row is next made dirty: never, before its release (whose
// flush turns it off). Gives the task VL_SETTLE_MAX s; logs the outcome once.
static void vl_settle(Ufo *u) {
    double now=ufo_now();
    VlMgr m;
    int pending=0, ok=0, vol=0, spots=0, caps=0;
    struct { int k; uint8_t d0, d1, rtype; uint64_t s; uint32_t before, after; float v; } first={-1,0,0,0,0,0,0,0};
    bool mgr=vl_manager(u,&m) && m.h==u->vl_mgr;
    for (int k=0;mgr && k<UFO_VLIGHTS;k++) {
        int32_t i=u->vl_idx[k];
        if (i<0 || !(u->vl_set>>k&1)) continue;
        spots+=u->vl_kind[k]==1;
        caps+=u->vl_kind[k]==2;
        if (u->vl_vol[k]) { ok++; vol++; continue; }
        uint8_t row[VL_ROW], s[VL_S_BYTES];
        if (vl_row(u,&m,i,row)!=1) { pending++; continue; }
        if (!vl_mine(u,k,row)) continue;
        uint64_t sp;
        memcpy(&sp,row+VL_M_SOURCE,8);
        if (first.k<0) { first.k=k; first.d0=row[VL_M_DIRTY]; first.d1=row[VL_M_DIRTY+1]; first.s=sp; }
        if (row[VL_M_DIRTY] || row[VL_M_DIRTY+1]) { pending++; continue; }
        ok++;
        if (sp<0x400000 || sp>UINT64_C(0x7fffffffffff) || (sp&3) || !ufo_read(&u->n,sp,s,sizeof s)) continue;
        uint32_t flags;
        memcpy(&flags,s+VL_S_FLAGS,4);
        uint8_t rtype=s[VL_S_RTYPE];
        bool spot=u->vl_kind[k]==1;
        const Band *e=&bands[u->vl_band];
        float exp=1.0f, v=spot ? e->spot_vol : e->core_vol, size=spot ? e->spot_size : e->core_size, outer=1.0f;
        uint32_t set=flags|VL_FLAG_VOLUME;
        bool good=rtype==(spot ? 2 : 4) &&
                  ufo_poke(&u->n,sp+VL_S_OUTER_EXP,&exp,4) && ufo_poke(&u->n,sp+VL_S_VOL,&v,4) &&
                  ufo_poke(&u->n,sp+VL_S_VOL_SIZE,&size,4) && ufo_poke(&u->n,sp+VL_S_OUTER,&outer,4) &&
                  ufo_poke(&u->n,sp+VL_S_FLAGS,&set,4);
        if (first.k==k) {
            first.rtype=rtype; first.before=flags; first.after=good ? set : flags; first.v=good ? v : 0;
        }
        if (good) { u->vl_vol[k]=true; vol++; }
    }
    u->vl_tries++;
    if (mgr && pending && now-u->vl_t<VL_SETTLE_MAX) return;   // the engine task has not run yet
    u->vl_done=true;
    u->vl_dirty_ok=ok;
    u->vl_svol=vol;
    phone_log("UFO: vlight lock count=%d spots=%d caps=%d dirty_ok=%d s_vol=%d mode=%s tries=%d ms=%d flush=%d "
              "hour=%d band=%s carrier_d=%.0f moved=%d%s",
              u->vl_n,spots,caps,ok,vol,style_names[u->style],u->vl_tries,(int)((now-u->vl_t)*1000+0.5),
              u->vl_flush,u->hour,bands[u->vl_band].name,u->vl_carrier_d,u->vl_moved,mgr ? "" : " manager=changed");
    if (first.k>=0)
        phone_log("UFO: vlight idx=%d dirty=%u/%u s=0x%llx rtype=%u flags=0x%x->0x%x vol=%.0f dist=%.1f",
                  u->vl_idx[first.k],first.d0,first.d1,(unsigned long long)first.s,first.rtype,first.before,
                  first.after,first.v,u->beam_dist);
}

// Sample fresh hull lamps and live target positions, then create and light the volley's
// managed volumetric beams right now (used when Scene 16 enters its vehicle beam or falls back,
// so moving vehicles are hit at their current position instead of where they were 1-2 s earlier).
static UFO_NOINLINE void vl_fire_beams(Ufo *u) {
    if (u->vl_n || !beamed(u) || u->volley_n<=0) return;
    UfoBeam plan[BEAM_MAX];
    VlMgr m;
    enum { MAX=1+8+UFO_VOLLEY+2+UFO_VLIGHTS };
    UfoCall calls[MAX];
    uint64_t r[MAX][3];
    int count=0, ship_at=count;
    calls[count++]=UCALL(U_POS,G(u->ship),0);
    int lamps_at=count;
    for (int j=0;j<8;j++) calls[count++]=UCALL(U_WORLD_OFFSET,G(u->ship),V(laser_lamps[j]));
    int pos_at=count;
    for (int i=0;i<u->volley_n;i++) calls[count++]=UCALL(U_POS,G(u->volley[i].id),0);
    int v=vortex_calls(u,calls+count), vortex=v ? count+1 : -1;
    count+=v;
    int nb=u->volley_n<BEAM_MAX ? u->volley_n : BEAM_MAX;
    int at=count, creates=nb && vl_guard(u,&m) ? vl_create_calls(nb,calls+count) : 0;
    count+=creates;
    if (!batch_all(u,calls,count,r)) return;
    Vec sp=vec_of(r[ship_at]);
    if (finite_vec(sp)) u->fly=sp;
    u->emit_ok=0;
    for (int j=0;j<8;j++) {
        Vec q=vec_of(r[lamps_at+j]);
        if (finite_vec(q) && (q.x || q.y || q.z) && distance2(q,u->fly)<=20.0f*20.0f) {
            u->emit[j]=q;
            u->emit_ok|=1<<j;
        }
    }
    for (int i=0;i<u->volley_n;i++) {
        Vec q=vec_of(r[pos_at+i]);
        if (finite_vec(q)) u->volley[i].pos=q;
    }
    if (vortex>=0 && (int32_t)r[vortex][0]>0) u->fx_loop[LOOP_VORTEX]=(int32_t)r[vortex][0];
    if (creates) {
        int made=plan_beams(u,-1,plan);
        if (made>0) vl_adopt(u,&m,plan,made,(const uint64_t (*)[3])(r+at),creates);
    }
}

// Scene 16 failed or ended before its vehicle beam: refresh live target positions, slam on the
// managed-light beams and vortex, and strike VOLLEY_CHARGE s later.
static void scene16_fallback(Ufo *u, Guid car) {
    (void)car;
    vl_fire_beams(u);
    u->locked=ufo_now();
    u->fx_pulsed=false;
    phone_log("UFO: scene16 fallback beams=%d vlights=%d vortex=%d",u->vl_spots,u->vl_n,u->fx_loop[LOOP_VORTEX]>0);
}

// 剧情光束: the story laser on the volley's primary vehicle, the first ground vehicle target (the
// lock check passed it: in range, >= 12 m horizontally from everything protected, no mission
// entity, every occupant hostile). The private scene 142F661F gets its origin at the vehicle (a
// first migration of the story's placement: no Scene 7 basis to carry over) but never more than
// 30 m under the clearance floor (the story places the hull about 30 m over its origin; its 8
// lights follow the bound vehicle wherever the origin is), the ship and the vehicle bound to
// their roles (rc 0 or 2), then Load, the story's order. No distance gate: the hull's distance to
// the vehicle and its whole GUID (hi:lo) are logged. Any step failing closes it and the volley
// goes on with its managed-light beams; once open it is closed at the strike, a cancel, a recall
// or teardown.
static bool scene16_open(Ufo *u) {
    int p=-1;
    for (int i=0;i<u->volley_n && p<0;i++) if (!u->volley[i].ped && !u->volley[i].airborne) p=i;
    if (p<0) return false;
    const UfoTarget *t=&u->volley[p];
    Vec rot={0}, origin=t->pos;
    origin.z=fmaxf(t->pos.z,clear_floor(u)-30.0f);
    uint64_t rc_ship=1, rc_car=1;
    const char *step=NULL;
    if (!ufo_create_scene(&u->n,S16_SCENE,S_SCENE16,&u->scene16)) step="create";
    else if (!NC(U_ORIGIN,NULL,u->scene16,V(origin),V(rot),2)) step="origin";
    else if (!NC(U_BIND,&rc_ship,u->scene16,S16_SHIP,G(u->ship),0) || !scene_rc_ok(rc_ship)) step="bind_ship";
    else if (!NC(U_BIND,&rc_car,u->scene16,S16_CAR,G(t->id),0) || !scene_rc_ok(rc_car)) step="bind_vehicle";
    else if (!NC(U_LOAD,NULL,u->scene16)) step="load";
    float x=u->fly.x-t->pos.x, y=u->fly.y-t->pos.y, z=u->fly.z-t->pos.z;
    phone_log("UFO: scene16 %s%s vehicle=%016llx:%016llx dist_xy=%.1f dist_3d=%.1f origin_dz=%.1f rc=%llu/%llu",
              step ? "fail step=" : "open",step ? step : "",(unsigned long long)t->id.hi,(unsigned long long)t->id.lo,
              sqrtf(x*x+y*y),sqrtf(x*x+y*y+z*z),origin.z-t->pos.z,(unsigned long long)rc_ship,(unsigned long long)rc_car);
    if (step) {
        close_scene16(u);
        return false;
    }
    u->s16=S16_LOADING;
    u->s16_target=t->id;
    u->s16_since=u->s16_t0=u->s16_load=ufo_now();
    u->s16_fire=0;
    u->s16_vseen=false;
    u->s16_bits=-1;
    return true;
}

// The laser sounds follow what is on screen (PID 178 iteration 6: "每个特效都有射激光的声音，很
// 违和"): the charge (slot 1) once a volley's lasers are out, the impact (slot 2) at the strike
// of a volley that had them. 反重力 never plays either (its hum, the mid-air blast and the shake
// carry it); 双满贯 plays no charge (lift and thunder) and the impact only with beams; 激光天雷
// both, only with beams (thunder alone stays thunder); 剧情光束 the charge at a lock with beams
// or at b_fire, the impact at the strike when it had beams or fired.
static bool laser_charge(const Ufo *u) {
    return !u->laser_sfx && u->vl_spots>0 && (u->style==STYLE_BOLT || u->style==STYLE_SCENE16);
}
static bool laser_impact(const Ufo *u, int beams, bool story) {
    if (u->style==STYLE_LIFT) return false;
    return beams>0 || (u->style==STYLE_SCENE16 && story);
}

static bool fire16(Ufo *u) {
    if (!NC(U_BOOL,NULL,u->scene16,S16_FIRE,1,0)) return false;
    u->s16=S16_FIRED;
    u->s16_fire=u->s16_since=ufo_now();
    if (!u->laser_sfx) {   // the story laser charges: its sound with it
        audio(u,1);
        u->laser_sfx=true;
    }
    return true;
}

// One charge tick of Scene 16: its state in one round trip (loaded, running, the preheat and
// vehicle beam sections, finished, the hull's position), then at most one step, each taken only
// once the engine confirmed the last: Start once loaded; s_target = vehicle once running; after
// a re-prepare (rc 2) loaded and running again; b_fire once. Every change is logged. It holds
// through the vehicle beam section (at most S16_FIRE_MAX s for it to begin, S16_BEAM_MAX s in
// all). 1: keep charging (after a failure too: the scene is closed, its vehicle beamed by managed
// lights instead and the charge timed from there); 0: strike now; -1: the round trip failed.
// load_ms runs from the Load call, lock_ms from the lock (the fallback resets neither).
static int scene16_step(Ufo *u) {
    uint64_t h=u->scene16, rc=1;
    int car=-1;
    for (int i=0;i<u->volley_n && car<0;i++) if (same(u->volley[i].id,u->s16_target)) car=i;
    UfoCall calls[6]={
        UCALL(U_READY,h,0),
        UCALL(U_RUNNING,h,0),
        UCALL(U_SECTION,h,S16_PREHEAT,1),
        UCALL(U_SECTION,h,S16_BEAM,1),
        UCALL(U_FINISHED,h,0),
        UCALL(U_POS,G(u->ship),0),
    };
    uint64_t r[6][3];
    if (!ufo_batch(&u->n,calls,6,r)) return -1;
    double now=ufo_now(), age=now-u->s16_since;
    bool ready=(uint32_t)r[0][0], running=(uint32_t)r[1][0], preheat=(uint32_t)r[2][0];
    bool beam=(uint32_t)r[3][0], finished=(uint32_t)r[4][0];
    Vec ship=vec_of(r[5]), at=car>=0 ? u->volley[car].pos : ship;
    int bits=ready|running<<1|preheat<<2|beam<<3|finished<<4|u->s16<<5;
    if (bits!=u->s16_bits) {
        float x=ship.x-at.x, y=ship.y-at.y, z=ship.z-at.z;
        phone_log("UFO: scene16 state=%s ready=%d running=%d preheat=%d vehicle=%d finished=%d dist_xy=%.1f dist_3d=%.1f "
                  "load_ms=%d lock_ms=%d",s16_names[u->s16],ready,running,preheat,beam,finished,sqrtf(x*x+y*y),
                  sqrtf(x*x+y*y+z*z),(int)((now-u->s16_load)*1000+0.5),(int)((now-u->s16_t0)*1000+0.5));
        u->s16_bits=bits;
    }
    const char *fail=NULL;
    switch (u->s16) {
    case S16_LOADING:
        if (ready) {
            if (NC(U_START,NULL,h)) {
                u->s16=S16_STARTING;
                u->s16_since=now;
            } else fail="start";
        } else if (age>=S16_LOAD_MAX) fail="load_timeout";
        break;
    case S16_STARTING:
        if (finished) fail="finished";
        else if (running) {
            if (!NC(U_STRING,&rc,h,S16_TARGET,S16_VEHICLE,0) || !scene_rc_ok(rc)) fail="string";
            else if ((uint32_t)rc==2) {
                u->s16=S16_REPREP;      // re-prepare: loaded and running again before b_fire
                u->s16_since=now;
            } else if (!fire16(u)) fail="fire";
        } else if (age>=S16_RUN_MAX) fail="run_timeout";
        break;
    case S16_REPREP:
        if (finished) fail="finished";
        else if (ready && running) {
            if (!fire16(u)) fail="fire";
        } else if (age>=S16_RUN_MAX) fail="reprepare_timeout";
        break;
    default: {
        double fired=now-u->s16_fire;
        if (beam && !u->s16_vseen) {
            u->s16_vseen=true;
            vl_fire_beams(u);
        }
        bool hold_done=u->s16_vseen && u->vl_n && ufo_now()-u->vl_t>=S16_BEAM_HOLD;
        if ((u->s16_vseen && (!beam || hold_done)) || finished || !running ||
            (!u->s16_vseen && fired>=S16_FIRE_MAX) || fired>=S16_BEAM_MAX) {
            phone_log("UFO: scene16 beam done vehicle_seen=%d finished=%d running=%d fired_ms=%d",
                      u->s16_vseen,finished,running,(int)(fired*1000+0.5));
            if (!u->vl_n && !u->s16_vseen) {
                Guid target=u->s16_target;
                close_scene16(u);
                scene16_fallback(u,target);
                return u->n.owner_lost ? -1 : 1;
            }
            return 0;
        }
        break;
    }
    }
    if (u->n.owner_lost || !ufo_current(&u->n)) return -1;
    if (!fail) return 1;
    phone_log("UFO: scene16 fallback step=%s state=%s load_ms=%d lock_ms=%d",fail,s16_names[u->s16],
              (int)((now-u->s16_load)*1000+0.5),(int)((now-u->s16_t0)*1000+0.5));
    Guid target=u->s16_target;
    close_scene16(u);
    scene16_fallback(u,target);
    return u->n.owner_lost ? -1 : 1;
}

static bool enter_seek(Ufo *u) {
    TEXT(phase,"正在锁定威胁目标");
    if (u->view.progress<20) u->view.progress=20;
    u->arrived=ufo_now();
    u->next_seek=0;
    return transition(u,SEEK);
}

static bool handoff_scene7(Ufo *u, bool arrived) {
    close_scene(u,&u->scene7);
    Vec p, r;
    if (ufo_vec(&u->n,U_POS,u->ship,&p) && distance2(p,u->anchor)<150*150)
        u->start_pos=p;
    else {
        u->start_pos=u->anchor;
        u->start_pos.z+=SPAWN_HEIGHT;
    }
    u->motion=ufo_now();
    if (!ufo_vec(&u->n,U_ROT,u->ship,&r)) return false;
    u->yaw=r.z;
    return NC(U_FREEZE,NULL,G(u->ship),1) && (arrived || hover(u));
}

// Scene 7 is the story fly-in, light show and THANK YOU Morse (scene 7 +462C..+4EB4) and
// ends with the story departure. Scan while it plays: hand over to the procedural attack
// as soon as a threat appears, otherwise let it play out and end the sortie there.
static void finish(Ufo *u, bool manual, const char *msg);
static bool show(Ufo *u) {
    enum SceneState state=scene_step(u);
    double now=ufo_now(), age=u->running ? now-u->scene_start : 0;
    if (state!=SCENE_PLAYING) {
        if (u->relocated && age>=SCENE7_SHOW) {
            phone_log("UFO: scene 7 complete age=%.1f",age);
            finish(u,false,"飞碟已返航");
            return true;
        }
        bool arrived=state==SCENE_DONE && u->relocated;
        if (!arrived) phone_log("UFO: scene 7 failed age=%.1f, procedural approach",age);
        if (!handoff_scene7(u,arrived)) return false;
        if (!arrived) return true;
        return enter_seek(u);
    }
    if (!u->relocated || age<3.0) return true;
    int progress=12+(int)(8*fmin(age/SCENE7_SHOW,1.0));
    if (progress>u->view.progress) u->view.progress=progress;
    if (now<u->next_scan) return true;
    u->threats=scan(u);
    u->next_scan=ufo_now()+SCAN_INTERVAL;
    if (u->threats<0) return !u->n.owner_lost && ufo_current(&u->n);
    if (!u->threats) {
        TEXT(phase,"飞碟灯语巡航中 · 未发现威胁");
        return true;
    }
    if (!handoff_scene7(u,true)) return false;
    return enter_seek(u);
}

// The create task can be collected before its result is read (00:45:10: ufo_result -1 at
// cleanup, the saucer left in the sky). A completed create registers the object with the
// hosting script, so ours is a mission entity of this SID: take the closest UFO model within
// 8 m of the spawn point only if DOES_ENTITY_BELONG_TO_THIS_SCRIPT, EXISTS, the model and the
// position all agree. 1 = adopted (u->ship), 0 = nothing yet, -1 = the queries failed.
static int adopt_ship(Ufo *u) {
    static double next_log;
    if (present(u->ship)) return 1;
    Guid g={0};
    if (!NC(U_CLOSEST,&g,V(u->start_pos),fbits(8.0f),UFO_MODEL64,0,0)) return -1;
    if (!present(g)) return 0;
    UfoCall calls[4]={
        UCALL(U_OWNED,G(g)),
        UCALL(U_EXISTS,G(g)),
        UCALL(U_MODEL,G(g)),
        UCALL(U_POS,G(g),0),
    };
    uint64_t r[4][3];
    if (!ufo_batch(&u->n,calls,4,r)) return -1;
    Vec p=vec_of(r[3]);
    bool near=finite_vec(p) && distance2(p,u->start_pos)<=64.0f;
    if ((uint32_t)r[0][0]!=1 || (uint32_t)r[1][0]!=1 || r[2][0]!=UFO_MODEL64 || !near) {
        if (ufo_now()>=next_log) {
            phone_log("UFO: orphan lookup rejected %llx/%llx owned=%u exists=%u model_ok=%d near=%d",
                      (unsigned long long)g.lo,(unsigned long long)g.hi,(uint32_t)r[0][0],
                      (uint32_t)r[1][0],r[2][0]==UFO_MODEL64,near);
            next_log=ufo_now()+5;
        }
        return 0;
    }
    u->ship=g;
    phone_log("UFO: task result lost, adopted ship %llx/%llx by script ownership",
              (unsigned long long)g.lo,(unsigned long long)g.hi);
    return 1;
}

// Closing the held phone once the call is accepted (PID 111: "还是不能自动退出手机界面").
// DESTROY_MOBILE_PHONE_FOR_PED alone is undone by the controller's keep-alive, so the story
// thread's own phone controller is resolved on the script thread, every type and state
// checked (ufo_phone_probe, OP_CHASE), and its close latch set there (OP_PHONE_LATCH): its
// next update runs the game's canonical put-away. phone_check() follows it for 2 s.
// Read-only up to the latch; logged once per call.
static void put_phone_away(Ufo *u) {
    if (u->phone_closed) return;
    u->phone_closed=true;
    UfoPhone p;
    if (!ufo_phone_probe(&u->n,&p)) {
        phone_log("UFO: phone close skipped reason=%s step=%d root=%08x sid=%u/%u ctx=%llx gblk=%llx "
                  "imports=%u base=%x svc=%llx pc=%llx cached=%d",
                  p.why,p.step,p.root_hash,p.sid,u->n.sid,(unsigned long long)p.ctx,
                  (unsigned long long)p.gblk,p.count,p.base,(unsigned long long)p.svc,
                  (unsigned long long)p.pc,p.cached);
        return;
    }
    uint64_t active=0;
    bool known=NC(U_PHONE_ACTIVE,&active,G(u->player));
    phone_log("UFO: phone state=%u latch=%u locked=%u closing=%u enabled=%d open_req=%u suspended=%u "
              "alt=%u wanted=%u mode=%d period=%d active=%d base=%x",
              p.state,p.latch,p.locked,p.closing,p.enabled,p.open_req,p.suspended,p.alt,p.wanted,
              p.mode,p.period,known ? (int)(uint32_t)active : -1,p.base);
    // The controller alone decides. U_PHONE_ACTIVE reads 0 while an app holds the phone open
    // (PID 178 04:52:59: every controller field closable, active=0), so it is logged only.
    if (p.state!=4 || p.latch || p.locked || p.closing || p.enabled!=1 ||
        p.open_req || p.suspended || p.alt || p.wanted!=1) {
        phone_log("UFO: phone close skipped reason=not_open_or_busy");
        return;
    }
    int rc=ufo_phone_latch(&u->n,&p);
    if (rc!=2) {
        phone_log("UFO: phone close skipped reason=latch rc=%x",rc);
        return;
    }
    u->phone_latched=true;
    u->phone_pc=p.pc;
    u->phone_set=u->phone_next=ufo_now();
    phone_log("UFO: phone close latch set pc=%llx",(unsigned long long)p.pc);
}

// The game consumes the latch on its next controller update (100 ms while open): state 4 ->
// 0 -> 1. A latch still set after 2 s is cleared again, so it can never close the phone the
// next time it is opened.
static void phone_check(Ufo *u) {
    double now=ufo_now();
    if (!u->phone_latched || now<u->phone_next) return;
    u->phone_next=now+0.25;
    UfoPhone p;
    bool same_pc=ufo_phone_probe(&u->n,&p) && p.pc==u->phone_pc;
    if (same_pc && p.state!=4 && !p.latch) {
        u->phone_latched=false;
        phone_log("UFO: phone close ok state=%u ms=%d",p.state,(int)((now-u->phone_set)*1000+0.5));
        return;
    }
    if (now-u->phone_set<2.0) return;
    u->phone_latched=false;
    bool cleared=same_pc && p.latch && ufo_phone_unlatch(&u->n,&p);
    phone_log("UFO: phone close unconfirmed state=%u latch=%u resolved=%d cleared=%d",
              p.state,p.latch,same_pc,cleared);
}

// The ship belongs to the script that created it, and DELETE_OBJECT from any other script
// does nothing: PID 178 sid 25 stalled (a STOP timed out at 03:57:48), the sortie ended
// "owner=lost" and the unpinned delete left the ship in the sky. A lost owner is replaced by a
// responsive script, which takes the ship over (SET_ENTITY_AS_MISSION_ENTITY with p2, grab
// from another script) and deletes it in the same batch. The deletion takes effect on a later
// frame (PID 178 04:52:16: DOES_ENTITY_EXIST in the same batch still read 1, the reaper found
// it gone 3 s later), so existence is asked up to 3 times in separate round trips.
// 1 gone, 0 still there, -1 not asked (no responsive script, the batch failed).
static int remove_ship(Ufo *u, Guid ship) {
    UfoNative *n=&u->n;
    uint32_t old=n->sid;
    if ((!n->sid || n->owner_lost) && !ufo_pin(n)) {
        // Still lost: keep the old owner marked lost, so the cleanup's own unpinned retries run.
        n->sid=old;
        n->owner_lost=old!=0;
        return -1;
    }
    UfoCall calls[2]={UCALL(U_GRAB,G(ship),1,1),UCALL(U_DELETE,n->scratch+S_DELETE)};
    uint64_t r[2][3];
    if (!ufo_write(n,S_DELETE,&ship,sizeof ship) || !batch_all(u,calls,2,r)) return -1;
    for (int i=0;i<3;i++) {
        uint64_t exists=1;
        if (!NC(U_EXISTS,&exists,G(ship))) return -1;
        if (!(uint32_t)exists) return 1;
        struct timespec delay={0,30000000L};
        nanosleep(&delay,NULL);
    }
    return 0;
}

// Left behind by a sortie: a ship teardown could not confirm removed (stranded), and volley
// leftovers (lifted vehicles' gravity, managed lights, looped effects) a cleanup could not put
// back. Retried every 2 s, in a sortie or not for the ship, leftovers only outside a sortie.
// Once the game stopped answering 3 times in a row (a pause: every try is a 1 s timeout and
// a log line), every STALL_BACKOFF s instead; the first healthy idle check retries at once,
// and an answer here ends the idle checks' backoff too.
static void reap(Ufo *u) {
    UfoNative *n=&u->n;
    double now=ufo_now();
    u->next_reap=now+2;
    if (!ufo_ready(n)) return;
    int gone=1;
    bool answered=false;
    if (present(u->stranded)) answered=(gone=remove_ship(u,u->stranded))>=0;
    bool cleared=true;
    if ((leftover(u) || sound_leftover(u) || sky_leftover(u)) && !u->view.active) {
        uint32_t old=n->sid;
        if ((n->sid && !n->owner_lost) || ufo_pin(n)) {
            if (leftover(u) || sound_leftover(u)) cleared=release(u);
            if (sound_leftover(u)) cleared=sounds_off(u) && cleared;
            if (wx_leftover(u)) cleared=wx_settle(u) && cleared;
            if (tc_leftover(u)) cleared=tc_settle(u,false) && cleared;
            answered=true;
        } else {
            n->sid=old;
            n->owner_lost=old!=0;
            cleared=false;
            if (gone>0) gone=-1;
        }
    }
    u->reap_tries++;
    u->reap_fails=gone<0 ? u->reap_fails+1 : 0;
    if (answered && u->stalls) {
        u->stalls=0;
        u->next_scan=0;
    }
    if (u->reap_fails>=3) u->next_reap=now+STALL_BACKOFF;
    if (gone==1 && present(u->stranded)) {
        phone_log("UFO: stranded ship removed tries=%d",u->reap_tries);
        u->stranded=(Guid){0};
    }
    if (cleared && !leftover(u) && !sound_leftover(u) && !sky_leftover(u) && gone==1) {
        if (u->reap_tries>1) phone_log("UFO: reaper done tries=%d",u->reap_tries);
        u->reap_tries=u->reap_fails=0;
        return;
    }
    if (u->reap_fails==3)
        phone_log("UFO: game not answering, reaper retries every %.0f s",STALL_BACKOFF);
    else if (u->reap_tries==1 || !(u->reap_tries%30))
        phone_log("UFO: reaper tries=%d ship=%s lifted=%d lights=%d loops=%d sounds=%d bank=%d weather=%d fog=%d (%s)",
                  u->reap_tries,present(u->stranded) ? "present" : "gone",u->floating_n,u->vl_n,
                  (u->fx_loop[0]>0)+(u->fx_loop[1]>0),(u->sounds[0]>=0)+(u->sounds[1]>=0)+(u->sounds[2]>=0),
                  u->bank>=0,u->wx,u->tc,gone<0 ? "no owner" : "exists");
}

// quit: /stop, a game event or a process change; ufo_init follows and no reaper runs after it.
static void teardown(Ufo *u, bool quit) {
    UfoNative *n=&u->n;
    uint32_t sid=n->sid;
    bool lost=false;   // the owner was lost, even if a responsive script took the ship over
    n->cleanup=true;
    bool current=ufo_current(n);
    if (current && n->verified && n->sid) {
        // Lifted vehicles first: gravity back on, then the managed lights and looped effects.
        if (leftover(u) && !release(u))
            phone_log("UFO: volley leftovers kept for the reaper lifted=%d lights=%d loops=%d",
                      u->floating_n,u->vl_n,(u->fx_loop[0]>0)+(u->fx_loop[1]>0));
        close_scene(u,&u->scene7);
        close_scene16(u);
        // Every sound stopped before its id and the bank are released; one not confirmed stopped
        // stays held (with the bank) for the reaper.
        if (!sounds_off(u))
            phone_log("UFO: sounds kept for the reaper hum=%d charge=%d impact=%d bank=%d",
                      u->sounds[0],u->sounds[1],u->sounds[2],u->bank);
        // The sky back to the forecast if DEPART did not get there (a recall, a cancel, /stop: the
        // engine finishes the return by itself), else the reaper asks until it went through.
        if (!wx_leave(u)) phone_log("UFO: weather return kept for the reaper");
        // The fog fades out if DEPART did not get there (on quit: below).
        if (!quit && !tc_leave(u)) phone_log("UFO: fog kept for the reaper");
        if (u->fx_requested) for (int i=0;i<FX_ASSETS;i++) NC(U_FX_REMOVE,NULL,fx_assets[i]);
        if (u->task && !present(u->ship)) {
            // Collect a creation racing an abort. Never submit the create twice.
            for (int i=0;i<=TASK_POLLS && !n->owner_lost && ufo_current(n);i++) {
                int state=ufo_result(n,u->task,&u->ship);
                if (state<0) state=adopt_ship(u);
                if (state || i==TASK_POLLS) break;
                struct timespec delay={0,TASK_POLL_MS*1000000L};
                nanosleep(&delay,NULL);
            }
            if (!present(u->ship)) phone_log("UFO: async creation unresolved at cleanup");
        }
        if (present(u->ship)) {
            lost=n->owner_lost;
            int gone=remove_ship(u,u->ship);
            if (gone<0 && ufo_write(n,S_DELETE,&u->ship,sizeof(Guid))) {
                // No responsive script: take over and delete unpinned (both most likely on the
                // same per-frame script), then the reaper confirms it.
                NC(U_GRAB,NULL,G(u->ship),1,1);
                NC(U_DELETE,NULL,n->scratch+S_DELETE);
            }
            if (gone!=1) {
                u->stranded=u->ship;
                u->next_reap=ufo_now()+2;
                u->reap_tries=u->reap_fails=0;
                phone_log("UFO: object removal unconfirmed (%s), reaper armed",gone<0 ? "no owner" : "still exists");
            }
        }
        UfoPhone p;
        if (u->phone_latched && ufo_phone_probe(n,&p) && p.pc==u->phone_pc && p.latch)
            ufo_phone_unlatch(n,&p); // a sortie ended before the game took it: never left armed
        if (u->streamed) NC(U_UNSTREAM,NULL,UFO_MODEL64);
        if (u->requested) NC(U_RELEASE,NULL,UFO_MODEL32);
    }
    // On quit no reaper follows: the sky still ours is given back now, through the last owner when
    // no sortie has one (never a probe of every script: a game not answering costs one timeout).
    // The return is the engine's to finish; ours in the timecycle slot (on, or fading: a finished
    // fade leaves its strength) is cleared at once.
    if (quit && current && sky_leftover(u) && n->verified && !n->owner_lost) {
        if (!n->sid) n->sid=n->last_sid;
        if (n->sid && !wx_leave(u)) phone_log("UFO: weather return lost at quit (no answer)");
        if (n->sid && !tc_settle(u,true)) phone_log("UFO: fog left at quit (no answer)");
    }
    // A new game process (or none) took every sound with it.
    if (!current || !ufo_current(n)) {
        u->bank=-1;
        for (int i=0;i<3;i++) u->sounds[i]=-1;
        u->vl_flush_due=false;
        u->wx=WX_OFF;   // and its weather
        u->tc=TC_OFF;   // and its timecycle
        u->tc_idx=-1;
    }
    if ((leftover(u) || sound_leftover(u) || sky_leftover(u)) && !present(u->stranded)) {
        u->next_reap=ufo_now()+2;
        u->reap_tries=u->reap_fails=0;
    }
    if (u->view.active) {
        const char *status=!current || !ufo_current(n) ? "game changed" : lost || n->owner_lost ? "lost" : "intact";
        phone_log("UFO: sortie ended sid=%u/%u owner=%s elapsed_ms=%llu scan_ms=%llu volleys=%d hits=%d",
                  sid,n->sid,status,(unsigned long long)((ufo_now()-u->started)*1000+0.5),
                  (unsigned long long)(u->scan_seconds*1000+0.5),u->volleys,u->hits);
    }
    n->sid=0;
    n->cleanup=n->owner_lost=false;
    u->task=u->scene7=u->scene16=0;
    u->s16=S16_OFF;
    u->s16_target=(Guid){0};
    u->relocated=false;
    u->ship=(Guid){0};
    u->ppos_ok=u->fx_requested=u->fx_logged=u->fx_pulsed=u->belly_ok=u->beam_ok=u->vl_logged=false;
    u->vl_why=NULL;
    u->queued=u->env_fails=u->volley_n=0;
    u->arrived=u->last_strike=u->locked=u->held=0;
    u->phone_closed=u->phone_latched=false;
    u->fx_ready=u->emit_ok=0;
    u->requested=u->streamed=u->hum=u->running=false;
    u->wx_due=u->wx_left=u->tc_left=false;
    if (u->bank<0) u->bank_ready=false;
}

static void notify_phase(Ufo *u, const char *msg) {
    TEXT(phase,"%s",msg);
    if (u->cfg.toasts && (!u->n.cancel || !atomic_load(u->n.cancel)) && ufo_current(&u->n)) {
        int status=phone_toast("UFO 空援",msg);
        if (status && status!=PHONE_TOAST_LIMITED) phone_log("UFO: toast status %d",status);
    }
}

static void finish(Ufo *u, bool manual, const char *msg) {
    teardown(u,false);
    u->view.active=0;
    u->view.progress=manual ? 0 : 100;
    u->view.can_call=0;
    u->threats=-1;
    if (manual) {
        TEXT(detail,"保护主角、同伴、个人车和任务目标");
        TEXT(env,"正在复核环境");
        TEXT(radar,"等待安全扫描");
    }
    transition(u,manual ? IDLE : COOLDOWN);
    u->until=u->since+(manual ? 0 : 15);
    u->next_scan=manual ? 0 : u->since+SCAN_INTERVAL;
    notify_phase(u,msg);
}

static bool create_ready(Ufo *u) {
    uint64_t loaded;
    if (ufo_now()-u->since>=5) return false;
    if (!u->streamed) {
        if (!NC(U_LOADED,&loaded,UFO_MODEL32)) return false;
        if (loaded && !NC(U_STREAMED,&loaded,UFO_MODEL64)) return false;
        if (!loaded && ufo_now()-u->since<0.5) return true;
        if (!loaded) {
            if (!NC(U_STREAM,NULL,UFO_MODEL64,0)) return false;
            u->streamed=true;
        }
    }
    if (u->streamed && !NC(U_STREAMED,&loaded,UFO_MODEL64)) return false;
    if (!loaded) return true;
    u->env=environment(u,true,true);
    if (u->env!=UFO_ENV_OPEN || ufo_now()-u->since>=5) return false;
    u->anchor=u->start_pos=u->pos;
    u->start_pos.z+=SPAWN_HEIGHT;   // above mid-rise roofs and billboards from the first frame
    if (!ufo_spawn(&u->n,u->start_pos,&u->task)) return false;
    return transition(u,SPAWNING);
}

static bool await_ship(Ufo *u) {
    int state=ufo_result(&u->n,u->task,&u->ship);
    if (state<0) state=adopt_ship(u);
    if (!state) return ufo_now()-u->since<TASK_TIMEOUT;
    if (state<0) return false;
    u->task=0;
    // Lit before its first visible frame: the base light set (ufo_natives.h UFO_LIGHT_BASE: 57
    // lights, the 200 m blue downlight, none gated by wetness; asked once, hover() only rewrites
    // the power), _SET_ENTITY_LIGHTS TRUE (+B0 bit 7, the ignore-day/night input of G00356A20), the
    // absolute intensity of the hour's band, then SET_ENTITY_VISIBLE, all in one batch (one
    // script frame).
    uint64_t hr=0;
    bool clock=u->n.clock_ok && NC(U_CLOCK,&hr);
    set_hour(u,clock,hr);
    const Band *b=&bands[u->band];
    phone_log("UFO: hull glow hour=%d band=%s cruise=%.0f charge=%.0f%s",u->hour,b->name,b->cruise,b->charge,
              u->n.clock_ok ? "" : " clock=off");
    _Static_assert(FX_ASSETS==3, "one request per asset below");
    UfoCall calls[4+FX_ASSETS]={
        UCALL(U_LIGHT_GRP,G(u->ship),UFO_LIGHT_BASE),
        UCALL(U_ENT_LIGHTS,G(u->ship),1),
        UCALL(U_LIGHT_POWER,G(u->ship),fbits(b->cruise)),
        UCALL(U_SHOW,G(u->ship),1),
        UCALL(U_FX_REQUEST,fx_assets[0]),
        UCALL(U_FX_REQUEST,fx_assets[1]),
        UCALL(U_FX_REQUEST,fx_assets[2]),
    };
    uint64_t r[4+FX_ASSETS][3];
    if (!ufo_batch(&u->n,calls,4+FX_ASSETS,r)) return false;
    u->fx_requested=true;
    u->fx_since=ufo_now();
    u->next_glow=ufo_now()+0.4;
    wx_arrive(u);
    tc_arrive(u);
    uint64_t h;
    if (u->bank>=0) {
        // Still held from a sortie whose sound the reaper is stopping: the same bank, reused.
    } else if (NC(U_BANK,&h,0xD6DCD5C2u,0) && (uint32_t)h<40) {
        u->bank=(int)h;
        if (!NC(U_BANK_LOAD,NULL,h)) {
            NC(U_BANK_FREE,NULL,h);
            u->bank=-1;
        }
    } else phone_log("UFO: audio bank unavailable");
    TEXT(phase,"飞碟抵近上空…");
    u->view.progress=12;
    transition(u,APPROACH);
    // Scene 7 (story fly-in) only on request: in free roam it failed to start or ended at
    // once in every PID 111 sortie (scene 7 failed age=0.0/0.1/1.2), stalling the arrival.
    if (u->cfg.scene7 && load_scene(u)) return true;
    if (u->cfg.scene7) phone_log("UFO: scene 7 unavailable, procedural approach");
    return handoff_scene7(u,false);
}


// The next volley from the cached queue: up to UFO_VOLLEY unstruck targets. The lock check
// (volley_check) rechecks every one of them live, so nothing is asked here.
static int pop_volley(Ufo *u) {
    int n=0;
    while (n<UFO_VOLLEY && u->queued>0 && ufo_now()-u->queue_t<QUEUE_AGE) {
        UfoTarget t=u->queue[0];
        memmove(u->queue,u->queue+1,(--u->queued)*sizeof t);
        if (struck(u,t.id)) continue;
        t.lifted=false;
        u->volley[n++]=t;
    }
    if (u->queued && ufo_now()-u->queue_t>=QUEUE_AGE) u->queued=0;
    return u->volley_n=n;
}

static bool start_volley(Ufo *u) {
    int vehicles=0;
    for (int i=0;i<u->volley_n;i++) vehicles+=!u->volley[i].ped;
    u->attempts++;
    u->style=u->cfg.effect>0 ? u->cfg.effect-1 : pick_style(u);
    char w[32];
    TEXT(phase,"齐射锁定 %d 个目标 (%s)",u->volley_n,wave(u,u->volleys+1,w));
    u->anchor=u->volley[0].pos;
    u->locked=0;
    u->bolt_k=0;
    u->bolt_held=false;
    u->next_glow=0;
    u->laser_sfx=false;   // the charge sound waits for the lasers (lock, fire16)
    u->fx_pulsed=u->beam_ok=false;
    transition(u,CHARGE);
    phone_log("UFO: volley %d targets=%d vehicles=%d top=%d style=%s",
              u->volleys+1,u->volley_n,vehicles,u->volley[0].score,style_names[u->style]);
    return true;
}

static bool seek(Ufo *u) {
    // 清完再走 (rounds 0): volleys until the radius stays clear, ended early only by a
    // recall, the environment, CLEAR_MISSES cancelled volleys in a row or UFO_CLEAR_CEILING.
    // A drill strikes nothing and records nothing (struck), so it would find the same targets
    // wave after wave: in 清完再走 it ends after DRILL_WAVES.
    bool clear=!u->cfg.rounds, drilled=clear && !u->cfg.live && u->volleys>=DRILL_WAVES;
    double now=ufo_now();
    if (clear ? u->misses>=CLEAR_MISSES || now-u->started>=UFO_CLEAR_CEILING || drilled :
                u->volleys>=u->cfg.rounds || u->attempts>=u->cfg.rounds*3) {
        TEXT(phase,"%s",drilled ? "演习完成 · 飞碟返航" : clear && u->misses<CLEAR_MISSES ?
             "已达 5 分钟上限 · 飞碟返航" : "空援完成 · 飞碟返航");
        return transition(u,DEPART);
    }
    if (!hover(u)) return false;
    now=ufo_now();
    if (now<u->next_seek) return true;
    // Strike the cached queue first: no full scan between volleys. A short remainder is
    // popped only if the last scan queued every threat it saw; else a rescan refills it.
    if ((u->queued>=UFO_VOLLEY || (u->queued>0 && u->threats<=UFO_QUEUE)) && pop_volley(u))
        return start_volley(u);
    u->threats=scan(u);
    if (u->threats<0) {
        u->next_seek=ufo_now()+0.5;
        return !u->n.owner_lost && ufo_current(&u->n);
    }
    u->next_seek=ufo_now()+(u->threats ? 0 : SEEK_RESCAN);
    if (u->threats && pop_volley(u)>0) return start_volley(u);
    if (u->threats) return true;
    // No threat: escort in front of the camera for a while before leaving. 清完再走 leaves
    // UFO_CLEAR_AFTER s after its last strike (rescanning every SEEK_RESCAN meanwhile).
    double until=clear && u->last_strike>0 ? u->last_strike+UFO_CLEAR_AFTER :
        fmax(u->arrived+ESCORT_ARRIVAL,u->last_strike+ESCORT_AFTER);
    if (ufo_now()<until) {
        TEXT(phase,clear && u->last_strike>0 ? "目标已清空 · 继续警戒" : "飞碟护航巡逻中 · 未发现威胁");
        return true;
    }
    TEXT(phase,"未发现威胁 · 飞碟返航");
    return transition(u,DEPART);
}

// A volley the check emptied: nothing struck, counted as a miss (清完再走 gives up after
// CLEAR_MISSES in a row). Lifted vehicles get their gravity back.
static bool cancel_volley(Ufo *u) {
    close_scene16(u);
    if (leftover(u) && !release(u)) phone_log("UFO: volley cancel could not restore lifted=%d lights=%d loops=%d",
                                              u->floating_n,u->vl_n,(u->fx_loop[0]>0)+(u->fx_loop[1]>0));
    stop_sound(u,1);
    u->volley_n=0;
    u->locked=0;
    u->misses++;
    u->next_seek=ufo_now()+0.3;
    if (u->env!=UFO_ENV_OPEN) return false;
    TEXT(phase,"安全复核未通过 · 已取消本波齐射");
    return transition(u,SEEK);
}

// The lock (锁定): the full check (volley_check) keeps only targets that pass, then in one batch
// the hull lights, a short shake, in a beamed style (激光天雷, 双满贯, 剧情光束) the vortex under the
// belly and the creates of the volley's managed lights (one spot per beamed target from its own
// lamp, BEAM_MAX at most, and the primary's core), configured in the next (vl_adopt) and made
// volumetric once the engine has rebuilt them (vl_settle, charge ticks). In a lifting style every
// vehicle target is hoisted in the next: both gravity switches off, LIFT_VZ up and LIFT_OUT away
// from the player, a slow spin. Lifted vehicles are listed before their batch goes out, so a
// failed round trip still restores them (release at the strike, a cancel, teardown or the reaper).
static UFO_NOINLINE bool lock(Ufo *u) {
    bool ok[UFO_VOLLEY];
    int n=volley_check(u,ok,&u->lock_g);
    if (!n) return cancel_volley(u);
    int k=0;
    for (int i=0;i<u->volley_n;i++) if (ok[i]) u->volley[k++]=u->volley[i];
    u->volley_n=k;
    if (u->disarmed && atomic_load(u->disarmed)) u->cfg.live=0;
    if (leftover(u) && !release(u)) {
        if (u->n.owner_lost || !ufo_current(&u->n)) return false;
        return cancel_volley(u);
    }
    // 剧情光束: Scene 16 on the primary vehicle first (the managed-light beams join the story laser).
    bool scene=u->style==STYLE_SCENE16 && u->cfg.live && scene16_open(u);
    if (u->n.owner_lost || !ufo_current(&u->n)) return false;
    UfoBeam plan[BEAM_MAX];
    VlMgr m;
    UfoCall calls[4+UFO_VLIGHTS];
    uint64_t r[4+UFO_VLIGHTS][3];
    int count=0, nb=beamed(u) ? plan_beams(u,-1,plan) : 0;
    calls[count++]=UCALL(U_LIGHT_POWER,G(u->ship),fbits(bands[u->band].charge));
    if (u->cfg.live) calls[count++]=UCALL(U_SHAKE,SHAKE_LOCK,fbits(0.25f));
    int vortex=-1, at, creates;
    if (nb) {
        int v=vortex_calls(u,calls+count);
        if (v) vortex=count+1;
        count+=v;
    }
    at=count;
    // When Scene 16 opened, defer managed volumetric beams until its vehicle beam actually fires
    // (vl_fire_beams) so moving cars are beamed at their live position rather than 1-2 s early.
    creates=nb && !scene && vl_guard(u,&m) ? vl_create_calls(nb,calls+count) : 0;
    count+=creates;
    bool sent=batch_all(u,calls,count,r);
    if (sent && vortex>=0 && (int32_t)r[vortex][0]>0) u->fx_loop[LOOP_VORTEX]=(int32_t)r[vortex][0];
    if (sent && creates) sent=vl_adopt(u,&m,plan,nb,(const uint64_t (*)[3])(r+at),creates);
    u->next_glow=ufo_now()+VOLLEY_CHARGE+0.3;
    int lifted=0;
    if (sent && lifting(u)) {
        UfoCall lift[4*UFO_VOLLEY];
        uint64_t lr[4*UFO_VOLLEY][3];
        int m4=0;
        for (int i=0;i<u->volley_n;i++) {
            UfoTarget *t=&u->volley[i];
            if (t->ped || t->airborne) continue;   // a helicopter keeps its own flight
            Vec v=away(u,t->pos,LIFT_OUT), w={0,0,(i&1) ? LIFT_SPIN : -LIFT_SPIN,0};
            v.z=LIFT_VZ;
            lift[m4++]=UCALL(U_GRAVITY,G(t->id),0);
            lift[m4++]=UCALL(U_VEH_GRAVITY,G(t->id),0);
            lift[m4++]=UCALL(U_VELOCITY,G(t->id),V(v));
            lift[m4++]=UCALL(U_SPIN,G(t->id),V(w));
            t->lifted=true;
            t->lift_z=t->pos.z;
            u->floating[u->floating_n++]=t->id;
            lifted++;
        }
        sent=!m4 || batch_all(u,lift,m4,lr);
    }
    if (!sent) return false;
    u->locked=ufo_now();
    if (u->scene16) u->s16_t0=u->locked;
    if (laser_charge(u)) {
        audio(u,1);
        u->laser_sfx=true;
    }
    phone_log("UFO: volley %d locked targets=%d lifted=%d beams=%d lamps=%02x vlights=%d vortex=%d style=%s scene16=%d",
              u->volleys+1,u->volley_n,lifted,u->vl_spots,u->emit_ok,u->vl_n,u->fx_loop[LOOP_VORTEX]>0,
              style_names[u->style],scene);
    TEXT(phase,"%s · 锁定 %d 个目标",scene ? "剧情光束" : lifted ? "反重力牵引" : "轨道光束",u->volley_n);
    return true;
}

// Fire-time recheck, one live batch right before the strike: every protected entity's
// position, the player's and partner's current vehicle, each target's position and
// existence (peds: what they ride). A target a protected ped now rides, a ped that boarded
// a vehicle, or one closer than 12 m (vehicles) / 4 m (peds) to a protected entity is
// dropped. The player gate and roof run every 0.5 s (advance); the lock ran the full check.
// Returns the targets left, -1 if the round trip failed.
static UFO_NOINLINE int recheck(Ufo *u, bool ok[UFO_VOLLEY]) {
    Guard *g=&u->lock_g;
    enum { MAX=9+2+UFO_VOLLEY*3 };
    UfoCall calls[MAX];
    int count=0, at[UFO_VOLLEY];
    memset(ok,0,UFO_VOLLEY*sizeof ok[0]);
    for (int i=0;i<g->count;i++) calls[count++]=UCALL(U_POS,G(g->ids[i]),0);
    int ride=count;
    calls[count++]=UCALL(U_RIDING,G(u->player),0);
    if (present(g->partner)) calls[count++]=UCALL(U_RIDING,G(g->partner),0);
    for (int i=0;i<u->volley_n;i++) {
        at[i]=count;
        calls[count++]=UCALL(U_POS,G(u->volley[i].id),0);
        calls[count++]=UCALL(U_EXISTS,G(u->volley[i].id));
        if (u->volley[i].ped) calls[count++]=UCALL(U_RIDING,G(u->volley[i].id),0);
    }
    uint64_t r[MAX][3];
    if (!batch_all(u,calls,count,r)) return -1;
    for (int i=0;i<g->count;i++) {
        g->pos[i]=vec_of(r[i]);
        if (!finite_vec(g->pos[i])) return 0;
    }
    Guid mine[2]={{0}};
    memcpy(&mine[0],r[ride],sizeof mine[0]);
    if (present(g->partner)) memcpy(&mine[1],r[ride+1],sizeof mine[1]);
    int n=0;
    for (int i=0;i<u->volley_n;i++) {
        UfoTarget *t=&u->volley[i];
        const uint64_t (*s)[3]=r+at[i];
        Vec p=vec_of(s[0]);
        if (!finite_vec(p) || (uint32_t)s[1][0]!=1) continue;
        if (t->ped) {
            Guid riding;
            memcpy(&riding,s[2],sizeof riding);
            if (present(riding) || !safe_ped(u,g,p)) continue;
        } else if ((present(mine[0]) && same(t->id,mine[0])) || (present(mine[1]) && same(t->id,mine[1])) ||
                   protected_id(g,t->id) || !safe_at(u,g,p,t->airborne)) continue;
        t->pos=p;
        ok[i]=true;
        n++;
    }
    return n;
}

// The strike (齐射), VOLLEY_CHARGE s after the lock: the recheck, then in the first round
// trip every lethal call (vehicles EXPLODE_VEHICLE, peds a lethal APPLY_DAMAGE_TO_PED), so
// lifted vehicles blow up in mid-air and peds go in the same frame; every lifted vehicle's
// gravity back on (struck or dropped); the beams off (the managed lights hidden and released,
// the vortex and the arc stopped); then the visuals: on vehicles (>= 12 m from everything
// protected) a blast of the zero-damage tag UFO_EXP_VISUAL with its camera shake; one impact
// flash per target, deduplicated: the primary (the first struck) exp_grd_breach (x1.0 a vehicle,
// x0.75 a ped) or, airborne, exp_air_generic_sm (x0.85), the next three sp_lightning_sparks
// (x0.85); on peds the story's own disintegration (anm_css_ufoara_ig3_bad_end_disinte),
// particles only (no explosion event: a custom blast is not guaranteed harmless,
// re-codex-beam\REPORT.md 3); a last sky bolt; a strong shake.
#define IMPACT_SPARKS 3
static UFO_NOINLINE bool strike(Ufo *u) {
    stop_sound(u,1);
    bool ok[UFO_VOLLEY];
    int n=recheck(u,ok);
    if (n<0) return false;
    if (!n) return cancel_volley(u);
    if (u->disarmed && atomic_load(u->disarmed)) u->cfg.live=0;
    enum { MAX=12*UFO_VOLLEY+4+2*UFO_VLIGHTS+1+2*LOOPS };
    UfoCall calls[MAX];
    int count=0;
    bool live=u->cfg.live;
    if (live) {
        for (int i=0;i<u->volley_n;i++) {
            if (!ok[i]) continue;
            Guid id=u->volley[i].id;
            calls[count++]=u->volley[i].ped ? UCALL(U_DAMAGE,G(id),1000,1,0,0,1,0) : UCALL(U_EXPLODE,G(id),1,0,0,0);
        }
    }
    for (int i=0;i<u->floating_n;i++) {
        calls[count++]=UCALL(U_GRAVITY,G(u->floating[i]),1);
        calls[count++]=UCALL(U_VEH_GRAVITY,G(u->floating[i]),1);
    }
    int vl_at=count, vl=vl_release_calls(u,calls+count);
    if (vl>0) count+=vl;
    count+=loop_stop_calls(u,calls+count);
    int bolt=-1, primary=-1, sparks=0;
    if (live) {
        for (int i=0;i<u->volley_n;i++) {
            if (!ok[i]) continue;
            const UfoTarget *t=&u->volley[i];
            bool ped=t->ped;
            Vec at=t->pos, rot={0};
            at.z+=ped ? 0.3f : 0.8f;
            if (!ped && bolt<0) bolt=i;
            if (!ped) calls[count++]=UCALL(U_EXPLOSION,V(at),UFO_EXP_VISUAL,fbits(2.0f),1,0,fbits(0.4f));
            if (primary<0) {
                primary=i;
                if (u->fx_ready&FXA_CORE) {
                    float scale=t->airborne ? 0.85f : ped ? 0.75f : 1.0f;
                    calls[count++]=UCALL(U_FX_USE,FX_EXP_CORE);
                    calls[count++]=UCALL(U_FX_AT,t->airborne ? FX_AIR : FX_BREACH,V(at),V(rot),fbits(scale),0,0,0,0,0);
                }
            } else if (sparks<IMPACT_SPARKS && (u->fx_ready&FXA_PUZZ)) {
                sparks++;
                calls[count++]=UCALL(U_FX_USE,FX_PUZZ);
                calls[count++]=UCALL(U_FX_AT,FX_SPARKS,V(at),V(rot),fbits(0.85f),0,0,0,0,0);
            }
            if (ped && (u->fx_ready&FXA_CSS)) {
                calls[count++]=UCALL(U_FX_USE,FX_CSS_UFO);
                calls[count++]=UCALL(U_FX_AT,FX_DISINTEGRATE,V(at),V(rot),fbits(2.5f),0,0,0,0,0);
            }
        }
        if (bolt>=0 && bolting(u)) calls[count++]=UCALL(U_BOLT,V(u->volley[bolt].pos));
        calls[count++]=UCALL(U_SHAKE,SHAKE_STRIKE,fbits(0.6f));
        if (u->fx_ready!=FX_ALL) phone_log("UFO: strike effects partial, assets ready=%x",u->fx_ready);
    }
    uint64_t r[MAX][3];
    int beams=u->vl_spots, svol=u->vl_svol;   // the release below forgets both
    bool story=u->scene16 && u->s16==S16_FIRED;
    if (count && !batch_all(u,calls,count,r)) return false;
    if (vl>0) vl_released(u,vl,r[vl_at+vl-1][0]);
    u->fx_loop[0]=u->fx_loop[1]=0;
    close_scene16(u);   // after the strike batch: the vehicle blew up under the story laser
    float rise=0;
    int vehicles=0, risen=0;
    for (int i=0;i<u->volley_n;i++) {
        if (!ok[i]) continue;
        vehicles+=!u->volley[i].ped;
        if (u->volley[i].lifted) {
            rise+=u->volley[i].pos.z-u->volley[i].lift_z;
            risen++;
        }
        u->hits++;
        if (live) u->struck[u->struck_n++%UFO_STRUCK_MAX]=u->volley[i].id;   // a drill blacklists nothing
    }
    u->floating_n=0;
    if (!live) phone_log("UFO: dry run volley targets=%d vehicles=%d",n,vehicles);
    else phone_log("UFO: volley %d fired targets=%d vehicles=%d hits=%d style=%s lift_m=%.1f beams=%d vol=%d ms=%d",
                   u->volleys+1,n,vehicles,u->hits,style_names[u->style],risen ? rise/risen : 0.0,beams,
                   svol,(int)((ufo_now()-u->locked)*1000+0.5));
    u->volleys++;
    u->misses=0;
    u->locked=0;
    u->last_strike=ufo_now();
    u->view.progress=sortie_progress(u);
    if (laser_impact(u,beams,story)) audio(u,2);
    char w[32];
    TEXT(phase,"%s %d 个目标 · %s",live ? "齐射命中" : "演习完成",n,wave(u,u->volleys,w));
    u->volley_n=0;
    u->next_seek=ufo_now()+VOLLEY_GAP;
    return transition(u,SEEK);
}

static bool charge(Ufo *u) {
    if (!hover(u)) return false;
    if (!u->locked) return lock(u);
    if (u->vl_n && !u->vl_done) vl_settle(u);   // memory only: no round trip
    if (u->scene16) {
        int s=scene16_step(u);
        if (s<0) return false;
        if (s>0) return true;
        return strike(u);
    }
    if (ufo_now()-u->locked<charge_time(u)) return true;
    return strike(u);
}

static bool proceed(Ufo *u) {
    double now=ufo_now();
    // The sortie's hard limit: 90 s of flight (scans excluded), or for 清完再走 the ceiling
    // plus the departure (seek leaves at UFO_CLEAR_CEILING).
    bool over=u->cfg.rounds ? now-u->started-u->scan_seconds>90 : now-u->started>UFO_CLEAR_CEILING+20;
    if (over || u->n.owner_lost || !ufo_current(&u->n)) return false;
    if (now>=u->next_guard && u->phase!=REQUEST) {
        // Player gate every 0.5 s (one batch), the roof probe every ROOF_PERIOD.
        UfoEnv env=environment(u,true,now>=u->next_roof);
        if (env==UFO_ENV_UNKNOWN && !u->n.owner_lost && ufo_current(&u->n) && ++u->env_fails<4) {
            env=UFO_ENV_OPEN; // one missed sample: keep the last state, ask again next tick
        } else if (env!=UFO_ENV_UNKNOWN) u->env_fails=0;
        u->env=env;
        if (u->env!=UFO_ENV_OPEN || (present(u->ship) && !u->ship_seen && !u->env_fails)) return false;
        fx_poll(u);
        u->next_guard=ufo_now()+0.5;
    }
    phone_check(u);
    if (u->wx_due && now>=u->wx_next && (u->phase==APPROACH || u->phase==SEEK || u->phase==CHARGE)) wx_arrive(u);
    if (u->bank>=0 && !u->n.audio_timeout && !u->hum && present(u->ship) && now-u->started<10 && u->phase!=DEPART) {
        audio(u,0);
        u->hum=u->bank_ready;
    }
    switch (u->phase) {
    case REQUEST: return create_ready(u);
    case SPAWNING: return await_ship(u);
    case APPROACH:
        if (u->scene7) return show(u);
        if (!hover(u)) return false;
        if (ufo_now()-u->motion<1.2) return true;
        return enter_seek(u);
    case SEEK: return seek(u);
    case CHARGE: return charge(u);
    case DEPART:
        if (!hover(u)) return false;
        if (ufo_now()-u->since>=1.6) finish(u,false,"飞碟已返航");
        return true;
    default: return false;
    }
}

// Asks the owner itself (pinned PLAYER_PED_ID) whether it answers; marks it lost if not.
static bool owner_answers(Ufo *u) {
    Guid p;
    u->n.owner_lost=false;
    if (NC(U_PLAYER,&p) && present(p)) return true;
    u->n.owner_lost=true;
    return false;
}

static bool resume(Ufo *u) {
    double paused=ufo_now()-u->held;
    double *timers[]={&u->started,&u->since,&u->next_seek,&u->next_guard,&u->next_roof,&u->queue_t,
                      &u->last_strike,&u->arrived,&u->locked,&u->fx_since,&u->next_glow,
                      &u->s16_since,&u->s16_fire,&u->s16_t0,&u->s16_load,&u->vl_t};
    for (unsigned i=0;i<sizeof timers/sizeof timers[0];i++) if (*timers[i]>0) *timers[i]+=paused;
    u->n.owner_lost=false;
    u->next_guard=ufo_now();
    u->held=0;
    u->hold_gone=0;
    phone_log("UFO: owner %u answering again after %d ms, sortie resumed",u->n.sid,(int)(paused*1000+0.5));
    return true;
}

// A paused game stops every script thread: pinned calls time out (status 2) and the owner
// reads lost. PID 178 04:54:10 ended a sortie that way and left its ship to the reaper. The
// sortie holds instead: every 2 s (STALL_BACKOFF after 3 misses) it asks its own script again
// and, once it answers, goes on with every timer shifted by the pause. If nothing answers at all
// the game is paused: it keeps holding. If another script answers (unpinned), the one that did
// may be the owner itself (FB_NC_WHO: the last caller, status 2 done), or the owner was busy for
// one call (PID 178 15:35:30, 15:36:06: one 1 s timeout, then "gone" at once): it is asked again
// right away, and only 3 such rounds in a row (0.5 s apart) mean it is gone and the sortie ends.
// HOLD_MAX ends a hold that never resolves.
static bool hold(Ufo *u) {
    UfoNative *n=&u->n;
    double now=ufo_now();
    if (!u->held) {
        u->held=now;
        u->next_hold=now+1.0;
        u->hold_tries=u->hold_gone=0;
        phone_log("UFO: owner %u not answering, sortie held",n->sid);
        TEXT(phase,"游戏无响应 · 飞碟原地待命");
        return true;
    }
    if (now-u->held>HOLD_MAX) {
        phone_log("UFO: sortie held %d s, ending",(int)(now-u->held));
        return false;
    }
    if (now<u->next_hold) return true;
    u->next_hold=now+(++u->hold_tries>=3 ? STALL_BACKOFF : 2.0);
    if (owner_answers(u)) return resume(u);
    uint32_t sid=n->sid, who[2]={0};
    Guid p;
    n->sid=0;
    n->owner_lost=false;
    bool other=NC(U_PLAYER,&p) && present(p);
    bool own=other && ufo_last_caller(n,who) && who[0]==sid && who[1]==2;
    n->sid=sid;
    n->owner_lost=true;
    if (!other) {
        u->hold_gone=0;   // nobody answers: a pause
        return true;
    }
    if (own) {
        phone_log("UFO: owner %u answered the unpinned probe",sid);
        return resume(u);
    }
    if (owner_answers(u)) return resume(u);
    if (++u->hold_gone<3) {
        phone_log("UFO: owner %u missed while other scripts answer (%d/3, who=%u)",sid,u->hold_gone,who[0]);
        u->next_hold=ufo_now()+0.5;
        return true;
    }
    phone_log("UFO: owner %u gone while other scripts answer (3 rounds), ending sortie",sid);
    return false;
}

static bool advance(Ufo *u) {
    bool aborting=u->n.cancel && atomic_load(u->n.cancel);
    if (!aborting && ufo_current(&u->n) && u->n.verified && (u->held || u->n.owner_lost)) {
        if (!hold(u)) return false;
        u->env=UFO_ENV_OPEN;
        return true;
    }
    if (proceed(u)) return true;
    if (aborting || !u->n.owner_lost || !ufo_current(&u->n) || !u->n.verified || !u->n.sid) return false;
    u->env=UFO_ENV_OPEN;
    return hold(u);
}

static void radar(Ufo *u) {
    if (u->threats<0) TEXT(radar,"%d 米 · 等待安全扫描",u->cfg.radius);
    else if (!u->threats) TEXT(radar,"%d 米内无追捕或交火目标",u->cfg.radius);
    else TEXT(radar,"%d 米 · 威胁 %d 个 · 通缉 %d 星",u->cfg.radius,u->threats,u->wanted);
}

// A paused game answers nothing: after 3 idle or cooldown checks in a row without an answer,
// check every STALL_BACKOFF s (PID 178 04:59-05:01: a timeout and two log lines every 2 s).
// The first answer ends the backoff and lets the reaper retry at once. Returns the delay to
// the next check.
static double stall(Ufo *u, bool ready, bool answered) {
    if (answered) {
        if (u->stalls>=3) phone_log("UFO: game answering again after %d checks",u->stalls);
        u->stalls=0;
        if (u->reap_fails) u->next_reap=0;
    } else if (ready && ++u->stalls==3) {
        phone_log("UFO: game not answering, checks every %.0f s",STALL_BACKOFF);
    }
    return u->stalls>=3 ? STALL_BACKOFF : SCAN_INTERVAL;
}

// call: a call from the button (quiet=false) or the app opening with auto call on
// (quiet=true: a blocked auto call shows its reason on screen without a toast).
static void idle(Ufo *u, bool call, bool quiet) {
    UfoNative *n=&u->n;
    u->threats=-1;
    u->env=UFO_ENV_WAIT;
    // A call never starts on a slow owner kept from an earlier pin: ask the scripts again.
    if (call && n->pin_slow) n->sid=0;
    bool ready=ufo_ready(n), pinned=false;
    if (ready && ((n->sid && !n->owner_lost) || ufo_pin(n))) {
        pinned=true;
        u->env=environment(u,false,true);
        if (u->env==UFO_ENV_OPEN && call) {
            Guard g;
            if (memo_run(u,guard_pass,&g,NULL)!=1) u->env=UFO_ENV_UNKNOWN;
        }
    }
    double wait=stall(u,ready,pinned && !n->owner_lost);
    // Collect the type evidence even if the first vehicle scan failed.
    // A diagnostic read must not replace the environment result or permit a call.
    if (u->env!=UFO_ENV_OPEN && n->verified && n->sid && !n->task_reported) {
        if (!ufo_resolve_task(n)) u->next_type=ufo_now()+5;
    }
    if (u->env==UFO_ENV_OPEN) {
        if (!n->task_id && !call && ufo_now()<u->next_type) u->env=UFO_ENV_TASK;
        else if (!ufo_resolve_task(n)) {
            if (call || !u->next_type)
                phone_log("UFO: global object task missing or changed, creation disabled");
            u->next_type=ufo_now()+5;
            u->env=UFO_ENV_TASK;
        } else u->next_type=0;
    }
    u->next_scan=ufo_now()+wait;
    TEXT(env,"%s",reason(u));
    u->view.can_call=u->env==UFO_ENV_OPEN;
    if (!u->view.can_call) {
        TEXT(phase,"无法呼叫 · %s",reason(u));
        if (call && !quiet) notify_phase(u,reason(u));
        if (call) phone_log("UFO: call blocked source=%s env=%d",quiet ? "auto" : "button",(int)u->env);
        u->blocked=true;
        return;
    }
    if (!call) {
        if (u->blocked) TEXT(phase,"待命中 · 仅限室外露天呼叫");
        u->blocked=false;
        // The call button goes live now; the radar scan below only fills in the threat count.
        if (u->publish) u->publish(u);
        int found=scan(u);
        if (found==-2) {
            u->next_scan=0;
            return;
        }
        u->threats=found;
        if (found<0) {
            u->env=UFO_ENV_UNKNOWN;
            u->view.can_call=0;
            TEXT(env,"%s",reason(u));
            TEXT(phase,"无法呼叫 · %s",reason(u));
            u->blocked=true;
        }
        u->next_scan=ufo_now()+SCAN_INTERVAL;
        return;
    }
    u->blocked=false;
    u->hits=u->attempts=u->volleys=u->volley_n=u->misses=u->struck_n=0;
    u->locked=u->held=0;
    u->vl_logged=false;
    u->vl_why=NULL;
    u->next_heli_log=0;
    u->clear_ok=u->clear_tall=false;
    u->ahead=u->clear_logged=0;
    u->clear_t=u->next_clear=u->pull_until=u->clear_log_t=0;
    u->view.active=1;
    u->view.can_call=0;
    u->view.progress=5;
    u->scan_seconds=0;
    u->started=ufo_now();
    u->next_guard=u->started+0.5;
    u->last_strike=0;
    transition(u,REQUEST);
    if (!NC(U_REQUEST,NULL,UFO_MODEL32)) {
        finish(u,false,"无法请求飞碟模型");
        return;
    }
    u->requested=true;
    notify_phase(u,"空援已受理 · 正在调度飞碟");
    phone_log("UFO: call accepted source=%s volleys=%d radius=%d live=%d effect=%d",
              quiet ? "auto" : "button",u->cfg.rounds,u->cfg.radius,u->cfg.live,u->cfg.effect);
    put_phone_away(u);
    u->since=ufo_now();
}

void ufo_step(Ufo *u, UfoPrefs prefs, int cmd, bool shown) {
    if ((cmd&(CMD_STOP|CMD_RESET)) || (u->n.pid && !ufo_current(&u->n))) {
        teardown(u,true);
        const atomic_bool *disarmed=u->disarmed;
        const atomic_bool *call_pending=u->call_pending;
        void (*publish)(Ufo *)=u->publish;
        ufo_init(u,u->n.cancel);
        u->disarmed=disarmed;
        u->call_pending=call_pending;
        u->publish=publish;
        return;
    }
    if (cmd&CMD_ABORT) {
        if (u->view.active) finish(u,true,"已紧急召回飞碟");
        return;
    }
    if ((present(u->stranded) || ((leftover(u) || sound_leftover(u) || sky_leftover(u)) && !u->view.active)) &&
        ufo_now()>=u->next_reap)
        reap(u);
    double now=ufo_now();
    if (u->phase==COOLDOWN && now>=u->until) {
        transition(u,IDLE);
        u->hits=0;
        u->view.progress=0;
        u->next_scan=0;
        TEXT(phase,"待命中 · 仅限室外露天呼叫");
        TEXT(detail,"保护主角、同伴、个人车和任务目标");
    }
    if (u->phase==IDLE) {
        u->cfg=ufo_prefs(prefs);
        u->hits=0;
        // CMD_AUTO calls only from here (IDLE): in a sortie or a cooldown it is ignored.
        bool call=(cmd&(CMD_CALL|CMD_AUTO))!=0;
        if (call || (cmd&CMD_SCAN) || (shown && now>=u->next_scan)) idle(u,call,!(cmd&CMD_CALL));
    } else if (u->view.active) {
        if (!prefs.live || (u->disarmed && atomic_load(u->disarmed))) u->cfg.live=0;
        // 特效模式 applies from the next volley on, in a sortie too.
        u->cfg.effect=ufo_prefs(prefs).effect;
        // Active sorties rescan at SEEK. Do not stall a running scene or charge.
        cmd&=~CMD_SCAN;
        if (u->env!=UFO_ENV_OPEN || !advance(u)) {
            bool aborting=u->n.cancel && atomic_load(u->n.cancel);
            const char *msg=u->env!=UFO_ENV_OPEN ? reason(u) :
                u->phase==REQUEST ? "飞碟模型或任务类型不可用" : "空援中断 · 安全检查失败";
            finish(u,aborting,aborting ? "已紧急召回飞碟" : msg);
        }
    }
    if (u->view.active) {
        char w[32];
        TEXT(env,"空援行动中");
        TEXT(detail,"%s %s%s · 命中 %d · 保护 12/4 米",u->cfg.live ? "齐射" : "演习",
             wave(u,u->volleys,w),u->cfg.rounds ? "" : " · 清完再走",u->hits);
    } else if (u->phase==COOLDOWN) {
        int left=(int)ceil(u->until-ufo_now());
        if (left<0) left=0;
        TEXT(env,"冷却中 (%d 秒)",left);
        if ((cmd&CMD_SCAN) || (shown && ufo_now()>=u->next_scan)) {
            int hits=u->hits;
            u->hits=0;
            u->env=UFO_ENV_WAIT;
            bool ready=ufo_ready(&u->n), pinned=ready && ((u->n.sid && !u->n.owner_lost) || ufo_pin(&u->n));
            if (pinned) u->env=environment(u,false,true);
            double wait=stall(u,ready,pinned && !u->n.owner_lost);
            u->threats=u->env==UFO_ENV_OPEN ? scan(u) : -1;
            u->hits=hits;
            u->next_scan=ufo_now()+wait;
        }
        if (cmd&CMD_CALL) notify_phase(u,u->view.env);
    }
    radar(u);
}

