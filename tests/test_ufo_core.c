// SPDX-License-Identifier: GPL-3.0-only
// Desktop fixture for FruitBasket v0.3.3. All game addresses below are synthetic.
#include "phone_desktop.h"
#include "app_gen.h"
#include "ufo_core.h"
#include <assert.h>
#include <unistd.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <time.h>

// Our data spaces laid out as phoned gave them on PID 178 (iteration 6: 0x103ceba360 scratch,
// +0x1000 batch), so the batch records straddle 4 KiB pages as they do there.
enum { CTL=0x11000000, SCR=0x12000360, BATCH=SCR+0x1000, CLEAR=SCR+0x3800, THUNK_VA=0x805ac800,
       ARRAY=0x13000000, TASK=0x14000000,
       TYPES=0x15000000, TYPE=0x16000000, WRAP=0x17000000, SID=123,
       SCRIPTS=0x18000000, INSTANCE=0x19000000, PROGRAM=0x1a000000, MODULE=0x1b000000,
       IMPORTS=0x1c000000, LOCAL=0x1d000000,
       ME=1, OTHER=2, UFO=3, CAR=10, PED=50, PHM=0x20000000, HELI=45,
       // Iteration 8: the script-managed light manager ([UFO_VL_MGR] = H), a second one (a session
       // change), its presets, each generation of its rows array (a grow moves it; row 0 sits 0xC0
       // short of a page end, so rows straddle pages), each row's source light S.
       VLH=0x22000000, VLH2=0x22010000, VLP=0x22020000, VLROWS=0x22100000, VLROW0=0xF40, VLS=0x22400000,
       VL_MAXROWS=64, VL_SSTRIDE=0x200,
       // Iteration 11: the carrier pool ([UFO_VL_POOL]), its flags, its entities (VL_ESTRIDE each);
       // a live slot has the mask bit VL_LIVE and its generation (bits 17-26).
       VLPOOL=0x22800000, VLFLAGS=0x22810000, VLENT=0x22900000, VL_ESTRIDE=0x100 };
#define VL_LIVE 0x40000000u
#define VL_FAKE_DRAW 300.0f   // a light farther than this from the player, or from its carrier, is not drawn
#define HELI_MODEL UINT64_C(0x1A2B3C4D5E6F7081)
// The story thread's phone chain in the fake's memory (offsets from PHM; ufo_phone_probe).
enum { PH_OWNER=0x400, PH_ROOT=0x800, PH_TAB=0xA00, PH_SHP=0xB00, PH_GBLK=0x1000, PH_BASE=0x100,
       PH_SVC=0x7000, PH_PC=0x7200, PH_PCD=0x7400, PH_EB=0x7500, PH_EBD=0x7600, PH_SM=0x7700, PH_SMD=0x7800 };
static atomic_uint millis;
static atomic_bool cancel;
static pthread_t main_thread;
static bool threaded;
static Ufo u;
static UfoPrefs prefs;
static int groups;
typedef struct {
    Vec pos;
    int seats[16], max, fight, cop, ride, personal, cls, siren, law;
    bool dead, gone, mission, wreck;
    bool nograv, vnograv;   // SET_ENTITY_HAS_GRAVITY / SET_VEHICLE_GRAVITY off
    float lift_from;        // z when its gravity went off
    // Iteration 6: GET_DRIVER_OF_VEHICLE's ped when it is not physical seat 0 (seats[0], what
    // seat -1 reads), its _GET_DRIVER_SEAT_INDEX, IS_ENTITY_IN_AIR.
    int driver, dseat;
    bool air;
} Entity;
static struct {
    Entity e[100];
    Guid near[40], near_peds[40], strikes[48], ped_strikes[48];
    int shot_batch[48], ped_batch[48], shot_scans[48];
    unsigned shot_ms[48];
    int count, ped_count, checks, calls[U_COUNT], batches, shots, ped_shots, wanted, partner, last, prev;
    int interior, hit, pending, status, corrupt, timeout, task_state, jump, miss;
    bool missing_type, missing_thunk, no_owner, reject, bad_array, far, no_scene, no_audio, no_model, wrong_id;
    bool laser, no_section, fail_binding, fallback, wrong_owner, cancel_last, stale, bad_model;
    uint8_t scratch[4096], batch[UFO_BATCH_BYTES];
    bool missing_batch;
    unsigned charged, scene7_start, scene7_length, seat_ms, request_ms;
    bool stuck, flip, invalid_who, owner_down, missing_scratch, no_fx;
    uint32_t fx_asset;
    int fx_loops, fx_stops, fx_starts, moves_at_charge, bound;
    bool foreign;
    unsigned lock_ms;
    int stale_seats;
    uint8_t mem[0x7900];
    bool phone, phone_open, phone_stuck;
    int latches, unlatches, blasts;
    unsigned latched_ms;
    uint64_t rebind_rc;
    // Iteration 4: OP_CHASE round trips, the ship's owning script, slow scripts.
    int chases, grabs, unpinned_grabs;
    uint32_t ship_owner, who, slow_sid;
    bool grab_refused;
    int who_reads, task_polls, delayed_polls, exists_error, pinned_timeouts;
    int unpinned_delete, unpinned_abort;
    bool recent, null_array, changed_count, partial_match, change_type, unrelated, fault;
    int table_reads, script_reads, local_reads, type_reads, array_reads;
    uint32_t array_flags;
    // Iteration 5: lift physics, sky bolts, shakes, pauses, the story thread.
    bool no_lamps, paused, alt_ok;
    int bolts, shakes, ped_lifts, midair;
    int lamp_reads, belly_reads, paused_calls;
    Vec hold_pos, hold_rot, ship_rot;
    unsigned story_sid, slow_ms;
    // Iteration 6: Scene 16, owner probes.
    int s16_scenes, s16_binds, s16_strings, s16_bools, s16_aborts, s16_clears, s16_car, s16_rc;
    bool s16_open, s16_started, s16_fired, s16_vseen, s16_never_ready, s16_no_section, s16_moved;
    unsigned s16_load_ms, s16_start_ms, s16_fire_ms, s16_reprep_until, s16_load_delay;
    Vec s16_origin;
    int down_calls, sid_players;
    uint32_t answer_sid;
    // Iteration 7: the clearance probes (towers: static geometry, a square footprint of half
    // side r up to top), the sounds played per slot, the largest batch, page-crossing copies.
    uint8_t clear[UFO_CLEAR_BYTES];
    bool missing_clear;
    struct { float x, y, r, top; } tower[4];
    int towers, clear_probes, sound_n[3], max_batch;
    Vec cprobe[64];
    unsigned cprobe_n;
    // Iteration 8: the managed lights. Each row as the natives left it (foreign: someone else's),
    // each row's source light S as the engine task rebuilt it (and the payload patched it); H's
    // state (2: photo mode), the rows' capacity, length and array generation; what [UFO_VL_MGR]
    // holds (0: no manager).
    struct VlRow {
        Vec pos, dir, tan, rgb;
        float power, range, inner, outer, width, length;
        uint8_t visible, type, preset, deleted, d0, d1;
        bool foreign;
        int target;      // the entity a shown row's beam ends on
        Vec origin;      // where a shown row's beam starts: its lamp or the belly
    } vl[VL_MAXROWS];
    uint8_t vl_s[VL_MAXROWS][VL_S_BYTES];
    uint64_t vl_h;
    uint32_t vl_state, vl_cap, vl_len, vl_gen, vl_preset_flags[4];
    uint16_t vl_npresets;
    bool vl_bad_rtype, vl_unreadable;
    int vl_creates, vl_releases, vl_counts, vl_shows, vl_shown, vl_rebuilds, vl_pokes, vl_idx0;
    // Iteration 9: OP_VL_FLUSH runs (the engine task, run by the payload: free roam's frame graph
    // never does), its bytes changed (1 the prologue, 2 the manager load); the clock's hour;
    // the sounds by id: a reference held, playing.
    int flushes, flush_corrupt, hour, clock_reads, last_clock;
    bool snd_held[3], snd_on[3];
    int snd_stops, snd_frees, bank_frees;
    int vl_spot_max, vl_cap_max, vl_svol;   // most spots / cores shown at once; volumetric S at the strike
    // Iteration 11: the carrier H+48 (handle, its +70 bytes, where the world last registered it: the
    // task's refresh; dead: its slot freed), H+3C; OP_VL_MOVE calls, moves, plain flushes, refreshes;
    // what the op meets (vl_inject 1 a foreign row, 2 the carrier replaced, 3 photo mode, 4 our rows
    // clean); what the first SHOW 1 brings (vl_after 1 photo mode, 2 a foreign row); the move's blocks
    // or constants changed; rows of ours drawn at the strike; S origins of the last rebuild.
    uint32_t vl_carrier, vl_deferred;
    uint8_t vl_cenc[16];
    Vec vl_creg, vl_origin;
    bool vl_cdead;
    int vl_move_calls, vl_moves, vl_plain, vl_refreshes, vl_inject, vl_after, move_corrupt, vl_drawn;
    uint8_t vl_written[16];   // the 16 bytes the last OP_VL_MOVE stored at +70
    unsigned vl_ms;                         // the last SHOW 1
    int site_corrupt, site_reads;           // ufo_hash_sites: that handler's hash one bit off
    // The looped effects (FX_LOOP handles), the one-shots by kind, USE-right-before-start.
    struct { int32_t h; uint32_t fx; bool live, killed; unsigned ms; } loop[64];
    int loop_n, portals, arcs, evolves, loop_stops, loop_kills;
    unsigned evolve_ms, portal_ms;
    int fx_breach, fx_air, fx_sparks, fx_dis, fx_primary_b, fx_sparks_b, fx_batch;
    uint64_t seq, use_seq;
    bool no_puzz;
    // Iteration 10: the weather as the updater G014EA190 keeps it (hashes, 0: none): the next type,
    // the persisted type, a transition's target, its end (ms), "persist at the end", "return after
    // it" and that return's ms; the type the forecast gives a return; frozen; the table without
    // overcastdark; a return that never starts (wx_stuck); counts.
    uint32_t wx_next, wx_held, wx_target, wx_forecast;
    unsigned wx_end, wx_ret_ms;
    bool wx_persist_end, wx_return, wx_frozen, wx_no_dark, wx_stuck;
    int wx_sets, wx_backs, wx_nows, wx_queries;
    // Iteration 12: the timecycle modifier slot (ufo_natives.h UFO_TC_STATE) as the natives and the
    // updater G00A70B10 keep it, and the fade-out's end (ms); the table without Mangrove fog; the
    // slot unreadable; its runtime checks changed (tc_corrupt 1 GET's read, 2 CLEAR's block); counts.
    UfoTc tc;
    unsigned tc_out_end;
    bool tc_no_fog, tc_unreadable;
    int tc_corrupt, tc_sets, tc_strengths, tc_outs, tc_clears, tc_gets;
    // Weather races: our transition read back as another type (a global key remap), and the
    // SET's answer lost wx_drop times (the transition lands, the round trip fails).
    uint32_t wx_remap;
    int wx_drop;
} w;

static Guid guid(int i) { return (Guid){i,i ? UINT64_C(0xabcde00000000000)+i : 0}; }
static void put(void *p, size_t off, uint64_t x) { memcpy((char *)p+off,&x,8); }
static uint32_t get32(void *p, size_t off) { uint32_t x; memcpy(&x,(char *)p+off,4); return x; }
static float f32(uint64_t slot) { float f; uint32_t b=(uint32_t)slot; memcpy(&f,&b,4); return f; }
static Vec vec2(const uint64_t *a) { return (Vec){f32(a[0]),f32(a[0]>>32),f32(a[1]),0}; }   // V()
static float flat2(Vec a, Vec b) { return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y); }
static float dist2(Vec a, Vec b) { return flat2(a,b)+(a.z-b.z)*(a.z-b.z); }
static bool same_vec(Vec a, Vec b) { return a.x==b.x && a.y==b.y && a.z==b.z; }
enum { SUNNY=0x614A1F91, CLOUDS=0x30FDAF5C, RAINY=0x54A69840 };
static bool wx_known(uint32_t h) {
    return h==SUNNY || h==CLOUDS || h==RAINY || h==UFO_WX_OVERCAST || (h==UFO_WX_DARK && !w.wx_no_dark);
}
// The updater, every call (a frame went by): at a transition's end its type is applied and kept
// (persist at the end) or applied with the persisted type and the target cleared (G014F29F0);
// "return after it" then starts the return to the forecast, persist at the end clear.
static void wx_tick(void) {
    if (!w.wx_target || atomic_load(&millis)<w.wx_end) return;
    uint32_t t=w.wx_target;
    w.wx_next=t;
    w.wx_target=0;
    w.wx_held=w.wx_persist_end ? t : 0;
    if (w.wx_return && !w.wx_stuck) {
        w.wx_target=w.wx_forecast;
        w.wx_end=atomic_load(&millis)+w.wx_ret_ms;
        w.wx_persist_end=false;
    }
    w.wx_return=false;
}
// The sky as nobody touched it: nothing persisted, nothing on its way, and nothing of ours left.
static bool sky(void) { return !w.wx_held && !w.wx_target && !u.wx; }
// The timecycle's modifier array: Mangrove fog at 7, another mission's modifier (TC_OTHER) at 3.
enum { TC_FOG_IDX=7, TC_OTHER=0x3D6C2A11, TC_OTHER_IDX=3 };
static int32_t tc_index(uint32_t key) {
    return key==UFO_TC_FOG && !w.tc_no_fog ? TC_FOG_IDX : key==TC_OTHER ? TC_OTHER_IDX : -1;
}
// The updater: a transition in first (G00A70B10 tests target before anything); else an out at its
// end clears current, out and weight; the strength stays (G00A732D4..330E).
static void tc_tick(void) {
    if (w.tc.target<0 && w.tc.current>=0 && w.tc.out && atomic_load(&millis)>=w.tc_out_end) {
        w.tc.current=-1; w.tc.out=0; w.tc.weight=0;
    }
}
// The slot as nobody touched it: free, at full strength, nothing of ours left.
static bool tc_clean(void) {
    return w.tc.current==-1 && w.tc.target==-1 && !w.tc.out && w.tc.strength==1.0f && !u.tc;
}
static void tc_reset(void) { w.tc=(UfoTc){.current=-1,.strength=1.0f,.target=-1}; }
static int index_of(uint64_t va) {
    for (int i=0;i<U_COUNT;i++) if (ufo_handlers[i].va==va) return i;
    return -1;
}
static void worker(void) { if (threaded) assert(!pthread_equal(pthread_self(),main_thread)); }
double ufo_now(void) { return atomic_load(&millis)*0.001; }
uint64_t ufo_test_ctl(void) { worker(); return CTL; }
uint64_t ufo_test_alloc(const char *tag, uint32_t len) {
    worker();
    if (!strcmp(tag,"ufo.batch")) {
        assert(len==UFO_BATCH_BYTES);
        return w.missing_batch ? 0 : BATCH;
    }
    if (!strcmp(tag,"ufo.clear")) {
        assert(len==sizeof w.clear);
        return w.missing_clear ? 0 : CLEAR;
    }
    assert(len==4096 && !strcmp(tag,"ufo.scratch"));
    return w.missing_scratch ? 0 : SCR;
}
uint64_t ufo_test_code_alloc(const char *tag, uint32_t len, uint64_t near) {
    worker();
    assert(!strcmp(tag,"ufo.vmthunk.v8") && len>0 && len<=2560 && near==0);
    return w.missing_thunk ? 0 : THUNK_VA;
}
int ufo_test_code_write(const char *tag, uint32_t off, const void *bytes, uint32_t n, const void *old) {
    worker();
    assert(!strcmp(tag,"ufo.vmthunk.v8") && off==0 && bytes && n>0 && n<=2560 && old==NULL);
    return w.missing_thunk ? PH_CODE_BUSY : PH_CODE_OK;
}

// The game's controller update: 200 ms after the latch, the canonical put-away.
static void phone_tick(void) {
    if (w.mem[PH_PC+0xB8] && !w.phone_stuck && atomic_load(&millis)>=w.latched_ms+200) {
        w.mem[PH_PC+0xB8]=0; w.mem[PH_SM+0x28]=1; w.mem[PH_EB+0x41]=0;
    }
}

// The PS5 SDK's kernel_proc_copyin / copyout fallback copies `size` bytes from every page after
// the first (ufo_natives.c game_copy): a copy may never cross a 4 KiB page.
static void one_page(uint64_t addr, uint32_t size) {
    assert(size>0 && (addr>>12)==((addr+size-1)>>12));
}

// ufo_hash_sites: the native hash each optional handler loads (movabs) at its offset.
static bool site_read(uint64_t addr, void *p, uint32_t size) {
    for (int s=0;s<UFO_HASH_SITES;s++) {
        const UfoHashSite *h=&ufo_hash_sites[s];
        uint64_t at=ufo_handlers[h->id].va+h->off;
        if (addr<at || addr+size>at+10) continue;
        memcpy(p,h->code+(addr-at),size);
        if (w.site_corrupt==(int)h->id && addr==at) ((uint8_t *)p)[2]^=1;
        w.site_reads++;
        return true;
    }
    return false;
}

// ---- Iteration 8: the script-managed light manager (ufo_natives.h UFO_VL_MGR) ----
static Vec vadd(Vec a, Vec b, float k) { return (Vec){a.x+b.x*k,a.y+b.y*k,a.z+b.z*k,0}; }
static float vdot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static uint64_t vl_rows_va(uint32_t gen) { return VLROWS+(uint64_t)gen*0x10000+VLROW0; }
static uint64_t vl_s_va(unsigned i) { return VLS+(uint64_t)i*VL_SSTRIDE; }
static float vl_f(unsigned i, unsigned off) { float f; memcpy(&f,w.vl_s[i]+off,4); return f; }
// The carrier's +70 as the task reads it (G06785190 067851FE..0678522D: int16 sectors at +7C/+7E,
// sector * 32 + remainder fused) and writes it back (0678535B..067853AD: truncated toward zero, the
// remainder p - t * 32 fused, z kept).
static Vec tq_decode(const uint8_t at[16]) {
    float fx, fy, z;
    int16_t sx, sy;
    memcpy(&fx,at,4); memcpy(&fy,at+4,4); memcpy(&z,at+8,4); memcpy(&sx,at+12,2); memcpy(&sy,at+14,2);
    return (Vec){fmaf((float)sx,32.0f,fx),fmaf((float)sy,32.0f,fy),z,0};
}
static void tq_encode(Vec p, uint8_t at[16]) {
    float tx=truncf(p.x*0.03125f), ty=truncf(p.y*0.03125f), fx=fmaf(-tx,32.0f,p.x), fy=fmaf(-ty,32.0f,p.y);
    int16_t sx=(int16_t)tx, sy=(int16_t)ty;
    memcpy(at,&fx,4); memcpy(at+4,&fy,4); memcpy(at+8,&p.z,4); memcpy(at+12,&sx,2); memcpy(at+14,&sy,2);
}
static uint32_t vl_cidx(void) { return w.vl_carrier&0x1ffff; }
static bool vl_clive(void) { return vl_cidx()!=0x1ffff && !w.vl_cdead; }
static uint32_t vl_cflags(uint32_t i) { return i==vl_cidx() && vl_clive() ? VL_LIVE|(w.vl_carrier&0x7fe0000u) : 0; }
static Vec vl_cpos(void) { return tq_decode(w.vl_cenc); }
static void vl_carrier_at(Vec p) { tq_encode(p,w.vl_cenc); w.vl_creg=vl_cpos(); }
// A live carrier is registered where its +70 says: nothing moves it without the task's refresh.
static bool vl_registered(void) {
    Vec c=vl_cpos();
    return !vl_clive() || (w.vl_creg.x==c.x && w.vl_creg.y==c.y && w.vl_creg.z==c.z);
}
// Rows not deleted, anyone's (what LIGHT_COUNT / LIGHT_RELEASE answer).
static int vl_active(void) {
    int n=0;
    for (unsigned i=0;i<w.vl_len;i++) n+=!w.vl[i].deleted;
    return n;
}
// Rows of ours not released.
static int vl_live(void) {
    int n=0;
    for (unsigned i=0;i<w.vl_len;i++) n+=!w.vl[i].foreign && !w.vl[i].deleted;
    return n;
}
static int loops_live(void) {
    int n=0;
    for (int i=0;i<w.loop_n;i++) n+=w.loop[i].live;
    return n;
}
static int loop_find(int32_t h) {
    for (int i=0;i<w.loop_n;i++) if (w.loop[i].h==h) return i;
    return -1;
}
// Row i as the game lays it out (the fields the payload reads: G06C92710, G06785190).
static void vl_row_bytes(unsigned i, uint8_t row[VL_ROW]) {
    const struct VlRow *r=&w.vl[i];
    memset(row,0,VL_ROW);
    memcpy(row+VL_M_POS,&r->pos,16);
    row[VL_M_VISIBLE]=r->visible;
    row[VL_M_TYPE]=r->type;
    row[VL_M_PRESET]=r->preset;
    row[VL_M_DELETED]=r->deleted;
    row[VL_M_DIRTY]=r->d0;
    row[VL_M_DIRTY+1]=r->d1;
    put(row,VL_M_SOURCE,vl_s_va(i));
}
// The manager's memory: VL_NOT_MINE for any other address.
enum { VL_NOT_MINE=0x7fff };
static int vl_read(uint64_t addr, void *p, uint32_t size) {
    uint8_t *b=p;
    if (addr==UFO_VL_MGR) {
        assert(size==8);
        if (w.vl_unreadable) return PHONE_GAME_FAULT;
        put(p,0,w.vl_h);
        return PHONE_GAME_OK;
    }
    if (addr==VLH || addr==VLH2) {
        assert(size==VL_H_BYTES && addr==w.vl_h);   // only the manager [UFO_VL_MGR] names now
        uint32_t carrier=w.vl_carrier;
        memcpy(b+VL_H_DEFERRED,&w.vl_deferred,4);
        memcpy(b+VL_H_STATE,&w.vl_state,4);
        put(b,VL_H_PRESETS,VLP);
        memcpy(b+VL_H_NPRESETS,&w.vl_npresets,2);
        memcpy(b+VL_H_CAP,&w.vl_cap,4);
        memcpy(b+VL_H_LEN,&w.vl_len,4);
        put(b,VL_H_ROWS,vl_rows_va(w.vl_gen));
        memcpy(b+VL_H_CARRIER,&carrier,4);
        return PHONE_GAME_OK;
    }
    if (addr>=VLP && addr<VLP+(uint64_t)w.vl_npresets*VL_PRESET_SIZE) {
        assert(size==4 && (addr-VLP)%VL_PRESET_SIZE==VL_PRESET_FLAGS);
        memcpy(p,&w.vl_preset_flags[(addr-VLP)/VL_PRESET_SIZE],4);
        return PHONE_GAME_OK;
    }
    if (addr>=VLROWS && addr<VLS) {
        uint64_t base=vl_rows_va(w.vl_gen);
        assert(addr>=base && "a stale rows pointer: a grow moved the array, the old one is freed");
        for (uint32_t k=0;k<size;) {
            uint64_t off=addr+k-base;
            unsigned i=(unsigned)(off/VL_ROW), o=(unsigned)(off%VL_ROW);
            assert(i<w.vl_len);   // a row past the length is never read
            uint8_t row[VL_ROW];
            vl_row_bytes(i,row);
            uint32_t n=VL_ROW-o;
            if (n>size-k) n=size-k;
            memcpy(b+k,row+o,n);
            k+=n;
        }
        return PHONE_GAME_OK;
    }
    if (addr>=VLS && addr<VLS+VL_MAXROWS*VL_SSTRIDE) {
        unsigned i=(unsigned)((addr-VLS)/VL_SSTRIDE), o=(unsigned)((addr-VLS)%VL_SSTRIDE);
        assert(i<w.vl_len && o+size<=VL_S_BYTES);
        memcpy(p,w.vl_s[i]+o,size);
        return PHONE_GAME_OK;
    }
    // Iteration 11: the carrier pool (G06785190 067851C2..067851FE), read only as the task reads it.
    if (addr==UFO_VL_POOL) { assert(size==8); put(p,0,VLPOOL); return PHONE_GAME_OK; }
    if (addr==VLPOOL) {
        uint32_t stride=VL_ESTRIDE, mask=VL_LIVE;
        assert(size==VL_POOL_BYTES);
        put(b,VL_POOL_BASE,VLENT); memcpy(b+VL_POOL_STRIDE,&stride,4);
        put(b,VL_POOL_FLAGS,VLFLAGS); memcpy(b+VL_POOL_MASK,&mask,4);
        return PHONE_GAME_OK;
    }
    if (addr>=VLFLAGS && addr<VLFLAGS+0x20000*4) {
        assert(size==4 && !((addr-VLFLAGS)&3));
        uint32_t f=vl_cflags((uint32_t)((addr-VLFLAGS)/4));
        memcpy(p,&f,4);
        return PHONE_GAME_OK;
    }
    if (addr>=VLENT && addr<VLENT+UINT64_C(0x20000)*VL_ESTRIDE) {
        uint64_t o=addr-VLENT;
        assert(size==16 && o%VL_ESTRIDE==VL_CARRIER_POS && o/VL_ESTRIDE==vl_cidx() && vl_clive());
        memcpy(p,w.vl_cenc,16);
        return PHONE_GAME_OK;
    }
    return VL_NOT_MINE;
}
// The engine task G06785190: each row with +81 set or +80 == 1 rebuilt into its S from scratch
// (G053A13A0: flags 2004000h | its preset's, no preset the defaults 1.0; intensity +2C its own
// for a visible row not deleted, else 0; the render type from the managed type, 1 -> 2, 2 -> 4),
// both bytes cleared. It runs on an OP_VL_FLUSH, and on its own only in photo mode (H+0 == 2,
// each OP_BATCH: a frame went by). vl_bad_rtype: S comes out a point light.
enum { VL_S_POWER=0x2C };
// Iteration 11: the S origin is the live carrier's +70 (else the focus entity: the player), each S
// at its row's position less the origin (S+10); a live carrier with a rebuilt +80 == 1 row is
// re-encoded where it is and re-registered there (0678533C..067853CA).
enum { VL_S_REL=0x10 };
static void vl_process(void) {
    bool live=vl_clive(), refresh=false;
    Vec origin=live ? vl_cpos() : w.e[ME].pos;
    w.vl_origin=origin;
    for (unsigned i=0;i<w.vl_len;i++) {
        struct VlRow *r=&w.vl[i];
        if (!r->d1 && r->d0!=1) continue;
        refresh|=r->d0==1;
        uint8_t *s=w.vl_s[i];
        uint32_t flags=0x2004000u|(r->preset<w.vl_npresets ? w.vl_preset_flags[r->preset] : 0);
        float one=1.0f, power=r->visible && !r->deleted ? r->power : 0.0f;
        memset(s,0,VL_S_BYTES);
        memcpy(s+VL_S_POWER,&power,4);
        memcpy(s+VL_S_FLAGS,&flags,4);
        memcpy(s+VL_S_OUTER_EXP,&one,4);
        memcpy(s+VL_S_VOL,&one,4);
        memcpy(s+VL_S_VOL_SIZE,&one,4);
        memcpy(s+VL_S_OUTER,&one,4);
        s[VL_S_RTYPE]=w.vl_bad_rtype ? 1 : r->type==1 ? 2 : r->type==2 ? 4 : 1;
        Vec rel={r->pos.x-origin.x,r->pos.y-origin.y,r->pos.z-origin.z,0};
        memcpy(s+VL_S_REL,&rel,12);
        r->d0=r->d1=0;
        w.vl_rebuilds++;
    }
    if (live && refresh) {
        uint8_t again[16];
        tq_encode(vl_cpos(),again);
        assert(same_vec(tq_decode(again),vl_cpos()));   // the re-encode keeps the position
        memcpy(w.vl_cenc,again,16);
        w.vl_creg=vl_cpos();
        w.vl_refreshes++;
    }
}
// The exposure band the payload is in (ufo_core.c bands): that of the hour the clock last
// answered (night 21-4, twilight 5-6 / 18-20, day 7-17), hour 12 before any reading, without the
// clock or for an hour outside 0..23.
typedef struct {
    float cruise, charge, spot_power, spot_vol, spot_size, spot_inner, spot_outer;
    float core_power, core_vol, core_size, core_radius, core_width;
} TBand;
static TBand tband(void) {
    static const TBand b[3]={
        { 140000, 280000,  150000, 1800,1.8f,0.6f,2.4f,  60000, 2500,1.4f,1.3f,0.08f},
        { 900000,2000000,  550000, 6500,1.8f,0.6f,2.4f, 240000, 9000,1.4f,1.3f,0.08f},
        {4500000,10000000,2000000,24000,2.2f,0.7f,2.6f, 900000,34000,1.6f,1.4f,0.10f},
    };
    int h=w.clock_reads ? w.last_clock : 12;
    if (h<0 || h>23) h=12;
    return b[h>=21 || h<=4 ? 0 : h>=7 && h<=17 ? 2 : 1];
}
// What vl_settle may write into S: the four volumetric fields and the flags (1000h added, last),
// each 4 bytes, on a shown row of ours the engine task has rebuilt as its type's render type.
static void vl_poke(uint64_t addr, const void *p, uint32_t size) {
    unsigned i=(unsigned)((addr-VLS)/VL_SSTRIDE), o=(unsigned)((addr-VLS)%VL_SSTRIDE);
    assert(size==4 && (o==VL_S_FLAGS || o==VL_S_OUTER_EXP || o==VL_S_VOL || o==VL_S_VOL_SIZE || o==VL_S_OUTER));
    assert(i<w.vl_len && w.vl_h==VLH);
    const struct VlRow *r=&w.vl[i];
    assert(!r->foreign && !r->deleted && !r->d0 && !r->d1 && r->visible);
    assert(w.vl_s[i][VL_S_RTYPE]==(r->type==1 ? 2 : 4));
    bool spot=r->type==1;
    TBand b=tband();
    float f, vol=spot ? b.spot_vol : b.core_vol;
    memcpy(&f,p,4);
    assert(vol<65504.0f);
    if (o==VL_S_FLAGS) {
        uint32_t set;
        memcpy(&set,p,4);
        assert(set==(get32(w.vl_s[i],VL_S_FLAGS)|VL_FLAG_VOLUME) && vl_f(i,VL_S_VOL)==vol);
    } else if (o==VL_S_VOL) assert(f==vol);
    else if (o==VL_S_VOL_SIZE) assert(f==(spot ? b.spot_size : b.core_size));
    else assert(f==1.0f);
    memcpy(w.vl_s[i]+o,p,4);
    w.vl_pokes++;
}
// The rows of ours shown and volumetric (S flags 1000h) as the volley strikes.
// Drawn (iteration 11): a live carrier within VL_FAKE_DRAW of the player, the S within it of its
// carrier and at its row's position from there.
static void vl_strike_sample(void) {
    int n=0, drawn=0;
    Vec c=vl_cpos();
    bool near=vl_clive() && dist2(c,w.e[ME].pos)<VL_FAKE_DRAW*VL_FAKE_DRAW;
    for (unsigned i=0;i<w.vl_len;i++) {
        const struct VlRow *r=&w.vl[i];
        if (r->foreign || r->deleted || !r->visible || !(get32(w.vl_s[i],VL_S_FLAGS)&VL_FLAG_VOLUME)) continue;
        n++;
        Vec rel;
        memcpy(&rel,w.vl_s[i]+VL_S_REL,12);
        rel.pad=0;
        drawn+=near && dist2(rel,(Vec){0})<VL_FAKE_DRAW*VL_FAKE_DRAW &&
               dist2((Vec){c.x+rel.x,c.y+rel.y,c.z+rel.z,0},r->pos)<1e-4f;
    }
    w.vl_svol=n;
    w.vl_drawn=drawn;
}
// Every index a light native gets must be a row of ours in the manager of the volley: the game
// never bounds-checks it.
static struct VlRow *vl_ours(uint64_t i) {
    assert(w.vl_h==VLH && i<w.vl_len && !w.vl[i].deleted && !w.vl[i].foreign);
    return &w.vl[i];
}

static int read_game(uint64_t addr, void *p, uint32_t size) {
    worker();
    one_page(addr,size);
    int id=index_of(addr), rc;
    memset(p,0,size);
    if (site_read(addr,p,size)) return PHONE_GAME_OK;
    // Iteration 12: the timecycle slot, and its two checks (GET's read, CLEAR's writes).
    if (addr==UFO_TC_STATE) {
        assert(size==sizeof(UfoTc));
        if (w.tc_unreadable) return PHONE_GAME_FAULT;
        memcpy(p,&w.tc,size);
        return PHONE_GAME_OK;
    }
    if (addr==ufo_handlers[U_TC_GET].va+UFO_TC_GET_SITE || addr==ufo_handlers[U_TC_CLEAR].va+UFO_TC_CLEAR_AT) {
        bool get=addr==ufo_handlers[U_TC_GET].va+UFO_TC_GET_SITE;
        assert(size==(get ? sizeof ufo_tc_get_site : UFO_TC_CLEAR_LEN));
        memcpy(p,get ? ufo_tc_get_site : ufo_tc_clear_code,size);
        if (w.tc_corrupt==(get ? 1 : 2)) ((uint8_t *)p)[get ? 4 : 27]^=1;
        return PHONE_GAME_OK;
    }
    if (addr==UFO_VL_FLUSH) {
        // The managed lights' engine task: its prologue, then its manager load at +0x11.
        uint8_t *b=p;
        assert(size==UFO_VL_FLUSH_SITE+7);
        memcpy(b,ufo_vl_flush_code,16);
        memcpy(b+UFO_VL_FLUSH_SITE,ufo_vl_flush_site,7);
        if (w.flush_corrupt==1) b[9]^=1;
        if (w.flush_corrupt==2) b[UFO_VL_FLUSH_SITE+3]^=1;
        return PHONE_GAME_OK;
    }
    // Iteration 11: the task's carrier and refresh blocks, the encoding's constants (rodata);
    // move_corrupt 1/2 a block's last byte, 3 the scale, 4 the encode's 32.0.
    if (addr==UFO_VL_FLUSH+UFO_VL_CARRIER_AT || addr==UFO_VL_FLUSH+UFO_VL_REFRESH_AT) {
        bool a=addr==UFO_VL_FLUSH+UFO_VL_CARRIER_AT;
        assert(size==(a ? UFO_VL_CARRIER_LEN : UFO_VL_REFRESH_LEN) && !w.flush_corrupt);
        memcpy(p,a ? ufo_vl_task_carrier : ufo_vl_task_refresh,size);
        if (w.move_corrupt==(a ? 1 : 2)) ((uint8_t *)p)[size-1]^=1;
        return PHONE_GAME_OK;
    }
    if (addr==UFO_VL_QMASK || addr==UFO_VL_QSCALE) {
        assert(size==16);
        memcpy(p,addr==UFO_VL_QMASK ? ufo_vl_qmask : ufo_vl_qscale,16);
        if (w.move_corrupt==3 && addr==UFO_VL_QSCALE) ((uint8_t *)p)[3]^=1;
        return PHONE_GAME_OK;
    }
    if (addr==UFO_VL_Q32 || addr==UFO_VL_Q1) {
        float f=addr==UFO_VL_Q1 ? 1.0f : w.move_corrupt==4 ? 16.0f : 32.0f;
        assert(size==4);
        memcpy(p,&f,4);
        return PHONE_GAME_OK;
    }
    if (id>=0) {
        assert(size==16);
        w.checks++;
        memcpy(p,ufo_handlers[id].code,16);
        uint8_t *b=p;
        if (id==U_POS && w.jump) {
            b[0]=0xe9;
            int32_t offset=(int32_t)(0x805ae100-addr-5);
            memcpy(b+1,&offset,4);
            b[5]=0x90;
            if (w.jump>1) b[w.jump-1]^=1;
        }
        if (w.corrupt==id) b[15]^=1;
    } else if (addr>=SCR && addr+size<=SCR+4096) {
        memcpy(p,w.scratch+(addr-SCR),size);
    } else if (addr>=BATCH && addr+size<=BATCH+UFO_BATCH_BYTES) {
        memcpy(p,w.batch+(addr-BATCH),size);
    } else if (addr>=CLEAR && addr+size<=CLEAR+sizeof w.clear) {
        memcpy(p,w.clear+(addr-CLEAR),size);
    } else if ((rc=vl_read(addr,p,size))!=VL_NOT_MINE) {
        return rc;
    } else if (addr==CTL+FB_NC_WHO) {
        assert(size==8);
        w.who_reads++;
        bool invalid=w.no_owner || (w.invalid_who && w.who_reads==1);
        put(p,0,invalid ? 0 : (UINT64_C(2)<<32)|(w.who ? w.who : SID));
    } else if (addr==CTL+FB_NC_SEEN) {
        assert(size==32);
        if (w.recent) {
            const uint32_t ids[8]={32,25,26,27,28,0,30,7};
            memcpy(p,ids,sizeof ids);
        } else if (!w.no_owner) {
            ((uint32_t *)p)[SID&7]=SID;
            if (w.slow_sid) ((uint32_t *)p)[w.slow_sid&7]=w.slow_sid;
        }
    } else if (addr==0x0e946310) {
        assert(size==16);
        w.table_reads++;
        if (w.recent) { put(p,0,16); put(p,8,SCRIPTS); }
    } else if (addr>=SCRIPTS && addr<SCRIPTS+16*16) {
        // Independently precomputed slots. 27 collides with 32, 30 with 26.
        const unsigned ids[16]={[0]=28,[4]=7,[8]=32,[9]=27,[10]=25,[12]=SID,[13]=26,[14]=30};
        unsigned sid=ids[(addr-SCRIPTS)/16];
        assert(size==16 && sid && !(addr&15));
        put(p,0,sid); put(p,8,INSTANCE+sid*4096);
    } else if (addr>=INSTANCE && addr<INSTANCE+128*4096) {
        unsigned sid=(addr-INSTANCE)/4096;
        uint32_t v=0;
        if ((addr&4095)==0x270) { assert(size==8); put(p,0,PROGRAM); }
        else {
            assert(size==4);
            if ((addr&4095)==0x350) { v=sid; w.script_reads++; }
            else { assert((addr&4095)==0x2b8); v=0x08d17348; }
            memcpy(p,&v,4);
        }
    } else if (addr==PROGRAM+0x10 || addr==MODULE+0x10) {
        assert(size==0x140);
        if (addr==PROGRAM+0x10) {
            put(p,0,0x08d17348); put(p,0x130,UINT64_C(2)<<32); put(p,0x138,IMPORTS);
        } else {
            put(p,0,0x48391b87); put(p,0x18,UINT64_C(0xfbc)<<32); put(p,0x20,LOCAL);
        }
    } else if (addr==IMPORTS || addr==IMPORTS+24) {
        assert(size==24);
        if (addr==IMPORTS) put(p,0,PROGRAM);
        else {
            put(p,0,MODULE); put(p,8,0x48391b87);
            put(p,16,(UINT64_C(0x8238)<<32)|0x727c);
        }
    } else if (addr==LOCAL+0x5a3*0x88) {
        assert(size==120);
        w.local_reads++;
        put(p,8,0x3025); put(p,16,UINT64_C(0x5A67CA801EB43EC7));
        put(p,24,UINT64_C(0x5a3b03d98fd)); put(p,0x68,UINT64_C(0x400022)<<32);
        put(p,0x70,0x30020);
    } else if (addr==ARRAY) {
        assert(size==40);
        put(p,0,0xeb6c690);
        bool again=w.array_reads++>0;
        put(p,8,(UINT64_C(40)<<32)+w.count+(again && w.changed_count));
        uint32_t flags=again ? w.array_flags : w.array_flags&1;
        put(p,16,(w.bad_array ? 8 : 16) | ((uint64_t)flags<<32));
        put(p,32,0xeb6c718);
    } else if (addr==ARRAY+40) {
        assert(size<=UFO_LIMIT*16);
        memcpy(p,w.near,size);
    } else if (addr==0x0e947e30) {
        assert(size==16);
        if (w.partial_match) { put(p,0,UINT64_C(0x200000002)); put(p,8,TYPES); }
        else if (!w.missing_type) { put(p,0,UINT64_C(0x100000001)); put(p,8,TYPES); }
    } else if (addr==TYPES) {
        assert(size==(w.partial_match ? 16 : 8));
        put(p,0,TYPE);
        if (w.partial_match) put(p,8,TYPE+0x88);
    } else if (addr==TYPE || addr==TYPE+0x88) {
        assert(size==120);
        put(p,8,0x3025); put(p,16,UINT64_C(0x5A67CA801EB43EC7));
        put(p,24,w.wrong_id ? UINT64_C(0x5a3b03d98fd) : UINT64_C(0xc0000000b03d98fd)); put(p,32,0x8000002e);
        put(p,0x70,0x30020);
        if (w.fault) return PHONE_GAME_FAULT;
        if (w.unrelated) { put(p,16,0); put(p,24,0); }
        if (w.partial_match) ((uint8_t *)p)[addr==TYPE ? 16 : 24]^=1;
        if (w.change_type && ++w.type_reads>1) put(p,8,0x3024);
    } else if (addr==TASK) {
        assert(size==56);
        put(p,0,TYPE); put(p,8,w.wrong_owner ? 777 : SID);
        if (w.delayed_polls && ++w.task_polls>w.delayed_polls) w.task_state=5;
        ((uint8_t *)p)[0x12]=w.task_state;
        Guid g=guid(UFO);
        if (w.task_state==5) memcpy((char *)p+0x28,&g,16);
    } else if (addr>=PHM && addr+size<=PHM+sizeof w.mem) {
        phone_tick();
        // The VM context names the running script only while one runs (PID 178: its +08
        // thread read 0 from outside): phone_game_read sees zeros there.
        if (addr>=PHM+0x30) memcpy(p,w.mem+(addr-PHM),size);
    } else if (addr>=UINT64_C(0x7f0000000000)) {
        return PHONE_GAME_FAULT;    // unmapped
    } else if (addr==WRAP) {
        assert(size==24);
        put(p,8,0x0a5cb4a0); put(p,16,w.laser ? 16 : 7);
    } else {
        fprintf(stderr,"unexpected read %llx/%u\n",(unsigned long long)addr,size);
        assert(0 && "unexpected read");
    }
    return PHONE_GAME_OK;
}

static int write_game(uint64_t addr, const void *p, uint32_t size) {
    worker();
    one_page(addr,size);
    if (addr>=CLEAR && addr+size<=CLEAR+sizeof w.clear) {
        memcpy(w.clear+(addr-CLEAR),p,size);
        return PHONE_GAME_OK;
    }
    if (addr>=BATCH && addr+size<=BATCH+UFO_BATCH_BYTES) {
        memcpy(w.batch+(addr-BATCH),p,size);
        return PHONE_GAME_OK;
    }
    if (addr>=VLS && addr<VLS+VL_MAXROWS*VL_SSTRIDE) {
        vl_poke(addr,p,size);
        return PHONE_GAME_OK;
    }
    assert(addr>=SCR && addr+size<=SCR+4096);
    memcpy(w.scratch+(addr-SCR),p,size);
    return PHONE_GAME_OK;
}

static void output(uint64_t *ret, int i) {
    Guid g=guid(i);
    memcpy(ret,&g,sizeof g);
}

// A paused game: no script thread runs, every call waits out its 1 s and reports status 2.
static int paused_call(void) {
    w.paused_calls++;
    atomic_fetch_add(&millis,1000);
    return PHONE_NATIVE_TIMEOUT;
}
// The script a test lets the pin choose besides SID (the story thread, sid 7).
static bool alt(unsigned sid) { return w.alt_ok && sid && sid==w.slow_sid; }
// What the fake's UFO lamps read: the hull position plus the local offset (no rotation).
static bool lamp(Vec l) {
    return fabsf(l.x)>=2.9f && fabsf(l.x)<=5.0f && l.y>=5.8f && l.y<=11.6f && l.z>0.8f && l.z<1.3f;
}

// The live target whose aim point (its centre raised 0.9 / 1.0, or 1.3 / 4.0 in a lifting style)
// the ray a + s d passes through most closely (within 5 cm), s >= 1 (*along); -1 if none.
static int vl_target(Vec a, Vec d, float *along) {
    static const float raise[4]={0.9f,1.0f,1.3f,4.0f};
    int best=-1;
    float bd=0.0025f;
    for (int i=CAR;i<100;i++) {
        if (w.e[i].gone || w.e[i].dead) continue;
        for (int k=0;k<4;k++) {
            Vec c=w.e[i].pos;
            c.z+=raise[k];
            float s=vdot((Vec){c.x-a.x,c.y-a.y,c.z-a.z,0},d), e=dist2(vadd(a,d,s),c);
            if (s>=1.0f && e<bd) { bd=e; best=i; *along=s; }
        }
    }
    return best;
}

// A row shown: fully configured with no preset, a unit direction and a unit tangent orthogonal to
// it. A spot starts BEAM_OUT out of a hull lamp (the belly without them) and points at a live
// target's aim point, never at the player: red-orange (1, 0.06, 0) at 100000, its cone 0.6 / 2 deg
// (the natives take radians), its range 1.15 x the beam + 4 m (45-140). The core sits on the
// primary's beam (a spot shown from the same end), centred, as long as it: (1, 0.32, 0.12) at
// 45000, radius 1.1, width 0.08. One spot per target, each from its own lamp, 8 at most; one core.
static void vl_shown_check(struct VlRow *r, unsigned idx) {
    Vec d=r->dir, t=r->tan, a=r->pos;
    assert(r->preset==VL_NO_PRESET && (r->type==1 || r->type==2) && r->power>0);
    assert(fabsf(vdot(d,d)-1)<1e-4f && fabsf(vdot(t,t)-1)<1e-4f && fabsf(vdot(d,t))<1e-4f);
    if (r->type==2) a=vadd(r->pos,d,-0.5f*r->length);   // the core's lamp end
    float s=0;
    int target=vl_target(a,d,&s);
    assert(target>=0);
    Vec o=vadd(a,d,-0.15f), hull=w.e[UFO].pos, belly=hull;
    Vec l={o.x-hull.x,o.y-hull.y,o.z-hull.z,0};
    belly.z-=2.0f;
    if (w.no_lamps) assert(dist2(o,belly)<1e-4f); else assert(lamp(l));
    assert(flat2(vadd(a,d,s),w.e[ME].pos)>=16.0f);
    r->target=target;
    r->origin=o;
    int spots=r->type==1, cores=r->type==2;
    bool primary=false;
    for (unsigned j=0;j<w.vl_len;j++) {
        const struct VlRow *q=&w.vl[j];
        if (j==idx || q->foreign || q->deleted || !q->visible) continue;
        spots+=q->type==1;
        cores+=q->type==2;
        if (q->type==1 && r->type==1) {
            assert(q->target!=target);                              // one spot per target
            if (!w.no_lamps) assert(dist2(q->origin,o)>1.0f);       // each from its own lamp
        }
        if (q->type==1 && r->type==2 && dist2(q->pos,a)<1e-4f) primary=true;
    }
    assert(spots<=8 && cores<=1);
    if (spots>w.vl_spot_max) w.vl_spot_max=spots;
    if (cores>w.vl_cap_max) w.vl_cap_max=cores;
    TBand b=tband();
    if (r->type==1) {
        assert(r->rgb.x==1.0f && fabsf(r->rgb.y-0.06f)<1e-6f && !r->rgb.z && r->power==b.spot_power);
        assert(fabsf(r->inner-b.spot_inner*0.017453292f)<1e-6f && fabsf(r->outer-b.spot_outer*0.017453292f)<1e-6f);
        assert(fabsf(r->range-fminf(140.0f,fmaxf(45.0f,s*1.15f+4.0f)))<0.05f);
    } else {
        assert(r->rgb.x==1.0f && fabsf(r->rgb.y-0.32f)<1e-6f && fabsf(r->rgb.z-0.12f)<1e-6f && r->power==b.core_power);
        assert(fabsf(r->range-b.core_radius)<1e-6f && fabsf(r->width-b.core_width)<1e-6f && fabsf(r->length-s)<0.05f && primary);
    }
}

static int native(uint64_t fn, const uint64_t *a, int count, uint64_t *ret, unsigned flags) {
    worker();
    unsigned sid=flags>>16;
    if (fn==THUNK_VA) {
        assert(count>=3 && (flags&PHONE_NATIVE_ANY_TIME));
        uint64_t op=a[0];
        // The pin reads each candidate's root program on that candidate (OP_CHASE).
        assert(sid==SID || alt(sid) || (op==UFO_OP_CHASE && w.slow_sid && sid==w.slow_sid));
        if (w.down_calls>0 && sid) {   // the owner busy for a few calls (PID 178 15:35:30)
            w.down_calls--;
            w.pinned_timeouts++;
            atomic_fetch_add(&millis,1000);
            return PHONE_NATIVE_TIMEOUT;
        }
        if (w.owner_down) {
            w.pinned_timeouts++;
            atomic_fetch_add(&millis,1000);
            return PHONE_NATIVE_TIMEOUT;
        }
        if (w.paused) return paused_call();
        if (op==UFO_OP_NEARBY) {
            assert(count==7 && a[5]==SCR);
            bool is_peds=(a[1]==ufo_handlers[U_PEDS].va);
            int id=is_peds ? U_PEDS : U_NEAR;
            assert(a[1]==ufo_handlers[id].va && a[2]==ufo_handlers[id].in);
            w.calls[id]++;
            if (id==w.miss) return PHONE_NATIVE_BUSY;
            if (w.null_array) { ret[0]=0; ret[1]=0; return PHONE_NATIVE_OK; }
            ret[0]=UINT64_C(0xf000100000);
            uint8_t hdr[40]={0};
            int nitems=is_peds ? w.ped_count : w.count;
            put(hdr,0,0xeb6c690);
            put(hdr,8,(UINT64_C(40)<<32)+(uint32_t)nitems);
            put(hdr,16,(w.bad_array ? 8 : 16) | ((uint64_t)w.array_flags<<32));
            put(hdr,32,0xeb6c718);
            memcpy(w.scratch+S_VM_HDR,hdr,40);
            if (w.bad_array || (w.array_flags&1)) { ret[1]=2; return PHONE_NATIVE_OK; }
            int clamped=nitems>UFO_LIMIT ? UFO_LIMIT : nitems;
            if (clamped) memcpy(w.scratch+S_VM_DATA,is_peds ? w.near_peds : w.near,clamped*sizeof(Guid));
            ret[1]=(UINT64_C(1)<<32)|(uint32_t)clamped;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_SPAWN) {
            assert(count==6 && a[1]==ufo_handlers[U_CREATE].va && a[2]==UFO_MODEL64 && a[5]==SCR);
            assert(a[4]==fbits(w.e[ME].pos.z+46));
            if (w.missing_type || w.wrong_id) { ret[0]=0; ret[1]=0x103; return PHONE_NATIVE_OK; }
            w.calls[U_CREATE]++;
            memcpy(&w.e[UFO].pos,a+3,16);
            w.e[UFO].gone=false;
            w.ship_owner=SID;
            put(w.scratch+S_VM_AUX,0,TYPE);
            put(w.scratch+S_VM_AUX,8,(UINT64_C(0x5b5eeffe)<<32)|0xabf4u);
            ret[0]=UINT64_C(0xf000200000);
            ret[1]=(UINT64_C(1)<<32)|0xabf4u;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_CHASE) {
            // Same checks as ufo_vmthunk.S .op_chase. Every address it follows must be fake
            // game memory: anything else would fault on the console.
            assert(count==3 && a[1]==SCR && a[2]>=1 && a[2]<=UFO_CHASE_MAX);
            w.chases++;
            phone_tick();
            uint64_t i=0;
            for (;i<a[2];i++) {
                UfoChase r;
                memcpy(&r,w.scratch+S_CHASE+i*16,16);
                uint64_t base=0;
                // The pinned thread's context: the story thread's, if story_sid names it.
                if (r.from==CHASE_CTX) base=w.phone && (!w.story_sid || sid==w.story_sid) ? PHM : 0;
                else if (r.from!=CHASE_ABS) {
                    assert(r.from<=4096-8);
                    memcpy(&base,w.scratch+r.from,8);
                    if (r.len==CHASE_EQ) { if (base!=r.add) break; continue; }
                }
                if (r.from!=CHASE_ABS && (base<0x400000 || base>>47 || (base&7))) break;
                uint64_t src=base+r.add;
                if (src<0x400000 || src>>47 || r.len>256 || r.dst+r.len>4096-8) break;
                if (!r.len) { memcpy(w.scratch+r.dst,&src,8); continue; }
                assert(src>=PHM && src+r.len<=PHM+sizeof w.mem);
                memcpy(w.scratch+r.dst,w.mem+(src-PHM),r.len);
            }
            ret[0]=i;
            ret[1]=i==a[2];
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_PHONE_LATCH) {
            assert(count==5 && w.phone && a[1]==PHM+PH_PC && a[2]==PHM+PH_PCD && a[3]==PHM+PH_SM && a[4]==PHM+PH_SMD);
            w.latches++;
            // The thunk's own recheck on the script thread.
            if (w.mem[PH_SM+0x28]!=4 || w.mem[PH_PC+0xB8] || w.mem[PH_PC+0x52] || w.mem[PH_PC+0x10]) { ret[1]=0x209; return PHONE_NATIVE_OK; }
            w.mem[PH_PC+0xB8]=1;
            w.latched_ms=atomic_load(&millis);
            ret[0]=a[1]; ret[1]=2;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_READ_VM && a[2]==PHM+PH_PC+0xB8) {
            assert(count==4 && a[1]==SCR+S_PHONE && a[3]==1);
            w.mem[PH_PC+0xB8]=w.scratch[S_PHONE];
            w.unlatches++;
            ret[0]=1;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_READ_VM) {
            assert(count==4 && a[1]==UINT64_C(0xf000200000) && a[2]==SCR+S_VM_COPY && a[3]==56);
            uint8_t buf[56]={0};
            put(buf,0,TYPE);
            put(buf,8,w.wrong_owner ? 777 : SID);
            if (w.delayed_polls && ++w.task_polls>w.delayed_polls) w.task_state=5;
            buf[0x12]=(uint8_t)w.task_state;
            Guid g=guid(UFO);
            if (w.task_state==5) memcpy(buf+0x28,&g,16);
            memcpy(w.scratch+S_VM_COPY,buf,56);
            ret[0]=1;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_BATCH) {
            // Same dispatch as ufo_vmthunk.S .op_batch: each record through the handler fake.
            bool own=a[1]==BATCH;
            assert(count==3 && (own || (w.missing_batch && a[1]==SCR+S_BATCH)) && a[2]>=1 &&
                   a[2]<=(own ? UFO_BATCH_MAX : UFO_BATCH_SCRATCH));
            w.batches++;
            if (w.vl_state==2) vl_process();   // a frame went by: photo mode runs its own task
            if ((int)a[2]>w.max_batch) w.max_batch=(int)a[2];
            ret[0]=ret[1]=0;
            for (uint64_t i=0;i<a[2];i++) {
                uint8_t *rec=(own ? w.batch : w.scratch+S_BATCH)+i*S_BATCH_REC;
                uint64_t fn, args[UFO_BATCH_ARGS], out[3]={0};
                uint32_t argc, chain;
                memcpy(&fn,rec,8);
                memcpy(&argc,rec+8,4);
                memcpy(&chain,rec+12,4);
                assert(index_of(fn)>=0 && argc<=UFO_BATCH_ARGS);
                if (chain) { assert(i>0 && argc>0); memcpy(rec+0x10,rec-S_BATCH_REC+0x80,8); }
                memcpy(args,rec+0x10,sizeof args);
                int rc=native(fn,args,(int)argc,out,flags);
                if (rc!=PHONE_NATIVE_OK) return rc;
                memcpy(rec+0x80,out,sizeof out);
                put(rec,0x98,1);
                ret[0]++;
            }
            ret[1]=1;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_VL_FLUSH) {
            // ufo_vmthunk.S .op_vl_flush: H from the manager pointer, refused without one or in
            // photo mode, else the engine task once.
            assert(count==3 && a[1]==UFO_VL_FLUSH && a[2]==UFO_VL_MGR && !w.flush_corrupt);
            ret[0]=0;
            ret[1]=VL_FLUSH_NO_MANAGER;
            if (!w.vl_h || w.vl_unreadable) return PHONE_NATIVE_OK;
            ret[1]=VL_FLUSH_PHOTO;
            if (w.vl_state==2) return PHONE_NATIVE_OK;
            vl_process();
            assert(vl_registered());
            w.flushes++;
            w.vl_plain++;
            ret[0]=1;
            ret[1]=VL_FLUSH_RAN;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_VL_MOVE) {
            // ufo_vmthunk.S .op_vl_move: every check of the op, nothing written on a refusal; else the
            // 16 bytes to the carrier's +70 and the engine task in the same call.
            assert(count==8 && a[1]==UFO_VL_FLUSH && a[2]==UFO_VL_MGR && a[3]==UFO_VL_POOL &&
                   !w.flush_corrupt && !w.move_corrupt);
            w.vl_move_calls++;
            if (w.vl_inject==1) w.vl[w.vl_len++]=(struct VlRow){.foreign=true,.type=1,.visible=1,.d0=1};
            if (w.vl_inject==2) w.vl_carrier+=1u<<17;   // freed and taken again: the next generation
            if (w.vl_inject==3) w.vl_state=2;
            if (w.vl_inject==4) for (unsigned i=0;i<w.vl_len;i++) w.vl[i].d0=w.vl[i].d1=0;
            uint8_t before[16];
            memcpy(before,w.vl_cenc,16);
            ret[0]=0;
            ret[1]=VL_FLUSH_NO_MANAGER;
            if (!w.vl_h || w.vl_unreadable) return PHONE_NATIVE_OK;
            ret[1]=VL_FLUSH_PHOTO;
            if (w.vl_state==2) return PHONE_NATIVE_OK;
            ret[1]=VL_MOVE_CARRIER;
            if ((uint32_t)a[4]!=w.vl_carrier || !vl_clive()) return PHONE_NATIVE_OK;
            int live=0, pos=0, still=0;
            for (unsigned i=0;i<w.vl_len;i++) {
                const struct VlRow *r=&w.vl[i];
                if (r->deleted) continue;
                live++;
                if (r->d0==1) pos++;
                else if (!r->d1) still++;
            }
            ret[1]=VL_MOVE_ROWS;
            if (w.vl_deferred || w.vl_len>64 || (uint64_t)live!=a[5]) return PHONE_NATIVE_OK;
            ret[1]=VL_MOVE_CLEAN;
            if (still || !pos) return PHONE_NATIVE_OK;
            assert(!memcmp(before,w.vl_cenc,16));
            memcpy(w.vl_cenc,a+6,16);
            memcpy(w.vl_written,a+6,16);
            w.vl_moves++;
            vl_process();
            assert(vl_registered() && same_vec(w.vl_origin,vl_cpos()));
            w.flushes++;
            ret[0]=1;
            ret[1]=VL_FLUSH_RAN;
            return PHONE_NATIVE_OK;
        }
        if (op==UFO_OP_CREATE_SCENE) {
            assert(count==4 && a[1]==ufo_handlers[U_SCENE].va);
            // Scene 7 in its slot; Scene 16 (剧情光束) in its own, never S_PHONE.
            bool laser=a[2]==0x142F661F;
            assert(laser ? a[3]==SCR+S_SCENE16 && !w.s16_open : a[3]==SCR+S_SCENE7 && a[2]==0xB07131C5);
            w.calls[U_SCENE]++;
            if (w.no_scene) { ret[0]=0; ret[1]=0; return PHONE_NATIVE_OK; }
            if (laser) {
                w.s16_scenes++;
                w.s16_open=true;
                w.s16_started=w.s16_fired=false;
                w.s16_load_ms=UINT32_MAX;
                w.s16_reprep_until=0;
            }
            uint8_t obj[24]={0};
            put(obj,8,0x0a5cb4a0);
            put(obj,16,laser || w.laser ? 16 : 7);
            memcpy(w.scratch+(a[3]-SCR),obj,24);
            ret[0]=UINT64_C(0xf000300000);
            ret[1]=1;
            return PHONE_NATIVE_OK;
        }
        assert(0 && "unhandled thunk op");
    }
    int id=index_of(fn);
    assert(id>=0 && ufo_handlers[id].in==count && (flags&PHONE_NATIVE_ANY_TIME));
    // Unpinned: the pin's own probe and the cleanup retries (ufo_invoke's list) only.
    assert(sid==SID || alt(sid) || (!sid && (id==U_PLAYER || id==U_DELETE || id==U_ABORT || id==U_GRAB ||
                                             id==U_GRAVITY || id==U_VEH_GRAVITY || id==U_VL_SHOW || id==U_VL_RELEASE ||
                                             id==U_VL_COUNT || id==U_FX_STOP || id==U_FX_KILL)) ||
           (id==U_PLAYER && w.slow_sid && sid==w.slow_sid));
    w.calls[id]++;
    w.seq++;
    wx_tick();
    tc_tick();
    if (id==U_PLAYER && sid==SID) w.sid_players++;
    if (w.down_calls>0 && sid) {
        w.down_calls--;
        w.pinned_timeouts++;
        atomic_fetch_add(&millis,1000);
        return PHONE_NATIVE_TIMEOUT;
    }
    if (w.owner_down && flags>>16) {
        w.pinned_timeouts++;
        atomic_fetch_add(&millis,1000);
        return PHONE_NATIVE_TIMEOUT;
    }
    if (w.paused) return paused_call();
    if (!(flags>>16)) {
        if (id==U_DELETE) w.unpinned_delete++;
        if (id==U_ABORT) w.unpinned_abort++;
    }
    if (id==w.timeout && flags>>16) { w.timeout=-1; return PHONE_NATIVE_TIMEOUT; }
    if (id==w.miss) return PHONE_NATIVE_BUSY;
    uint64_t x=count ? a[0] : 0;
    Entity *e=x<100 ? &w.e[x] : NULL;
    switch (id) {
    case U_PLAYER:
        // FB_NC_WHO: the script that ran the call. Unpinned, the test names it (answer_sid).
        if (flags>>16) w.who=flags>>16;
        else if (w.answer_sid) w.who=w.answer_sid;
        if (w.slow_sid && (flags>>16)==w.slow_sid) atomic_fetch_add(&millis,w.slow_ms);
        output(ret,ME);
        break;
    case U_PARTNER: output(ret,w.partner); break;
    case U_LAST: output(ret,w.last); break;
    case U_PREV: output(ret,w.prev); break;
    case U_EXISTS:
        if (x && x==(uint64_t)w.exists_error) return PHONE_NATIVE_BUSY;
        *ret=e && x && !e->gone; break;
    case U_DEAD: *ret=e->dead; break;
    case U_MISSION: *ret=e->mission; break;
    case U_DRIVE: *ret=!e->wreck; break;
    case U_POS: case U_ROT:
        assert(a[1]==guid((int)x).hi);
        if (id==U_POS && x==CAR && w.stale && w.calls[U_SEATS]>w.stale_seats)
            e->pos.x=2; // after the fire-time qualify: only the final live batch sees it
        if (id==U_POS && x==CAR && w.cancel_last && w.calls[U_SEATS]>w.stale_seats) atomic_store(&cancel,true);
        if (id==U_POS) memcpy(ret,&e->pos,sizeof(Vec));
        break;
    case U_MOVE:
        assert(x==UFO && a[8]==fbits(-1));
        assert(!(w.s16_open && w.s16_started));   // a started Scene 16 places the hull
        memcpy(&e->pos,a+2,16);
        // While beams are out the hull holds still: each beam stays on its lamp.
        if (w.vl_shown) assert(same_vec(e->pos,w.hold_pos));
        break;
    case U_TURN: {
        Vec rot; memcpy(&rot,a+2,16);
        assert(x==UFO && fabsf(rot.z)<=40 && a[4]==2);
        assert(!(w.s16_open && w.s16_started));
        w.ship_rot=rot;
        if (w.vl_shown) assert(same_vec(rot,w.hold_rot));
        break;
    }
    case U_FREEZE: case U_SHOW:
        assert(x==UFO);
        // Lit before the first visible frame: light set, entity lights and intensity first.
        if (id==U_SHOW && a[2]) assert(w.calls[U_LIGHT_GRP] && w.calls[U_ENT_LIGHTS] && w.calls[U_LIGHT_POWER]);
        break;
    case U_CAM: { Vec c=w.e[ME].pos; c.y-=4.5f; memcpy(ret,&c,sizeof c); break; }
    case U_INTERIOR: *ret=w.interior; break;
    case U_VALID: *ret=x!=0; break;
    case U_PROBE: {
        assert(a[4]==1 && (a[5]==ME || a[5]==UFO) && a[7]==4);
        Vec from=vec2(a), to=vec2(a+2);
        if (from.z!=w.e[ME].pos.z+1.5f) {
            // A clearance ray: straight down from 135 m to 2 m above the player, the ship ignored.
            assert(a[5]==UFO && a[6]==guid(UFO).hi && from.x==to.x && from.y==to.y);
            assert(from.z==w.e[ME].pos.z+135.0f && to.z==w.e[ME].pos.z+2.0f);
            w.cprobe[w.cprobe_n%64]=from;
            *ret=0x100+w.cprobe_n++%64;
            w.clear_probes++;
            break;
        }
        assert(a[3]==fbits(w.e[ME].pos.z+60));
        *ret=43;
        break;
    }
    case U_RESULT:
        if (x>=0x100 && x<0x140) {
            // A clearance result: the highest tower over the ray's point, into its own block.
            Vec q=w.cprobe[x-0x100];
            assert(a[1]>=CLEAR && a[1]+0x40<=CLEAR+sizeof w.clear && !((a[1]-CLEAR)%0x40));
            assert(a[2]==a[1]+0x10 && a[3]==a[1]+0x20 && a[4]==a[1]+0x30 && !a[5]);
            uint8_t *b=w.clear+(a[1]-CLEAR);
            float top=-1e9f;
            for (int i=0;i<w.towers;i++)
                if (fabsf(q.x-w.tower[i].x)<=w.tower[i].r && fabsf(q.y-w.tower[i].y)<=w.tower[i].r) top=fmaxf(top,w.tower[i].top);
            uint32_t hit=top>-1e9f;
            memcpy(b,&hit,4);
            if (hit) { Vec end={q.x,q.y,top,0}; memcpy(b+0x10,&end,16); }
            *ret=2;
            break;
        }
        assert(x==43 && a[1]==SCR && a[2]==SCR+16 && a[3]==SCR+32 && a[4]==SCR+48);
        *ret=w.pending-->0 ? 1 : w.status;
        if (*ret==2) memcpy(w.scratch,&w.hit,4);
        break;
    case U_RIDING: output(ret,e->ride); break;
    case U_PERSIST: output(ret,e->personal ? (int)x : 0); break;
    case U_PERSONAL: output(ret,e->personal); break;
    case U_WANTED: assert(x==ME); *ret=w.wanted; break;
    case U_NEAR:
        assert(a[2]==SCR+S_ARRAY && !get32(w.scratch,S_ARRAY));
        w.array_reads=0;
        if (!w.null_array) put(w.scratch,S_ARRAY,ARRAY);
        break;
    case U_SEATS: *ret=e->max; break;
    case U_PASSENGERS:
        assert(count==2 && e && a[1]==guid((int)x).hi);
        for (int i=1;i<16;i++) if (e->seats[i]) (*ret)++;
        break;
    case U_SEAT:
        atomic_fetch_add(&millis,w.seat_ms);
        assert((int32_t)a[2]>=-1 && (int32_t)a[2]<15);
        output(ret,e->seats[(int32_t)a[2]+1]); break;
    case U_COMBAT: *ret=e->fight==(int)a[2]; break;
    case U_COP: *ret=e->cop; break;
    case U_REQUEST: atomic_fetch_add(&millis,w.request_ms); assert(x==UFO_MODEL32); break;
    case U_RELEASE: case U_LOADED:
        assert(x==UFO_MODEL32); *ret=!w.no_model && !w.fallback; break;
    case U_STREAM: case U_STREAMED: case U_UNSTREAM:
        assert(x==UFO_MODEL64); *ret=!w.no_model; break;
    case U_CREATE:
        assert(x==UFO_MODEL64 && a[2]==fbits(w.e[ME].pos.z+46) && a[10]==0xc0000000);
        memcpy(&w.e[UFO].pos,a+1,16);
        w.e[UFO].gone=false;
        w.ship_owner=SID;
        *ret=TASK;
        break;
    case U_MODEL:
        if (x==UFO) *ret=w.bad_model ? 0 : UFO_MODEL64;
        else { assert(x>=CAR && x<PED && a[1]==guid((int)x).hi); *ret=e->cls==15 ? HELI_MODEL : 0x1234; }
        break;
    case U_IS_HELI: *ret=x==HELI_MODEL; break;
    case U_IN_AIR: assert(a[1]==guid((int)x).hi); *ret=e->air; break;
    case U_DRIVER:
        assert(x>=CAR && x<PED && a[1]==guid((int)x).hi);
        output(ret,e->driver ? e->driver : e->seats[0]);
        break;
    case U_DRIVER_SEAT:
        assert(x>=CAR && x<PED && a[1]==guid((int)x).hi);
        *ret=(uint32_t)(e->driver ? e->dseat : -1);
        break;
    case U_DELETE: {
        Guid g;
        assert(x==SCR+S_DELETE);
        memcpy(&g,w.scratch+S_DELETE,16);
        assert(same(g,guid(UFO)));
        // Unpinned calls run in some per-frame script (1 here), not necessarily the owner.
        if (w.ship_owner==((flags>>16) ? (flags>>16) : 1)) w.e[UFO].gone=true;
        break;
    }
    case U_GRAB:
        assert(x==UFO && a[1]==guid(UFO).hi && a[2]==1 && a[3]==1);
        w.grabs++;
        if (!(flags>>16)) w.unpinned_grabs++;
        if (!w.grab_refused) w.ship_owner=(flags>>16) ? (flags>>16) : 1;
        break;
    case U_SCENE: assert(x==0xB07131C5); *ret=w.no_scene ? 0 : WRAP; break;
    // Scene 16 (剧情光束): loaded s16_load_delay ms after Load, running once started, a
    // re-prepare (rc 2) drops "loaded" for 200 ms; after b_fire the preheat section +100..600 ms,
    // the vehicle beam section +600..1400 ms, finished at +3000 ms.
    case U_READY: {
        unsigned now=atomic_load(&millis);
        if (x==SCR+S_SCENE16) *ret=w.s16_open && !w.s16_never_ready && w.s16_load_ms!=UINT32_MAX &&
                                    now>=w.s16_load_ms+w.s16_load_delay && now>=w.s16_reprep_until;
        else *ret=!w.reject;
        break;
    }
    case U_ABORT: case U_LOAD: case U_CLEAR: case U_ORIGIN:
        assert(x==SCR+S_SCENE7 || x==SCR+S_SCENE16);
        if (x==SCR+S_SCENE16) {
            assert(w.s16_open || id==U_CLEAR);
            if (id==U_LOAD) w.s16_load_ms=atomic_load(&millis);
            if (id==U_ORIGIN) { w.s16_origin=vec2(a+1); assert(!a[3] && !a[4] && a[5]==2); }
            if (id==U_ABORT) { w.s16_aborts++; w.s16_open=false; }
            if (id==U_CLEAR) w.s16_clears++;
        }
        break;
    case U_BIND:
        if (x==SCR+S_SCENE16) {
            // The ship's role, then the vehicle's: a vehicle target >= 12 m from the player and
            // partner, no mission entity, the scene's origin at it.
            assert(w.s16_open && !a[4]);
            if (a[1]==0xE5F6D891) assert(a[2]==UFO && a[3]==guid(UFO).hi);
            else {
                Entity *c=&w.e[a[2]];
                assert(a[1]==0xAE8A1BF4 && a[2]>=CAR && a[2]<PED && a[3]==guid((int)a[2]).hi && !c->mission);
                assert(flat2(c->pos,w.e[ME].pos)>=144.0f && flat2(c->pos,w.e[OTHER].pos)>=144.0f);
                // The origin at the vehicle, raised to 30 m under the clearance floor.
                float floor=u.clear_ok ? fminf(u.clear_z,u.ppos.z+105.0f) : u.ppos.z+44.0f;
                assert(flat2(w.s16_origin,c->pos)<0.01f && fabsf(w.s16_origin.z-fmaxf(c->pos.z,floor-30.0f))<0.01f);
                w.s16_car=(int)a[2];
            }
            w.s16_binds++;
            *ret=w.fail_binding ? 1 : 0;
            break;
        }
        assert(a[1]==0x18EAD869 && a[2]==UFO);
        *ret=w.fail_binding ? 1 : w.rebind_rc;
        break;
    case U_STRING:
        if (x==SCR+S_SCENE16) {
            // s_target = vehicle, once running; never the player branch 47F2E448.
            assert(a[1]==0x71522EEC && a[2]==0xDD245B9C && w.s16_started && !w.s16_fired);
            w.s16_strings++;
            *ret=(uint64_t)w.s16_rc;
            if (w.s16_rc==2) w.s16_reprep_until=atomic_load(&millis)+200;
            break;
        }
        assert(a[1]==0x4BAE1903 && a[2]==0xFA84C3FC);
        break;
    case U_START:
        if (x==SCR+S_SCENE16) {
            assert(w.s16_open && !w.s16_started && w.s16_load_ms!=UINT32_MAX &&
                   atomic_load(&millis)>=w.s16_load_ms+w.s16_load_delay);
            w.s16_started=true;
            w.s16_start_ms=atomic_load(&millis);
            break;
        }
        w.scene7_start=atomic_load(&millis);
        if (!w.stuck) w.e[UFO].pos.x+=w.far ? 400 : 1;
        break;
    case U_BOOL:
        // b_fire once, after s_target, loaded and running again after a re-prepare.
        assert(x==SCR+S_SCENE16 && a[1]==0x4429867D && a[2]==1 && !a[3]);
        assert(w.s16_open && w.s16_started && w.s16_strings==w.s16_bools+1 && !w.s16_fired);
        assert(atomic_load(&millis)>=w.s16_reprep_until);
        w.s16_fired=true;
        w.s16_fire_ms=atomic_load(&millis);
        w.s16_bools++;
        break;
    case U_RUNNING: *ret=x==SCR+S_SCENE16 ? w.s16_open && w.s16_started : 1; break;
    case U_FINISHED:
        if (x==SCR+S_SCENE16) *ret=w.s16_open && w.s16_fired && atomic_load(&millis)>=w.s16_fire_ms+3000;
        else *ret=x==SCR+S_SCENE7 && atomic_load(&millis)-w.scene7_start>=w.scene7_length;
        break;
    case U_SECTION: {
        assert(x==SCR+S_SCENE16 && (a[1]==0xCEBEB4C4 || a[1]==0x7DEF5749) && a[2]==1);
        unsigned t=atomic_load(&millis)-w.s16_fire_ms;
        bool on=w.s16_open && w.s16_fired && !w.s16_no_section &&
                (a[1]==0xCEBEB4C4 ? t>=100 && t<600 : t>=600 && t<1400);
        if (on && a[1]==0x7DEF5749) w.s16_vseen=true;
        *ret=on;
        break;
    }
    case U_BANK: assert(x==0xD6DCD5C2); *ret=w.no_audio ? UINT32_MAX : 0; break;
    case U_BANK_READY: *ret=1; break;
    case U_SOUND:
        assert(!x && a[2]==SCR+S_CREATE_SOUND && get32(w.scratch,S_CREATE_SOUND+0x18)==2);
        *ret=a[1]==0xB1809F27 ? 0 : a[1]==0xBFFB41FF ? 1 : 2;
        assert(!w.snd_held[*ret]);   // the last one of this id released first
        w.snd_held[*ret]=true;
        w.sound_n[*ret]++;
        if (*ret==1) w.lock_ms=atomic_load(&millis);
        break;
    case U_PLAY:
        assert(a[1]==SCR+S_PLAY && get32(w.scratch,S_PLAY+8)==(x==2?2:1) && x<3 && w.snd_held[x]);
        w.snd_on[x]=true;
        break;
    case U_BANK_LOAD: break;
    // STOP_SOUND (id, release 0: at once) on an id we hold; its release only once stopped (a
    // release never stops a sound: G04358310); the bank once no sound is held.
    case U_STOP: assert(x<3 && w.snd_held[x] && !a[1]); w.snd_on[x]=false; w.snd_stops++; break;
    case U_SOUND_FREE: assert(x<3 && w.snd_held[x] && !w.snd_on[x]); w.snd_held[x]=false; w.snd_frees++; break;
    case U_BANK_FREE:
        assert(!x && !w.snd_held[0] && !w.snd_held[1] && !w.snd_held[2]);
        w.bank_frees++;
        break;
    case U_EXPLODE:
        assert(w.shots<48 && x>=CAR && x<PED && a[1]==guid((int)x).hi && a[2]==1 && !a[3] && !a[4] && !a[5]);
        // The beams have been on for the whole charge (0.15 s beamed, 0.35 s lift).
        assert(!w.lock_ms || atomic_load(&millis)>=w.lock_ms+150);
        // Scene 16's vehicle: with managed beams, strikes S16_BEAM_HOLD (0.20 s) after the
        // vehicle section begins (+600 ms); without a manager, holds through the full section
        // (+1400 ms); without a vehicle section, falls back at +750 ms then charges +150 ms.
        if ((int)x==w.s16_car && w.s16_fired)
            assert(w.s16_no_section ? atomic_load(&millis)>=w.s16_fire_ms+750 :
                   w.s16_vseen && atomic_load(&millis)>=w.s16_fire_ms+(w.vl_shown ? 800 : 1400));
        if (w.vl_shown) assert(atomic_load(&millis)>=w.vl_ms+150);
        vl_strike_sample();
        w.shot_batch[w.shots]=w.batches;
        w.shot_scans[w.shots]=w.calls[U_NEAR];
        w.shot_ms[w.shots]=atomic_load(&millis);
        w.strikes[w.shots++]=guid((int)x);
        // A lifted vehicle blows up in mid-air: still weightless, at least 1 m up.
        if (e->nograv) { assert(e->vnograv && e->pos.z>=e->lift_from+1.0f); w.midair++; }
        e->dead=true;
        break;
    case U_DAMAGE:
        // Lethal (1000), no splash: APPLY_DAMAGE_TO_PED on the ped alone.
        assert(w.ped_shots<48 && x>=PED && a[1]==guid((int)x).hi && a[2]==1000 && a[3]==1 && !a[4] && !a[5] && a[6]==1 && !a[7]);
        assert(!w.lock_ms || atomic_load(&millis)>=w.lock_ms+150);
        if (w.vl_shown) assert(atomic_load(&millis)>=w.vl_ms+150);
        vl_strike_sample();
        w.e[x].dead=true;
        w.ped_batch[w.ped_shots]=w.batches;
        w.ped_strikes[w.ped_shots++]=guid((int)x);
        break;
    case U_LIGHT_GRP:
        assert(x==UFO && a[1]==guid(UFO).hi && a[2]==UFO_LIGHT_BASE);
        break;
    case U_ENT_LIGHTS: assert(x==UFO && a[1]==guid(UFO).hi && a[2]==1); break;
    case U_LIGHT_POWER: {
        // The hull at its band's cruise or charge level.
        float level; uint32_t bits=(uint32_t)a[2]; memcpy(&level,&bits,4);
        TBand b=tband();
        assert(x==UFO && a[1]==guid(UFO).hi && (level==b.cruise || level==b.charge));
        break;
    }
    case U_CLOCK: *ret=(uint64_t)(int64_t)w.hour; w.last_clock=w.hour; w.clock_reads++; break;
    // The weather (ufo_natives.c): only in daylight, never at night.
    case U_WX_NEXT: assert(w.hour>=6 && w.hour<=19); *ret=(uint64_t)(int64_t)(int32_t)w.wx_next; break;
    case U_WX_FROZEN: *ret=w.wx_frozen; break;
    case U_WX_HELD:
        assert(x==SCR+S_WX && a[1]==SCR+S_WX+4);
        memcpy(w.scratch+S_WX,&w.wx_held,4);
        memcpy(w.scratch+S_WX+4,&w.wx_target,4);
        w.wx_queries++;
        break;
    case U_WX_SET: {
        // Our two forms: a transition of WX_IN s that persists, or (the last resort) a type at once
        // with the persisted type cleared.
        uint32_t h=(uint32_t)x;
        bool now=a[1]==1 && !a[2] && !a[3] && !a[4] && !a[5] && !a[6];
        assert(now || (!a[1] && !a[2] && a[3]==1 && f32(a[4])==2.5f && !a[5] && !a[6]));
        if (!now) assert(w.hour>=6 && w.hour<=19);
        if (!wx_known(h)) break;
        if (now) {
            w.wx_next=h; w.wx_held=w.wx_target=0; w.wx_frozen=false; w.wx_return=false;
            w.wx_nows++;
            break;
        }
        assert(h==UFO_WX_DARK || h==UFO_WX_OVERCAST);
        w.wx_target=w.wx_remap ? w.wx_remap : h; w.wx_end=atomic_load(&millis)+2500; w.wx_persist_end=true;
        w.wx_return=false;
        w.wx_sets++;
        if (w.wx_drop>0) { w.wx_drop--; return PHONE_NATIVE_BUSY; }
        break;
    }
    case U_WX_BACK: {
        // To our own type in 0.05 s, then back to the forecast in 3 s.
        uint32_t h=(uint32_t)x;
        assert((h==UFO_WX_DARK || h==UFO_WX_OVERCAST) && f32(a[1])==0.05f && f32(a[2])==3.0f);
        assert(w.wx_held==h || w.wx_target==h);
        w.wx_target=h; w.wx_end=atomic_load(&millis)+50; w.wx_persist_end=true;
        w.wx_return=true; w.wx_ret_ms=3000;
        w.wx_backs++;
        break;
    }
    // The timecycle slot (ufo_natives.c): our fog only, only in daylight.
    case U_TC_GET: *ret=(uint64_t)(int64_t)w.tc.current; w.tc_gets++; break;
    case U_TC_SET:
        assert((uint32_t)x==UFO_TC_FOG && w.hour>=6 && w.hour<=19);
        w.tc.current=tc_index((uint32_t)x); w.tc.target=-1; w.tc_sets++;
        break;
    case U_TC_STRENGTH:
        // Only ever ours (just set) or a free slot's: never someone else's modifier.
        assert(f32(x)>=0 && f32(x)<=1 && w.tc.target==-1 && (w.tc.current==-1 || w.tc.current==TC_FOG_IDX));
        w.tc.strength=f32(x); w.tc_strengths++;
        break;
    case U_TC_OUT:
        assert(f32(x)==UFO_TC_FOG_OUT && w.tc.current==TC_FOG_IDX && w.tc.target==-1);
        w.tc.out=1; w.tc.weight=w.tc.strength; w.tc.step=w.tc.strength/f32(x);
        w.tc_out_end=atomic_load(&millis)+(unsigned)(f32(x)*1000); w.tc_outs++;
        break;
    case U_TC_CLEAR:
        assert(w.tc.current==TC_FOG_IDX && w.tc.target==-1);   // never someone else's
        w.tc.current=w.tc.target=-1; w.tc.strength=1.0f; w.tc.out=0; w.tc_clears++;
        break;
    case U_VCLASS: assert(a[1]==guid((int)x).hi); *ret=e->cls; break;
    case U_SIREN: assert(a[1]==guid((int)x).hi && x>=CAR && x<PED); *ret=e->siren; break;
    case U_PHONE_ACTIVE: assert(x==ME && w.phone); *ret=w.phone_open; break;
    case U_LAW: assert(a[1]==guid((int)x).hi && x>=CAR && x<PED); *ret=e->law; break;
    case U_EXPLOSION: {
        // Visual only: the zero-damage tag on a struck vehicle (>= 12 m), never on a ped.
        Vec p=vec2(a);
        float scale=f32(a[3]), shake=f32(a[6]);
        assert(a[2]==UFO_EXP_VISUAL && scale==2.0f && a[4]==1 && !a[5] && shake>=0 && shake<=0.4f);
        assert(flat2(p,w.e[ME].pos)>=144.0f && flat2(p,w.e[OTHER].pos)>=144.0f && w.shots>w.blasts);
        w.blasts++;
        break;
    }
    case U_FX_REQUEST: case U_FX_REMOVE:
        assert(x==FX_EXP_CORE || x==FX_CSS_UFO || x==FX_PUZZ); break;
    case U_FX_LOADED:
        assert(x==FX_EXP_CORE || x==FX_CSS_UFO || x==FX_PUZZ); *ret=!w.no_fx && !(w.no_puzz && x==FX_PUZZ); break;
    case U_FX_USE:
        assert(!w.fx_asset && (x==FX_EXP_CORE || x==FX_CSS_UFO || x==FX_PUZZ));
        w.fx_asset=(uint32_t)x;
        w.use_seq=w.seq;
        break;
    case U_FX_AT: {
        // USE right before each start, in the same batch (one-shot asset slot). One impact flash
        // per strike: the primary's breach (x1 on a vehicle, x0.75 on a ped) or, airborne, the air
        // burst (x0.85); sparks on at most 3 more (x0.85); the story's disintegration on a ped (x2.5).
        uint32_t asset=x==FX_BREACH || x==FX_AIR ? FX_EXP_CORE : x==FX_SPARKS ? FX_PUZZ :
                       x==FX_DISINTEGRATE ? FX_CSS_UFO : 0;
        assert(asset && w.fx_asset==asset && w.use_seq==w.seq-1);
        Vec p=vec2(a+1), r=vec2(a+3);
        float scale=f32(a[5]);
        assert(dist2(p,w.e[ME].pos)>=12.0f && !r.x && !r.y && !r.z);   // never at the player
        for (int k=6;k<11;k++) assert(!a[k]);
        if (w.fx_batch!=w.batches) { w.fx_batch=w.batches; w.fx_primary_b=w.fx_sparks_b=0; }
        if (x==FX_BREACH || x==FX_AIR) {
            int on=-1;
            for (int i=CAR;i<100 && on<0;i++) if (flat2(p,w.e[i].pos)<0.01f) on=i;
            assert(on>=0 && ++w.fx_primary_b==1);
            assert(x==FX_AIR ? scale==0.85f && w.e[on].air : scale==(on>=(int)PED ? 0.75f : 1.0f));
            if (x==FX_AIR) w.fx_air++; else w.fx_breach++;
        } else if (x==FX_SPARKS) {
            assert(++w.fx_sparks_b<=3 && scale==0.85f);
            w.fx_sparks++;
        } else {
            assert(scale==2.5f);
            w.fx_dis++;
        }
        w.fx_starts++;
        w.fx_asset=0;
        break;
    }
    case U_FX_LOOP: {
        // The looped starts (USE right before): the vortex under the belly at the lock of a beamed
        // style (Rx +pi/2, x0.85), the primary lamp's arc along its beam just before the strike (x0.6).
        assert(w.fx_asset==FX_PUZZ && w.use_seq==w.seq-1 && (x==FX_PORTAL || x==FX_ARC));
        Vec p=vec2(a+1), r=vec2(a+3), hull=w.e[UFO].pos, belly=hull;
        float scale=f32(a[5]);
        unsigned now=atomic_load(&millis);
        for (int k=6;k<11;k++) assert(!a[k]);
        if (x==FX_PORTAL) {
            belly.z-=3.2f;
            assert(dist2(p,belly)<1e-4f && fabsf(r.x-1.5707963f)<1e-6f && !r.y && !r.z && scale==1.8f);
            w.portals++;
            w.portal_ms=now;
        } else {
            // Local +Z after the rotation (Rz*Rx) is the beam; it starts BEAM_OUT out of a lamp
            // (or the belly), where the primary's spot is when one is shown.
            Vec z={sinf(r.x)*sinf(r.z),-sinf(r.x)*cosf(r.z),cosf(r.x),0}, o=vadd(p,z,-0.15f);
            Vec l={o.x-hull.x,o.y-hull.y,o.z-hull.z,0};
            belly.z-=2.0f;
            assert(!r.y && scale==0.6f && now>=w.portal_ms+70 && (lamp(l) || (w.no_lamps && dist2(o,belly)<1e-4f)));
            bool spots=false, on=false;
            for (unsigned j=0;j<w.vl_len;j++) {
                const struct VlRow *q=&w.vl[j];
                if (q->foreign || q->deleted || !q->visible || q->type!=1) continue;
                spots=true;
                on|=dist2(q->pos,p)<1e-4f && dist2(q->dir,z)<1e-4f;
            }
            assert(on || !spots);
            w.arcs++;
        }
        assert(w.loop_n<64);
        int32_t h=0x7100+w.loop_n;
        w.loop[w.loop_n++]=(typeof(w.loop[0])){h,(uint32_t)x,true,false,now};
        *ret=(uint32_t)h;
        w.fx_asset=0;
        break;
    }
    case U_FX_EVOLVE: {
        // The vortex's merge pulse: a live vortex handle, evolution 5EDDCFEA to 1.0.
        int k=loop_find((int32_t)x);
        assert(k>=0 && w.loop[k].live && w.loop[k].fx==FX_PORTAL && a[1]==FX_MERGE && f32(a[2])==1.0f && !a[3]);
        w.evolves++;
        w.evolve_ms=atomic_load(&millis);
        break;
    }
    case U_FX_STOP: {
        int k=loop_find((int32_t)x);
        assert(k>=0 && w.loop[k].live && !a[1]);   // a live handle of ours, stopped once
        w.loop[k].live=false;
        w.loop_stops++;
        break;
    }
    case U_FX_KILL: {
        int k=loop_find((int32_t)x);
        assert(k>=0 && !w.loop[k].killed && !a[1]);
        w.loop[k].live=false;
        w.loop[k].killed=true;
        w.loop_kills++;
        break;
    }
    case U_FX_ON: assert(0 && "the old looped start is never used"); break;
    case U_WORLD_OFFSET: {
        // The hull's 8 red laser lamps and the vortex point under the belly, read before a lock.
        Vec l=vec2(a+2);
        bool belly=!l.x && !l.y && fabsf(l.z+3.2f)<1e-4f;
        assert(x==UFO && a[1]==guid(UFO).hi && (lamp(l) || belly));
        if (belly) w.belly_reads++; else w.lamp_reads++;
        Vec q=w.no_lamps ? (Vec){0} : (Vec){e->pos.x+l.x,e->pos.y+l.y,e->pos.z+l.z,0};
        memcpy(ret,&q,sizeof q);
        break;
    }
    // Iteration 8: the script-managed lights. Create (G06C92710): a released row is taken again
    // (undeleted, +81, its old fields kept), else one appended (visible 0), the array reallocated
    // (moved) when full; the index from 0. The rest take the index in slot 0, never bounds-checked
    // by the game: each must be a row of ours (vl_ours). Pos, dir, tan, range, outer and preset
    // set +80, the others +81 (re-codex-iter8 setters).
    case U_VL_CREATE: {
        assert(w.vl_h==VLH && w.vl_state!=2);   // never in photo mode, never in another manager
        unsigned i=0;
        while (i<w.vl_len && !w.vl[i].deleted) i++;
        if (i<w.vl_len) {
            w.vl[i].deleted=0;
            w.vl[i].d1=1;
            w.vl[i].foreign=false;
        } else {
            assert(w.vl_len<VL_MAXROWS);
            if (w.vl_len==w.vl_cap) { w.vl_cap*=2; w.vl_gen++; }
            i=w.vl_len++;
            w.vl[i]=(struct VlRow){.d1=1};
            memset(w.vl_s[i],0,VL_S_BYTES);
            // G053A24B0 on an appended row: a dead carrier is made again at the focus entity (the
            // player), its slot's next generation.
            if (!vl_clive()) {
                w.vl_carrier=(w.vl_carrier&0x1ffff)|((((w.vl_carrier>>17)+1)&0x3ff)<<17);
                w.vl_cdead=false;
                vl_carrier_at(w.e[ME].pos);
            }
        }
        w.vl_creates++;
        *ret=i;
        break;
    }
    case U_VL_RELEASE: {
        struct VlRow *r=vl_ours(x);
        assert(!r->visible);   // hidden first
        r->deleted=1;
        r->d1=1;
        if (!x) w.vl_idx0++;
        w.vl_releases++;
        *ret=(uint64_t)vl_active();
        break;
    }
    case U_VL_COUNT: w.vl_counts++; *ret=(uint64_t)vl_active(); break;
    case U_VL_PRESET: {
        struct VlRow *r=vl_ours(x);
        assert(a[1]==VL_NO_PRESET);   // its own values: no preset multiplier, no preset flags
        r->preset=(uint8_t)a[1];
        r->d0=1;
        break;
    }
    case U_VL_TYPE: {
        struct VlRow *r=vl_ours(x);
        assert(a[1]==1 || a[1]==2);   // spot, capsule
        r->type=(uint8_t)a[1];
        r->d1=1;
        break;
    }
    case U_VL_POS: case U_VL_DIR: case U_VL_TAN: case U_VL_RGB: {
        struct VlRow *r=vl_ours(x);
        Vec v=vec2(a+1);
        assert(fabsf(v.x)<100000 && fabsf(v.y)<100000 && fabsf(v.z)<100000);   // finite
        if (id==U_VL_POS) r->pos=v; else if (id==U_VL_DIR) r->dir=v; else if (id==U_VL_TAN) r->tan=v; else r->rgb=v;
        if (id==U_VL_RGB) r->d1=1; else r->d0=1;
        break;
    }
    case U_VL_POWER: case U_VL_RANGE: case U_VL_INNER: case U_VL_OUTER: case U_VL_WIDTH: case U_VL_LENGTH: {
        struct VlRow *r=vl_ours(x);
        float f=f32(a[1]);
        assert(f>0 && f<1e7f);   // day spot 2.0e6: the main intensity stays float on the GPU path
        if (id==U_VL_POWER) r->power=f;
        else if (id==U_VL_RANGE) r->range=f;
        else if (id==U_VL_INNER) r->inner=f;
        else if (id==U_VL_OUTER) r->outer=f;
        else if (id==U_VL_WIDTH) r->width=f;
        else r->length=f;
        if (id==U_VL_RANGE || id==U_VL_OUTER) r->d0=1; else r->d1=1;
        break;
    }
    case U_VL_SHOW: {
        struct VlRow *r=vl_ours(x);
        assert(a[1]<=1);
        if (a[1] && w.vl_after>0) {   // brought by the first SHOW 1 of a volley (before its lock)
            if (w.vl_after==1) w.vl_state=2;
            if (w.vl_after==2) w.vl[w.vl_len++]=(struct VlRow){.foreign=true,.type=2,.visible=1,.d1=1};
            w.vl_after=-w.vl_after;
        }
        if (a[1]) {
            vl_shown_check(r,(unsigned)x);
            if (!r->visible && !w.vl_shown++) { w.hold_pos=w.e[UFO].pos; w.hold_rot=w.ship_rot; }
            w.vl_shows++;
            w.vl_ms=atomic_load(&millis);
        } else if (r->visible) w.vl_shown--;
        r->visible=(uint8_t)a[1];
        r->d1=1;
        break;
    }
    case U_GRAVITY: case U_VEH_GRAVITY: {
        // Vehicles only, switched off only >= 12 m from the player and partner.
        assert(x>=CAR && x<PED && a[1]==guid((int)x).hi && a[2]<=1 && !e->mission);
        bool off=!a[2];
        if (off) assert(!e->air);   // never an airborne target
        if (off) assert(flat2(e->pos,w.e[ME].pos)>=144.0f && flat2(e->pos,w.e[OTHER].pos)>=144.0f);
        if (off && !e->nograv && !e->vnograv) e->lift_from=e->pos.z;
        if (id==U_GRAVITY) e->nograv=off; else e->vnograv=off;
        break;
    }
    case U_VELOCITY: {
        // Up (never down) and, horizontally, only away from the player. Integrated over one
        // 0.1 s tick here.
        Vec v=vec2(a+2), from={e->pos.x-w.e[ME].pos.x,e->pos.y-w.e[ME].pos.y,0,0};
        assert(x>=CAR && x<100 && a[1]==guid((int)x).hi && v.z>=0 && from.x*v.x+from.y*v.y>=-1e-3f);
        if (x<PED) assert(e->nograv && e->vnograv && !e->air && v.z<=12.0f && v.x*v.x+v.y*v.y<=1.6f*1.6f);
        else {
            assert(!v.x && !v.y && v.z<=3.0f && flat2(e->pos,w.e[ME].pos)>=16.0f);
            w.ped_lifts++;
        }
        e->pos.x+=v.x*0.1f; e->pos.y+=v.y*0.1f; e->pos.z+=v.z*0.1f;
        break;
    }
    case U_SPIN: {
        Vec v=vec2(a+2);
        assert(x>=CAR && x<PED && e->nograv && !v.x && !v.y && fabsf(v.z)<=2.0f);
        break;
    }
    case U_SHAKE: {
        // Named by the PS5 explosion table: GRENADE_ / GAMEPLAY_EXPLOSION_SHAKE.
        float amp=f32(a[1]);
        assert((x==0xFC4ADDB2u || x==0x2DD2BA79u) && amp>0 && amp<=0.6f);
        w.shakes++;
        break;
    }
    case U_BOLT: {
        // A sky bolt only on a vehicle target: >= 12 m from the player and partner.
        Vec p=vec2(a);
        assert(flat2(p,w.e[ME].pos)>=144.0f && flat2(p,w.e[OTHER].pos)>=144.0f);
        w.bolts++;
        break;
    }
    case U_CLOSEST: {
        // The spawn point, an 8 m box, the 64-bit model key; found once the create ran.
        Vec p; memcpy(&p,a,16);
        float r; memcpy(&r,a+2,4);
        assert(r==8.0f && a[3]==UFO_MODEL64 && !a[4] && !a[5]);
        Vec s=w.e[UFO].pos;
        bool found=w.calls[U_CREATE] && !w.e[UFO].gone && fabsf(s.x-p.x)<=r && fabsf(s.y-p.y)<=r && fabsf(s.z-p.z)<=r;
        if (found) output(ret,UFO); else memset(ret,0,16);
        break;
    }
    case U_OWNED: // a task owned by another SID registers its object there
        assert(x==UFO && a[1]==guid(UFO).hi); *ret=!w.foreign && !w.wrong_owner; break;
    default: assert(0 && "unhandled native");
    }
    return PHONE_NATIVE_OK;
}


static void setup(void) {
    memset(&w,0,sizeof w);
    atomic_store(&millis,1000);
    atomic_store(&cancel,false);
    w.timeout=w.corrupt=w.miss=w.moves_at_charge=w.site_corrupt=-1;
    w.hour=12;
    w.wx_next=w.wx_forecast=SUNNY;
    tc_reset();
    w.slow_ms=400;
    // Free roam's light manager: no row in use, room for 4 before the array moves, 3 presets (the
    // second volumetric by itself).
    w.vl_h=VLH; w.vl_cap=4; w.vl_npresets=3; w.vl_preset_flags[1]=VL_FLAG_VOLUME;
    // Its carrier, made where the session's first light was (here, by the player).
    w.vl_carrier=0x5a1d;
    vl_carrier_at((Vec){0,0,0,0});
    w.status=2; w.task_state=5; w.scene7_length=2000;
    w.e[ME].pos.z=1;
    w.e[OTHER].pos.z=1;
    w.partner=OTHER;
    prefs=(UfoPrefs){1,80,4,0,0,1,0};
    ufo_init(&u,&cancel);
    desktop_game(700,"01.002.001");
}

static void mput(unsigned off, uint64_t x, int n) { memcpy(w.mem+off,&x,n); }
static void phone_mem(void) {
    w.phone=w.phone_open=true;
    mput(0x08,PHM+PH_OWNER,8); mput(0x18,PHM+PH_GBLK,8); mput(0x20,PHM+PH_ROOT,8);
    mput(PH_OWNER+0x350,SID,4);
    mput(PH_ROOT+0x10,0x5B5EEFFE,4); mput(PH_ROOT+0x118,0x6000,4);
    mput(PH_ROOT+0x144,2,4); mput(PH_ROOT+0x148,PHM+PH_TAB,8);
    mput(PH_TAB,PHM+PH_ROOT,8); mput(PH_TAB+8,0x5B5EEFFE,4);
    mput(PH_TAB+24,PHM+PH_SHP,8); mput(PH_TAB+24+8,0x08D17348,4); mput(PH_TAB+24+0xC,PH_BASE,4);
    mput(PH_SHP+0x10,0x08D17348,4);
    mput(PH_GBLK+PH_BASE+0x5540,PHM+PH_SVC,8);
    mput(PH_SVC+0xB8,PHM+PH_PC,8);
    mput(PH_PC,PHM+PH_PCD,8); mput(PH_PCD+0x10,UINT64_C(0xA9F90F25011700E2),8); mput(PH_PCD+0x70,0xB8,2);
    mput(PH_PC+0x60,PHM+PH_EB,8); mput(PH_PC+0x0C,1,4); mput(PH_PC+0xB0,100,4);
    mput(PH_EB,PHM+PH_EBD,8); mput(PH_EBD+0x10,UINT64_C(0xEBB8AC6967384836),8); mput(PH_EBD+0x70,0x70,2);
    mput(PH_EB+0x48,PHM+PH_SM,8); w.mem[PH_EB+0x41]=1; mput(PH_EB+0x44,3,4);
    mput(PH_SM,PHM+PH_SMD,8); mput(PH_SMD+0x10,UINT64_C(0xACE130993BEF5218),8); mput(PH_SMD+0x70,0x30,2);
    w.mem[PH_SM+0x28]=4;
}

static void add_car(int i, float x, int fight) {
    w.near[w.count++]=guid(CAR+i);
    w.e[CAR+i].pos=(Vec){x,0,1,0};
    w.e[CAR+i].seats[0]=PED+i;
    w.e[PED+i].fight=fight;
}

static void step(int cmd, unsigned ms) {
    atomic_fetch_add(&millis,ms);
    ufo_step(&u,prefs,cmd,true);
}
static void reach(UfoPhase phase) {
    for (int i=0;i<400 && u.phase!=phase;i++) step(0,100);
    if (u.phase!=phase) fprintf(stderr,"expected phase %d, got %d (%s)\n",phase,u.phase,u.view.phase);
    assert(u.phase==phase);
}
// Vehicles whose gravity is off (either switch).
static int floating(void) {
    int n=0;
    for (int i=0;i<100;i++) n+=w.e[i].nograv || w.e[i].vnograv;
    return n;
}
// Nothing a volley put in the world is left, in the game or in the reaper's lists: no vehicle
// weightless, no managed light of ours, no looped effect running.
// Rows of ours whose source light still has intensity though the row is released or hidden (a
// ghost beam: the release's flush rebuilds them dark).
static int vl_ghosts(void) {
    int n=0;
    for (unsigned i=0;i<w.vl_len;i++)
        n+=!w.vl[i].foreign && (w.vl[i].deleted || !w.vl[i].visible) && vl_f(i,VL_S_POWER)>0;
    return n;
}
static bool clean(void) {
    return !floating() && !u.floating_n && !vl_live() && !w.vl_shown && !u.vl_n && !loops_live() &&
           u.fx_loop[0]<=0 && u.fx_loop[1]<=0 && !vl_ghosts() && vl_registered();
}
// No sound of ours playing or held, and the bank back.
static bool quiet(void) {
    for (int i=0;i<3;i++) if (w.snd_on[i] || w.snd_held[i] || u.sounds[i]>=0) return false;
    return u.bank<0;
}
// The next volley's style (ufo_core.c pick_style: xorshift32 on u.rng, last + 1 + x % 2).
enum { BOLT, LIFT, PURGE, SCENE16 };
// Sounds a sortie of one beamed volley plays in style s (ufo_core.c laser_charge / laser_impact):
// the hum, the laser charge in 激光天雷 and 剧情光束, the impact in all but 反重力 (no beam).
static int sortie_sounds(int s) { return 1+(s==BOLT || s==SCENE16)+(s!=LIFT); }
static void force_style(int style) {
    uint32_t x=0x2545F491u;
    u.rng=x;
    x^=x<<13; x^=x>>17; x^=x<<5;
    u.last_style=((style-1-(int)(x%2))%3+3)%3;
}

static void validation(void) {
    setup();
    desktop_game(700,"01.002.002");
    step(CMD_CALL,0);
    assert(!w.checks && !w.calls[U_PLAYER] && !u.view.can_call);
    for (int i=0;i<U_COUNT;i++) {
        setup();
        w.corrupt=i;
        step(CMD_CALL,0);
        if (i>=U_FXL_FIRST) {
            // An optional handler changed (iteration 8, 9, 10, 12): only its own path off, the PID kept.
            assert(!u.n.rejected && u.n.verified && w.calls[U_PLAYER]);
            if (i>=U_TC_FIRST) assert(!u.n.tc_ok && u.n.wx_ok && u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok && u.n.flush_ok);
            else if (i>=U_WX_FIRST) assert(!u.n.wx_ok && u.n.tc_ok && u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok && u.n.flush_ok);
            else if (i==U_CLOCK) assert(!u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok && u.n.flush_ok && u.n.wx_ok && u.n.tc_ok);
            else if (i>=U_VL_FIRST) assert(!u.n.vl_ok && !u.n.flush_ok && u.n.fxl_ok && u.n.clock_ok && u.n.wx_ok && u.n.tc_ok);
            else assert(!u.n.fxl_ok && u.n.vl_ok && u.n.clock_ok && u.n.wx_ok && u.n.tc_ok);
            continue;
        }
        assert(u.n.rejected && !w.calls[U_PLAYER]);
    }
    // The native hash an optional handler loads, changed: its path off the same way.
    for (int s=0;s<UFO_HASH_SITES;s++) {
        setup();
        int id=ufo_hash_sites[s].id;
        w.site_corrupt=id;
        step(CMD_SCAN,0);
        assert(!u.n.rejected && u.n.verified && u.view.can_call && w.site_reads==UFO_HASH_SITES);
        if (id>=U_TC_FIRST) assert(!u.n.tc_ok && u.n.wx_ok && u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok);
        else if (id>=U_WX_FIRST) assert(!u.n.wx_ok && u.n.tc_ok && u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok);
        else if (id==U_CLOCK) assert(!u.n.clock_ok && u.n.vl_ok && u.n.fxl_ok && u.n.wx_ok && u.n.tc_ok);
        else assert(id>=U_VL_FIRST ? !u.n.vl_ok && u.n.fxl_ok && u.n.clock_ok : !u.n.fxl_ok && u.n.vl_ok && u.n.clock_ok);
    }
    setup(); step(CMD_SCAN,0);
    assert(u.n.vl_ok && u.n.fxl_ok && u.n.clock_ok && u.n.wx_ok && u.n.tc_ok && u.n.flush_ok &&
           w.site_reads==UFO_HASH_SITES);
    // The timecycle slot's runtime checks (GET's read, CLEAR's writes of UFO_TC_STATE) changed: the
    // fog off, the weather and everything else kept.
    for (int c=1;c<=2;c++) {
        setup(); w.tc_corrupt=c; step(CMD_SCAN,0);
        assert(!u.n.rejected && u.n.verified && !u.n.tc_ok && u.n.wx_ok && u.n.vl_ok && u.view.can_call);
    }
    // The managed lights' engine task changed (its prologue, its manager load): the flush off,
    // the managed lights themselves kept.
    for (int c=1;c<=2;c++) {
        setup(); w.flush_corrupt=c; step(CMD_SCAN,0);
        assert(!u.n.rejected && u.n.verified && u.n.vl_ok && !u.n.flush_ok && u.n.clock_ok);
    }
    // No marker path is left: neither marker handler, nor the "ufo.marks" area (ufo_test_alloc
    // takes no such tag).
    for (int i=0;i<U_COUNT;i++) assert(ufo_handlers[i].va!=0x06f8fc90u && ufo_handlers[i].va!=0x06f902c0u);
    for (int j=1;j<=16;j++) {
        setup(); w.jump=j; step(CMD_SCAN,0);
        assert(u.view.can_call==(j==1));
        int before=w.checks;
        step(0,501);
        assert(w.checks==before);
    }
    setup(); w.no_owner=true; step(CMD_CALL,0);
    assert(!w.calls[U_REQUEST]);
    setup(); w.missing_thunk=true; step(CMD_CALL,0);
    assert(!w.calls[U_REQUEST] && !u.view.can_call);
    setup(); w.missing_type=true; step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.calls[U_CREATE] && w.calls[U_RELEASE]==1);
    setup(); w.task_state=3; step(CMD_CALL,0); reach(SPAWNING); step(0,250);
    assert(u.phase==SPAWNING && !w.calls[U_SHOW]);
    w.task_state=5; step(0,50); assert(u.phase==APPROACH); step(CMD_ABORT,10);
    setup(); w.wrong_owner=true; step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.calls[U_SHOW] && !w.calls[U_DELETE]);
    setup(); w.bad_model=true; step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.calls[U_SHOW] && !w.calls[U_DELETE]);
    setup(); w.bad_array=true; step(CMD_SCAN,0); assert(!u.view.can_call);
    setup(); w.count=39; step(CMD_SCAN,0); assert(u.threats==0);
    // A roof probe without an answer leaves the interior test as the gate; the player
    // gate itself failing blocks the call.
    setup(); w.miss=U_RESULT; step(CMD_CALL,0); assert(w.calls[U_REQUEST]==1); step(CMD_ABORT,0);
    setup(); w.miss=U_INTERIOR; step(CMD_CALL,0); assert(!w.calls[U_REQUEST] && u.env==UFO_ENV_UNKNOWN);
    printf("PASS versions, %d prologues (%d optional), %d hash sites, no marker handler, PP jump, ownership, task and VM array guards\n",
           U_COUNT,U_COUNT-U_FXL_FIRST,UFO_HASH_SITES); groups++;
}

static void diagnostics(void) {
    setup();
    w.last=CAR+5; w.prev=CAR+6; w.bad_array=true;
    step(CMD_SCAN,0);
    assert(w.calls[U_NEAR]==1 && !strcmp(u.n.near_step,"header") && u.threats==-1);
    assert(u.n.next_near_log==11 && u.env==UFO_ENV_UNKNOWN);
    step(CMD_SCAN,9999); assert(u.n.next_near_log==11);
    step(CMD_SCAN,1); assert(u.n.next_near_log==21);
    w.bad_array=false; w.null_array=true;
    step(CMD_SCAN,100); assert(!strcmp(u.n.near_step,"null") && u.n.next_near_log>21);
    w.null_array=false; w.array_flags=1;
    step(CMD_SCAN,100); assert(!strcmp(u.n.near_step,"header"));
    w.array_flags=0x80000000u;
    step(CMD_SCAN,100); assert(u.threats==0 && u.env==UFO_ENV_OPEN);

    setup();
    w.e[ME].personal=CAR+5; w.last=CAR+6; w.wanted=6;
    step(CMD_SCAN,0);
    assert(!w.calls[U_NEAR] && u.threats==-1 && !strcmp(u.n.guard_step,"WANTED.result"));
    assert(u.n.next_guard_log==11 && u.env==UFO_ENV_UNKNOWN);
    step(CMD_SCAN,9999); assert(u.n.next_guard_log==11);
    step(CMD_SCAN,1); assert(u.n.next_guard_log==21);
    // A busy batch (phoned's queue full) is retried, then the scan fails without a live
    // fallback: no 100+ single round trips.
    w.miss=U_PERSONAL; unsigned trips=u.n.calls;
    step(CMD_SCAN,100); assert(u.threats==-1 && u.env==UFO_ENV_UNKNOWN && u.n.busy_retries>=3);
    assert(!w.calls[U_NEAR] && u.n.calls-trips<16);
    puts("PASS VM-thunk nearby errors, rate limits, empty array and guard failures");
    groups++;
}

static void gate(void) {
    setup(); step(0,0); assert(u.view.can_call && w.checks==U_COUNT);
    int reads=w.calls[U_PROBE];
    step(0,2499); assert(reads==w.calls[U_PROBE]);
    w.hit=1; step(0,1); assert(!u.view.can_call && u.env==UFO_ENV_ROOF_BLOCKED);
    step(CMD_CALL,0); assert(!w.calls[U_REQUEST] && strstr(u.view.phase,"遮挡"));
    w.hit=0; w.interior=1; step(CMD_CALL,0); assert(u.env==UFO_ENV_INDOORS && !w.calls[U_REQUEST]);
    w.interior=0; w.e[ME].dead=true; step(CMD_CALL,0); assert(u.env==UFO_ENV_DEAD);
    // Probe status 0 (no result) or a result still pending after the polls: the interior
    // test decides, so a call outdoors is never stuck on "无法确认安全". A roof hit blocks.
    w.e[ME].dead=false; w.status=0; step(CMD_CALL,0);
    assert(u.env==UFO_ENV_OPEN && u.phase==REQUEST && w.calls[U_PROBE]>=2);
    step(CMD_ABORT,0); w.status=2;
    w.pending=12; step(CMD_CALL,0); assert(u.phase==REQUEST); step(CMD_ABORT,0);
    w.pending=4; step(CMD_CALL,0); assert(u.phase==REQUEST);
    w.hit=1; step(0,10); assert(u.phase==COOLDOWN && !w.calls[U_CREATE] && w.calls[U_RELEASE]==3);
    setup(); w.no_model=true; step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.calls[U_CREATE] && w.calls[U_RELEASE]==1 && w.calls[U_UNSTREAM]==1);
    puts("PASS 2500 ms scan, interior, roof, death, pending LOS, pre-spawn gate, streaming timeout"); groups++;
}

static void filters(void) {
    for (int i=0;i<22;i++) {
        setup(); add_car(0,30,ME);
        Entity *v=&w.e[CAR];
        switch (i) {
        case 0: v->pos.x=11.99f; break;
        case 1: v->pos.z=80; break;
        case 2: v->gone=true; break;
        case 3: v->dead=true; break;
        case 4: v->mission=true; break;
        case 5: w.e[ME].ride=CAR; break;
        case 6: w.last=CAR; break;
        case 7: w.e[OTHER].ride=CAR; break;
        case 8: w.e[OTHER].pos.x=25; break;
        case 9: w.prev=CAR+1; w.e[CAR+1].pos.x=25; break;
        case 10: v->seats[0]=OTHER; break;
        case 11: v->seats[0]=ME; break;
        case 12: v->max=2; v->seats[2]=PED+1; break;
        case 13: w.e[PED].mission=true; break;
        case 14: w.e[PED].fight=0; w.e[PED].cop=1; break;
        case 15: v->max=16; break;
        case 16: v->wreck=true; break;
        case 17: w.e[ME].personal=CAR; break;
        case 18: v->pos.x=NAN; break;
        case 19: w.e[OTHER].personal=CAR; break;
        case 20: w.e[PED].dead=true; break;
        case 21: v->pos.x=8; v->pos.z=16; break;   // 17 m away, 8 m horizontally: overhead
        }
        step(CMD_SCAN,0);
        assert(u.threats==0);
    }
    setup(); add_car(0,12,ME); add_car(1,80,OTHER); add_car(2,99,ME);
    w.near[w.count++]=guid(CAR);
    w.e[CAR+1].max=3; w.e[CAR+1].seats[0]=0; w.e[CAR+1].seats[3]=PED+1;
    step(CMD_SCAN,0); assert(u.threats==2);
    prefs.radius=60; step(CMD_SCAN,0); assert(u.threats==1);
    prefs.radius=100; step(CMD_SCAN,0); assert(u.threats==3);
    // An abandoned emergency vehicle (class 18, empty) is a target only while wanted, ranked
    // after occupied hostile vehicles; an abandoned civilian car never is.
    setup(); add_car(0,20,0); w.e[CAR].seats[0]=0; w.e[CAR].cls=UFO_CLASS_EMERGENCY;
    step(CMD_SCAN,0); assert(!u.threats && !w.calls[U_VCLASS]);
    w.wanted=1; add_car(1,60,ME); step(CMD_SCAN,0);
    assert(u.threats==2 && u.queued==2 && u.queue[0].id.lo==CAR+1 && u.queue[1].id.lo==CAR && u.queue[1].score==4);
    w.e[CAR].cls=1; step(CMD_SCAN,0); assert(u.threats==1 && u.queue[0].id.lo==CAR+1);
    // GTA VI police models outside class 18 (PID 111: score 4 matched once in five sorties):
    // an empty vehicle with its siren lights on is abandoned police too, while wanted only.
    w.e[CAR].siren=1; step(CMD_SCAN,0);
    assert(u.threats==2 && u.queue[1].id.lo==CAR && u.queue[1].score==4 && w.calls[U_SIREN]);
    w.e[CAR].siren=0; w.e[CAR].law=1; step(CMD_SCAN,0);   // a police recipe, lights off
    assert(u.threats==2 && u.queue[1].id.lo==CAR && u.queue[1].score==4 && w.calls[U_LAW]);
    w.wanted=0; step(CMD_SCAN,0); assert(u.threats==1 && u.queue[0].id.lo==CAR+1);
    puts("PASS 22 exclusions (overhead), 12/60/80/100 m bounds, sparse seats, deduplication, abandoned police by class, law flag or siren"); groups++;
}

static void sortie(void) {
    setup(); prefs.effect=1;   // 激光天雷: a beamed style
    add_car(0,16,0); w.wanted=3; w.e[PED].cop=1;
    add_car(1,40,ME); add_car(2,25,OTHER); add_car(3,60,ME);
    step(CMD_CALL,0); reach(CHARGE);
    // One volley: every target locked at once, best first (fighting crews, then the cop car).
    assert(u.volley_n==4 && u.volley[0].id.lo==CAR+2 && u.volley[3].id.lo==CAR);
    // Locked: one volumetric spot per target from its own lamp, the primary's core, the vortex;
    // the lamps and the belly read with the hull's last move (memo passes move it too).
    step(0,100); assert(!w.shots && w.vl_shown==5 && w.vl_spot_max==4 && w.vl_cap_max==1 && w.portals==1);
    assert(w.lamp_reads>=8 && !(w.lamp_reads%8) && w.belly_reads==w.lamp_reads/8);
    for (int i=0;i<10 && !w.shots;i++) step(0,100);
    // The strike 0.15 s after the lock (one 0.1 s tick of slack).
    assert(w.shot_ms[0]>=w.vl_ms+150 && w.shot_ms[0]<=w.vl_ms+250);
    assert(w.shots==4 && w.strikes[0].lo==CAR+2 && w.strikes[1].lo==CAR+1 &&
           w.strikes[2].lo==CAR+3 && w.strikes[3].lo==CAR);
    assert(w.shot_batch[0]==w.shot_batch[3]);              // the whole volley in one OP_BATCH
    reach(COOLDOWN);
    assert(w.shots==4 && u.hits==4 && u.volleys==1 && w.blasts==4 && clean());
    assert(w.vl_creates==5 && w.vl_releases==5 && w.vl_svol==5 && w.fx_breach==1 && w.fx_sparks==3);
    assert(!w.calls[U_SCENE] && !w.calls[U_STRING] && !w.calls[U_BIND]); // no Scene 16; Scene 7 is opt-in
    int sounds=sortie_sounds(u.style);   // hum, then the laser sounds this style plays
    assert(w.calls[U_SOUND]==sounds && w.calls[U_SOUND_FREE]==sounds && w.calls[U_BANK_FREE]==1);
    assert(w.calls[U_DELETE]==1 && w.calls[U_RELEASE]==1 && u.view.progress==100);
    step(CMD_CALL,14999); assert(w.calls[U_REQUEST]==1 && u.phase==COOLDOWN);
    step(0,2); assert(u.phase==IDLE && u.view.can_call);
    // A drill strikes nothing and records nothing (struck): the same five are drilled every wave.
    setup(); prefs.live=0; w.fallback=true; w.no_audio=true;
    for (int i=0;i<5;i++) add_car(i,20+i,ME);
    step(CMD_CALL,0); prefs.live=1; reach(COOLDOWN);
    assert(!w.shots && u.hits==20 && u.volleys==4 && !u.struck_n && w.calls[U_UNSTREAM]==1 && !w.calls[U_SOUND]);
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(CHARGE);
    prefs.live=0; step(0,100); prefs.live=1; reach(COOLDOWN);
    assert(u.hits==4 && !w.shots && !u.struck_n);
    // Beams on every live strike of a beamed style, on for the whole charge before the blast
    // (U_EXPLODE asserts), hidden and released in the strike batch with the vortex and the arc
    // stopped; one impact flash per target: the primary's breach, sparks on the other.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.shots==2 && w.shot_batch[0]==w.shot_batch[1] && w.fx_starts==2 && w.fx_breach==1 && w.fx_sparks==1);
    assert(w.vl_creates==3 && w.vl_releases==3 && w.loop_stops==2 && clean());
    // No threat: escort in front of the camera for 17 s after arrival, then leave.
    setup(); step(CMD_CALL,0); reach(SEEK);
    double t0=ufo_now();
    while (u.phase==SEEK && ufo_now()-t0<40) step(0,100);
    // Checked after each rescan (SEEK_RESCAN 0.6 s apart): leaves 17-17.7 s after arrival.
    assert(u.phase!=SEEK && ufo_now()-t0>=16.9 && ufo_now()-t0<=17.8 && !w.shots);
    puts("PASS ranked volley in one batch, 0.25 s charge, settings snapshot, dry run, beams, cleanup, cooldown, escort"); groups++;
}

static void volleys(void) {
    // 12 threats: one volley of all 12 (UFO_VOLLEY 16), every lethal call in one OP_BATCH; the
    // first 8 beamed (BEAM_MAX: one spot per hull lamp) and the primary's core; one breach and
    // three sparks, never a flash per target.
    setup(); prefs.effect=1;
    for (int i=0;i<12;i++) add_car(i,20+5*i,ME);
    step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.shots==12 && u.hits==12 && u.volleys==1 && w.vl_creates==9 && w.vl_spot_max==8 && clean());
    assert(w.fx_starts==4 && w.fx_breach==1 && w.fx_sparks==3);
    for (int i=0;i<12;i++) {
        assert(w.shot_batch[i]==w.shot_batch[0] && w.shot_scans[i]==w.shot_scans[0]);
        for (int j=0;j<i;j++) assert(!same(w.strikes[i],w.strikes[j]));
    }
    // 25 threats: 16, then the other 9 from a fresh scan (the queue keeps 20 of the 25 seen),
    // the second strike 0.35 s gap + 0.45 s charge later, within 1.65 s.
    setup();
    for (int i=0;i<25;i++) add_car(i,15+2.5f*i,ME);
    step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.shots==25 && u.hits==25 && u.volleys==2 && clean());
    assert(w.shot_batch[0]==w.shot_batch[15] && w.shot_batch[16]==w.shot_batch[24] && w.shot_batch[16]!=w.shot_batch[15]);
    assert(w.shot_scans[16]>w.shot_scans[15] && w.shot_scans[15]==w.shot_scans[0]);
    assert(w.shot_ms[16]-w.shot_ms[15]>=300 && w.shot_ms[16]-w.shot_ms[15]<=1300);
    for (int i=0;i<25;i++) for (int j=0;j<i;j++) assert(!same(w.strikes[i],w.strikes[j]));
    puts("PASS volleys of 16 in one batch each, 0.25 s charge, 0.20 s gap, refill scan"); groups++;
}

static void recheck(void) {
    // The final check is per target: one that turns unsafe during the charge is dropped and
    // the rest of the volley still fires, in one batch.
    for (int i=0;i<5;i++) {
        setup(); add_car(0,30,ME); add_car(1,40,ME); add_car(2,50,ME);
        step(CMD_CALL,0); reach(CHARGE); assert(u.volley_n==3);
        Entity *v=&w.e[CAR+1];
        switch (i) {
        case 0: v->pos.x=8; break;          // into the 12 m bubble
        case 1: v->mission=true; break;
        case 2: w.e[PED+1].fight=0; break;  // no longer hostile
        case 3: v->gone=true; break;
        case 4: v->pos=(Vec){5,0,25,0}; break; // overhead: 24 m away, 5 m horizontally
        }
        for (int j=0;j<20 && !w.shots;j++) step(0,100);
        assert(w.shots==2 && w.strikes[0].lo==CAR && w.strikes[1].lo==CAR+2 && w.shot_batch[0]==w.shot_batch[1]);
        reach(COOLDOWN);
        assert(w.shots==2 && w.calls[U_DELETE]==1 && clean());
    }
    setup(); add_car(0,40,ME); w.timeout=U_PLAY; step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.shots==1 && w.calls[U_PLAY]==1 && w.calls[U_SOUND_FREE]==1);
    setup(); step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.shots && w.calls[U_DELETE]==1);
    puts("PASS per-target final recheck inside a volley (bubble, mission, hostility, gone, overhead), audio timeout, empty sortie"); groups++;
}

static void interrupts(void) {
    for (int i=0;i<11;i++) {
        setup(); add_car(0,30,ME);
        step(CMD_CALL,0); reach(CHARGE);
        switch (i) {
        case 0: w.e[CAR].pos.x=5; break;
        case 1: w.e[PED].fight=0; break;
        case 2: w.hit=1; break;
        case 3: w.interior=3; break;
        case 4: w.e[ME].dead=true; break;
        case 5: w.e[CAR].mission=true; break;
        case 6: w.e[OTHER].pos.x=25; break;
        case 7: w.last=CAR; break;
        case 8: w.e[CAR].gone=true; break;
        case 9: w.e[ME].ride=CAR; break;
        case 10: w.stale=true; w.stale_seats=w.calls[U_SEATS]; break;
        }
        reach(COOLDOWN);
        assert(!w.shots && w.calls[U_DELETE]==1 && w.calls[U_RELEASE]==1 && clean());
    }
    for (int i=0;i<5;i++) {
        setup(); add_car(0,34,ME); step(CMD_CALL,0); reach(CHARGE);
        if (i==1) w.timeout=U_DELETE;
        if (i==2) w.timeout=U_ABORT;
        step(i==3 ? CMD_STOP : i==4 ? CMD_RESET : CMD_ABORT,10);
        // No scene to abort: Scene 7 is opt-in and the volley has none.
        assert(!w.shots && u.phase==IDLE && w.calls[U_DELETE]==1+(i==1) && !w.calls[U_ABORT]);
        step(CMD_STOP,0); assert(w.calls[U_RELEASE]==(i!=1));
    }
    setup(); step(CMD_CALL,0); reach(SPAWNING); step(CMD_ABORT,0); assert(w.calls[U_DELETE]==1);
    setup(); step(CMD_CALL,0); reach(APPROACH); desktop_game(701,"01.002.001"); step(CMD_RESET,0);
    assert(!w.calls[U_DELETE] && !u.n.pid && !u.n.scratch);
    setup(); add_car(0,34,ME); step(CMD_CALL,0); reach(CHARGE);
    w.cancel_last=true; w.stale_seats=w.calls[U_SEATS]; step(0,0);
    for (int i=0;i<80 && !atomic_load(&cancel);i++) step(0,100);
    step(0,100);
    assert(atomic_load(&cancel) && !w.shots && w.calls[U_DELETE]==1);
    puts("PASS revalidation, manual abort, reset, stop, pending task, owner timeout, PID rollover"); groups++;
}

static void stale_guards(void) {
    for (int i=0;i<4;i++) {
        setup(); add_car(0,30,ME);
        if (i==0) w.last=CAR+5;
        if (i==1) w.prev=CAR+5;
        if (i==2) w.e[ME].personal=CAR+5;
        if (i==3) w.e[OTHER].personal=CAR+5;
        w.e[CAR+5].gone=true;
        step(CMD_SCAN,0);
        assert(u.view.can_call && u.threats==1);
        step(CMD_CALL,0); reach(COOLDOWN);
        assert(w.shots==1 && w.calls[U_DELETE]==1);
    }
    setup(); w.last=w.exists_error=CAR+5; step(CMD_SCAN,0);
    assert(!u.view.can_call && u.env==UFO_ENV_UNKNOWN);
    step(CMD_CALL,0);
    assert(!u.view.active && u.phase==IDLE && !w.calls[U_REQUEST] && !w.calls[U_CREATE]);
    setup(); w.e[OTHER].gone=true; step(CMD_CALL,0);
    assert(u.phase==IDLE && !w.calls[U_REQUEST]);
    puts("PASS stale LAST, PREV, personal cars, guard query failure and missing ped"); groups++;
}

static void owners(void) {
    setup(); w.no_owner=true; step(CMD_CALL,0);
    assert(!strcmp(u.view.env,"等待游戏脚本就绪"));
    setup(); w.missing_scratch=true; step(CMD_SCAN,0);
    assert(!strcmp(u.view.env,"等待游戏脚本就绪"));
    setup(); w.invalid_who=true; step(CMD_CALL,0);
    assert(u.phase==REQUEST && u.n.sid==SID && w.who_reads==2);
    step(CMD_ABORT,0);
    assert(!u.n.sid);
    step(CMD_CALL,0);
    assert(u.phase==REQUEST && u.n.sid==SID && w.who_reads==4);
    step(CMD_ABORT,0);

    // The owner stops answering while a volley charges (激光天雷, locked: beams out, the charge
    // sound playing): the first pinned cleanup call times out once (the beams' release), the
    // rest of the pinned queue is skipped (the sound's stop too), a new owner is looked for (the
    // same dead script: a second timeout), and the ship is taken over and deleted unpinned, the
    // reaper armed.
    setup(); prefs.effect=1; add_car(0,25,ME); step(CMD_CALL,0); reach(CHARGE);
    for (int i=0;i<5 && !u.locked;i++) step(0,100);
    assert(u.locked>0 && u.sounds[1]>=0 && u.volley_n==1 && !w.shots);
    int clear=w.calls[U_CLEAR], stop=w.calls[U_STOP];
    unsigned start=atomic_load(&millis);
    w.owner_down=true;
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && !u.n.sid && !w.shots);
    assert(w.pinned_timeouts==2 && w.unpinned_delete==1 && w.unpinned_grabs==1 && !w.unpinned_abort);
    assert(atomic_load(&millis)-start==2000 && w.calls[U_CLEAR]==clear && w.calls[U_STOP]==stop);
    // The beams hidden and released and the vortex stopped and removed, each once unpinned.
    assert(!vl_live() && !w.vl_shown && !loops_live() && w.loop_kills==1 && !u.vl_n);
    assert(!w.calls[U_BANK_FREE] && !w.calls[U_RELEASE] && w.e[UFO].gone && present(u.stranded));
    // /stop asks the last owner once to give the sky back (no reaper after it): one more timeout,
    // then nothing else pinned.
    step(CMD_STOP,0); assert(w.pinned_timeouts==3 && w.calls[U_DELETE]==1);
    // Loss on an audio cleanup call also short-circuits the remaining queue.
    setup(); w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    assert(u.sounds[0]>=0 && !u.scene7);
    w.owner_down=true; step(CMD_STOP,0);
    assert(w.pinned_timeouts==2 && w.unpinned_delete==1 && w.calls[U_STOP]==1 && w.e[UFO].gone);
    // The most recent caller answers in 0.4 s (PID 178 sid 25), a listed script in a frame:
    // the fast one is pinned.
    setup(); w.slow_sid=25; w.who=25; step(CMD_SCAN,0);
    assert(u.n.sid==SID && !u.n.pin_slow && u.view.can_call);
    // PID 178 04:56:00: after a pause one round-trip sample (sid 7 119 ms, sid 25 56 ms)
    // bound sid 25, which has no phone. A fast story-rooted thread (root story000, read on
    // the thread) is preferred to a faster other script.
    setup(); phone_mem(); mput(PH_OWNER+0x350,7,4);
    w.story_sid=w.slow_sid=7; w.slow_ms=120; w.alt_ok=true;
    step(CMD_SCAN,0);
    assert(u.n.sid==7 && !u.n.pin_slow && u.n.last_sid==7 && u.view.can_call);
    // The same story thread answering slowly (0.4 s): the fast one is pinned.
    setup(); phone_mem(); mput(PH_OWNER+0x350,7,4);
    w.story_sid=w.slow_sid=7; w.alt_ok=true;
    step(CMD_SCAN,0);
    assert(u.n.sid==SID && !u.n.pin_slow);
    puts("PASS script readiness, WHO to SEEN, repin, persistent pinned timeout in volley/audio cleanup, slow owner skipped, story thread first"); groups++;
}

static void pending_abort(void) {
    setup(); w.task_state=3; step(CMD_CALL,0); reach(SPAWNING);
    w.delayed_polls=100; // 100 pending samples separated by 10 ms waits
    step(CMD_ABORT,0);
    assert(w.task_polls==102 && w.calls[U_CREATE]==1 && w.calls[U_DELETE]==1);
    assert(!u.task && !present(u.ship) && !w.calls[U_SHOW] && !w.shots);
    step(CMD_STOP,0); assert(w.calls[U_DELETE]==1);
    // The task result is lost (status 7) after the create ran: the saucer is adopted by script
    // ownership near the spawn point, lit and shown, and deleted at teardown.
    setup(); w.task_state=7; step(CMD_CALL,0); reach(APPROACH);
    assert(w.calls[U_CLOSEST]>=1 && w.calls[U_OWNED]==1 && present(u.ship) && w.calls[U_SHOW]==1);
    step(CMD_ABORT,0); assert(w.calls[U_DELETE]==1 && u.phase==IDLE);
    // Another script's object of the same model is never taken, shown or deleted.
    setup(); w.task_state=7; w.foreign=true; step(CMD_CALL,0);
    for (int i=0;i<400 && u.phase!=COOLDOWN && u.phase!=IDLE;i++) step(0,100);
    assert(!present(u.ship) && w.calls[U_OWNED]>=1 && !w.calls[U_SHOW] && !w.calls[U_DELETE]);
    step(CMD_STOP,0);
    puts("PASS delayed task collected after 100 waits on abort, deleted exactly once, lost task adopted by ownership"); groups++;
}

// Native queries actually answered by the handler fakes, batched or direct.
static unsigned queries(void) {
    unsigned s=0;
    for (int i=0;i<U_COUNT;i++) s+=(unsigned)w.calls[i];
    return s;
}

static void traffic(void) {
    setup(); step(CMD_SCAN,0);
    unsigned base=queries();
    step(CMD_SCAN,1);
    unsigned fixed=queries()-base;
    assert(w.calls[U_NEAR]==2);
    for (int i=0;i<32;i++) {
        add_car(i,i<20 ? 30 : 150,0);
        w.e[CAR+i].max=3;
        w.e[CAR+i].seats[0]=0;
    }
    base=queries(); unsigned trips=u.n.calls;
    step(CMD_SCAN,0);
    assert(queries()-base==fixed+20*4+12 && !u.threats && w.calls[U_PASSENGERS]==20);   // POS, DRIVER, SEAT -1, PASSENGERS
    assert(u.n.calls-trips<=10); // memo replay with 48-record batches: 8 round trips measured here
    assert(!w.calls[U_SEATS] && !w.calls[U_MISSION]);
    w.last=CAR; w.e[CAR].pos.x=-30;
    step(CMD_SCAN,0);
    assert(w.calls[U_PASSENGERS]==39); // the protected car never reaches the driver query
    setup(); add_car(0,30,ME);
    w.e[CAR].max=3; w.e[CAR].seats[3]=PED+1;
    step(CMD_SCAN,0); assert(!u.threats && w.calls[U_SEAT]==4);
    setup(); w.request_ms=2400; prefs.toasts=1; step(CMD_CALL,0);
    assert(u.phase==REQUEST && u.since==ufo_now());
    step(0,4900); assert(u.phase==SPAWNING);
    step(CMD_ABORT,0);
    setup();
    for (int i=0;i<20;i++) add_car(i,20+i,i==0 ? ME : 0);
    step(CMD_CALL,0); reach(SEEK);
    u.started-=80; u.queued=0; w.seat_ms=1100; // force a rescan instead of a queue pop
    step(0,0); w.seat_ms=0;
    assert(u.phase==CHARGE && u.scan_seconds>=13 && ufo_now()-u.started>90);
    int scans=w.calls[U_NEAR];
    step(CMD_SCAN,0);
    assert(u.phase==CHARGE && w.calls[U_NEAR]==scans);
    reach(COOLDOWN); assert(w.shots==1);
    scans=w.calls[U_NEAR];
    step(0,2499); assert(w.calls[U_NEAR]==scans);
    step(0,1); assert(w.calls[U_NEAR]==scans+1);
    step(CMD_SCAN,1); assert(w.calls[U_NEAR]==scans+2);
    puts("PASS parked traffic budget, sparse veto, request timer, slow SEEK and cooldown scheduling"); groups++;
}

static void scenes(void) {
    setup(); prefs.scene7=1; add_car(0,30,ME); w.scene7_length=30700; // Scene 7 is opt-in
    step(CMD_CALL,0); reach(APPROACH); step(0,0); step(0,2600);
    assert(u.phase==APPROACH && u.scene7 && u.relocated && !w.calls[U_ABORT] && !w.calls[U_MOVE]);
    step(0,500); assert(u.phase==SEEK && !u.scene7 && !w.calls[U_MOVE]);
    // The handoff closes Scene 7 once; the volley itself needs no scene.
    reach(COOLDOWN);
    assert(w.shots==1 && w.calls[U_SCENE]==1 && w.calls[U_ABORT]==1 && w.calls[U_CLEAR]==1);
    setup(); prefs.scene7=1; w.stuck=true;
    step(CMD_CALL,0); reach(APPROACH); step(0,0); step(0,1100);
    assert(u.scene7 && !w.calls[U_MOVE]); // START is deferred: 1.2 s grace, above the 1.0 s run grace
    step(0,200);
    assert(!u.scene7 && w.calls[U_MOVE] && u.phase==APPROACH);
    step(CMD_ABORT,0);
    puts("PASS 3s relocated Scene 7 handoff to a volley, failed relocation"); groups++;
}

static void add_ped(int i, float x, int fight, int cop) {
    w.near_peds[w.ped_count++]=guid(PED+i);
    w.e[PED+i].pos=(Vec){x,0,1,0};
    w.e[PED+i].fight=fight;
    w.e[PED+i].cop=cop;
}

static void onfoot(void) {
    setup();
    w.wanted=2;
    add_car(0,35,ME);                 // vehicle (score 6: EXPLODE_VEHICLE)
    add_ped(10,15,ME,0);              // combating hostile on foot (rank 2: APPLY_DAMAGE_TO_PED)
    add_ped(11,22,0,1);               // pursuing on-foot cop (rank 1: APPLY_DAMAGE_TO_PED)
    add_ped(12,3.5f,ME,0);            // too close (< 4m): excluded
    add_ped(13,20,0,0);               // peaceful civilian: excluded
    add_ped(14,25,ME,0); w.e[PED+14].mission=true;  // active fighting mission ped (Stash House/ambush): targeted
    add_ped(17,26,0,1); w.e[PED+17].mission=true;   // non-fighting mission cop: still excluded
    add_ped(18,27,0,0); w.e[PED+18].mission=true;   // neutral mission NPC: still excluded
    add_ped(15,28,ME,0); w.e[PED+15].ride=CAR+5;    // ped inside vehicle: excluded from ped path
    add_ped(16,90,ME,0);              // outside 80m: excluded
    w.near_peds[w.ped_count++]=guid(ME);
    w.near_peds[w.ped_count++]=guid(OTHER);

    step(CMD_SCAN,0);
    assert(u.threats==4);
    step(CMD_CALL,0); reach(COOLDOWN);
    // All four in one volley: the car and three peds (including active fighting mission ped).
    // Peds get the story's disintegration, no explosion event (blasts are on vehicles only).
    assert(w.shots==1 && w.ped_shots==3 && u.hits==4 && u.volleys==1 && w.blasts==1 && clean());
    assert(w.fx_starts==4+3);   // impact flash per target + disintegration per ped
    assert(w.shot_batch[0]==w.ped_batch[0] && w.ped_batch[0]==w.ped_batch[1] && w.ped_batch[1]==w.ped_batch[2]);
    assert(w.strikes[0].lo==CAR && w.ped_strikes[0].lo==PED+10 && w.ped_strikes[1].lo==PED+14 && w.ped_strikes[2].lo==PED+11);
    assert(w.e[PED+10].dead && w.e[PED+11].dead && w.e[PED+14].dead &&
           !w.e[PED+12].dead && !w.e[PED+13].dead && !w.e[PED+17].dead && !w.e[PED+18].dead);

    // Dry-run mode: no APPLY_DAMAGE_TO_PED
    setup(); prefs.live=0;
    add_ped(10,12,ME,0);
    step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.shots && !w.ped_shots && u.hits==4 && !w.e[PED+10].dead && !w.blasts);
    puts("PASS on-foot targets in the vehicle volley (lethal, no splash; 4m/80m bounds, exclusions, dry run)"); groups++;
}

static void autocall(void) {
    // Opening the app with auto call on (CMD_AUTO) calls from IDLE like the button.
    setup(); step(CMD_AUTO|CMD_SCAN,0);
    assert(u.phase==REQUEST && u.view.active && w.calls[U_REQUEST]==1);
    reach(COOLDOWN);
    // In a cooldown or a sortie it is ignored without a message: nothing is requested.
    char phase[sizeof u.view.phase];
    strcpy(phase,u.view.phase);
    step(CMD_AUTO,10); assert(u.phase==COOLDOWN && w.calls[U_REQUEST]==1 && !strcmp(u.view.phase,phase));
    step(0,15000); assert(u.phase==IDLE);
    step(CMD_AUTO,0); assert(u.phase==REQUEST && w.calls[U_REQUEST]==2);
    step(CMD_AUTO,10); assert(w.calls[U_REQUEST]==2 && u.view.active);
    step(CMD_ABORT,0);
    // Indoors it is refused like a button call, the reason on screen.
    setup(); w.interior=1; step(CMD_AUTO,0);
    assert(u.phase==IDLE && !w.calls[U_REQUEST] && u.env==UFO_ENV_INDOORS && strstr(u.view.phase,"室内"));
    puts("PASS auto call on opening: IDLE only, ignored in cooldown and sorties, refused indoors"); groups++;
}

static void phone(void) {
    // The accepted call closes the held phone: the story controller's latch, then the game's
    // own put-away (the fake: 200 ms later, state 4 -> 1 and the latch cleared).
    // The walk runs on the pinned thread (OP_CHASE: context, imports, Global_5540, controller,
    // objects); phone_game_read sees the context as zeros (PID 178 "reason=ctx").
    // The pin's own root check is one more chase first.
    setup(); phone_mem(); step(CMD_CALL,0);
    assert(u.phase==REQUEST && w.latches==1 && w.mem[PH_PC+0xB8]==1 && u.phone_latched && w.chases==6);
    assert(u.n.ph_pc==PHM+PH_PC && u.n.ph_gblk==PHM+PH_GBLK);
    for (int i=0;i<10;i++) step(0,100);
    assert(w.mem[PH_SM+0x28]==1 && !w.mem[PH_PC+0xB8] && !u.phone_latched && !w.unlatches);
    assert(w.chases>6 && (w.chases-6)%2==0);   // each check: the context and the cached objects
    step(CMD_ABORT,0);
    // PID 178 04:52:59: IS_PHONE_ACTIVE reads 0 while the app holds the phone open, every
    // controller field closable. The controller alone decides: it closes.
    setup(); phone_mem(); w.phone_open=false; step(CMD_CALL,0);
    assert(w.latches==1 && u.phone_latched);
    for (int i=0;i<5;i++) step(0,100);
    assert(w.mem[PH_SM+0x28]==1 && !u.phone_latched);
    step(CMD_ABORT,0);
    // Every guard: a wrong thread, root or type, a phone not open, locked, closing, suspended,
    // with its open request pending, in its alternate mode, not enabled, not wanted, or the
    // services global out of reach: nothing is written.
    for (int i=0;i<16;i++) {
        setup(); phone_mem();
        switch (i) {
        case 0: mput(PH_OWNER+0x350,SID+1,4); break;
        case 1: mput(PH_ROOT+0x10,0x0E8E47D1,4); break;
        case 2: mput(PH_TAB+24+8,0x48391B87,4); break;
        case 3: mput(PH_PCD+0x10,0xA9F90F25011700E3,8); break;
        case 4: mput(PH_EBD+0x70,0x78,2); break;
        case 5: mput(PH_SMD+0x10,0,8); break;
        case 6: w.mem[PH_SM+0x28]=1; break;
        case 7: w.mem[PH_PC+0x10]=1; break;
        case 8: w.mem[PH_PC+0x52]=1; break;
        case 9: w.mem[PH_EB+0x3E]=1; break;
        case 10: w.mem[PH_EB+0x41]=0; break;
        case 11: w.mem[PH_EB+0x3D]=1; break;   // open request pending
        case 12: mput(PH_ROOT+0x118,0x5000,4); break;   // Global_5540 outside the block
        case 13: mput(PH_GBLK+PH_BASE+0x5540,UINT64_C(0x7f0000001000),8); break;   // unmapped services
        case 14: w.mem[PH_EB+0x3F]=1; break;   // alternate mode
        case 15: mput(PH_PC+0x0C,0,4); break;  // not enabled
        }
        step(CMD_CALL,0);
        assert(u.phase==REQUEST && !w.latches && !u.phone_latched);
        step(CMD_ABORT,0);
    }
    // Not consumed within 2 s: cleared again, never left armed for the next open.
    setup(); phone_mem(); w.phone_stuck=true; step(CMD_CALL,0); assert(w.latches==1);
    for (int i=0;i<30;i++) step(0,100);
    assert(!w.mem[PH_PC+0xB8] && !u.phone_latched && w.unlatches==1);
    step(CMD_ABORT,0);
    // An abort before the game took it clears it too.
    setup(); phone_mem(); w.phone_stuck=true; step(CMD_CALL,0); step(CMD_ABORT,0);
    assert(!w.mem[PH_PC+0xB8] && w.unlatches==1);
    puts("PASS phone put-away on the script thread: story controller close latch, closes with IS_PHONE_ACTIVE 0, 16 guards, cached walk, unconsumed latch cleared"); groups++;
}

static void clear_mode(void) {
    // 清完再走 (rounds 0, the default): 30 cars and 15 hostiles on foot, more than the
    // iteration-3 cap of 8 volleys x 5 and its 40-entry struck list. Volleys until nothing
    // qualifies, the radius watched UFO_CLEAR_AFTER s after the last strike, then home.
    setup(); prefs.rounds=0; w.wanted=2;
    for (int i=0;i<30;i++) add_car(i,15+2.0f*i,ME);
    for (int i=30;i<45;i++) add_ped(i,8+2.0f*(i-30),ME,0);
    step(CMD_CALL,0);
    double last=0;
    for (int i=0;i<3000 && u.phase!=COOLDOWN;i++) {
        int before=w.shots+w.ped_shots;
        step(0,100);
        if (w.shots+w.ped_shots>before) last=ufo_now();
    }
    assert(u.phase==COOLDOWN && w.shots==30 && w.ped_shots==15 && u.hits==45 && u.volleys>=3 && clean());
    for (int i=0;i<w.shots;i++) for (int j=0;j<i;j++) assert(!same(w.strikes[i],w.strikes[j]));
    for (int i=0;i<w.ped_shots;i++) for (int j=0;j<i;j++) assert(!same(w.ped_strikes[i],w.ped_strikes[j]));
    // Rescans 0.6 s apart while clear, then the 1.6 s departure.
    double left=ufo_now()-last;
    assert(left>=UFO_CLEAR_AFTER+1.6 && left<=UFO_CLEAR_AFTER+0.6+1.6+0.3);
    // The ceiling: threats left after UFO_CLEAR_CEILING s of sortie, the saucer goes home.
    setup(); prefs.rounds=0;
    for (int i=0;i<30;i++) add_car(i,15+2.0f*i,ME);
    step(CMD_CALL,0);
    for (int i=0;i<400 && !w.shots;i++) step(0,100);
    assert(w.shots==UFO_VOLLEY && u.phase==SEEK);
    step(0,(unsigned)(UFO_CLEAR_CEILING*1000));
    for (int i=0;i<5 && u.phase==SEEK;i++) step(0,100);
    assert(u.phase==DEPART && strstr(u.view.phase,"5 分钟"));
    reach(COOLDOWN);
    assert(w.shots<30 && w.calls[U_DELETE]==1);
    puts("PASS 清完再走: 45 targets in waves of 16, none twice, home 10 s after the last strike, 300 s ceiling"); groups++;
}

static void orphans(void) {
    // PID 178: the sortie ended with the ship owned by another script (sid 25 after a repin)
    // and the delete did nothing: it stayed in the sky. The pinned script takes it over
    // (SET_ENTITY_AS_MISSION_ENTITY p2) and deletes it in the same batch.
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(CHARGE);
    w.ship_owner=25;
    step(CMD_ABORT,0);
    assert(!u.view.active && !w.shots && w.grabs==1 && !w.unpinned_grabs && w.e[UFO].gone);
    assert(w.calls[U_DELETE]==1 && !present(u.stranded) && !w.unpinned_delete);
    // A STOP timing out mid-volley (PID 178 03:57:48) no longer ends the sortie: it holds,
    // the owner answers again, the volley fires and the ship is deleted at the end.
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(CHARGE);
    w.timeout=U_STOP;
    reach(COOLDOWN);
    assert(w.shots==1 && w.calls[U_DELETE]==1 && w.e[UFO].gone && !present(u.stranded) && clean());
    // The take-over refused: the ship is stranded; the reaper takes it over and deletes it
    // 2 s later, once that works.
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(CHARGE);
    w.ship_owner=25; w.grab_refused=true;
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && present(u.stranded) && !w.e[UFO].gone && w.grabs==1);
    w.grab_refused=false;
    step(0,1000); assert(present(u.stranded) && w.grabs==1);
    step(0,1100); assert(!present(u.stranded) && w.e[UFO].gone && w.grabs==2 && w.calls[U_DELETE]==2);
    step(0,5000); assert(w.grabs==2);
    puts("PASS lost owner: ship taken over and deleted by a responsive script, stranded ship reaped"); groups++;
}

// Calls until the next volley is locked, at most 2 s.
static void until_locked(void) {
    for (int i=0;i<20 && !u.locked;i++) step(0,100);
    assert(u.locked>0);
}

static void alien(void) {
    // 反重力悬空处决 (lift): every vehicle target hoisted at the lock (both gravity switches
    // off, up and away from the player, a spin), peds pulled up gently, struck in mid-air in
    // one batch with gravity back on in it; no sky bolt, no beam, no vortex in this style.
    setup(); w.wanted=2;
    add_car(0,20,ME); add_car(1,35,ME); add_car(2,-30,ME); add_ped(10,15,ME,0);
    step(CMD_CALL,0); reach(SEEK); force_style(LIFT); reach(CHARGE);
    until_locked();
    assert(u.style==LIFT && floating()==3 && w.calls[U_SPIN]==3 && !w.vl_creates && !w.portals && !w.bolts);
    reach(COOLDOWN);
    assert(w.shots==3 && w.ped_shots==1 && w.midair==3 && w.ped_lifts>0 && !w.bolts && w.shakes==2);
    assert(w.shot_batch[0]==w.ped_batch[0] && !w.loop_n && w.fx_breach==1 && w.fx_sparks==3 && clean());
    // 天雷光束 (bolt): nothing lifted, a sky bolt on a vehicle target every charge tick and at
    // the strike, all >= 12 m from the player and partner (U_BOLT asserts).
    setup(); add_car(0,20,ME); add_car(1,35,ME);
    step(CMD_CALL,0); reach(SEEK); force_style(BOLT); reach(COOLDOWN);
    assert(w.shots==2 && !w.calls[U_GRAVITY] && !w.calls[U_VEH_GRAVITY] && !w.calls[U_VELOCITY]);
    assert(w.bolts>=3 && w.shakes==2 && !w.midair && w.vl_creates==3 && w.portals==1 && clean());
    // 三体清场 (purge): both, beamed.
    setup(); w.wanted=2; add_car(0,20,ME); add_car(1,35,ME); add_ped(10,15,ME,0);
    step(CMD_CALL,0); reach(SEEK); force_style(PURGE); reach(COOLDOWN);
    assert(w.shots==2 && w.ped_shots==1 && w.midair==2 && w.ped_lifts>0 && w.bolts>=3 && w.vl_creates==4 && clean());
    // Ten targets: eight spots on eight different targets, each from its own lamp (vl_shown_check),
    // the primary's core; the last two struck unbeamed.
    setup(); prefs.effect=1; for (int i=0;i<10;i++) add_car(i,20+6.0f*i,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    assert(w.vl_shown==9 && w.vl_spot_max==8 && w.vl_cap_max==1);
    reach(COOLDOWN); assert(w.shots==10 && clean());
    // Without the lamp positions every beam leaves the belly; the vortex sits under the hull.
    setup(); prefs.effect=1; w.no_lamps=true; add_car(0,30,ME); add_car(1,40,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.shots==2 && w.vl_creates==3 && w.portals==1 && clean());
    // A drill (live off) beams every target, but neither lifts nor bolts nor shakes nor flashes.
    setup(); prefs.live=0; prefs.effect=3; add_car(0,20,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.shots && u.hits==4 && w.vl_creates==8 && w.portals==4 && !w.fx_starts && !w.calls[U_GRAVITY]);
    assert(!w.bolts && !w.shakes && clean());
    // Gravity comes back, the beams go and the loops stop whatever ends a lifted, beamed volley
    // (双满贯): a recheck that drops every target (gone), a recall, the owner lost (each restore
    // retried once unpinned), a paused game (the reaper, once it answers again).
    for (int i=0;i<4;i++) {
        setup(); add_car(0,20,ME); add_car(1,35,ME);
        step(CMD_CALL,0); reach(SEEK); force_style(PURGE); reach(CHARGE);
        until_locked();
        assert(floating()==2 && w.vl_shown==3 && loops_live()==1);
        if (i==0) {
            w.e[CAR].gone=w.e[CAR+1].gone=true;
            for (int j=0;j<10 && floating();j++) step(0,100);
            assert(u.view.active && u.misses==1);
        }
        if (i==1) step(CMD_ABORT,0);
        if (i==2) {
            // Released unpinned; the release's flush needs a script: the beams' source lights stay
            // lit until the reaper runs it on the next responsive one.
            w.owner_down=true; step(CMD_ABORT,0);
            assert(vl_ghosts()==3 && u.vl_flush_due && !vl_live());
            w.owner_down=false;
            for (int j=0;j<60 && (u.vl_flush_due || present(u.stranded));j++) step(0,100);
            assert(!u.vl_flush_due && !vl_ghosts());
        }
        if (i==3) {
            w.paused=true; step(CMD_ABORT,0);
            assert(!u.view.active && floating()==2 && u.floating_n==2 && u.vl_n==3 && vl_live()==3 && present(u.stranded));
            for (int j=0;j<50;j++) step(0,100);
            assert(floating()==2 && vl_live()==3);   // still paused: nothing restored, nothing lost
            w.paused=false;
            for (int j=0;j<120 && (floating() || present(u.stranded) || vl_live());j++) step(0,100);
            assert(!present(u.stranded) && w.e[UFO].gone);
        }
        assert(clean() && !w.shots);
        if (i==0) step(CMD_ABORT,0);
    }
    puts("PASS alien styles: lift (mid-air, gravity restored, unbeamed), bolt (>= 12 m), purge, 8 beams from 8 lamps on 8 targets, belly fallback, drill, restore on cancel/recall/lost owner/pause"); groups++;
}

static void paused(void) {
    // PID 178 04:54:10: a pause times out every call; the sortie ended "owner=lost" and left
    // its ship to the reaper. It holds now, checking its own script every 2 s (10 s after 3
    // misses), and on the first answer goes on with its timers shifted by the pause.
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(SEEK);
    w.paused=true;
    for (int i=0;i<60;i++) step(0,100);
    assert(u.view.active && u.held>0 && !w.shots && strstr(u.view.phase,"待命"));
    int calls=w.paused_calls;
    for (int i=0;i<200;i++) step(0,100);   // 20 s of steps (and 1 s per unanswered call)
    assert(u.view.active && u.hold_tries>=3 && w.paused_calls-calls<=8);
    w.paused=false;
    reach(COOLDOWN);
    assert(w.shots==1 && u.volleys==1 && w.calls[U_DELETE]==1 && w.e[UFO].gone && !present(u.stranded) && clean());
    // A pause while lifted vehicles float: they wait in the air, then the volley fires.
    setup(); add_car(0,20,ME); add_car(1,35,ME);
    step(CMD_CALL,0); reach(SEEK); force_style(LIFT); reach(CHARGE);
    until_locked();
    w.paused=true;
    for (int i=0;i<40;i++) step(0,100);
    assert(u.view.active && u.held>0 && floating()==2 && !w.shots);
    w.paused=false;
    reach(COOLDOWN);
    assert(w.shots==2 && w.midair==2 && clean());
    // The owner gone while another script (25) answers: the sortie ends after 3 rounds (holds).
    setup(); w.answer_sid=w.slow_sid=25; add_car(0,40,ME); step(CMD_CALL,0); reach(SEEK);
    w.owner_down=true;
    for (int i=0;i<60 && u.view.active;i++) step(0,100);
    assert(!u.view.active && !w.shots && w.e[UFO].gone && w.unpinned_delete==1);
    // Idle with a stranded ship while paused: after 3 unanswered checks the reaper and the
    // radar check every 10 s, not every 2-2.5 s; the first answer reaps at once.
    setup(); add_car(0,40,ME); step(CMD_CALL,0); reach(CHARGE);
    w.ship_owner=25; w.grab_refused=true; step(CMD_ABORT,0);
    assert(present(u.stranded));
    w.grab_refused=false; w.paused=true;
    for (int i=0;i<100;i++) step(0,100);
    calls=w.paused_calls;
    for (int i=0;i<300;i++) step(0,100);   // 30 s of steps
    assert(present(u.stranded) && u.reap_fails>=3 && u.stalls>=3 && w.paused_calls-calls<=12);
    w.paused=false;
    for (int i=0;i<110 && present(u.stranded);i++) step(0,100);
    assert(!present(u.stranded) && w.e[UFO].gone && !u.stalls && !u.reap_fails);
    puts("PASS pause: sortie held and resumed (timers shifted), lifted volley waits, owner gone ends it, 10 s backoff, reaped on the first answer"); groups++;
}

// build.sh --test: run with a no_scene16 file in the working directory. Scene 16 is gone:
// strikes never create a scene and the volley fires after its 0.45 s charge.
static void no_scene16(void) {
    setup(); add_car(0,25,ME); add_car(1,35,ME); step(CMD_CALL,0); reach(CHARGE);
    assert(u.volley_n==2);
    step(0,200); assert(!w.shots);
    reach(COOLDOWN);
    assert(w.shots==2 && w.shot_batch[0]==w.shot_batch[1] && !w.calls[U_SCENE] && !w.calls[U_BOOL] && !w.calls[U_SECTION]);
    puts("PASS no Scene 16: two targets in one volley after a 0.25 s charge");
}

static void wait_active(const struct desktop_screen *screen, int want) {
    struct timespec pause={0,10000000};
    for (int i=0;i<200 && screen->ints[INT_ACTIVE]!=want;i++) { nanosleep(&pause,NULL); desktop_advance(10); }
    assert(screen->ints[INT_ACTIVE]==want);
}

static void ui(void) {
    setup(); threaded=true;
    desktop_start();
    const struct desktop_screen *screen=desktop_screen();
    assert(screen->ints[INT_PROGRESS_MAX]==100 && !strcmp(screen->texts[TXT_MODE],"实弹打击"));
    assert(!strcmp(screen->texts[TXT_AUTOCALL],"关闭") && !strcmp(screen->texts[TXT_ROUNDS],"清完再走"));
    // Opening the app shows page 0, the call button focused, and calls nothing (auto call is
    // off by default, PID 178 "我选一下再叫"): one Cross (UFO_CALL) calls.
    struct timespec pause={0,10000000};
    desktop_phone(1,1,1); desktop_advance(1);
    assert(screen->page==0);
    for (int i=0;i<30;i++) { nanosleep(&pause,NULL); desktop_advance(10); }
    assert(!screen->ints[INT_ACTIVE] && !w.calls[U_REQUEST]);
    desktop_event(EV_UFO_CALL); wait_active(screen,1);
    assert(w.calls[U_REQUEST]==1);
    desktop_event(EV_UFO_ABORT); wait_active(screen,0);
    desktop_event(EV_UFO_SETTINGS); desktop_advance(1); assert(screen->page==PAGE_SETTINGS);
    desktop_event(EV_UFO_MODE); desktop_event(EV_UFO_TOAST); desktop_event(EV_UFO_AUTO);
    const char *reverse[]={"60 米","100 米","80 米"};
    const int rev_r[]={0,2,1};
    assert(!strcmp(screen->texts[TXT_RADIUS],"80 米") && screen->ints[INT_RANGE_PACK]==1*3+0);
    for (int i=0;i<3;i++) {
        desktop_event(PHONE_EV_LEFT|EV_UFO_RADIUS);
        assert(!strcmp(screen->texts[TXT_RADIUS],reverse[i]) && screen->ints[INT_RANGE_PACK]==rev_r[i]*3+0);
    }
    desktop_event(EV_UFO_RADIUS);
    // 齐射波次: 清完再走 -> 4 波 -> 8 波 -> 清完再走, Left back.
    const char *cycle[]={"4 波","8 波","清完再走"}, *back[]={"8 波","4 波"};
    const int cyc_w[]={1,2,0}, back_w[]={2,1};
    for (int i=0;i<3;i++) { desktop_event(EV_UFO_ROUNDS); assert(!strcmp(screen->texts[TXT_ROUNDS],cycle[i]) && screen->ints[INT_RANGE_PACK]==2*3+cyc_w[i]); }
    for (int i=0;i<2;i++) { desktop_event(PHONE_EV_LEFT|EV_UFO_ROUNDS); assert(!strcmp(screen->texts[TXT_ROUNDS],back[i]) && screen->ints[INT_RANGE_PACK]==2*3+back_w[i]); }
    // 特效模式 (INT_EFFECT, layout.py shows its label): 随机 -> 激光天雷 -> 反重力 -> 双满贯 ->
    // 剧情光束 -> 随机, Left back.
    assert(!screen->ints[INT_EFFECT]);
    for (int i=1;i<=5;i++) { desktop_event(EV_UFO_EFFECT); assert(screen->ints[INT_EFFECT]==i%5); }
    desktop_event(PHONE_EV_LEFT|EV_UFO_EFFECT); assert(screen->ints[INT_EFFECT]==4);
    desktop_event(PHONE_EV_LEFT|EV_UFO_EFFECT); assert(screen->ints[INT_EFFECT]==3);
    assert(!strcmp(screen->texts[TXT_MODE],"声光演习") && !strcmp(screen->texts[TXT_RADIUS],"100 米"));
    assert(!strcmp(screen->texts[TXT_TOAST],"关闭") && !strcmp(screen->texts[TXT_AUTOCALL],"开启"));
    // Reopened from Settings with auto call turned on: page 0 and a call at once.
    desktop_phone(1,0,0); desktop_phone(1,1,1); desktop_advance(1);
    assert(screen->page==0);
    wait_active(screen,1);
    desktop_phone(1,0,0);
    for (int i=0;i<30;i++) nanosleep(&pause,NULL);
    desktop_stop();
    threaded=false;
    assert(w.calls[U_REQUEST]==2 && w.calls[U_DELETE]==w.calls[U_CREATE]);
    puts("PASS SDK desktop worker, generated UI, no call on open by default, page 0, rounds and effect cycles, auto call on reopen, shutdown"); groups++;
}

// 特效模式 (effect_mode): 0 随机, 1-3 one style each, 4 剧情光束 (Scene 16 on the primary vehicle).
static void effects(void) {
    assert(!ufo_prefs((UfoPrefs){1,80,0,0,0,0,7}).effect && !ufo_prefs((UfoPrefs){1,80,0,0,0,0,-1}).effect);
    assert(ufo_prefs((UfoPrefs){1,80,0,0,0,0,4}).effect==4);
    // 1 激光天雷, 2 反重力, 3 双满贯: the wave in that style, whatever the random pick would be.
    // Laser sounds only with lasers out: 激光天雷 the charge at the lock and the impact, 双满贯
    // the impact only, 反重力 neither (never beamed); without a light manager no beam and none
    // at all (the hum stays), the vortex and the flashes all the same.
    for (int e=1;e<=3;e++) for (int beams=1;beams>=0;beams--) {
        setup(); prefs.effect=e; w.wanted=2;
        if (!beams) w.vl_h=0;
        add_car(0,20,ME); add_car(1,35,ME); add_ped(10,15,ME,0);
        step(CMD_CALL,0); reach(COOLDOWN);
        assert(u.style==e-1 && w.shots==2 && w.ped_shots==1 && !w.s16_scenes && clean());
        assert((w.bolts>0)==(e!=LIFT+1) && (w.midair==2)==(e!=BOLT+1) && (w.ped_lifts>0)==(e!=BOLT+1));
        assert(w.vl_creates==(beams && e!=LIFT+1 ? 4 : 0));
        assert((w.portals==1)==(e!=LIFT+1) && w.portals<=1 && w.fx_breach==1);
        assert(w.sound_n[0]==1 && w.sound_n[1]==(beams && e==BOLT+1) && w.sound_n[2]==(beams && e!=LIFT+1));
        assert(w.calls[U_SOUND]==(beams ? sortie_sounds(e-1) : 1));
    }
    // Changed during a sortie: the next volley takes it (20 targets: 16, then 4).
    setup(); prefs.effect=1; prefs.rounds=0;
    for (int i=0;i<20;i++) add_car(i,15+2.5f*i,ME);
    step(CMD_CALL,0);
    for (int i=0;i<300 && !w.shots;i++) step(0,100);
    assert(w.shots==16 && u.style==BOLT && w.bolts>0 && !w.midair);
    prefs.effect=2; reach(COOLDOWN);
    assert(w.shots==20 && u.style==LIFT && w.midair==4 && clean());
    // 4 剧情光束: Scene 16 on the primary vehicle (the best ground target): origin at it (raised
    // to 30 m under the clearance floor, U_BIND asserts), ship and vehicle bound, loaded, started,
    // s_target = vehicle, b_fire once; a managed-light spot on every target, the scene's vehicle
    // too, and the primary's core (4 rows), the vortex; the vehicle struck once its beam section
    // ended, the scene closed after the strike. The charge sound at the lock (beams out), the
    // impact at the strike.
    setup(); prefs.effect=4; w.wanted=2;
    add_car(0,30,ME); add_car(1,45,ME); add_ped(10,15,ME,0);
    step(CMD_CALL,0); reach(COOLDOWN);
    assert(u.style==3 && w.s16_scenes==1 && w.s16_car==CAR && w.s16_binds==2 && w.s16_strings==1 && w.s16_bools==1);
    assert(w.s16_vseen && w.s16_aborts==1 && w.s16_clears==1 && !u.scene16 && !w.s16_open);
    assert(w.shots==2 && w.ped_shots==1 && w.vl_creates==4 && w.portals==1 && !w.bolts && !w.calls[U_GRAVITY] && clean());
    assert(w.s16_origin.z>w.e[CAR].pos.z+10.0f && w.sound_n[1]==1 && w.sound_n[2]==1);
    // Without a light manager the story laser alone: the charge sound at b_fire, the impact.
    setup(); prefs.effect=4; w.vl_h=0; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.s16_bools==1 && w.shots==1 && !w.vl_creates && w.sound_n[1]==1 && w.sound_n[2]==1);
    // A re-prepare (rc 2) after s_target: b_fire only once loaded and running again (U_BOOL asserts).
    setup(); prefs.effect=4; w.s16_rc=2; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.s16_strings==1 && w.s16_bools==1 && w.s16_vseen && w.shots==1 && w.s16_aborts==1 && w.vl_creates==2);
    // Never loaded: closed after 2.5 s, the volley strikes without it.
    setup(); prefs.effect=4; w.s16_never_ready=true; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.s16_scenes==1 && !w.s16_started && !w.s16_bools && w.s16_aborts==1 && w.shots==1);
    // No vehicle beam section: the strike 2.5 s after b_fire (U_EXPLODE asserts).
    setup(); prefs.effect=4; w.s16_no_section=true; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.s16_bools==1 && !w.s16_vseen && w.shots==1 && w.s16_aborts==1);
    // A recall, the target moving into the 12 m bubble, the owner lost: closed every time.
    for (int i=0;i<3;i++) {
        setup(); prefs.effect=4; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
        for (int j=0;j<20 && !w.s16_fired;j++) step(0,100);
        assert(w.s16_fired && u.scene16);
        if (i==0) step(CMD_ABORT,0);
        if (i==1) {
            w.e[CAR].pos.x=5;
            for (int j=0;j<30 && u.scene16;j++) step(0,100);
            assert(u.view.active && u.misses==1);
        }
        if (i==2) { w.owner_down=true; step(CMD_ABORT,0); assert(w.unpinned_abort==1); }
        assert(!u.scene16 && !w.s16_open && w.s16_aborts==1 && !w.shots);
        if (i==1) step(CMD_ABORT,0);
    }
    // A drill plays no scene; a wave of peds gets the managed-light beams, the primary's breach
    // (x0.75 on a ped), sparks and the disintegration.
    setup(); prefs.effect=4; prefs.live=0; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.s16_scenes && !w.shots && w.vl_creates>=2);
    setup(); prefs.effect=4; w.wanted=2; add_ped(10,15,ME,0); add_ped(11,25,ME,0); step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.s16_scenes && w.ped_shots==2 && w.vl_creates==3 && w.fx_starts==4 && w.fx_breach==1 && w.fx_dis==2 && clean());
    puts("PASS effect modes: 3 forced styles, laser sounds per style with and without beams, changed mid-sortie, Scene 16 (raised origin, roles, load, start, re-prepare, b_fire, sections, managed-light overlay, fallbacks, closed on strike/recall/cancel/lost owner), drill and peds without it"); groups++;
}

// The end of what the PS5 SDK's kernel_proc_copyin fallback writes for len bytes at addr
// (crt1.o: each piece min(rest of the 4 KiB page, len), the whole length, not what is left).
static uint64_t sdk_fallback_end(uint64_t addr, uint64_t len) {
    uint64_t done=0, end=addr;
    while (done<len) {
        uint64_t at=addr+done, piece=0x1000-(at&0xfff);
        if (piece>len) piece=len;
        end=at+piece;
        done+=piece;
    }
    return end;
}

// Runs fn with stderr (phone_log on the desktop) in a file, kept for logged().
static char logtext[1<<20];
static void capture(void (*fn)(void)) {
    fflush(stderr);
    int saved=dup(2);
    FILE *f=fopen("ufo_stderr.txt","w+");
    assert(saved>=0 && f);
    dup2(fileno(f),2);
    fn();
    fflush(stderr);
    dup2(saved,2);
    close(saved);
    rewind(f);
    size_t n=fread(logtext,1,sizeof logtext-1,f);
    logtext[n]=0;
    fclose(f);
    fputs(logtext,stderr);
}
static bool logged(const char *needle) { return strstr(logtext,needle)!=NULL; }
static void one_sortie(void) { step(CMD_CALL,0); reach(COOLDOWN); }
static void sortie_rest(void) { reach(COOLDOWN); }

// PID 178 iteration 6: payload=0 on all 11 sorties: the SDK's fallback copy writes a copy that
// crosses a page `len` bytes past each later page start. Every copy stays in one page (one_page
// asserts each): the 48-record batches, the light manager's rows (here they straddle pages,
// VLROW0) and each row's source light S, read and patched.
static void pages(void) {
    assert(sdk_fallback_end(BATCH,48*S_BATCH_REC)>BATCH+48*S_BATCH_REC);   // the overrun one_page rules out
    assert((vl_rows_va(0)>>12)!=((vl_rows_va(0)+2*VL_ROW-1)>>12));        // row 1 straddles a page
    // 20 targets: full 48-record batches (scan passes, the lock check, the recheck) around a lock
    // of 16 targets: 8 spots and a core, each made volumetric (5 writes into its S) before the strike.
    setup(); prefs.effect=1; prefs.rounds=0;
    for (int i=0;i<20;i++) add_car(i,15+2.5f*i,ME);
    step(CMD_CALL,0);
    for (int i=0;i<300 && !w.shots;i++) step(0,100);
    assert(w.max_batch>=46 && w.shots==16 && w.vl_creates==9 && w.vl_svol==9 && w.vl_pokes==9*5);
    reach(COOLDOWN);
    assert(w.shots==20 && w.vl_creates==9+5 && clean());
    puts("PASS pages: SDK fallback overrun modelled, page-bounded copies of 48-record batches, light rows straddling pages and source lights"); groups++;
}

// The beam geometry (ufo_beam.h), pure.
static void beam_math(void) {
    // The frame: d unit along a -> b, t unit and orthogonal to it, Z x d (horizontal) unless
    // |d.z| >= 0.98, then X x d; the effect rotation turns local +Z onto d.
    const Vec dirs[]={{1,0,0,0},{0,1,-1,0},{3,-4,-20,0},{0.01f,0,-1,0},{0,0,1,0},{0,0,-1,0},{-2,5,0.3f,0},{0.1f,0.1f,-1,0}};
    for (unsigned i=0;i<sizeof dirs/sizeof dirs[0];i++) {
        Vec a={10,-20,40,0}, b=vadd(a,dirs[i],7), d, t;
        float dist;
        assert(beam_frame(a,b,&d,&t,&dist));
        assert(fabsf(beam_len(d)-1)<1e-5f && fabsf(beam_len(t)-1)<1e-5f && fabsf(vdot(d,t))<1e-5f);
        assert(fabsf(dist-7*beam_len(dirs[i]))<1e-3f);
        if (fabsf(d.z)<0.98f) assert(!t.z); else assert(!t.x);
        Vec r=beam_rot(d), z={sinf(r.x)*sinf(r.z),-sinf(r.x)*cosf(r.z),cosf(r.x),0};
        assert(dist2(z,d)<1e-10f && !r.y);
    }
    Vec o={0,0,0,0}, d, t;
    float dist;
    assert(!beam_frame(o,(Vec){0.5f,0,0,0},&d,&t,&dist) && !beam_frame(o,(Vec){NAN,0,0,0},&d,&t,&dist));
    assert(!beam_frame(o,(Vec){3000,0,0,0},&d,&t,&dist));
    // A beam starts BEAM_OUT out of its lamp: a = o + 0.15 d, dist = |b - a|; the core on it is
    // centred (the midpoint) and as long as it.
    UfoBeam bm;
    Vec b={0,0,-30,0};
    assert(beam_make(o,b,3,7,&bm) && bm.lamp==3 && bm.target==7);
    assert(fabsf(bm.a.z+0.15f)<1e-6f && fabsf(bm.dist-29.85f)<1e-4f && dist2(bm.b,b)==0);
    Vec mid={(bm.a.x+bm.b.x)/2,(bm.a.y+bm.b.y)/2,(bm.a.z+bm.b.z)/2,0};
    assert(dist2(vadd(mid,bm.d,-bm.dist/2),bm.a)<1e-8f && dist2(vadd(mid,bm.d,bm.dist/2),bm.b)<1e-8f);
    // The plan: the nearest lamp not yet taken, in priority order; the volley index kept.
    Vec lamps[8];
    for (int j=0;j<8;j++) lamps[j]=(Vec){(float)(j-4)*2,0,40,0};   // a row of lamps, x -8..6
    Vec aims[3]={{6.5f,10,0,0},{-8.5f,10,0,0},{0.2f,10,0,0}};
    UfoBeam plan[BEAM_MAX];
    int targets[3]={4,9,2};
    assert(beam_plan(lamps,0xff,o,aims,targets,3,plan)==3);
    assert(plan[0].lamp==7 && plan[1].lamp==0 && plan[2].lamp==4 && plan[0].target==4 && plan[2].target==2);
    // Lamps missing (bit j of lamp_ok) are skipped; none left: the belly.
    Vec belly={0,0,38,0};
    assert(beam_plan(lamps,0x81,belly,aims,NULL,3,plan)==3);
    assert(plan[0].lamp==7 && plan[1].lamp==0 && plan[2].lamp==-1 && plan[2].target==2 && fabsf(plan[2].a.z-38.0f)<0.2f);
    assert(beam_plan(lamps,0,belly,aims,NULL,3,plan)==3 && plan[0].lamp==-1 && plan[1].lamp==-1);
    // Greedy crosses two beams (the first target takes the nearer lamp, the second the far one
    // past it): swapped, shorter, uncrossed.
    Vec two[8]={{0,0,40,0},{10,0,40,0}}, cross[2]={{4,10,0,0},{-2,10,0,0}};
    assert(beam_plan(two,0x3,o,cross,NULL,2,plan)==2 && plan[0].lamp==1 && plan[1].lamp==0);
    // An aim at its lamp (closer than BEAM_MIN) gets no beam; more than BEAM_MAX: the first 8.
    Vec near[2]={{0,0,40.5f,0},{4,10,0,0}};
    int ids[2]={5,9};
    assert(beam_plan(two,0x3,o,near,ids,2,plan)==1 && plan[0].target==9);
    Vec many[10];
    for (int i=0;i<10;i++) many[i]=(Vec){(float)i*3-12,20,0,0};
    assert(beam_plan(lamps,0xff,o,many,NULL,10,plan)==8);
    int used=0;
    for (int k=0;k<8;k++) {
        assert(plan[k].target==k && plan[k].lamp>=0 && !(used>>plan[k].lamp&1));
        used|=1<<plan[k].lamp;
        // Targets left to right take lamps left to right: no two beams cross.
        if (k) assert(lamps[plan[k-1].lamp].x<lamps[plan[k].lamp].x);
    }
    puts("PASS beam math: orthonormal frame (vertical fallback), rotation onto the beam, BEAM_OUT start, core midpoint and length, nearest free lamp, belly fallback, uncrossed, BEAM_MIN, BEAM_MAX"); groups++;
}

// The managed lights (ufo_natives.h UFO_VL_MGR): never a row this volley did not create.
static void vlights(void) {
    // Index 0 is a row like any other: a fresh manager hands it out first; configured, shown. Free
    // roam never runs the engine task (G06785190), so the payload runs it once right after the
    // setters (OP_VL_FLUSH): the rows come back clean, lit at their own intensity, and are made
    // volumetric at the lock itself (day: spot 24000 / 2.2, core 34000 / 1.6, 1000h). Hidden and
    // released at the strike, then flushed once more: both source lights dark, the count back to 0.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    assert(u.vl_idx[0]==0 && u.vl_idx[1]==1 && w.vl[0].visible && w.vl[0].type==1 && w.vl[1].type==2);
    assert(w.flushes==1 && u.vl_flush==VL_FLUSH_RAN && !w.vl[0].d0 && !w.vl[0].d1 && !w.vl[1].d1);
    assert(u.vl_done && u.vl_svol==2 && u.vl_dirty_ok==2 && w.vl_pokes==10);
    assert(get32(w.vl_s[0],VL_S_FLAGS)==(0x2004000u|VL_FLAG_VOLUME) && get32(w.vl_s[1],VL_S_FLAGS)==(0x2004000u|VL_FLAG_VOLUME));
    assert(vl_f(0,VL_S_VOL)==24000.0f && vl_f(1,VL_S_VOL)==34000.0f && vl_f(0,VL_S_VOL_SIZE)==2.2f && vl_f(1,VL_S_VOL_SIZE)==1.6f);
    assert(vl_f(0,VL_S_OUTER)==1.0f && vl_f(1,VL_S_OUTER_EXP)==1.0f && w.vl_s[0][VL_S_RTYPE]==2 && w.vl_s[1][VL_S_RTYPE]==4);
    assert(vl_f(0,VL_S_POWER)==2000000.0f && vl_f(1,VL_S_POWER)==900000.0f);
    step(0,100);
    assert(w.flushes==1 && w.vl_pokes==10);   // nothing more until the release
    reach(COOLDOWN);
    assert(w.shots==1 && w.vl_idx0==1 && w.vl_releases==2 && w.vl_counts==1 && !vl_active() && w.vl_svol==2);
    assert(w.flushes==2 && vl_f(0,VL_S_POWER)==0 && vl_f(1,VL_S_POWER)==0 && clean());
    // Without the release's flush the released rows would keep their lit source lights (the ghost
    // check in clean() sees them): a release batch alone leaves them dirty.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    w.flush_corrupt=3;   // from here on the op is refused
    u.n.flush_ok=false;
    reach(COOLDOWN);
    assert(w.shots==1 && w.vl_releases==2 && w.flushes==1 && vl_ghosts()==2 && w.vl[0].d1);
    w.flush_corrupt=0;
    // Photo mode (H+0 == 2), a row someone else holds, no manager, an unreadable pointer, the
    // handlers changed: nothing created, the reason logged; the volley strikes with its vortex
    // and flashes, the other row never touched (any call on it asserts).
    const char *why[5]={"skip reason=photo_mode","skip reason=in_use","skip reason=no_manager",
                        "skip reason=unreadable","skip reason=handlers"};
    for (int i=0;i<5;i++) {
        setup(); prefs.effect=1; add_car(0,30,ME);
        if (i==0) w.vl_state=2;
        if (i==1) { w.vl_len=1; w.vl[0]=(struct VlRow){.foreign=true,.type=1,.visible=1,.preset=2}; }
        if (i==2) w.vl_h=0;
        if (i==3) w.vl_unreadable=true;
        if (i==4) w.corrupt=U_VL_SHOW;
        capture(one_sortie);
        assert(logged(why[i]) && w.shots==1 && !w.vl_creates && w.portals==1 && w.fx_breach==1 && clean());
        if (i==1) assert(logged("vlight mgr=0x22000000 state=0 presets=3 active=1") && !w.vl[0].deleted && w.vl[0].visible);
    }
    // The rows array moves as it grows (capacity 1 -> 2 -> 4): every access goes through the
    // pointer read now (a read of a moved-out array asserts). A row someone else released, at 0,
    // is taken again by the first create and is ours from then on.
    setup(); prefs.effect=1; w.vl_cap=1; w.vl_len=1; w.vl[0]=(struct VlRow){.foreign=true,.deleted=1,.type=2};
    add_car(0,30,ME); add_car(1,45,ME); one_sortie();
    assert(w.shots==2 && w.vl_creates==3 && w.vl_gen==2 && w.vl_cap==4 && w.vl_idx0==1 && w.vl_svol==3 && clean());
    // The engine task's bytes changed (flush off): the rows stay dirty (nothing runs the task in
    // free roam), nothing written into S; after VL_SETTLE_MAX the lock is logged with s_vol=0
    // flush=0 and the S pointer of its first row (dirty); the beams are released all the same.
    setup(); prefs.effect=1; w.flush_corrupt=1; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("vlight lock count=2 spots=1 caps=1 dirty_ok=0 s_vol=0 mode=bolt") && !w.vl_pokes && !w.flushes);
    assert(logged(" flush=0 hour=12 band=day") && logged("UFO: vlight idx=0 dirty=1/1 s=0x22400000 rtype=0 "));
    assert(logged("UFO: vlight release n=2 left=0 flush=0\n"));
    assert(w.shots==1 && w.vl_releases==2 && clean());
    // S rebuilt as another render type (not 2 for a spot, 4 for a core): left alone.
    setup(); prefs.effect=1; w.vl_bad_rtype=true; add_car(0,30,ME); one_sortie();
    assert(!w.vl_pokes && w.shots==1 && w.vl_releases==2 && clean());
    // Mid-charge one of our rows released and taken again by someone else (moved): left alone at
    // the strike, the others released; the count says what is left.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    int k=u.vl_idx[1];
    w.vl[k].foreign=true; w.vl[k].pos.x+=3; w.vl[k].visible=0; w.vl_shown--;
    capture(sortie_rest);
    assert(logged("vlight 1 rows no longer ours, left alone") && logged("vlight release n=2 left=1 flush=1 (rows of others remain)"));
    assert(w.shots==2 && w.vl_releases==2 && !w.vl[k].deleted && clean());
    // The manager replaced mid-charge (a session change; the old rows went with it): nothing is
    // called on the new one, the old rows are forgotten.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    w.vl_h=VLH2; w.vl_shown=0;
    for (unsigned i=0;i<w.vl_len;i++) w.vl[i].foreign=true;
    capture(sortie_rest);
    assert(logged("vlight manager changed (22000000 -> 22010000), 2 rows left alone") && !w.vl_releases && w.shots==1 && clean());
    // Photo mode entered mid-charge: the rows are still ours and go at the strike; the release's
    // flush is refused (photo mode runs its own task, never doubled), which darkens them.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    w.vl_state=2;
    capture(sortie_rest);
    assert(w.shots==1 && w.vl_releases==2 && !vl_active() && w.flushes==1 && clean());
    assert(logged("UFO: vlight release n=2 left=0 flush=514\n"));
    // The runtime diagnostics: the manager and its presets once a sortie, the lock, its first row,
    // the release, the volley lines.
    setup(); prefs.effect=1; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: vlight mgr=0x22000000 state=0 presets=3 active=0 carrier=0x5a1d rows=0/4 deferred=0 flush=on\n"));
    assert(logged("UFO: vlight presets=3 read=3 volumetric=1 first=1 flags0=0x0"));
    assert(logged("UFO: vlight lock count=2 spots=1 caps=1 dirty_ok=2 s_vol=2 mode=bolt tries=1 ms=0 flush=1 hour=12 band=day "
                  "carrier_d=1 moved=0\n"));
    assert(logged("UFO: vlight idx=0 dirty=0/0 s=0x22400000 rtype=2 flags=0x2004000->0x2005000 vol=24000 dist="));
    assert(logged("UFO: vlight release n=2 left=0 flush=1\n") && logged("beams=1 lamps=ff vlights=2 vortex=1 style=bolt"));
    assert(logged("style=bolt lift_m=0.0 beams=1 vol=2 ms="));
    puts("PASS managed lights: index 0, the engine task flushed at the lock (clean rows, volumetric at once) and after the release (dark, no ghost), flush off waits and logs, photo mode / in use / no manager / unreadable / handlers skipped, rows moved on grow, foreign rows and a new manager left alone, released back to 0, diagnostics"); groups++;
}

// Iteration 9: the exposure bands by the clock's hour, on the hull (the spawn glow logged once,
// cruise and charge: U_LIGHT_POWER asserts the band) and on the beams (the setters and the
// volumetric patch: vl_shown_check and vl_poke assert it). Values stay under half precision's
// 65504 (vl_poke).
static void exposure(void) {
    static const int hours[]={23,0,4,5,6,18,19,20,7,12,17};
    static const char *names[]={"night","night","night","twilight","twilight","twilight","twilight","twilight",
                                "day","day","day"};
    for (int i=0;i<11;i++) {
        setup(); prefs.effect=1; w.hour=hours[i]; add_car(0,30,ME);
        capture(one_sortie);
        TBand b=tband();
        char line[160];
        snprintf(line,sizeof line,"UFO: hull glow hour=%d band=%s cruise=%.0f charge=%.0f\n",hours[i],names[i],b.cruise,b.charge);
        assert(logged(line) && !strstr(strstr(logtext,line)+strlen(line),"hull glow"));   // once a sortie
        snprintf(line,sizeof line," flush=1 hour=%d band=%s carrier_d=1 moved=0\n",hours[i],names[i]);
        assert(logged(line) && w.clock_reads>1 && w.shots==1 && w.vl_pokes==10 && clean());
    }
    // The clock's handler or its hash changed: never read, the day band (hour 12), clock=off.
    for (int i=0;i<2;i++) {
        setup(); prefs.effect=1; w.hour=23; add_car(0,30,ME);
        if (i) w.site_corrupt=U_CLOCK; else w.corrupt=U_CLOCK;
        capture(one_sortie);
        assert(logged("UFO: hull glow hour=12 band=day cruise=4500000 charge=10000000 clock=off\n") && !w.clock_reads);
        assert(logged(" flush=1 hour=12 band=day carrier_d=1 moved=0\n") && w.shots==1 && w.vl_pokes==10 && clean());
    }
    // An hour outside 0..23: 12.
    setup(); prefs.effect=1; w.hour=31; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: hull glow hour=12 band=day") && logged(" hour=12 band=day carrier_d=1 moved=0\n") && clean());
    // The hour moves on during the sortie: night at the spawn, day by the lock (the clock is read
    // with every hull glow; each glow takes the band of the last reading).
    setup(); prefs.effect=1; w.hour=22; add_car(0,30,ME); step(CMD_CALL,0); reach(APPROACH);
    w.hour=9;
    capture(sortie_rest);
    assert(logged(" flush=1 hour=9 band=day carrier_d=1 moved=0\n") && w.shots==1 && clean());
    puts("PASS exposure bands: night 21-4 / twilight 5-6, 18-20 / day 7-17 on the hull glow and the beams (power, cone, capsule, volumetric patch), clock off or out of range -> day, the band follows the clock"); groups++;
}

// Iteration 9: a sky bolt during the charge only on a vehicle target still >= 12 m horizontally
// from everything protected at that tick's positions (U_BOLT asserts it against the player and
// the partner where they are now). A target that came within 12 m is skipped (logged once a
// volley) and dropped at the strike's recheck.
static void bolt_guard(void) {
    for (int c=0;c<2;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,70,ME); step(CMD_CALL,0); reach(CHARGE);
        until_locked();
        int bolts=w.bolts;
        if (c) w.e[OTHER].pos=(Vec){25,0,1,0};   // the partner walks up to it
        else w.e[CAR].pos=(Vec){8,0,1,0};        // it drives up to the player
        capture(sortie_rest);
        assert(logged("UFO: bolt held, target 0 within 12 m of a protected entity") && w.bolts>bolts);
        assert(w.shots==1 && w.strikes[0].lo==CAR+1 && clean());
    }
    puts("PASS bolt guard: each charge-tick sky bolt rechecked >= 12 m from the player, partner and their vehicles at that tick's positions; a target come close is skipped and dropped"); groups++;
}

static void abort_now(void) { step(CMD_ABORT,0); }

// Iteration 10: the daytime sky (ufo_core.c wx_arrive; PID 178 20:52, hour 13: still washed out).
// In daylight (6-19 h) the arrival asks for overcastdark in 2.5 s (a transition that persists);
// DEPART asks for SET_WEATHER_TYPE_OVERTIME_PERSIST(ours, 0.05, 3): the engine's own return to the
// forecast, whose end clears the persisted type; the reaper sees that end. Night is never touched.
static void sky_sortie(void) {
    step(CMD_CALL,0); reach(APPROACH);
    assert(u.wx==1 && w.wx_target==UFO_WX_DARK && w.wx_sets==1 && u.wx_saved==SUNNY);
    for (int i=0;i<400 && u.phase!=DEPART;i++) step(0,100);
    assert(u.phase==DEPART && u.wx==2 && w.wx_backs==1 && w.wx_held==UFO_WX_DARK && w.wx_target==UFO_WX_DARK);
    reach(COOLDOWN);
    for (int i=0;i<20 && u.wx;i++) step(0,500);
}
static void sky_settle(void) { for (int i=0;i<60 && u.wx;i++) step(0,1000); }
static void stop_now(void) { step(CMD_STOP,0); }
static void weather(void) {
    setup(); prefs.effect=1; w.hour=13; add_car(0,30,ME);
    capture(sky_sortie);
    assert(logged("UFO: weather overcast set target=0x5ebc0df0 prev=0x614a1f91 hour=13 in 2.5 s\n"));
    assert(logged("UFO: weather back to the forecast prev=0x614a1f91 in 3.0 s (try 1)\n"));
    assert(logged("UFO: weather restored prev=0x614a1f91 after "));
    assert(sky() && w.wx_next==SUNNY && w.shots==1 && clean() && !w.wx_nows);
    // Daylight is 6-19 h; at 20-5 h no weather native runs at all.
    static const int hours[]={6,19,20,5,1,23};
    for (int i=0;i<6;i++) {
        setup(); prefs.effect=1; w.hour=hours[i]; add_car(0,30,ME);
        capture(one_sortie);
        capture(sky_settle);
        int wx=0;
        for (int id=U_WX_FIRST;id<U_COUNT;id++) wx+=w.calls[id];
        assert(i<2 ? w.wx_sets==1 && w.wx_backs==1 : !wx);
        assert(sky() && w.wx_next==SUNNY && w.shots==1);
    }
    // Back-to-back: recalled in SEEK (the return asked for), called again at once: the sky is still
    // ours, so the saved type stays the player's (never our overcast); restored once at the end.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && u.wx==2 && w.wx_backs==1);
    step(0,100);
    capture(one_sortie);
    assert(logged("UFO: weather overcast kept target=0x5ebc0df0 prev=0x614a1f91 hour=12 in 2.5 s\n"));
    assert(u.wx_saved==SUNNY && w.wx_sets==2);
    capture(sky_settle);
    assert(sky() && w.wx_next==SUNNY && u.wx_saved==SUNNY);
    // The return busy at teardown (phoned's queue full): kept for the reaper, which asks every 2 s
    // until it goes through, then sees its end.
    setup(); w.no_scene=true; add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
    w.miss=U_WX_BACK;
    capture(abort_now);
    assert(logged("UFO: weather return kept for the reaper") && u.phase==IDLE && u.wx==1 &&
           (w.wx_held==UFO_WX_DARK || w.wx_target==UFO_WX_DARK));   // held, or still on its way
    step(0,2100);
    assert(u.wx==1 && w.wx_held==UFO_WX_DARK && !w.wx_target && !w.wx_backs);
    w.miss=-1;
    step(0,2100);
    assert(u.wx==2 && w.wx_backs==1);
    capture(sky_settle);
    assert(logged("UFO: weather restored prev=0x614a1f91") && sky() && w.wx_next==SUNNY);
    // A sky someone else holds (a mission's persisted rain, a frozen one) is never borrowed.
    for (int c=0;c<2;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME);
        if (c) w.wx_frozen=true; else w.wx_held=RAINY;
        capture(one_sortie);
        assert(logged(c ? "UFO: weather held elsewhere (held=0x00000000 target=0x00000000 frozen=1), sky left alone\n" :
                          "UFO: weather held elsewhere (held=0x54a69840 target=0x00000000 frozen=0), sky left alone\n"));
        assert(!w.wx_sets && !w.wx_backs && !u.wx && w.wx_held==(c ? 0u : (uint32_t)RAINY) && w.shots==1);
    }
    // No overcastdark in the table: plain overcast.
    setup(); prefs.effect=1; w.wx_no_dark=true; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: weather overcast set target=0xbb898d2d prev=0x614a1f91 hour=12 in 2.5 s\n"));
    capture(sky_settle);
    assert(sky() && w.wx_next==SUNNY);
    // Changed by the game during the sortie (rain persisted over ours): left as it is.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
    w.wx_held=RAINY; w.wx_target=0;
    capture(sortie_rest);
    assert(logged("UFO: weather changed by the game (held=0x54a69840 target=0x00000000 frozen=0), not restored\n"));
    assert(!w.wx_backs && !u.wx && w.wx_held==RAINY);
    // Iteration 12 (re-codex-hurricane REPORT.md 8): leaving gives the sky back only while it is
    // still ours. Ours held but frozen since (H,T,F 1,0,1), or ours held and another transition on
    // its way (1,2,0): no return asked, the sky left to its new owner.
    for (int c=0;c<2;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
        for (int i=0;i<40 && w.wx_target;i++) step(0,100);   // our transition landed
        assert(u.phase!=DEPART && w.wx_held==UFO_WX_DARK && !w.wx_target);
        if (c) w.wx_frozen=true; else { w.wx_target=RAINY; w.wx_end=UINT32_MAX; w.wx_persist_end=true; }
        capture(sortie_rest);
        assert(logged(c ? "UFO: weather changed by the game (held=0x5ebc0df0 target=0x00000000 frozen=1), not restored\n" :
                          "UFO: weather changed by the game (held=0x5ebc0df0 target=0x54a69840 frozen=0), not restored\n"));
        assert(!w.wx_backs && !w.wx_nows && !u.wx && w.wx_held==UFO_WX_DARK && w.shots==1);
    }
    // Our return asked for (WX_BACK), then a mission's transition took the target before the next
    // call (0,2,0): the next arrival never counts it as ours, and writes nothing.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    step(CMD_ABORT,0);
    assert(u.wx==2 && w.wx_backs==1);
    w.wx_held=0; w.wx_target=RAINY; w.wx_end=UINT32_MAX; w.wx_return=false; w.wx_persist_end=true;
    capture(one_sortie);
    assert(logged("UFO: weather changed by the game (held=0x00000000 target=0x54a69840 frozen=0), ours dropped\n"));
    assert(logged("UFO: weather held elsewhere (held=0x00000000 target=0x54a69840 frozen=0), sky left alone\n"));
    assert(w.wx_sets==1 && w.wx_backs==1 && !w.wx_nows && !u.wx && w.wx_target==RAINY);
    // A return that never starts, then the sky frozen, or a mission's rain persisted over ours: the
    // settle drops ours and never puts the old saved type over theirs.
    for (int c=0;c<2;c++) {
        setup(); prefs.effect=1; w.wx_stuck=true; add_car(0,30,ME);
        capture(one_sortie);
        assert(u.wx==2 && w.wx_backs==1);
        step(0,7000);   // the reaper sees it never started: asked again
        assert(u.wx==2 && w.wx_backs==2);
        w.wx_target=0; w.wx_return=false;   // the snap to ours landed (the return never starts), then:
        if (c) { w.wx_held=UFO_WX_DARK; w.wx_frozen=true; } else w.wx_held=RAINY;
        capture(sky_settle);
        assert(logged(c ? "UFO: weather taken over (held=0x5ebc0df0 target=0x00000000 frozen=1), ours dropped\n" :
                          "UFO: weather taken over (held=0x54a69840 target=0x00000000 frozen=0), ours dropped\n"));
        assert(!u.wx && !w.wx_nows && w.wx_backs==2 && w.wx_next!=SUNNY && (c ? w.wx_frozen : w.wx_held==(uint32_t)RAINY));
    }
    // Our transition read back as another type (a global key remap): not ours, never claimed or returned.
    setup(); prefs.effect=1; w.wx_remap=RAINY; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: weather overcast not taken (target=0x54a69840), sky left alone\n"));
    capture(sky_settle);
    assert(!u.wx && w.wx_sets==1 && !w.wx_backs && !w.wx_nows && w.shots==1);
    // The SET's answer lost (it landed): claimed as asked, so the next attempt finds it ours and the
    // sky goes back at the end. Never landed (the SET itself refused): the claim finds nothing of
    // ours at DEPART and writes nothing.
    setup(); prefs.effect=1; w.wx_drop=4; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: weather overcast kept target=0x5ebc0df0 prev=0x614a1f91 hour=12 in 2.5 s\n"));
    capture(sky_settle);
    assert(logged("UFO: weather restored prev=0x614a1f91") && sky() && w.wx_next==SUNNY && w.wx_backs==1);
    setup(); prefs.effect=1; w.miss=U_WX_SET; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: weather changed by the game (held=0x00000000 target=0x00000000 frozen=0), not restored\n"));
    capture(sky_settle);
    assert(sky() && !w.wx_sets && !w.wx_backs && w.wx_next==SUNNY && w.shots==1);
    // A return that never starts: asked 3 times, then the saved type at once, persist cleared.
    setup(); prefs.effect=1; w.wx_stuck=true; add_car(0,30,ME);
    capture(one_sortie);
    capture(sky_settle);
    assert(logged("UFO: weather back to the forecast prev=0x614a1f91 in 3.0 s (try 3)\n"));
    assert(logged("UFO: weather return not started after "));
    assert(logged("UFO: weather put back at once prev=0x614a1f91 (the return never started)\n"));
    assert(w.wx_backs==3 && w.wx_nows==1 && sky() && w.wx_next==SUNNY);
    // The group changed: the sky left alone, the sortie as before.
    setup(); prefs.effect=1; w.corrupt=U_WX_SET; add_car(0,30,ME);
    capture(one_sortie);
    assert(!u.n.wx_ok && !w.wx_sets && !w.wx_queries && sky() && w.shots==1);
    // Back-to-back recall while WX_BACK is returning: second SET lands in-game, then its answer
    // is dropped (w.wx_drop=1). Local state must move to WX_ON (not stay WX_BACK, keeping wx_saved)
    // so DEPART still restores the sky instead of leaving AM_Overcast stuck.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && u.wx==2 && w.wx_backs==1);
    step(0,100);
    w.wx_drop=1;
    step(CMD_CALL,0); reach(APPROACH);
    assert(u.wx==1 && u.wx_saved==SUNNY && !w.wx_return);
    capture(sortie_rest);
    capture(sky_settle);
    assert(sky() && w.wx_next==SUNNY && w.wx_backs==2);
    // /stop mid-sortie: the return asked for on the way out; the engine finishes it on its own.
    setup(); add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
    capture(stop_now);
    assert(w.wx_backs==1 && !u.wx);
    for (int i=0;i<2;i++) { atomic_fetch_add(&millis,3100); wx_tick(); }
    assert(sky() && w.wx_next==SUNNY);
    puts("PASS daytime sky: AM_Overcast (else overcast) in 2.5 s from the arrival at 6-19 h, never at night; back to the forecast in 3 s at DEPART, persist cleared by the engine; back-to-back keeps the saved type; busy return reaped; a held, frozen or changed sky left alone (frozen or foreign target at DEPART, foreign target in WX_BACK, frozen or foreign hold in the settle never overwritten); read-back type checked; lost answer claimed, refused SET writes nothing; stuck return put back at once; group off; /stop"); groups++;
}

// Iteration 12: the daytime fog (ufo_core.c tc_arrive; MISSION_Mangrove_Fog at 0.20 in the shared
// timecycle slot). Set with the overcast at 6-19 h in one batch (SET, STRENGTH, GET), faded out in
// 3 s at DEPART; the engine's fade end leaves the strength at 0.20, put back by the reaper once the
// slot is free. A busy slot, or one someone else took, is never written.
static int tc_calls(void) { int n=0; for (int id=U_TC_FIRST;id<=U_TC_LAST;id++) n+=w.calls[id]; return n; }
static void fog_sortie(void) {
    step(CMD_CALL,0); reach(APPROACH);
    assert(u.tc==1 && u.tc_idx==TC_FOG_IDX && w.tc.current==TC_FOG_IDX && w.tc.strength==UFO_TC_FOG_STRENGTH &&
           w.tc_sets==1 && w.tc_strengths==1 && w.tc_gets==1 && u.tc_saved==1.0f);
    for (int i=0;i<400 && u.phase!=DEPART;i++) step(0,100);
    assert(u.phase==DEPART && u.tc==2 && w.tc_outs==1 && w.tc.out==1 && w.tc.current==TC_FOG_IDX);
    reach(COOLDOWN);
}
static void fog_settle(void) { for (int i=0;i<60 && u.tc;i++) step(0,1000); }
static void fog_full(void) { fog_sortie(); fog_settle(); }
static void fog_one(void) { one_sortie(); fog_settle(); }
static void fog_rest(void) { sortie_rest(); fog_settle(); }
static void fog(void) {
    setup(); prefs.effect=1; w.hour=13; add_car(0,30,ME);
    capture(fog_full);
    assert(logged("UFO: fog set mod=0x995b6359 idx=7 strength=1.00\n"));
    assert(logged("UFO: fog fading out idx=7 in 3.0 s\n"));
    assert(logged("UFO: fog restored idx=7 strength=1.00\n"));
    assert(tc_clean() && w.tc_strengths==2 && !w.tc_clears && w.wx_sets==1 && sky() && w.shots==1 && clean());
    // 6-19 h only; at 20-5 h no timecycle native runs.
    static const int hours[]={6,19,20,5,1,23};
    for (int i=0;i<6;i++) {
        setup(); prefs.effect=1; w.hour=hours[i]; add_car(0,30,ME);
        capture(one_sortie);
        capture(fog_settle);
        assert(i<2 ? w.tc_sets==1 && w.tc_outs==1 && w.tc_strengths==2 : !tc_calls());
        assert(tc_clean() && w.shots==1);
    }
    // No clock (its group off: maybe night), or the timecycle group off (a prologue, or a read of
    // UFO_TC_STATE changed): no fog, the overcast and the sortie as before.
    for (int c=0;c<4;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME);
        if (c==0) w.corrupt=U_CLOCK; else if (c==1) w.corrupt=U_TC_SET; else w.tc_corrupt=c-1;
        capture(one_sortie);
        capture(fog_settle);
        assert(!tc_calls() && tc_clean() && w.shots==1 && (c ? !u.n.tc_ok && w.wx_sets==1 : !w.wx_sets));
    }
    // A busy slot (another modifier, a transition in, an out running) or an abnormal strength:
    // skipped, logged once, nothing written; the overcast still set.
    for (int c=0;c<5;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME);
        if (c==0) w.tc.current=TC_OTHER_IDX;
        else if (c==1) w.tc.target=TC_OTHER_IDX;
        else if (c==2) { w.tc.out=1; w.tc_out_end=UINT32_MAX; }
        else w.tc.strength=c==3 ? 1.5f : NAN;
        UfoTc before=w.tc;
        capture(fog_one);
        assert(logged("UFO: fog skipped (slot busy current="));
        assert(!tc_calls() && !u.tc && !memcmp(&w.tc,&before,sizeof before) && w.wx_sets==1 && w.shots==1);
    }
    // A free slot at a strength other than 1: saved and put back as found.
    setup(); prefs.effect=1; add_car(0,30,ME); w.tc.strength=0.5f;
    capture(fog_one);
    assert(logged("UFO: fog restored idx=7 strength=0.50\n") && w.tc.strength==0.5f && w.tc.current==-1 && !u.tc);
    // Taken over while on (a mission's SET over ours) or while fading (its SET, or its transition in):
    // ours given up, never faded, cleared or re-strengthened.
    for (int c=0;c<3;c++) {
        setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
        if (c==0) w.tc.current=TC_OTHER_IDX;
        else {
            for (int i=0;i<400 && u.phase!=DEPART;i++) step(0,100);
            assert(u.tc==2 && w.tc.out==1);
            if (c==1) w.tc=(UfoTc){.current=TC_OTHER_IDX,.strength=1.0f,.target=-1};   // their CLEAR, SET
            else w.tc.target=TC_OTHER_IDX;
        }
        UfoTc theirs=w.tc;
        capture(fog_rest);
        assert(logged(c ? "UFO: fog taken over (current=" : "UFO: fog not ours any more (current=3 target=-1 out=0 strength=1.00 idx=7), left alone\n"));
        assert(!u.tc && w.tc_outs==(c ? 1 : 0) && !w.tc_clears && w.tc_strengths==1);
        assert(!memcmp(&w.tc,&theirs,sizeof theirs));
    }
    // Back-to-back: recalled (ours fading), called again at once: ours kept (the fade cut by CLEAR,
    // SET keeps the out flag), the saved strength still the player's; restored once at the end.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && u.tc==2 && w.tc_outs==1 && w.tc.out==1);
    step(0,100);
    capture(one_sortie);
    assert(logged("UFO: fog kept mod=0x995b6359 idx=7 strength=1.00\n"));
    assert(w.tc_clears==1 && w.tc_sets==2 && u.tc_saved==1.0f);
    capture(fog_settle);
    assert(tc_clean() && w.tc_outs==2);
    // The same after the fade finished (strength left at 0.20) but before the reaper put it back:
    // the slot is free, yet the saved strength stays 1, never our 0.20.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    step(CMD_ABORT,0);
    step(0,2100);   // the reaper at 2 s: the fade under way, next look at 4 s
    assert(u.tc==2 && w.tc.out==1);
    atomic_fetch_add(&millis,1000); tc_tick();
    assert(u.tc==2 && w.tc.current==-1 && !w.tc.out && w.tc.strength==UFO_TC_FOG_STRENGTH);
    capture(one_sortie);
    assert(logged("UFO: fog kept mod=0x995b6359 idx=7 strength=1.00\n") && u.tc_saved==1.0f && !w.tc_clears);
    capture(fog_settle);
    assert(tc_clean());
    // /stop while on, or while fading: cleared at once if still ours (no reaper after it), the
    // strength back to the saved one; taken over: nothing written.
    for (int c=0;c<3;c++) {
        setup(); add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
        if (c==1) { w.no_scene=true; step(CMD_ABORT,0); assert(u.tc==2); w.no_scene=false; }
        if (c==2) w.tc.current=TC_OTHER_IDX;
        capture(stop_now);
        assert(!u.tc);
        if (c<2) assert(logged("UFO: fog cleared idx=7 strength=1.00 (stop)\n") && tc_clean() && w.tc_clears==1);
        else assert(!w.tc_clears && !w.tc_outs && w.tc_strengths==1 && w.tc.current==TC_OTHER_IDX);
    }
    // The fade asked for but never running (out cleared under us, ours still in place): cleared
    // after 6 s, the strength put back.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0);
    for (int i=0;i<400 && u.phase!=DEPART;i++) step(0,100);
    w.tc.out=0;
    capture(fog_rest);
    assert(logged("UFO: fog cleared idx=7 strength=1.00 (the fade never ran)\n") && tc_clean() && w.tc_clears==1);
    // The fade-out busy at DEPART and teardown (phoned's queue full): kept for the reaper, which
    // fades it once the queue drains, then puts the strength back.
    setup(); w.no_scene=true; add_car(0,30,ME); step(CMD_CALL,0); reach(SEEK);
    w.miss=U_TC_OUT;
    capture(abort_now);
    assert(logged("UFO: fog kept for the reaper") && u.tc==1 && !w.tc_outs);
    w.miss=-1;
    capture(fog_settle);
    assert(logged("UFO: fog fading out idx=7") && logged("UFO: fog restored idx=7 strength=1.00\n") && tc_clean());
    // Mangrove fog not in this game's table: current stays -1, our strength undone at once.
    setup(); prefs.effect=1; w.tc_no_fog=true; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: fog unavailable (modifier 0x995b6359 not in the table)\n"));
    assert(tc_clean() && w.tc_strengths==2 && !w.tc_outs && w.shots==1);
    // The arrival's batch without an answer when index is NOT yet known: never blindly adopt an
    // arbitrary foreign modifier just because its strength happens to equal 0.20.
    setup(); prefs.effect=1; add_car(0,30,ME); w.miss=U_TC_SET;
    step(CMD_CALL,0); reach(APPROACH);
    assert(u.tc==0 && u.tc_idx==-1);
    w.miss=-1;
    w.tc=(UfoTc){.current=TC_OTHER_IDX,.strength=UFO_TC_FOG_STRENGTH,.target=-1};
    UfoTc foreign=w.tc;
    capture(fog_rest);
    assert(!u.tc && !w.tc_outs && !w.tc_clears && !memcmp(&w.tc,&foreign,sizeof foreign));
    // Back-to-back sortie when index WAS already verified on sortie 1, and sortie 2's batch loses
    // its GET answer after SET and STRENGTH ran: keeps verified tc_idx and cleanly fades/restores.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME);
    w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    assert(u.tc==1 && u.tc_idx==TC_FOG_IDX);
    step(CMD_ABORT,0);
    assert(u.phase==IDLE && u.tc==2);
    step(0,100);
    w.miss=U_TC_GET;
    step(CMD_CALL,0); reach(APPROACH);
    assert(u.tc==1 && u.tc_idx==TC_FOG_IDX && w.tc.current==TC_FOG_IDX);
    w.miss=-1;
    capture(fog_rest);
    assert(logged("UFO: fog fading out idx=7 in 3.0 s\n") && tc_clean());
    // The slot unreadable: skipped, nothing written.
    setup(); prefs.effect=1; w.tc_unreadable=true; add_car(0,30,ME);
    capture(one_sortie);
    assert(logged("UFO: fog skipped (slot unreadable)\n") && !tc_calls() && !u.tc && w.shots==1);
    puts("PASS daytime fog: Mangrove fog 0.20 with the overcast at 6-19 h (one batch, index read back), never at night, without a clock or with the group off; busy slot or odd strength skipped; strength saved and put back; taken over on or fading: never faded, cleared or re-strengthened; back-to-back (fading, or faded) keeps the saved strength; /stop clears ours only; a fade that never ran cleared; busy fade reaped; missing modifier undone; lost answer adopted; unreadable slot"); groups++;
}

// The hum (PID 178: "飞船飞走了，飞船嗡嗡声还在播"). It stops as the ship leaves (DEPART). A stop that
// does not go through at teardown (phoned's queue full: STOP_SOUND busy on all 4 tries) keeps the
// id: never released unstopped (a release does not stop a sound), the bank held with it. The
// reaper asks again every 2 s, then releases the id and the bank.
static void sound_reaper(void) {
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0);
    for (int i=0;i<400 && u.phase!=DEPART;i++) step(0,100);
    assert(u.phase==DEPART && !w.snd_on[0] && !w.snd_held[0] && u.sounds[0]<0);
    reach(COOLDOWN);
    assert(quiet() && w.bank_frees==1 && w.snd_frees==w.snd_stops && clean());
    // Busy at teardown.
    setup(); w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    assert(w.snd_on[0] && u.sounds[0]==0);
    w.miss=U_STOP;
    capture(abort_now);
    assert(logged("UFO: sound stop failed slot=0 h=0, kept for the reaper") &&
           logged("UFO: sounds kept for the reaper hum=0 charge=-1 impact=-1 bank=0"));
    assert(u.phase==IDLE && w.snd_on[0] && w.snd_held[0] && u.sounds[0]==0 && u.bank==0 && !w.bank_frees && !w.snd_frees);
    step(0,2100);   // the reaper: still busy, kept
    assert(w.snd_on[0] && w.snd_held[0] && u.sounds[0]==0 && !w.bank_frees);
    w.miss=-1;
    step(0,2100);   // room again: stopped, released, then the bank
    assert(quiet() && !w.snd_on[0] && w.snd_frees==1 && w.bank_frees==1);
    // A kept hum and its bank carried into the next call: the bank is reused, the hum stopped
    // before a new one starts on its id.
    setup(); w.no_scene=true; step(CMD_CALL,0); reach(SEEK);
    w.miss=U_STOP; step(CMD_ABORT,0); w.miss=-1;
    assert(u.sounds[0]==0 && u.bank==0);
    int banks=w.calls[U_BANK];
    step(CMD_CALL,0); reach(SEEK);
    assert(w.calls[U_BANK]==banks && w.snd_on[0] && w.snd_held[0] && w.snd_stops==1 && w.snd_frees==1);
    step(CMD_ABORT,0);
    assert(quiet() && w.bank_frees==1);
    puts("PASS sounds: the hum stops at DEPART; a stop busy at teardown keeps the id and the bank (never released unstopped) until the reaper stops it; a kept bank is reused"); groups++;
}

// The particle layers (USE right before every start: U_FX_AT / U_FX_LOOP assert it).
static void ptfx(void) {
    // A beamed volley: the vortex under the belly at the lock, its merge pulse and the primary
    // lamp's arc 0.33-0.45 s in, both stopped in the strike batch; no handle left.
    setup(); prefs.effect=1; add_car(0,30,ME); add_car(1,45,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    assert(w.portals==1 && loops_live()==1 && u.fx_loop[0]>0 && !w.evolves && !w.arcs);
    for (int i=0;i<10 && !w.shots;i++) step(0,100);
    assert(w.evolves==1 && w.arcs==1 && w.evolve_ms>=w.portal_ms+70 && w.evolve_ms<w.portal_ms+150);
    assert(w.shots==2 && !loops_live() && w.loop_stops==2 && !w.loop_kills && !u.fx_loop[0] && !u.fx_loop[1]);
    assert(w.fx_breach==1 && w.fx_sparks==1);
    reach(COOLDOWN); assert(clean());
    // A recall while charging: stopped and removed at teardown (FX_STOP, FX_KILL), the lights gone.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    step(CMD_ABORT,0);
    assert(!w.shots && w.loop_stops==1 && w.loop_kills==1 && clean());
    // A cancelled volley (its target gone): stopped with the lights released, nothing struck.
    setup(); prefs.effect=1; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    w.e[CAR].gone=true;
    for (int i=0;i<10 && (loops_live() || vl_live());i++) step(0,100);
    assert(!w.shots && !loops_live() && !vl_live() && u.misses==1 && clean());
    step(CMD_ABORT,0);
    // Without anm_puzz_substn (never loaded) or with the looped handlers changed: no vortex, no
    // arc (and without the asset no sparks); the beams and the primary's flash stay.
    for (int i=0;i<2;i++) {
        setup(); prefs.effect=1;
        if (i) w.corrupt=U_FX_LOOP; else w.no_puzz=true;
        add_car(0,30,ME); add_car(1,45,ME); one_sortie();
        assert(w.shots==2 && !w.loop_n && w.fx_breach==1 && w.fx_sparks==i && w.vl_creates==3 && clean());
    }
    // 剧情光束: the vortex at the lock, no pulse while the scene holds the charge, stopped at the
    // strike; its vehicle's whole GUID (hi:lo) and the load / lock times logged.
    setup(); prefs.effect=4; add_car(0,30,ME);
    capture(one_sortie);
    assert(w.s16_bools==1 && w.shots==1 && w.portals==1 && !w.evolves && !w.arcs && w.loop_stops==1 && clean());
    assert(logged("UFO: scene16 open vehicle=abcde0000000000a:000000000000000a") && logged(" load_ms=") && logged(" lock_ms="));
    // Scene 16 never loading: the fallback restarts the charge, the pulse 0.33-0.45 s into it.
    setup(); prefs.effect=4; w.s16_never_ready=true; add_car(0,30,ME);
    capture(one_sortie);
    assert(w.shots==1 && w.portals==1 && w.evolves==1 && w.arcs==1 && clean());
    assert(logged("UFO: scene16 fallback step=load_timeout") && logged("UFO: scene16 fallback beams=1 vlights=2 vortex=1"));
    // Scene 16 failing before the lock made its beams (no manager then, one now): the fallback
    // gives its vehicle its own spot and core.
    setup(); prefs.effect=4; w.s16_never_ready=true; w.vl_h=0; add_car(0,30,ME); step(CMD_CALL,0); reach(CHARGE);
    until_locked();
    assert(!w.vl_creates && u.scene16);
    w.vl_h=VLH;
    capture(sortie_rest);
    assert(logged("UFO: scene16 fallback beams=1 vlights=2 vortex=1") && w.vl_creates==2 && w.shots==1 && clean());
    puts("PASS particles: USE right before every start, vortex at the lock, merge pulse and arc before the strike, stopped at strike/cancel, stopped and removed at recall, no asset / no handler, Scene 16 (no pulse, fallback beams), GUID and timings logged"); groups++;
}

// The flight's clearance (PID 178 iteration 6: a billboard, apartment balconies). The camera
// looks along +y, so the forward goal is 28 m north of the player (0,0,1).
static float hull_dz(void) { return w.e[UFO].pos.z-w.e[ME].pos.z; }
static float hull_xy(void) { return sqrtf(flat2(w.e[UFO].pos,w.e[ME].pos)); }
static void tower(float x, float y, float r, float dz) {
    w.tower[w.towers++]=(typeof(w.tower[0])){x,y,r,w.e[ME].pos.z+dz};
}
static void clipping(void) {
    // Open sky: created 46 m up (U_SPAWN asserts), cruising 44 m up, 5 rays per probe.
    setup(); step(CMD_CALL,0); reach(SEEK);
    for (int i=0;i<30;i++) step(0,100);
    assert(u.clear_ok && fabsf(u.clear_z-w.e[ME].pos.z-44.0f)<0.01f && hull_dz()>=42.0f && hull_dz()<=47.5f);
    assert(w.clear_probes>=5 && !(w.clear_probes%5) && u.ahead==28.0f);
    // A 50 m block under the hull (below a tower's 65 m): the floor 15 m over it, at once; the
    // hull climbs to it. It goes: the floor sinks at 4 m/s.
    tower(0,28,30,50);
    step(0,100); step(0,500);
    assert(fabsf(u.clear_z-w.e[ME].pos.z-65.0f)<0.01f);
    for (int i=0;i<40;i++) step(0,100);
    assert(hull_dz()>=62.0f && u.ahead==28.0f);
    w.towers=0;
    float before=u.clear_z;
    for (int i=0;i<10;i++) step(0,100);
    assert(u.clear_z<before && u.clear_z>=before-4.0f*1.0f-2.0f && u.clear_z>w.e[ME].pos.z+44.0f);
    // A tower at the forward goal only (90 m, 8 m footprint): the goal comes in over the street
    // near the player; once the hull is off it the tower no longer sets the floor.
    setup(); step(CMD_CALL,0); reach(SEEK);
    for (int i=0;i<5;i++) step(0,100);
    tower(0,28,8,90);
    for (int i=0;i<50;i++) step(0,100);
    assert(u.ahead<=6.01f && hull_xy()<=6.0f+6.0f+3.0f && u.pull_until>ufo_now());
    float pulled=u.clear_z;
    assert(pulled<=w.e[ME].pos.z+105.0f);
    for (int i=0;i<20;i++) step(0,100);
    assert(u.clear_z<pulled && u.phase==SEEK);
    // Gone: the goal goes back out PULL_HOLD s after the last tall hit.
    w.towers=0;
    for (int i=0;i<60;i++) step(0,100);
    assert(u.ahead==28.0f && hull_xy()>=18.0f && u.phase==SEEK);
    // A 130 m mass everywhere: the floor stops 105 m over the player.
    setup(); step(CMD_CALL,0); reach(SEEK);
    tower(0,0,500,130);
    for (int i=0;i<60;i++) step(0,100);
    assert(fabsf(u.clear_z-w.e[ME].pos.z-105.0f)<0.01f && hull_dz()>=100.0f);
    // 剧情光束 under a raised floor: the scene's origin 30 m under it, over the car (U_BIND asserts).
    setup(); prefs.effect=4; tower(0,28,30,50); add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(w.s16_scenes==1 && fabsf(w.s16_origin.z-(w.e[ME].pos.z+35.0f))<0.01f && w.shots==1);
    // No clearance area: no probes, the cruise height alone.
    setup(); w.missing_clear=true; step(CMD_CALL,0); reach(SEEK);
    for (int i=0;i<30;i++) step(0,100);
    assert(!w.clear_probes && !u.clear_ok && hull_dz()>=42.0f && hull_dz()<=47.5f);
    puts("PASS clearance: 44 m cruise, 46 m spawn, floor 15 m over the highest of 5 rays, climb at once and sink at 4 m/s, tower pull-in to 6 m and back, 105 m ceiling, Scene 16 origin under the floor, no area"); groups++;
}

// A police helicopter: its pilot in the nearby ped list riding it, in the dynamic driver seat.
static void add_heli(float x, float z) {
    Entity *h=&w.e[HELI];
    h->pos=(Vec){x,0,z,0}; h->cls=15; h->air=true; h->max=4; h->driver=PED+20; h->dseat=1;
    w.near_peds[w.ped_count++]=guid(PED+20);
    w.e[PED+20].pos=h->pos; w.e[PED+20].ride=HELI; w.e[PED+20].cop=1;
}

static void helis(void) {
    // PID 178 15:35-36: two 5-star police helicopters fired next to the hull while the scan saw
    // none. The vehicle list is full (32 empty wrecks) without the helicopter; its pilot is in the
    // ped list riding it, in the dynamic driver seat while seat -1 reads empty and the passenger
    // count is 0. 60 m up and 90 m out: outside 100 m in 3D, inside horizontally.
    setup(); prefs.radius=100; w.wanted=5;
    for (int i=0;i<32;i++) { add_car(i,20+2.0f*i,0); w.e[CAR+i].seats[0]=0; w.e[CAR+i].wreck=true; }
    add_heli(90,61);
    step(CMD_SCAN,0);
    assert(u.threats==1 && u.queue[0].id.lo==HELI && u.queue[0].airborne && u.queue[0].score==5);
    assert(same(u.queue[0].crew,guid(PED+20)));
    // Struck in a lifting style without being lifted (U_GRAVITY / U_VELOCITY assert): its own
    // flight; the sortie's scans log it (DRIVER_SEAT, IS_THIS_MODEL_A_HELI).
    step(CMD_CALL,0); reach(SEEK); force_style(LIFT); reach(COOLDOWN);
    assert(w.shots==1 && w.strikes[0].lo==HELI && !w.midair && !w.calls[U_SPIN] && !w.calls[U_GRAVITY] && clean());
    assert(w.fx_air==1 && !w.fx_breach);   // an airborne primary: the air burst, not the ground breach
    assert(w.calls[U_DRIVER_SEAT] && w.calls[U_IS_HELI] && w.calls[U_MODEL]);
    // Overhead (inside 12 m horizontally), beyond the radius horizontally, 120+ m up: never.
    const float spots[3][2]={{5,41},{101,30},{60,125}};
    for (int i=0;i<3;i++) {
        setup(); prefs.radius=100; w.wanted=5; add_heli(spots[i][0],spots[i][1]);
        step(CMD_SCAN,0); assert(!u.threats);
    }
    // The same spot on the ground (a vehicle on a hill): judged in 3D, out of range.
    setup(); prefs.radius=100; w.wanted=5; add_heli(90,61); w.e[HELI].cls=2; w.e[HELI].air=false;
    step(CMD_SCAN,0); assert(!u.threats);
    // In range in 3D as well (still airborne, never lifted), and a ground car whose driver is not
    // in seat 0: GET_DRIVER_OF_VEHICLE finds the crew seat -1 and the passenger count miss.
    setup(); w.wanted=5; add_heli(40,25); add_car(0,30,ME); w.e[CAR].seats[0]=0; w.e[CAR].driver=PED; w.e[CAR].dseat=2;
    step(CMD_SCAN,0);
    assert(u.threats==2 && u.queue[0].id.lo==CAR && !u.queue[0].airborne && u.queue[1].id.lo==HELI && u.queue[1].airborne);
    // A drill records nothing: in 清完再走 it drills the same target for DRILL_WAVES waves.
    setup(); prefs.live=0; prefs.rounds=0; add_car(0,30,ME); step(CMD_CALL,0); reach(COOLDOWN);
    assert(!w.shots && u.volleys==4 && u.hits==4 && !u.struck_n && !w.e[CAR].dead);
    puts("PASS helicopters: found through the riding ped past a full vehicle list, dynamic driver, horizontal range with 120 m height, 12 m overhead bubble, never lifted; drills record nothing"); groups++;
}

static void holds(void) {
    // PID 178 15:35:30 / 15:36:06: the owner (sid 7) timed out once, another script answered the
    // unpinned probe and the sortie ended at once ("owner 7 gone"). Now the owner, asked again
    // right away, answers: the sortie resumes and fires.
    setup(); w.answer_sid=w.slow_sid=25; add_car(0,40,ME); step(CMD_CALL,0); reach(SEEK);
    w.down_calls=2;   // the call that starts the hold and the hold's first probe time out
    step(0,100); assert(u.held>0 && u.view.active);
    int asked=w.sid_players;
    step(0,1000);
    assert(!u.held && u.view.active && w.sid_players-asked==2 && !w.down_calls);
    reach(COOLDOWN);
    assert(w.shots==1 && w.calls[U_DELETE]==1 && w.e[UFO].gone && !w.unpinned_delete && clean());
    // The script that answered the unpinned probe was the owner itself (FB_NC_WHO): resumed
    // without asking it again.
    setup(); w.answer_sid=SID; add_car(0,40,ME); step(CMD_CALL,0); reach(SEEK);
    w.down_calls=2;
    step(0,100); assert(u.held>0);
    asked=w.sid_players;
    step(0,1000);
    assert(!u.held && w.sid_players-asked==1);
    reach(COOLDOWN); assert(w.shots==1 && clean());
    // Really gone while another script answers: 3 rounds 0.5 s apart (each asking it twice), then
    // the sortie ends and the ship is deleted unpinned.
    setup(); w.answer_sid=w.slow_sid=25; add_car(0,40,ME); step(CMD_CALL,0); reach(SEEK);
    w.owner_down=true;
    step(0,100); assert(u.held>0);
    for (int i=0;i<12 && u.hold_gone<1;i++) step(0,100);
    assert(u.view.active && u.hold_gone==1);
    for (int i=0;i<40 && u.view.active;i++) step(0,100);
    assert(!u.view.active && u.hold_gone==3 && !w.shots && w.e[UFO].gone && w.unpinned_delete==1);
    puts("PASS hold: a transient owner timeout survives a re-probe, FB_NC_WHO names the owner, 3 confirmed misses end it"); groups++;
}

// Iteration 11: the managed lights' carrier H+48 follows the player (ufo_natives.h UFO_VL_POOL).
static void to_lock(void) { step(CMD_CALL,0); reach(CHARGE); until_locked(); }
// Every entity (player, partner, targets) carried by (dx, dy): the player drove there.
static void drive(float dx, float dy) {
    for (int i=0;i<100;i++) { w.e[i].pos.x+=dx; w.e[i].pos.y+=dy; }
}
// Each shown row of ours: its S at the row's position less the carrier's (the S origin), on the
// beam within max of the carrier.
static void s_on_beam(float max) {
    Vec c=vl_cpos();
    int n=0;
    for (unsigned i=0;i<w.vl_len;i++) {
        const struct VlRow *r=&w.vl[i];
        if (r->foreign || r->deleted || !r->visible) continue;
        Vec rel;
        memcpy(&rel,w.vl_s[i]+VL_S_REL,12);
        rel.pad=0;
        assert(rel.x==r->pos.x-c.x && rel.y==r->pos.y-c.y && rel.z==r->pos.z-c.z && dist2(rel,(Vec){0})<max*max);
        n++;
    }
    assert(n==2);
}
static void carrier(void) {
    // The carrier still where the session's first light was made while the player drove 2.5 km
    // away (PID 222 22:48-22:53: downtown, then a stash house). At the lock it goes to the player in the same
    // call as the engine task, before any S is rebuilt (one task run, no plain flush before it):
    // stored in the engine's encoding of the player's position (negative, fractional), each S on
    // its beam around it, the carrier registered where it now is, the beams drawn at the strike.
    setup(); prefs.effect=1; add_car(0,30,ME); drive(-2412.375f,-655.5f);
    Vec me=w.e[ME].pos;
    capture(to_lock);
    uint8_t want[16];
    tq_encode(me,want);
    assert(w.vl_move_calls==1 && w.vl_moves==1 && !w.vl_plain && w.flushes==1 && u.vl_moved==1);
    assert(same_vec(vl_cpos(),me) && !memcmp(w.vl_written,want,16) && same_vec(w.vl_origin,me) && vl_registered());
    assert(w.vl_refreshes==1 && w.vl_carrier==0x5a1d);
    s_on_beam(100);
    assert(logged("UFO: vlight carrier move carrier=0x5a1d from=0,0,0 d=2500 rows=2 status=1\n"));
    assert(logged(" flush=1 hour=12 band=day carrier_d=0 moved=1\n"));
    capture(sortie_rest);
    assert(w.shots==1 && w.vl_svol==2 && w.vl_drawn==2 && w.vl_releases==2 && w.vl_moves==1 && clean());
    assert(logged("UFO: vlight release n=2 left=0 flush=1\n") && same_vec(vl_cpos(),me));
    // Without the move (its blocks changed: the move off) the same drive leaves every S 2.5 km
    // from its carrier and nothing is drawn: the PID 222 stash house.
    setup(); prefs.effect=1; w.move_corrupt=2; add_car(0,30,ME); drive(-2412.375f,-655.5f);
    capture(one_sortie);
    assert(logged("UFO: managed-light carrier blocks at 06b85190 changed, carrier move off"));
    assert(logged(" flush=1 hour=12 band=day carrier_d=-1 moved=0\n") && !w.vl_move_calls && w.vl_plain==2);
    assert(w.shots==1 && w.vl_svol==2 && !w.vl_drawn && same_vec(vl_cpos(),(Vec){0,0,0,0}) && clean());
    // Each of the move's checks at verification: the other block, the scale, the encode's 32.0.
    for (int k=1;k<=4;k++) {
        if (k==2) continue;
        setup(); prefs.effect=1; w.move_corrupt=k; add_car(0,30,ME); drive(2500,0);
        capture(one_sortie);
        assert(logged("carrier move off") && !w.vl_move_calls && !w.vl_drawn && w.shots==1 && clean());
    }
    // Near (40 m, and 61 m just past VL_MOVE_DIST): kept within 60 m, moved past it.
    setup(); prefs.effect=1; add_car(0,30,ME); vl_carrier_at((Vec){40,0,1,0});
    capture(one_sortie);
    assert(!w.vl_move_calls && w.vl_plain==2 && same_vec(vl_cpos(),(Vec){40,0,1,0}) && w.vl_drawn==2 && clean());
    assert(logged(" band=day carrier_d=40 moved=0\n") && !logged("vlight carrier move") && !logged("vlight carrier kept"));
    setup(); prefs.effect=1; add_car(0,30,ME); vl_carrier_at((Vec){0,61,1,0});
    capture(one_sortie);
    assert(w.vl_moves==1 && w.vl_plain==1 && same_vec(vl_cpos(),w.e[ME].pos) && w.vl_drawn==2 && clean());
    assert(logged("carrier move carrier=0x5a1d from=0,61,1 d=61 rows=2 status=1") && logged(" carrier_d=0 moved=1\n"));
    // A dead carrier (its slot freed): the first create makes it again at the player (G053A24B0),
    // the next generation; nothing to move.
    setup(); prefs.effect=1; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0}); w.vl_cdead=true;
    capture(one_sortie);
    assert(w.vl_carrier==0x25a1d && !w.vl_move_calls && same_vec(vl_cpos(),w.e[ME].pos) && w.vl_drawn==2 && clean());
    assert(logged(" carrier_d=0 moved=0\n"));
    // Photo mode: at the volley's start nothing is created (vl_guard); entered between the creates
    // and the lock, nothing moves (the plain task is refused as before); entered as the op runs,
    // the op refuses it (nothing written, no second try).
    setup(); prefs.effect=1; w.vl_state=2; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0});
    capture(one_sortie);
    assert(logged("skip reason=photo_mode") && !w.vl_creates && !w.vl_move_calls && same_vec(vl_cpos(),(Vec){2500,0,1,0}));
    setup(); prefs.effect=1; w.vl_after=1; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0});
    capture(one_sortie);
    assert(w.vl_after==-1 && !w.vl_move_calls && !w.vl_moves && same_vec(vl_cpos(),(Vec){2500,0,1,0}) && vl_registered());
    assert(logged(" moved=0") && w.shots==1 && !vl_live());
    setup(); prefs.effect=1; w.vl_inject=3; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0});
    capture(one_sortie);
    assert(w.vl_move_calls==1 && !w.vl_moves && !w.vl_plain && same_vec(vl_cpos(),(Vec){2500,0,1,0}) && vl_registered());
    assert(logged("carrier move carrier=0x5a1d from=2500,0,1 d=2500 rows=2 status=514\n") && w.shots==1 && !vl_live());
    // Lights not ours: a row in use at the start (nothing created); one made between the creates and
    // the lock (kept, the beams flushed where the carrier is, the row never touched); one appearing
    // as the op runs (0x205, nothing written); a deferred entry (H+3C); the carrier replaced as the op
    // runs (0x203); our rows already clean there (0x206, no re-registration would follow).
    setup(); prefs.effect=1; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0});
    w.vl_len=1; w.vl[0]=(struct VlRow){.foreign=true,.type=1,.visible=1,.preset=2};
    capture(one_sortie);
    assert(logged("skip reason=in_use") && !w.vl_creates && !w.vl_move_calls && same_vec(vl_cpos(),(Vec){2500,0,1,0}));
    static const struct { int after, inject; uint32_t deferred; const char *why; } kept[]={
        {2,0,0,"reason=foreign"},{0,1,0,"reason=rows"},{0,0,1,"reason=deferred"},{0,2,0,"reason=carrier"},
        {0,4,0,"reason=clean"},
    };
    for (int k=0;k<5;k++) {
        setup(); prefs.effect=1; add_car(0,30,ME); vl_carrier_at((Vec){2500,0,1,0});
        w.vl_after=kept[k].after; w.vl_inject=kept[k].inject; w.vl_deferred=kept[k].deferred;
        capture(one_sortie);
        char line[96];
        snprintf(line,sizeof line,"UFO: vlight carrier kept %s carrier=0x5a1d d=2500\n",kept[k].why);
        assert(logged(line) && !w.vl_moves && same_vec(vl_cpos(),(Vec){2500,0,1,0}) && vl_registered());
        assert(w.vl_move_calls==(kept[k].inject ? 1 : 0) && w.vl_plain==2 && w.shots==1 && !vl_live() && !w.vl_drawn);
        assert(logged(" carrier_d=2500 moved=0\n"));
        if (kept[k].after==2 || kept[k].inject==1) assert(logged("(rows of others remain)") && vl_active()==1);
    }
    puts("PASS carrier: 2.5 km from its carrier the lock moves it to the player in the task's call (engine encoding, S on the beams, re-registered, drawn); move off leaves the beams undrawn; kept within 60 m; a dead carrier made again at the player; never in photo mode (start, before the lock, in the op), never with lights not ours (in use, made before the lock, in the op), a deferred entry, a replaced carrier or clean rows"); groups++;
}

int main(int argc, char **argv) {
    setvbuf(stdout,NULL,_IONBF,0);
    main_thread=pthread_self();
    desktop_caps(PH_CAP_NATIVE|PH_CAP_EXT|PH_CAP_SHOWN);
    desktop_game_calls((struct desktop_game_calls){read_game,write_game,native});
    if (argc==2 && !strcmp(argv[1],"--no-scene16")) {
        no_scene16();
        return 0;
    }
    validation(); diagnostics(); gate(); filters(); sortie(); volleys(); recheck(); interrupts();
    stale_guards(); owners(); pending_abort(); traffic(); scenes(); onfoot(); autocall(); phone();
    clear_mode(); orphans(); alien(); paused(); effects(); helis(); holds(); pages(); clipping();
    beam_math(); vlights(); ptfx(); ui();
    exposure(); bolt_guard(); sound_reaper(); weather(); fog(); carrier();
    assert(groups==35);
    printf("UFO desktop tests: %d/%d groups passed\n",groups,35);
    return 0;
}

