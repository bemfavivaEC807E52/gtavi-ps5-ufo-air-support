// SPDX-License-Identifier: GPL-3.0-only
#include "ufo_natives.h"
#include "ufo_vmthunk.h"
#include "proto.h"
#include <math.h>
#include <stdio.h>
#include <time.h>
#ifdef UFO_DESKTOP
// The SDK's desktop implementation has no allocator, symbol file or phoned.
extern uint64_t ufo_test_alloc(const char *, uint32_t);
extern uint64_t ufo_test_code_alloc(const char *, uint32_t, uint64_t);
extern int ufo_test_code_write(const char *, uint32_t, const void *, uint32_t, const void *);
extern uint64_t ufo_test_ctl(void);
#define phone_data_alloc ufo_test_alloc
#define phone_code_alloc ufo_test_code_alloc
#define phone_code_write ufo_test_code_write
#define fb_ctl ufo_test_ctl
#else
#include "fbcode.h"
#endif

// A new tag for every layout change: the same tag in the same game process gets its first
// block back, sized for the old image. v4: OP_BATCH takes 48 records and chained handles.
// v5: OP_PHONE_LATCH. v6: OP_CHASE (the phone walk on the script thread), OP_CTX removed.
// v7: OP_VL_FLUSH (the managed lights' engine task on the script thread).
#define UFO_THUNK_TAG "ufo.vmthunk.v8"

// PPSA38500 01.002.001 only. See docs/NATIVES_VERIFIED.md for the ELF and call sites.
const UfoHandler ufo_handlers[U_COUNT] = {
    [U_PLAYER_ID] = {0x0707c550u, 0, 1, "PLAYER_ID", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x26}},
    [U_PLAYER] = {0x0707c1d0u, 0, 2, "PLAYER", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_EXISTS] = {0x06f5d230u, 2, 1, "EXISTS", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x83,0xec,0x20,0x4c,0x8b,0x35,0x66,0xcd}},
    [U_DEAD] = {0x06f5b5b0u, 2, 1, "DEAD", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_MISSION] = {0x06f675e0u, 2, 1, "MISSION", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_DRIVE] = {0x07193030u, 4, 1, "DRIVE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_POS] = {0x06f5d2e0u, 3, 2, "POS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x20,0x4c}},
    [U_ROT] = {0x06f60530u, 3, 2, "ROT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x50,0x4c}},
    [U_MOVE] = {0x06f5e540u, 9, 0, "MOVE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x49,0x89,0xfe,0x78,0x72}},
    [U_TURN] = {0x06f61090u, 6, 0, "TURN", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x81,0xec}},
    [U_FREEZE] = {0x06f641e0u, 3, 0, "FREEZE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x33}},
    [U_SHOW] = {0x06f60110u, 3, 0, "SHOW", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x20,0x4c}},
    [U_MODEL] = {0x06f5c1a0u, 2, 1, "MODEL", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_DELETE] = {0x07017650u, 1, 0, "DELETE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_EXPLODE] = {0x07192a70u, 6, 0, "EXPLODE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x28,0x4c,0x8b,0x35}},
    [U_DAMAGE] = {0x070378c0u, 8, 0, "DAMAGE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x81,0xec}},
    [U_REQUEST] = {0x070a8f10u, 1, 0, "REQUEST", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0xe2}},
    [U_LOADED] = {0x070a9020u, 1, 1, "LOADED", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0xf2}},
    [U_RELEASE] = {0x070a8e00u, 1, 0, "RELEASE", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0xe0}},
    [U_STREAM] = {0x070d1e10u, 2, 0, "STREAM", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x28}},
    [U_STREAMED] = {0x070d0cd0u, 1, 1, "STREAMED", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x30}},
    [U_UNSTREAM] = {0x070d6590u, 1, 0, "UNSTREAM", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x26}},
    [U_CREATE] = {0x07018150u, 11, 1, "CREATE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_NEAR] = {0x07040150u, 3, 0, "NEAR", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_PEDS] = {0x070388f0u, 4, 0, "PEDS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_WANTED] = {0x06fb9b40u, 2, 1, "WANTED", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_PROBE] = {0x070d06f0u, 8, 1, "PROBE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x81,0xec}},
    [U_RESULT] = {0x070cf0a0u, 6, 1, "RESULT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_INTERIOR] = {0x06fd88d0u, 2, 1, "INTERIOR", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_VALID] = {0x06fd7770u, 1, 1, "VALID", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x2d}},
    [U_SEAT] = {0x0719caf0u, 3, 2, "SEAT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x20,0x4c}},
    [U_PASSENGERS] = {0x071b9de0u, 2, 1, "PASSENGERS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_SEATS] = {0x071ab1d0u, 2, 1, "SEATS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x20,0x4c}},
    [U_RIDING] = {0x06eeeb50u, 3, 2, "RIDING", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_PARTNER] = {0x0707c390u, 0, 2, "PARTNER", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_LAST] = {0x07083f00u, 0, 2, "LAST", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_PREV] = {0x0703a890u, 2, 2, "PREV", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_COP] = {0x06fb9280u, 2, 1, "COP", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_COMBAT] = {0x06f2ca30u, 4, 1, "COMBAT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x20,0x4c}},
    [U_PERSIST] = {0x07072010u, 2, 2, "PERSIST", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_PERSONAL] = {0x070722c0u, 2, 2, "PERSONAL", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_SCENE] = {0x06ef8900u, 5, 1, "SCENE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_BANK] = {0x06edb240u, 2, 1, "BANK", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x81,0xec}},
    [U_BANK_LOAD] = {0x06edf2b0u, 1, 0, "BANK_LOAD", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4f}},
    [U_BANK_READY] = {0x06ee0e50u, 1, 1, "BANK_READY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89}},
    [U_BANK_FREE] = {0x06edb1d0u, 1, 0, "BANK_FREE", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4f,0x48}},
    [U_SOUND] = {0x06ed8310u, 3, 1, "SOUND", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_PLAY] = {0x06ed86b0u, 2, 0, "PLAY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x30,0x4c}},
    [U_STOP] = {0x06ed88e0u, 2, 0, "STOP", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88}},
    [U_SOUND_FREE] = {0x06ed8290u, 1, 0, "SOUND_FREE", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x53,0x48}},
    [U_LOAD] = {0x06f00b30u, 1, 0, "LOAD", {0x55,0x48,0x89,0xe5,0x53,0x48,0x83,0xec,0x28,0x48,0x8b,0x1d,0x68,0x94,0x8e,0x03}},
    [U_READY] = {0x06f00cc0u, 2, 1, "READY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_CLEAR] = {0x06f01ae0u, 4, 0, "CLEAR", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_START] = {0x06f02900u, 1, 0, "START", {0x55,0x48,0x89,0xe5,0x53,0x48,0x83,0xec,0x28,0x48,0x8b,0x1d,0x98,0x76,0x8e,0x03}},
    [U_ABORT] = {0x06f02ba0u, 4, 0, "ABORT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x30,0x48}},
    [U_RUNNING] = {0x06f02d60u, 2, 1, "RUNNING", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x83,0xec,0x30,0x4c,0x8b,0x35,0x36,0x72}},
    [U_FINISHED] = {0x06f02e30u, 2, 1, "FINISHED", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_SECTION] = {0x06f03af0u, 3, 1, "SECTION", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_ORIGIN] = {0x06f04430u, 6, 0, "ORIGIN", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x81,0xec,0x90,0x00,0x00,0x00,0x48,0x8b}},
    [U_BIND] = {0x06f04f40u, 5, 1, "BIND", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_BOOL] = {0x06f059b0u, 4, 0, "BOOL", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x48,0x83,0xec,0x30,0x4c}},
    [U_STRING] = {0x06f064e0u, 4, 1, "STRING", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_LIGHT_GRP] = {0x06f88910u, 3, 0, "LIGHT_GRP", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_CAM] = {0x06f1b3a0u, 0, 2, "CAM_COORD", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4d}},
    [U_ENT_LIGHTS] = {0x06f6d680u, 3, 0, "ENTITY_LIGHTS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_LIGHT_POWER] = {0x06f86f00u, 3, 0, "LIGHTS_INTENSITY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_FX_REQUEST] = {0x070d2140u, 1, 0, "FX_REQUEST", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x83,0xec,0x40,0x4c,0x8b,0x35,0x56,0x7e}},
    [U_FX_LOADED] = {0x070d25f0u, 1, 1, "FX_LOADED", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0x2b}},
    [U_FX_REMOVE] = {0x070d1f30u, 1, 0, "FX_REMOVE", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0x8a}},
    [U_FX_USE] = {0x06f4f880u, 1, 0, "FX_USE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x2b}},
    [U_FX_AT] = {0x06f4f730u, 11, 1, "FX_AT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_FX_ON] = {0x06f4f280u, 13, 1, "FX_ON", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x75}},
    [U_FX_STOP] = {0x06f4e870u, 2, 0, "FX_STOP", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88}},
    [U_VCLASS] = {0x071947e0u, 2, 1, "VEHICLE_CLASS", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    // GET_CLOSEST_OBJECT_OF_TYPE (G06C19A60): pos +0, radius f32 +0x10 (box half-size), model
    // key +0x18 (64-bit), +0x20 unused, flag +0x28 -> Guid. No mission-entity filter.
    [U_CLOSEST] = {0x07019a60u, 6, 2, "CLOSEST_OBJECT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x58,0x4c,0x8b,0x3d}},
    // DOES_ENTITY_BELONG_TO_THIS_SCRIPT (G06B6EA10): judged against the calling SID.
    [U_OWNED] = {0x06f6ea10u, 2, 1, "BELONGS_TO_SCRIPT", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    // IS_VEHICLE_SIREN_ON (G06D96910): vehicle type check (F820AAA9), then the siren state
    // looked up from +9C (null -> 0) and (+60 & 0x38) != 0. Read-only.
    [U_SIREN] = {0x07196910u, 2, 1, "SIREN_ON", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    // _IS_PED_MOBILE_PHONE_ACTIVE (G06C16B70): ped type check (94821659), then the phone task
    // state. The game's own "phone still out" test (Shared func_3D7503). Read-only.
    [U_PHONE_ACTIVE] = {0x07016b70u, 2, 1, "PHONE_ACTIVE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    // _IS_LAW_ENFORCEMENT_VEHICLE (G06DA8ED0): vehicle type check (F820AAA9), then the
    // recipe's tag bit for 79FBB0C5, or without a recipe the model flag [+407] bit 2. Read-only.
    [U_LAW] = {0x071a8ed0u, 2, 1, "LAW_VEHICLE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    // ADD_EXPLOSION (G06B53F10): +00 pos (2 slots), +10 tag, +18 size scale (clamped 0.01-20,
    // scales the radius), +20 audible, +28 invisible, +30 camera shake. No "no damage" slot.
    [U_EXPLOSION] = {0x06f53f10u, 7, 0, "ADD_EXPLOSION", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x81,0xec,0xe8,0x02,0x00,0x00}},
    // SET_ENTITY_AS_MISSION_ENTITY (G06B6B500): entity (2 slots), +10 p1, +18 p2, and the
    // calling script (G028D14D0) -> G028CED10. An entity owned by another live script moves to
    // the caller only with p2 set (G028CF138..CF1A6); already the caller's: no change. DELETE_OBJECT
    // from any other script than the owner does nothing, so a ship whose owner stalled is
    // taken over first (PID 178 sid 25, 03:57:48).
    [U_GRAB] = {0x06f6b500u, 4, 0, "SET_AS_MISSION", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x50,0x83,0x7f}},
    // SET_ENTITY_VELOCITY (G06B61490, hash 91692E90E3664484): entity (2 slots), then one
    // 16-byte vector load at +0x10 (x|y, z|0), m/s. It replaces the velocity: a car closing on
    // the player stops closing. Physical-entity type check only; no ownership, mission or
    // network check (re-opus-5\physics\REPORT.md). Nothing happens to a frozen or physics-less
    // (far "dummy") entity.
    [U_VELOCITY] = {0x06f61490u, 4, 0, "SET_VELOCITY", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x83,0xec,0x30,0x4c,0x8b,0x35,0x06,0x8b}},
    // SET_ENTITY_ANGULAR_VELOCITY (G06B64820, 6C024422F1CAC1EA): same layout, rad/s.
    [U_SPIN] = {0x06f64820u, 4, 0, "SET_ANGULAR_VELOCITY", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x48,0x83,0xec,0x30,0x4c,0x8b,0x35,0x76,0x57}},
    // GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS (G06B73DC0, 4F1ED7B7E7660CD7): entity (2), local
    // offset (2) -> world position (2 slots: x|y, z). G06B73DF7..3E84: the entity's translation
    // plus the offset on its +40/+50/+60 axes; a zero vector when the entity is not found.
    [U_WORLD_OFFSET] = {0x06f73dc0u, 4, 2, "WORLD_OFFSET", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x28,0x4c,0x8b,0x3d}},
    // SET_ENTITY_HAS_GRAVITY (G06B639A0, 5EF7C058F31248D7): entity, bool. 0 sets bit 0x40 of
    // the physics instance's +0x18 flags (no gravity), 1 clears it.
    [U_GRAVITY] = {0x06f639a0u, 3, 0, "SET_HAS_GRAVITY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x35}},
    // SET_VEHICLE_GRAVITY (G06D986A0, 588ADBCC60B33179): vehicle, bool -> G00642160 writes the
    // vehicle's own gravity (+0x438) = (bool ? 9.8 : 0) x the model multiplier; 1 restores the
    // default exactly. Both are switched for a lift and both restored.
    [U_VEH_GRAVITY] = {0x071986a0u, 3, 0, "SET_VEHICLE_GRAVITY", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x35}},
    // SHAKE_GAMEPLAY_CAM (G06B1A130, AFADFAD6264CE4B9): u32 joaat of a cam-shake metadata name,
    // float amplitude. G046943E0 looks the name up; an unknown name returns without effect.
    [U_SHAKE] = {0x06f1a130u, 2, 0, "SHAKE_GAMEPLAY_CAM", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x38}},
    // _FORCE_LIGHTNING_FLASH_AT_COORDS (G06BD00D0, 2E86A683986BCAC8): pos (2 slots). Fills the
    // weather system's single lightning request (RVA D0D0600..0690): one bolt per frame, the
    // last request of a frame wins. No explosion, damage or fire call on its consumer path
    // (G081EE1A0/G081EE570, re-opus-5\physics\REPORT.md 5.3); used only where a strike is
    // already allowed (>= 12 m from every protected entity).
    [U_BOLT] = {0x06fd00d0u, 2, 0, "LIGHTNING_AT", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4d}},
    // Iteration 6 (re-codex-iter6\REPORT.md 2, re-opus-6\verify6.txt: prologue, NativeTable hash ->
    // RVA, hash immediate in the body). GET_DRIVER_OF_VEHICLE (G06D993B0, 9C8175D8D69C4A3E):
    // vehicle -> the ped in the dynamic driver seat (component +40h index into +84h), which need
    // not be physical seat 0 (U_SEAT -1). _GET_DRIVER_SEAT_INDEX (G06AF5210, 6CAB093019D8AB2F):
    // vehicle -> i32. IS_THIS_MODEL_A_HELI (G06D99E10, B9874E62FB539C94): 64-bit model key -> bool.
    // IS_ENTITY_IN_AIR (G06B5BD00, B68DFF497791C813): entity -> bool. All read-only.
    [U_DRIVER] = {0x071993b0u, 2, 2, "DRIVER_OF_VEHICLE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec}},
    [U_DRIVER_SEAT] = {0x06ef5210u, 2, 1, "DRIVER_SEAT_INDEX", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x18,0x4c,0x8b,0x3d}},
    [U_IS_HELI] = {0x07199e10u, 1, 1, "IS_MODEL_A_HELI", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0x20}},
    [U_IN_AIR] = {0x06f5bd00u, 2, 1, "IN_AIR", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x81,0xec}},
    // Iteration 8 (re-codex-iter8 fx/native.tsv, re-opus-8\verify8.txt and dis8.txt: prologue,
    // NativeTable hash -> RVA, the hash movabs in the body). _START_PTFX_LOOPED_AT_COORD
    // (G06B4F030, 98DF1D7AC33CD18C): effect key, position (2), rotation (2, radians, Y->X->Z),
    // scale, then slots 6, 7, 8 (bools) and 10 -> the handle (int). SET_PARTICLE_FX_LOOPED_EVOLUTION
    // (G06B4F830, 4F05327FC98B0C76): handle, evolution key, f32 (slot 3 unread).
    // REMOVE_PARTICLE_FX (G06B4E940, 863676D6BA6A670A): handle (generation-checked in its pool).
    [U_FX_LOOP] = {0x06f4f030u, 11, 1, "FX_LOOP", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x48,0x83,0xec,0x48,0x4c,0x8b,0x3d}},
    [U_FX_EVOLVE] = {0x06f4f830u, 4, 0, "FX_EVOLVE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x2d}},
    [U_FX_KILL] = {0x06f4e940u, 2, 0, "FX_KILL", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88}},
    // Script-managed lights (re-codex-iter8\REPORT.md 2.1, ufo_natives.h UFO_VL_MGR), each under
    // the manager's lock 0E6B6F10. Create (G06C92710, 11368BCD95E31E73) -> the row index (from 0;
    // a deleted row is reused first, its old fields kept). Release (G06C92F40, F29380B47E3A6801):
    // index -> marks it deleted and dirty, returns the rows still active. Count (G06C93150,
    // 5C24185C34EB3087): the active rows. The setters write the row by index without a bound check
    // and mark it dirty: preset (G06C93AA0, u8), type (G06C93060, u8), position / direction /
    // tangent (G06C93570 / G06C93950 / G06C93440, vector), RGB (G06C931D0, vector 0..1 -> bytes),
    // intensity (G06C939C0), range (G06C93360), inner / outer angle (G06C94170 / G06C941E0,
    // radians), emitter width (G06C93870), capsule length (G06C938E0), visible (G06C93DB0, bool).
    [U_VL_CREATE] = {0x07092710u, 0, 1, "LIGHT_CREATE", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x50,0x83,0x7f}},
    [U_VL_RELEASE] = {0x07092f40u, 1, 1, "LIGHT_RELEASE", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x7f,0x48}},
    [U_VL_COUNT] = {0x07093150u, 0, 1, "LIGHT_COUNT", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x5c,0x48}},
    [U_VL_PRESET] = {0x07093aa0u, 2, 0, "LIGHT_PRESET", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89}},
    [U_VL_TYPE] = {0x07093060u, 2, 0, "LIGHT_TYPE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x42}},
    [U_VL_POS] = {0x07093570u, 3, 0, "LIGHT_POS", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_DIR] = {0x07093950u, 3, 0, "LIGHT_DIR", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_TAN] = {0x07093440u, 3, 0, "LIGHT_TAN", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_RGB] = {0x070931d0u, 3, 0, "LIGHT_RGB", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88}},
    [U_VL_POWER] = {0x070939c0u, 2, 0, "LIGHT_INTENSITY", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_RANGE] = {0x07093360u, 2, 0, "LIGHT_RANGE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_INNER] = {0x07094170u, 2, 0, "LIGHT_INNER", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4e}},
    [U_VL_OUTER] = {0x070941e0u, 2, 0, "LIGHT_OUTER", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x4e}},
    [U_VL_WIDTH] = {0x07093870u, 2, 0, "LIGHT_WIDTH", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_LENGTH] = {0x070938e0u, 2, 0, "LIGHT_LENGTH", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x46}},
    [U_VL_SHOW] = {0x07093db0u, 2, 0, "LIGHT_VISIBLE", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x44}},
    // The clock's hour (G06B14800, 3D4E6E6637D30DF7; iteration 9, re-opus-9\verify9.txt): no
    // argument, under the clock lock 0E6B6F10 the i32 at 0DCEC6E0 (the game clock 0DCEC6D0 +0x10,
    // where the clock setter G0537AFD0 stores the hour; +14 minute, +18 second) -> ret. Read-only.
    [U_CLOCK] = {0x06f14800u, 0, 1, "CLOCK_HOURS", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x29}},
    // Weather (iteration 10, ufo_natives.h UFO_WX_DARK; re-opus-10\verify10.txt), all under the lock
    // 0E6B6F10. GET_NEXT_WEATHER_TYPE_HASH_NAME (G06BC7EA0, 09D5557CAEFDE2C9): the next type's hash,
    // sign-extended. _GET_WEATHER_PERSIST_AND_OVERRIDE (G06BC9A80, 0A2C87B322A9F541): two u32
    // pointers, each zeroed, then the persisted type's and the transition target's hash (0: none).
    // _GET_WEATHER_FLAG (G06BC6450, 538F38AD956F1774): the frozen byte (_SET_WEATHER_TYPE_FROZEN).
    // SET_WEATHER_TYPE_NOW_PERSIST (G06BC52E0, 01F6A4A5A6E8B0E5): type, a1, a2, transition, f
    // seconds, a5, a6. SET_WEATHER_TYPE_OVERTIME_PERSIST (G06BCE180, B271E5BC174BBA1F): type, f
    // seconds, f return seconds.
    [U_WX_NEXT] = {0x06fc7ea0u, 0, 1, "WEATHER_NEXT", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x37}},
    [U_WX_HELD] = {0x06fc9a80u, 2, 0, "WEATHER_HELD", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x6a,0x48}},
    [U_WX_FROZEN] = {0x06fc6450u, 0, 1, "WEATHER_FROZEN", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x29}},
    [U_WX_SET] = {0x06fc52e0u, 7, 0, "WEATHER_NOW_PERSIST", {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x54,0x53,0x83,0x7f,0x10,0x00,0x48}},
    [U_WX_BACK] = {0x06fce180u, 3, 0, "WEATHER_OVERTIME_PERSIST", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0xa7}},
    // The timecycle modifier slot (iteration 12, ufo_natives.h UFO_TC_STATE; re-opus-12 verify12.txt),
    // all under the lock 0E6B6F10. GET_TIMECYCLE_MODIFIER_INDEX (G06B85DF0, 6C1D4C2C58FAC6BD): no
    // argument, current sign-extended -> ret. SET_TIMECYCLE_MODIFIER (G06B87970, DF6B189FEBC2F881):
    // the key's low 32 bits. SET_TIMECYCLE_MODIFIER_STRENGTH (G06B88150, 3AB3C0C80248B363): f32.
    // SET_TRANSITION_OUT_OF_TIMECYCLE_MODIFIER (G06B8B680, DF26AA2B44938F80): f32 seconds.
    // CLEAR_TIMECYCLE_MODIFIER (G06B84040, 29CB6E04F1C0B50D): no argument, no result.
    [U_TC_GET] = {0x06f85df0u, 0, 1, "TIMECYCLE_INDEX", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x29}},
    [U_TC_SET] = {0x06f87970u, 1, 0, "TIMECYCLE_SET", {0x55,0x48,0x89,0xe5,0x53,0x50,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x0f,0x88,0x05}},
    [U_TC_STRENGTH] = {0x06f88150u, 1, 0, "TIMECYCLE_STRENGTH", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x2a}},
    [U_TC_OUT] = {0x06f8b680u, 1, 0, "TIMECYCLE_OUT", {0x55,0x48,0x89,0xe5,0x41,0x56,0x53,0x83,0x7f,0x10,0x00,0x48,0x89,0xfb,0x78,0x41}},
    [U_TC_CLEAR] = {0x06f84040u, 0, 0, "TIMECYCLE_CLEAR", {0x83,0x7f,0x10,0x00,0x78,0x4f,0x55,0x48,0x89,0xe5,0x53,0x50,0x48,0x8d,0x1d,0xbd}},
};

// G06B85DF0 +0x1F: 48 63 05 disp32, 06B85E16 + disp = G0D79C344. G06B84040 +0x1B..+0x4A:
// mov rax,3F800000FFFFFFFFh; mov [G0BF0D480],3; mov rdi,rbx; mov [G0D79C344],rax;
// mov [G0D79C34C],-1; mov byte [G0D79C358],0.
const uint8_t ufo_tc_get_site[7]={0x48,0x63,0x05,0x2e,0x65,0xc1,0x06};
const uint8_t ufo_tc_clear_code[UFO_TC_CLEAR_LEN]={
    0x48,0xb8,0xff,0xff,0xff,0xff,0x00,0x00,0x80,0x3f,0xc7,0x05,0x11,0x94,0x38,0x05,
    0x03,0x00,0x00,0x00,0x48,0x89,0xdf,0x48,0x89,0x05,0xcb,0x82,0xc1,0x06,0xc7,0x05,
    0xc9,0x82,0xc1,0x06,0xff,0xff,0xff,0xff,0xc6,0x05,0xce,0x82,0xc1,0x06,0x00,
};
_Static_assert(0x06f85df0u+UFO_TC_GET_SITE+7+0x06c1652eu==UFO_TC_STATE, "GET reads UFO_TC_STATE+0");
_Static_assert(0x06f84040u+0x32+7+0x06c182cbu==UFO_TC_STATE &&
               0x06f84040u+0x39+10+0x06c182c9u==UFO_TC_STATE+8 &&
               0x06f84040u+0x43+7+0x06c182ceu==UFO_TC_STATE+0x14, "CLEAR writes current, target and out");

// G06785190 (ufo_natives.h UFO_VL_FLUSH): push rbp .. sub rsp, then at +0x11 the manager load
// 4C 8B 2D disp32 with 06B851A8 + disp = UFO_VL_MGR.
const uint8_t ufo_vl_flush_code[16]={0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec};
const uint8_t ufo_vl_flush_site[7]={0x4c,0x8b,0x2d,0x20,0xaf,0xf7,0x06};
_Static_assert(UFO_VL_FLUSH+UFO_VL_FLUSH_SITE+7+0x06f7af20u==UFO_VL_MGR, "the flush's manager load names UFO_VL_MGR");
// OP_VL_MOVE (ufo_natives.h UFO_VL_POOL): G06785190 067851B5..06785232, the carrier's handle from
// H+48, its pool slot (the generation check), entity +70 decoded into the S origin [rbp-50]; and
// 0678533C..067853CA, the refresh: live carrier and a row with +80 == 1, the origin re-encoded into
// +70, then [vtbl+1A8] (devirtualised to G00362840).
const uint8_t ufo_vl_task_carrier[125]={
    0x41,0x8b,0x55,0x48,0x48,0x81,0xfa,0xff,0xff,0x01,0x00,0x74,0x75,0x48,0x8b,0x0d,
    0xe7,0x6a,0x56,0x07,0x89,0xd0,0x25,0xff,0xff,0x01,0x00,0x48,0x8b,0x71,0x20,0x8b,
    0x34,0x86,0xc4,0xe2,0x48,0xf2,0x79,0x28,0x75,0x58,0x81,0xe2,0x00,0x00,0xfe,0xff,
    0x81,0xe6,0x00,0x00,0xfe,0x07,0x39,0xd6,0x75,0x48,0x48,0x8b,0x11,0x48,0x85,0xd2,
    0x74,0x40,0x0f,0xaf,0x41,0x08,0x4d,0x89,0xec,0xc5,0xfa,0x6f,0x44,0x02,0x70,0xc4,
    0xe2,0x79,0x00,0x0d,0xc3,0x5c,0x32,0x03,0x48,0x8d,0x0c,0x02,0xb0,0x01,0x48,0x89,
    0x4d,0xd0,0x48,0x89,0x45,0xc8,0xc5,0xf1,0x72,0xe1,0x10,0xc5,0xf8,0x5b,0xc9,0xc4,
    0xe2,0x79,0x98,0x0d,0x53,0x69,0x32,0x03,0xc5,0xf8,0x29,0x4d,0xb0,
};
const uint8_t ufo_vl_task_refresh[142]={
    0x44,0x84,0x6d,0xc8,0x4d,0x89,0xe5,0x0f,0x84,0xc8,0x00,0x00,0x00,0x48,0x8b,0x5d,
    0xd0,0x66,0x83,0xbb,0xc0,0x00,0x00,0x00,0x0a,0x0f,0x84,0x32,0x03,0x00,0x00,0xc4,
    0xe2,0x79,0x18,0x05,0xa0,0x8c,0x4f,0x03,0xc4,0xe2,0x79,0x18,0x15,0x6f,0x4f,0x4f,
    0x03,0xc5,0xf8,0x28,0x5d,0xb0,0x48,0x8d,0x0d,0xc7,0xd4,0xbd,0xf9,0x48,0x89,0xdf,
    0xc5,0xf8,0x53,0xc8,0xc4,0xe2,0x71,0xbc,0xd0,0xc4,0xe2,0x71,0x98,0xd1,0xc5,0xe8,
    0x59,0xcb,0xc4,0xe3,0x79,0x08,0xc9,0x03,0xc4,0xe2,0x71,0xac,0xc3,0xc5,0xfa,0x5b,
    0xc9,0xc4,0xe3,0x61,0x0c,0xc0,0x03,0xc5,0xf1,0x6b,0xc9,0xc4,0xe3,0x79,0x21,0xc1,
    0x30,0xc5,0xf8,0x11,0x43,0x70,0x48,0x8b,0x03,0x48,0x8b,0x80,0xa8,0x01,0x00,0x00,
    0x48,0x39,0xc8,0x0f,0x85,0x26,0x03,0x00,0x00,0xe8,0x76,0xd4,0xbd,0xf9,
};
const uint8_t ufo_vl_qmask[16]={0x00,0x00,0x0c,0x0d,0x00,0x00,0x0e,0x0f,0x00,0x00,0x0c,0x0d,0x00,0x00,0x0e,0x0f};
const uint8_t ufo_vl_qscale[16]={0x00,0x00,0x00,0x42,0x00,0x00,0x00,0x42,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
// The pool load at +0x32 (48 8B 0D disp32, inside the carrier block) names UFO_VL_POOL.
_Static_assert(UFO_VL_FLUSH+0x32+7+0x07566ae7u==UFO_VL_POOL, "the task's carrier pool is UFO_VL_POOL");

const UfoHashSite ufo_hash_sites[UFO_HASH_SITES] = {
    {U_FX_LOOP,0x0e4,{0x48,0xb9,0x8c,0xd1,0x3c,0xc3,0x7a,0x1d,0xdf,0x98}},
    {U_FX_EVOLVE,0x040,{0x48,0xb9,0x76,0x0c,0x8b,0xc9,0x7f,0x32,0x05,0x4f}},
    {U_FX_KILL,0x0b1,{0x48,0xb9,0x0a,0x67,0x6a,0xba,0xd6,0x76,0x36,0x86}},
    {U_VL_CREATE,0x2a6,{0x48,0xb9,0x73,0x1e,0xe3,0x95,0xcd,0x8b,0x36,0x11}},
    {U_VL_RELEASE,0x091,{0x48,0xb9,0x01,0x68,0x3a,0x7e,0xb4,0x80,0x93,0xf2}},
    {U_VL_COUNT,0x06e,{0x48,0xb9,0x87,0x30,0xeb,0x34,0x5c,0x18,0x24,0x5c}},
    {U_VL_PRESET,0x069,{0x48,0xb9,0xfe,0xa7,0xe8,0xf7,0x0f,0xdb,0x21,0x03}},
    {U_VL_TYPE,0x055,{0x48,0xb9,0xa0,0x5a,0x6f,0x12,0x48,0xf6,0x8a,0x87}},
    {U_VL_POS,0x059,{0x48,0xb9,0xbe,0xcc,0x8b,0xf8,0xdf,0xb7,0xe1,0x6d}},
    {U_VL_DIR,0x059,{0x48,0xb9,0xd2,0xc3,0x51,0x0b,0xe3,0xcc,0xba,0xc0}},
    {U_VL_TAN,0x059,{0x48,0xb9,0xc6,0x57,0x5f,0x01,0x05,0x92,0x68,0x36}},
    {U_VL_RGB,0x097,{0x48,0xb9,0x19,0xd5,0xc9,0x24,0xac,0x1f,0xc7,0x35}},
    {U_VL_POWER,0x059,{0x48,0xb9,0x88,0xa9,0x18,0x20,0x8d,0xed,0xc8,0x30}},
    {U_VL_RANGE,0x059,{0x48,0xb9,0x4e,0xe6,0xe2,0xfd,0x33,0xde,0xb0,0x7e}},
    {U_VL_INNER,0x061,{0x48,0xb9,0x80,0xdb,0x59,0x77,0x3d,0x5b,0xed,0x58}},
    {U_VL_OUTER,0x061,{0x48,0xb9,0xca,0x53,0xfa,0xb0,0x46,0x56,0x91,0x7f}},
    {U_VL_WIDTH,0x059,{0x48,0xb9,0xdd,0x28,0x50,0x57,0x49,0xa7,0xe1,0x96}},
    {U_VL_LENGTH,0x059,{0x48,0xb9,0x24,0x10,0x38,0x18,0xa4,0x96,0x16,0xf0}},
    {U_VL_SHOW,0x057,{0x48,0xb9,0x6f,0x51,0x36,0x89,0x1f,0x67,0x98,0xe9}},
    {U_CLOCK,0x03c,{0x48,0xb9,0xf7,0x0d,0xd3,0x37,0x66,0x6e,0x4e,0x3d}},
    {U_WX_NEXT,0x04a,{0x48,0xb9,0xc9,0xe2,0xfd,0xae,0x7c,0x55,0xd5,0x09}},
    {U_WX_HELD,0x07c,{0x48,0xb9,0x41,0xf5,0xa9,0x22,0xb3,0x87,0x2c,0x0a}},
    {U_WX_FROZEN,0x03c,{0x48,0xb9,0x74,0x17,0x6f,0x95,0xad,0x38,0x8f,0x53}},
    {U_WX_SET,0x1aa,{0x48,0xb9,0xe5,0xb0,0xe8,0xa6,0xa5,0xa4,0xf6,0x01}},
    {U_WX_BACK,0x0bd,{0x48,0xb9,0x1f,0xba,0x4b,0x17,0xbc,0xe5,0x71,0xb2}},
    {U_TC_GET,0x03c,{0x48,0xb9,0xbd,0xc6,0xfa,0x58,0x2c,0x4c,0x1d,0x6c}},
    {U_TC_SET,0x11b,{0x48,0xb9,0x81,0xf8,0xc2,0xeb,0x9f,0x18,0x6b,0xdf}},
    {U_TC_STRENGTH,0x03d,{0x48,0xb9,0x63,0xb3,0x48,0x02,0xc8,0xc0,0xb3,0x3a}},
    {U_TC_OUT,0x054,{0x48,0xb9,0x80,0x8f,0x93,0x44,0x2b,0xaa,0x26,0xdf}},
    {U_TC_CLEAR,0x058,{0x48,0xb9,0x0d,0xb5,0xc0,0xf1,0x04,0x6e,0xcb,0x29}},
};
_Static_assert(U_VL_FIRST==U_FXL_LAST+1 && U_CLOCK==U_VL_LAST+1 && U_WX_FIRST==U_CLOCK+1 &&
               U_WX_LAST==U_WX_FIRST+4 && U_TC_FIRST==U_WX_LAST+1 && U_TC_LAST==U_TC_FIRST+4 &&
               U_COUNT==U_TC_LAST+1 && U_COUNT==122 && UFO_HASH_SITES==30,
               "the optional handlers come last, in hash-site order");

// The optional group a handler belongs to: its flag, and what goes off without it.
static bool *optional_group(UfoNative *n, int id, const char **what) {
    if (id>=U_TC_FIRST) { *what="timecycle (daytime fog)"; return &n->tc_ok; }
    if (id>=U_WX_FIRST) { *what="weather (daytime overcast)"; return &n->wx_ok; }
    if (id>=U_CLOCK) { *what="clock (day band)"; return &n->clock_ok; }
    if (id>=U_VL_FIRST) { *what="managed lights"; return &n->vl_ok; }
    *what="looped effects";
    return &n->fxl_ok;
}

// Read-only queries that a scan may serve from its memo. Everything else always runs live.
static bool memo_ok(UfoId id) {
    switch (id) {
    case U_PLAYER: case U_EXISTS: case U_DEAD: case U_MISSION: case U_DRIVE: case U_POS: case U_ROT:
    case U_MODEL: case U_INTERIOR: case U_VALID: case U_SEAT: case U_SEATS: case U_PASSENGERS:
    case U_RIDING: case U_PARTNER: case U_LAST: case U_PREV: case U_COP: case U_COMBAT:
    case U_PERSIST: case U_PERSONAL: case U_WANTED: case U_VCLASS: case U_SIREN: case U_LAW:
    case U_DRIVER: case U_DRIVER_SEAT: case U_IS_HELI: case U_IN_AIR:
        return true;
    default:
        return false;
    }
}

// Owned by the single worker thread that issues every native call.
#define MEMO_MAX 1024
#define MEMO_PENDING 256
static struct {
    int count, pending;
    struct { UfoId id; int argc; uint64_t args[UFO_BATCH_ARGS], ret[3]; } e[MEMO_MAX];
    UfoCall p[MEMO_PENDING];
    int near_count[2];
    bool near_valid[2];
    Guid near[2][UFO_LIMIT];
} memo;

static bool memo_same(UfoId id, int argc, const uint64_t *a, UfoId id2, int argc2, const uint64_t *b) {
    return id==id2 && argc==argc2 && !memcmp(a,b,argc*sizeof(uint64_t));
}

bool ufo_current(const UfoNative *n) {
    return n->pid > 0 && phone_game_pid()==n->pid && phone_game_supported()==1 &&
           (phone_host_caps() & PH_CAP_NATIVE);
}

static bool cancelled(const UfoNative *n) {
    return !n->cleanup && n->cancel && atomic_load(n->cancel);
}

// Every read and write of the game's memory goes in pieces within one 4 KiB game page (as
// phoned's own transfers do, copy_bounds.h). The PS5 payload SDK's kernel_proc_copyin / copyout (crt1.o)
// try mdbg first; when that fails they walk the game's page tables (kernel_proc_getpaddr: the
// rest of a 4 KiB page, 2 MiB on a large page) and copy through the DMAP, but clamp each piece to
// the whole length instead of what is left (cmp r15,rbx; cmovae r15,rbx): from the second page
// on a copy moves `size` bytes, so it runs past both buffers by the first piece. PID 178
// (iteration 6): a 46-48 record batch at ufo.batch+0 (0x103cebb360, 0xCA0 bytes short of a page)
// wrote 0x103cebd000-0x103cebe000 from beyond its local buffer, the marker descriptor and every
// marker struct (payload=0 on all 11 sorties, _CREATE_MARKER 0, the pool untouched), and reading
// it back overran that buffer. Within one page the SDK makes one copy of exactly `size` bytes
// (the local side is the kernel's copyin / copyout, any range).
static bool game_copy(uint64_t addr, void *data, uint32_t size, bool write) {
    uint8_t *p=data;
    if (!size) return false;
    while (size) {
        uint32_t piece=0x1000u-(uint32_t)(addr&0xfff);
        if (piece>size) piece=size;
        if ((write ? phone_game_write(addr,p,piece) : phone_game_read(addr,p,piece))!=PHONE_GAME_OK) return false;
        addr+=piece;
        p+=piece;
        size-=piece;
    }
    return true;
}

static bool game_write(uint64_t addr, const void *data, uint32_t size) {
    return game_copy(addr,(void *)data,size,true);
}

bool ufo_read(UfoNative *n, uint64_t addr, void *data, uint32_t size) {
    return !cancelled(n) && ufo_current(n) && addr >= 0x400000 &&
           addr <= UINT64_C(0x7fffffffffff)-size && game_copy(addr,data,size,false);
}

bool ufo_write(UfoNative *n, unsigned off, const void *data, uint32_t size) {
    return !cancelled(n) && n->verified && n->scratch && off<4096 && size<=4096-off &&
           ufo_current(n) && game_write(n->scratch+off,data,size);
}

bool ufo_poke(UfoNative *n, uint64_t addr, const void *data, uint32_t size) {
    uint8_t back[8];
    return !cancelled(n) && n->verified && size>=4 && size<=8 && !(addr&3) && (addr>>12)==((addr+size-1)>>12) &&
           ufo_current(n) && addr>=0x400000 && addr<=UINT64_C(0x7fffffffffff)-size &&
           game_write(addr,data,size) && game_copy(addr,back,size,false) && !memcmp(back,data,size);
}

static bool expected(int i, const uint8_t *code) {
    const UfoHandler *h=&ufo_handlers[i];
    if (!memcmp(h->code,code,16)) return true;
    if (i!=U_POS || code[0]!=0xe9 || code[5]!=0x90 || memcmp(h->code+6,code+6,10)) return false;
    int32_t rel;
    memcpy(&rel,code+1,4);
    return (int64_t)h->va+5+rel==0x805ae100;
}

bool ufo_ready(UfoNative *n) {
    if (!n->pid) n->pid=phone_game_pid();
    if (!ufo_current(n) || n->rejected || cancelled(n)) return false;
    if (n->verified) return true;
#ifndef UFO_DESKTOP
    if (!phone_syms_ready()) return false;
    if (phone_sym("PLAYER_PED_ID")!=ufo_handlers[U_PLAYER].va ||
        phone_sym("REQUEST_MODEL")!=ufo_handlers[U_REQUEST].va ||
        phone_sym("HAS_MODEL_LOADED")!=ufo_handlers[U_LOADED].va ||
        phone_sym("SET_MODEL_AS_NO_LONGER_NEEDED")!=ufo_handlers[U_RELEASE].va ||
        phone_sym("DELETE_PED")!=0x7033b20) {
        phone_log("UFO: SDK symbol mismatch for pid %d",n->pid);
        n->rejected=true;
        return false;
    }
#endif
    n->ctl=fb_ctl();
    if (!n->ctl) return false;
    n->fxl_ok=n->vl_ok=n->clock_ok=n->wx_ok=n->tc_ok=true;
    for (int i=0;i<U_COUNT;i++) {
        uint8_t code[16];
        const UfoHandler *h=&ufo_handlers[i];
        if (!ufo_read(n,h->va,code,16)) return false;
        if (expected(i,code)) continue;
        // An optional group (iteration 8, 9, 10, 12) only turns its own path off.
        if (i>=U_FXL_FIRST) {
            const char *what;
            *optional_group(n,i,&what)=false;
            phone_log("UFO: %s at %08x changed, %s off",h->name,h->va,what);
            continue;
        }
        phone_log("UFO: refusing PID %d, %s at %08x changed",n->pid,h->name,h->va);
        n->rejected=true;
        return false;
    }
    for (int i=0;i<UFO_HASH_SITES;i++) {
        const UfoHashSite *s=&ufo_hash_sites[i];
        uint8_t code[10];
        if (!ufo_read(n,ufo_handlers[s->id].va+s->off,code,10)) return false;
        if (memcmp(code,s->code,10)) {
            const char *what;
            *optional_group(n,s->id,&what)=false;
            phone_log("UFO: %s hash at %08x+%x changed, %s off",ufo_handlers[s->id].name,ufo_handlers[s->id].va,s->off,what);
        }
    }
    // The managed lights' engine task (iteration 9): without it the beams wait for the engine.
    uint8_t task[UFO_VL_FLUSH_SITE+7];
    if (!ufo_read(n,UFO_VL_FLUSH,task,sizeof task)) return false;
    n->flush_ok=n->vl_ok && !memcmp(task,ufo_vl_flush_code,16) &&
                !memcmp(task+UFO_VL_FLUSH_SITE,ufo_vl_flush_site,sizeof ufo_vl_flush_site);
    if (n->vl_ok && !n->flush_ok) phone_log("UFO: managed-light task at %08x changed, flush off",UFO_VL_FLUSH);
    // The carrier move on top of it (iteration 11): the task's carrier and refresh blocks and the
    // encoding's constants as this build has them, else the beams keep the carrier where it is.
    n->move_ok=false;
    if (n->flush_ok) {
        uint8_t a[UFO_VL_CARRIER_LEN], b[UFO_VL_REFRESH_LEN], mask[16], scale[16];
        float q32=0, q1=0;
        if (!ufo_read(n,UFO_VL_FLUSH+UFO_VL_CARRIER_AT,a,sizeof a) ||
            !ufo_read(n,UFO_VL_FLUSH+UFO_VL_REFRESH_AT,b,sizeof b) || !ufo_read(n,UFO_VL_QMASK,mask,16) ||
            !ufo_read(n,UFO_VL_QSCALE,scale,16) || !ufo_read(n,UFO_VL_Q32,&q32,4) || !ufo_read(n,UFO_VL_Q1,&q1,4))
            return false;
        n->move_ok=!memcmp(a,ufo_vl_task_carrier,sizeof a) && !memcmp(b,ufo_vl_task_refresh,sizeof b) &&
                   !memcmp(mask,ufo_vl_qmask,16) && !memcmp(scale,ufo_vl_qscale,16) &&
                   q32==UFO_VL_SECTOR && q1==1.0f;
        if (!n->move_ok) phone_log("UFO: managed-light carrier blocks at %08x changed, carrier move off",UFO_VL_FLUSH);
    }
    // The timecycle slot (iteration 12): read directly (ufo_core.c tc_read), so both of its readers
    // and writers must name UFO_TC_STATE in this build, else no fog.
    if (n->tc_ok) {
        uint8_t get[7], clear[UFO_TC_CLEAR_LEN];
        if (!ufo_read(n,ufo_handlers[U_TC_GET].va+UFO_TC_GET_SITE,get,sizeof get) ||
            !ufo_read(n,ufo_handlers[U_TC_CLEAR].va+UFO_TC_CLEAR_AT,clear,sizeof clear)) return false;
        n->tc_ok=!memcmp(get,ufo_tc_get_site,sizeof get) && !memcmp(clear,ufo_tc_clear_code,sizeof clear);
        if (!n->tc_ok) phone_log("UFO: timecycle slot reads at %08x/%08x changed, timecycle (daytime fog) off",
                                 ufo_handlers[U_TC_GET].va,ufo_handlers[U_TC_CLEAR].va);
    }
    n->scratch=phone_data_alloc("ufo.scratch",4096);
    if (n->scratch<0x400000 || (n->scratch&15) || !ufo_current(n)) {
        phone_log("UFO: scratch allocation unavailable");
        return false;
    }
    // A separate record area lets one round trip carry UFO_BATCH_MAX calls.
    n->batch_va=phone_data_alloc("ufo.batch",UFO_BATCH_BYTES);
    n->batch_cap=UFO_BATCH_MAX;
    if (n->batch_va<0x400000 || (n->batch_va&15)) {
        phone_log("UFO: batch area unavailable, %d records per round trip",UFO_BATCH_SCRATCH);
        n->batch_va=n->scratch+S_BATCH;
        n->batch_cap=UFO_BATCH_SCRATCH;
    }
    // The flight's clearance probes write their results here (UFO_CLEAR_BYTES). Optional: without
    // it the saucer keeps its cruise height only.
    n->clear_va=phone_data_alloc("ufo.clear",UFO_CLEAR_BYTES);
    if (n->clear_va<0x400000 || (n->clear_va&15)) {
        phone_log("UFO: clearance area unavailable (%llx), cruise height only",(unsigned long long)n->clear_va);
        n->clear_va=0;
    }
    uint64_t code_va=phone_code_alloc(UFO_THUNK_TAG,(uint32_t)sizeof g_ufo_vmthunk_code,0);
    if (code_va<0x400000 || (code_va&15) ||
        phone_code_write(UFO_THUNK_TAG,0,g_ufo_vmthunk_code,(uint32_t)sizeof g_ufo_vmthunk_code,NULL)!=PH_CODE_OK ||
        !ufo_current(n)) {
        phone_log("UFO: vmthunk code allocation/write unavailable");
        return false;
    }
    n->thunk_va=code_va;
    n->verified=true;
    phone_log("UFO: verified %d handlers, PID %d, vmthunk %llx (%u B), looped effects %s, managed lights %s, "
              "flush %s, carrier move %s, clock %s, weather %s, timecycle %s",
              U_COUNT,n->pid,(unsigned long long)n->thunk_va,(unsigned)sizeof g_ufo_vmthunk_code,
              n->fxl_ok ? "on" : "off",n->vl_ok ? "on" : "off",n->flush_ok ? "on" : "off",n->move_ok ? "on" : "off",
              n->clock_ok ? "on" : "off",n->wx_ok ? "on" : "off",n->tc_ok ? "on" : "off");
    return true;
}

bool ufo_invoke(UfoNative *n, UfoId id, void *out, const uint64_t *args, int count) {
    if ((unsigned)id>=U_COUNT || !n->verified || !ufo_current(n)) return false;
    const UfoHandler *h=&ufo_handlers[id];
    if (count!=h->in || (h->out!=0)!=(out!=NULL) || (!n->sid && id!=U_PLAYER)) return false;
    if (n->memo && !n->memo_hold && memo_ok(id) && count<=UFO_BATCH_ARGS) {
        if (n->owner_lost || cancelled(n)) return false;
        for (int i=0;i<memo.count;i++) {
            if (!memo_same(id,count,args,memo.e[i].id,memo.e[i].argc,memo.e[i].args)) continue;
            memcpy(out,memo.e[i].ret,h->out*sizeof(uint64_t));
            return true;
        }
        n->memo_missed=true;
        for (int i=0;i<memo.pending;i++)
            if (memo_same(id,count,args,memo.p[i].id,memo.p[i].argc,memo.p[i].args)) return false;
        if (memo.pending<MEMO_PENDING) {
            UfoCall *c=&memo.p[memo.pending++];
            *c=(UfoCall){.id=id,.argc=count};
            memcpy(c->args,args,count*sizeof(uint64_t));
        }
        return false;
    }
    uint64_t ret[3]={0};
    unsigned flags=PHONE_NATIVE_ANY_TIME | PHONE_NATIVE_WAIT(1);
    // The managed lights have no owning script (any thread may hide and release a row); a looped
    // effect is asked to stop from whatever script answers (at worst a no-op).
    bool retry=n->cleanup && (id==U_DELETE || id==U_ABORT || id==U_GRAB || id==U_GRAVITY ||
                              id==U_VEH_GRAVITY || id==U_VL_SHOW || id==U_VL_RELEASE || id==U_VL_COUNT ||
                              id==U_FX_STOP || id==U_FX_KILL);
    bool audio=id>=U_BANK && id<=U_SOUND_FREE;
    if (audio && n->audio_timeout && id!=U_STOP && id!=U_SOUND_FREE && id!=U_BANK_FREE) return false;
    if ((n->owner_lost && !retry) || cancelled(n)) return false;
    unsigned sid=n->owner_lost ? 0 : n->sid;
    int rc;
    for (int attempt=0;;attempt++) {
        // BUSY: phoned's 16-entry queue was full and the call was not queued. Ask again.
        n->calls++;
        rc=phone_native(h->va,args,count,ret,flags|PHONE_NATIVE_SCRIPT(sid));
        if (rc!=PHONE_NATIVE_BUSY || attempt>=3 || cancelled(n)) break;
        n->busy_retries++;
        struct timespec delay={0,15000000L};
        nanosleep(&delay,NULL);
    }
    if (rc==PHONE_NATIVE_TIMEOUT && sid) {
        if (audio) n->audio_timeout=true;
        if (!audio || n->cleanup) n->owner_lost=true;
        if (retry && ufo_current(n)) {
            phone_log("UFO: owner %u timed out, retry %s once unpinned",sid,h->name);
            n->calls++;
            rc=phone_native(h->va,args,count,ret,flags);
        }
    }
    if (rc!=PHONE_NATIVE_OK || !ufo_current(n)) {
        phone_log("UFO: %s sid %u status %d",h->name,n->sid,rc);
        return false;
    }
    if (h->out) memcpy(out,ret,h->out*sizeof(uint64_t));
    return true;
}

static bool invoke_thunk(UfoNative *n, const char *label, const uint64_t *args, int argc, uint64_t ret[3]) {
    if (!n->verified || !n->thunk_va || !n->sid || !ufo_current(n)) return false;
    if (n->owner_lost || cancelled(n)) return false;
    memset(ret,0,3*sizeof(uint64_t));
    unsigned flags=PHONE_NATIVE_ANY_TIME | PHONE_NATIVE_WAIT(1) | PHONE_NATIVE_SCRIPT(n->sid);
    int rc;
    for (int attempt=0;;attempt++) {
        n->calls++;
        rc=phone_native(n->thunk_va,args,argc,ret,flags);
        if (rc!=PHONE_NATIVE_BUSY || attempt>=3 || cancelled(n)) break;
        n->busy_retries++;
        struct timespec delay={0,15000000L};
        nanosleep(&delay,NULL);
    }
    if (rc==PHONE_NATIVE_TIMEOUT) n->owner_lost=true;
    if (rc!=PHONE_NATIVE_OK || !ufo_current(n)) {
        phone_log("UFO: thunk %s sid %u status %d",label,n->sid,rc);
        return false;
    }
    return true;
}

static int story_thread(UfoNative *n);

// The story thread (root program story000) runs every frame for the whole session, and the
// phone controller resolves only on it. PID 178 04:56:00: after a pause, one round-trip
// sample (sid 7 119 ms, sid 25 56 ms) bound sid 25, which has no phone ("reason=root") and
// took 11.6 s a scan. So the pin ranks every responsive script: answering within PIN_SLOW
// first, then a story-rooted thread (read on the thread, OP_CHASE), then the previous owner,
// then the fastest. A fast story thread is taken at once.
#define PIN_SLOW 0.3
bool ufo_pin(UfoNative *n) {
    uint32_t seen[8], probe[2], list[9], prev=n->sid ? n->sid : n->last_sid, best=0;
    int count=0, best_rank=-1, best_story=0;
    double best_rtt=0;
    Guid p;
    n->owner_lost=false;
    n->sid=0;
    if (!CALL(n,U_PLAYER,&p) || !present(p) ||
        !ufo_read(n,n->ctl+FB_NC_WHO,probe,sizeof probe) ||
        !ufo_read(n,n->ctl+FB_NC_SEEN,seen,sizeof seen)) return false;
    // FB_NC_WHO: the last caller (status 2 = done); FB_NC_SEEN[i]: the last sid with sid&7 == i.
    if (probe[0] && probe[0]<=UINT16_MAX && probe[1]==2) list[count++]=probe[0];
    for (int i=0;i<8;i++) {
        uint32_t sid=seen[i];
        if (!sid || sid>UINT16_MAX || (sid&7)!=(unsigned)i || (count && sid==list[0])) continue;
        list[count++]=sid;
    }
    for (int i=1;i<count;i++) if (list[i]==prev) { list[i]=list[0]; list[0]=prev; break; }
    for (int i=0;i<count;i++) {
        uint32_t sid=list[i], check[2];
        n->sid=sid;
        n->owner_lost=false;
        Guid again;
        double t0=ufo_now();
        bool ok=CALL(n,U_PLAYER,&again) && same(p,again);
        double rtt=ufo_now()-t0;
        if (ok && ufo_read(n,n->ctl+FB_NC_WHO,check,sizeof check) && check[0]==sid && check[1]==2) {
            int story=story_thread(n);
            if (!n->owner_lost && story>=0) {
                bool fast=rtt<=PIN_SLOW;
                int rank=fast*4+story*2+(sid==prev);
                if (rank>best_rank || (rank==best_rank && rtt<best_rtt)) {
                    best=sid; best_rtt=rtt; best_rank=rank; best_story=story;
                }
                if (fast && story) break;
            }
        }
        if (cancelled(n) || !ufo_current(n)) break;
    }
    n->owner_lost=false;
    n->sid=best;
    n->pin_slow=best && best_rtt>PIN_SLOW;
    if (!best) {
        phone_log("UFO: no responsive script owner");
        return false;
    }
    if (best!=n->last_sid || n->pin_slow)
        phone_log("UFO: owner %u story=%d rtt_ms=%d prev=%u candidates=%d%s",best,best_story,
                  (int)(best_rtt*1000+0.5),prev,count,n->pin_slow ? " slow" : "");
    n->last_sid=best;
    return true;
}

// FB_NC_WHO: the script that ran the last native call (who[0]) and its status (who[1], 2 = done).
bool ufo_last_caller(UfoNative *n, uint32_t who[2]) {
    return ufo_read(n,n->ctl+FB_NC_WHO,who,2*sizeof who[0]);
}

bool ufo_vec(UfoNative *n, UfoId id, Guid g, Vec *v) {
    if (!CALL(n,id,v,G(g),id==U_ROT ? 2 : 0)) return false;
    v->pad=0;
    return fabsf(v->x)<100000 && fabsf(v->y)<100000 && fabsf(v->z)<100000;
}

static int nearby_live(UfoNative *n, UfoId id, Guid player, Guid out[UFO_LIMIT], const char *kind);

// A scan replays its decisions several times against the memo; list the area once per scan.
static int nearby_common(UfoNative *n, UfoId id, Guid player, Guid out[UFO_LIMIT], const char *kind) {
    int k=id==U_PEDS;
    if (!n->memo) return nearby_live(n,id,player,out,kind);
    if (!memo.near_valid[k]) {
        memo.near_count[k]=nearby_live(n,id,player,memo.near[k],kind); // a failure is kept too
        memo.near_valid[k]=true;
    }
    if (memo.near_count[k]<0) return -1;
    memcpy(out,memo.near[k],memo.near_count[k]*sizeof(Guid));
    return memo.near_count[k];
}

static int nearby_live(UfoNative *n, UfoId id, Guid player, Guid out[UFO_LIMIT], const char *kind) {
    struct Header {
        uint64_t type;
        uint32_t count, capacity, stride, flags;
        uint64_t layout, element;
    } h={0};
    _Static_assert(sizeof h==0x28, "VM array");
    const UfoHandler *uh=&ufo_handlers[id];
    uint64_t args[7]={UFO_OP_NEARBY, uh->va, uh->in, G(player), n->scratch, 0};
    uint64_t ret[3]={0};
    const char *step=NULL;
    int count=0;
    if (!invoke_thunk(n,kind,args,7,ret)) step="thunk";
    else if ((ret[1]>>32)!=1) {
        ufo_read(n,n->scratch+S_VM_HDR,&h,sizeof h);
        step=ret[1]==2 ? "header" : "null";
    } else {
        uint32_t got=(uint32_t)(ret[1]&0xffffffffu);
        if (got>UFO_LIMIT) step="count";
        else {
            count=(int)got;
            if (count && !ufo_read(n,n->scratch+S_VM_DATA,out,count*sizeof(Guid))) step="data.read";
        }
    }
    if (!step) return count;
    double now=ufo_now();
    if (!n->near_step || strcmp(n->near_step,step) || now>=n->next_near_log) {
        n->near_step=step;
        n->next_near_log=now+10;
        phone_log("UFO: %s sid=%u step=%s ptr=%llx ret1=%llx type=%llx element=%llx "
                  "count=%u capacity=%u stride=%u flags=%08x",
                  kind,n->sid,step,(unsigned long long)ret[0],(unsigned long long)ret[1],
                  (unsigned long long)h.type,(unsigned long long)h.element,
                  h.count,h.capacity,h.stride,h.flags);
    }
    return -1;
}

int ufo_nearby(UfoNative *n, Guid player, Guid vehicles[UFO_LIMIT]) {
    return nearby_common(n,U_NEAR,player,vehicles,"nearby_veh");
}

int ufo_nearby_peds(UfoNative *n, Guid player, Guid peds[UFO_LIMIT]) {
    return nearby_common(n,U_PEDS,player,peds,"nearby_ped");
}

int ufo_batch_cap(const UfoNative *n) {
    return n->batch_cap>0 ? n->batch_cap : UFO_BATCH_SCRATCH;
}

// The clearance probes' hit words set to UINT32_MAX (not written by the result), the rest 0.
bool ufo_clear_reset(UfoNative *n) {
    uint32_t init[UFO_CLEAR_BYTES/4]={0};
    for (unsigned i=0;i<UFO_CLEAR_PROBES;i++) init[i*16]=UINT32_MAX;
    return n->clear_va && !cancelled(n) && ufo_current(n) && game_write(n->clear_va,init,sizeof init);
}

static bool write_batch(UfoNative *n, const void *data, uint32_t size) {
    if (n->batch_va==n->scratch+S_BATCH || !n->batch_va) return ufo_write(n,S_BATCH,data,size);
    return !cancelled(n) && n->verified && size<=UFO_BATCH_BYTES && ufo_current(n) &&
           game_write(n->batch_va,data,size);
}

bool ufo_batch(UfoNative *n, const UfoCall *calls, int count, uint64_t ret[][3]) {
    static uint8_t rec[UFO_BATCH_MAX*S_BATCH_REC];
    if (!n->batch_va && n->scratch) n->batch_va=n->scratch+S_BATCH;
    if (count<1 || count>ufo_batch_cap(n) || !n->verified || !n->scratch) return false;
    memset(rec,0,count*S_BATCH_REC);
    for (int i=0;i<count;i++) {
        const UfoCall *c=&calls[i];
        if ((unsigned)c->id>=U_COUNT || c->argc!=ufo_handlers[c->id].in || c->argc>UFO_BATCH_ARGS ||
            (c->chain && (!i || c->argc<1))) return false;
        uint64_t va=ufo_handlers[c->id].va;
        uint32_t argc=(uint32_t)c->argc, chain=c->chain ? 1 : 0;
        memcpy(rec+i*S_BATCH_REC,&va,8);
        memcpy(rec+i*S_BATCH_REC+8,&argc,4);
        memcpy(rec+i*S_BATCH_REC+12,&chain,4);
        memcpy(rec+i*S_BATCH_REC+0x10,c->args,c->argc*sizeof(uint64_t));
        _Static_assert(0x10+UFO_BATCH_ARGS*8==0x80 && S_BATCH_REC==0xA0, "ufo_vmthunk.S record layout");
    }
    uint64_t args[3]={UFO_OP_BATCH, n->batch_va, (uint64_t)count}, r[3];
    if (!write_batch(n,rec,count*S_BATCH_REC) || !invoke_thunk(n,"batch",args,3,r)) return false;
    n->batches++;
    if (r[0]!=(uint64_t)count || r[1]!=1) {
        phone_log("UFO: batch ran %llu of %d",(unsigned long long)r[0],count);
        return false;
    }
    bool old=n->cleanup;
    n->cleanup=true; // the calls ran: always collect their results
    bool ok=ufo_read(n,n->batch_va,rec,count*S_BATCH_REC);
    n->cleanup=old;
    if (!ok) return false;
    for (int i=0;i<count;i++) {
        uint64_t done;
        memcpy(&done,rec+i*S_BATCH_REC+0x98,8);
        if (done!=1) return false;
        memcpy(ret[i],rec+i*S_BATCH_REC+0x80,3*sizeof(uint64_t));
    }
    return true;
}

void ufo_memo_begin(UfoNative *n) {
    memo.count=memo.pending=0;
    memo.near_valid[0]=memo.near_valid[1]=false;
    n->memo=true;
    n->memo_missed=false;
    n->memo_hold=0;
}

// Fetch every queued miss: one OP_BATCH round trip per 22. -1 if a batch failed or the memo is full.
int ufo_memo_flush(UfoNative *n) {
    int fetched=0;
    n->memo_missed=false;
    while (memo.pending>0) {
        int cap=ufo_batch_cap(n);
        int k=memo.pending<cap ? memo.pending : cap;
        uint64_t ret[UFO_BATCH_MAX][3];
        if (memo.count+k>MEMO_MAX || !ufo_batch(n,memo.p,k,ret)) {
            memo.pending=0;
            return -1;
        }
        for (int i=0;i<k;i++) {
            memo.e[memo.count].id=memo.p[i].id;
            memo.e[memo.count].argc=memo.p[i].argc;
            memcpy(memo.e[memo.count].args,memo.p[i].args,sizeof memo.p[i].args);
            memcpy(memo.e[memo.count].ret,ret[i],sizeof ret[i]);
            memo.count++;
        }
        memmove(memo.p,memo.p+k,(memo.pending-k)*sizeof(UfoCall));
        memo.pending-=k;
        fetched+=k;
    }
    return fetched;
}

void ufo_memo_end(UfoNative *n) {
    n->memo=n->memo_missed=false;
    n->memo_hold=0;
    memo.count=memo.pending=0;
    memo.near_valid[0]=memo.near_valid[1]=false;
}

bool ufo_resolve_task(UfoNative *n) {
    // Active-frame 0x5A3 verification executes atomically inside OP_SPAWN on the live script thread.
    return n->verified && n->thunk_va>=0x400000;
}

bool ufo_spawn(UfoNative *n, Vec at, uint64_t *task) {
    uint64_t args[6]={UFO_OP_SPAWN, ufo_handlers[U_CREATE].va, UFO_MODEL64, V(at), n->scratch};
    uint64_t ret[3]={0}, aux[2]={0};
    *task=0;
    n->task_desc=0;
    if (!invoke_thunk(n,"spawn",args,6,ret)) return false;
    if ((ret[1]>>32)!=1 || ret[0]<0x400000 || (ret[0]&7)) {
        phone_log("UFO: spawn thunk failed ptr=%llx status=%llx",
                  (unsigned long long)ret[0],(unsigned long long)ret[1]);
        return false;
    }
    if (!ufo_read(n,n->scratch+S_VM_AUX,aux,sizeof aux) || aux[0]<0x400000) {
        phone_log("UFO: spawn aux descriptor read failed");
        return false;
    }
    n->task_desc=aux[0];
    *task=ret[0];
    phone_log("UFO: spawned async task=%llx type=%08x prog=%08x desc=%llx",
              (unsigned long long)*task,(unsigned)(aux[1]&0xffffffffu),
              (unsigned)(aux[1]>>32),(unsigned long long)n->task_desc);
    return true;
}

static bool read_vm_block(UfoNative *n, uint64_t src_va, void *dst, uint32_t len) {
    if (len==0 || len>256 || src_va<0x400000) return false;
    uint64_t args[4]={UFO_OP_READ_VM, src_va, n->scratch+S_VM_COPY, len};
    uint64_t ret[3]={0};
    return invoke_thunk(n,"read_vm",args,4,ret) && ret[0]==1 &&
           ufo_read(n,n->scratch+S_VM_COPY,dst,len);
}

int ufo_result(UfoNative *n, uint64_t task, Guid *result) {
    struct Task {
        uint64_t type;
        uint32_t owner, flags;
        uint16_t field;
        uint8_t status, reserved[0x28-0x13];
        Guid guid;
    } a, b;
    _Static_assert(offsetof(struct Task,guid)==0x28,"async object result");
    if (!n->task_desc || !read_vm_block(n,task,&a,sizeof a) || a.owner!=n->sid ||
        a.type!=n->task_desc || a.status==6 || a.status==7) return -1;
    if (a.status!=5 || !present(a.guid)) return 0;
    if (!read_vm_block(n,task,&b,sizeof b) || a.type!=b.type || a.owner!=b.owner ||
        b.status!=5 || !same(a.guid,b.guid)) return -1;
    uint64_t exists, model;
    if (!CALL(n,U_EXISTS,&exists,G(a.guid)) || !exists) return n->owner_lost ? -1 : 0;
    if (!CALL(n,U_MODEL,&model,G(a.guid)) || model!=UFO_MODEL64) return -1;
    *result=a.guid;
    return 1;
}

bool ufo_create_scene(UfoNative *n, uint32_t scene_key, unsigned scratch_off, uint64_t *out_handle) {
    uint64_t args[4]={UFO_OP_CREATE_SCENE, ufo_handlers[U_SCENE].va, scene_key, n->scratch+scratch_off};
    uint64_t ret[3]={0}, object[3]={0};
    *out_handle=0;
    if (!invoke_thunk(n,"create_scene",args,4,ret) || ret[1]!=1 || !ret[0]) return false;
    bool old=n->cleanup;
    n->cleanup=true;
    bool ok=ufo_read(n,n->scratch+scratch_off,object,sizeof object) &&
            object[1]==0x0A5CB4A0 && (uint32_t)object[2]!=0;
    n->cleanup=old;
    if (!ok) {
        phone_log("UFO: invalid scene wrapper ptr=%llx hdr=%llx/%llx/%llx",
                  (unsigned long long)ret[0],(unsigned long long)object[0],
                  (unsigned long long)object[1],(unsigned long long)object[2]);
        return false;
    }
    *out_handle=n->scratch+scratch_off;
    return true;
}

/// ---- Phone put-away (docs/NATIVES_VERIFIED.md "手机收起（第三轮）", "第四轮") ----
// The VM context [fs:0 - 0x180] describes the script that is running at that moment: read
// from outside a script (phone_game_read, PID 178) its +08 thread is 0 and the walk stopped
// at "ctx". So the chain is read on the pinned script thread (OP_CHASE), one round trip per
// stage. Each stage starts from pointers the game itself follows or that a previous stage
// checked; the one value from script data (the services pointer) and the controller read from
// it must also be readable with the fault-safe phone_game_read before the thread follows them,
// and every typed object is matched to its descriptor on the thread before going deeper.
// The final compare-and-set is OP_PHONE_LATCH.
#define PH_ROOT_STORY 0x5B5EEFFEu   // story000: builds the services object and the controller
#define PH_SHARED 0x08D17348u
#define PH_G5540 0x5540u            // Shared Global_5540, a byte offset in the global block
#define PH_TYPE_PC UINT64_C(0xA9F90F25011700E2)
#define PH_TYPE_EB UINT64_C(0xEBB8AC6967384836)
#define PH_TYPE_SM UINT64_C(0xACE130993BEF5218)

static bool ph_ptr(uint64_t p) { return p>=0x400000 && p<=UINT64_C(0x7fffffffffff) && !(p&7); }

#define RD(at,from_,len_,dst_) ((UfoChase){(at),(from_),(len_),(dst_),0})
#define EQ(slot,value) ((UfoChase){(value),(slot),CHASE_EQ,0,0})

// Records run, or -1 if the round trip failed.
static int chase(UfoNative *n, const char *label, const UfoChase *r, int count) {
    uint64_t args[3]={UFO_OP_CHASE,n->scratch,(uint64_t)count}, ret[3]={0};
    if (count<1 || count>UFO_CHASE_MAX || !ufo_write(n,S_CHASE,r,count*(uint32_t)sizeof *r) ||
        !invoke_thunk(n,label,args,3,ret)) return -1;
    return ret[1]==1 && ret[0]==(uint64_t)count ? count : (int)ret[0];
}

// Output layout in the scratch page, from S_CHASE_OUT.
enum {
    PO_CTX=0x00,            // ctx address, then its 0x28 bytes: +08 thread, +18 globals, +20 root
    PO_SID=0x30, PO_HASH=0x34, PO_ROOT=0x38,   // root +0x118..+0x150
    PO_TABLE=0x80,          // up to 64 x 24-byte imports
    PO_OWN=0x680, PO_SVC=0x688,
    PO_PC=0x690, PO_PCD=0x698, PO_PCH=0x6A0, PO_PCS=0x6A8, PO_PCB=0x6B0,   // +0xC0
    PO_EBD=0x770, PO_EBH=0x778, PO_EBS=0x780, PO_EBB=0x788,                // +0x78
    PO_SMD=0x800, PO_SMH=0x808, PO_SMS=0x810, PO_SMB=0x818,                // +0x38
    PO_END=0x850
};
_Static_assert(S_CHASE_OUT+PO_END<=4088 && PO_TABLE+64*24<=PO_OWN, "chase output fits the scratch page");

static bool chase_out(UfoNative *n, unsigned off, void *p, uint32_t size) {
    return ufo_read(n,n->scratch+S_CHASE_OUT+off,p,size);
}

// The controller, its hand-prop controller and state machine from pc, every descriptor
// matched on the thread before the next pointer is followed.
static bool ph_objects(UfoNative *n, UfoPhone *p) {
    enum { O=S_CHASE_OUT };
    const UfoChase r[]={
        RD(0,O+PO_PC,8,O+PO_PCD), RD(0x10,O+PO_PCD,8,O+PO_PCH), EQ(O+PO_PCH,PH_TYPE_PC),
        RD(0x70,O+PO_PCD,2,O+PO_PCS), RD(0,O+PO_PC,0xC0,O+PO_PCB),
        RD(0,O+PO_PCB+0x60,8,O+PO_EBD), RD(0x10,O+PO_EBD,8,O+PO_EBH), EQ(O+PO_EBH,PH_TYPE_EB),
        RD(0x70,O+PO_EBD,2,O+PO_EBS), RD(0,O+PO_PCB+0x60,0x78,O+PO_EBB),
        RD(0,O+PO_EBB+0x48,8,O+PO_SMD), RD(0x10,O+PO_SMD,8,O+PO_SMH), EQ(O+PO_SMH,PH_TYPE_SM),
        RD(0x70,O+PO_SMD,2,O+PO_SMS), RD(0,O+PO_EBB+0x48,0x38,O+PO_SMB),
    };
    enum { COUNT=sizeof r/sizeof r[0] };
    p->why="controller";
    if (!ufo_write(n,S_CHASE_OUT+PO_PC,&p->pc,8)) return false;
    p->step=chase(n,"phone_objects",r,COUNT);
    if (p->step!=COUNT) {
        p->why=p->step<5 ? "controller" : p->step<10 ? "handprop" : "statemachine";
        return false;
    }
    uint8_t o[PO_END-PO_PC];
    if (!chase_out(n,PO_PC,o,sizeof o)) return false;
    const uint8_t *pc=o+(PO_PCB-PO_PC), *eb=o+(PO_EBB-PO_PC), *sm=o+(PO_SMB-PO_PC);
    uint16_t pcs, ebs, sms;
    memcpy(&pcs,o+(PO_PCS-PO_PC),2);
    memcpy(&ebs,o+(PO_EBS-PO_PC),2);
    memcpy(&sms,o+(PO_SMS-PO_PC),2);
    memcpy(&p->pc_desc,o+(PO_PCD-PO_PC),8);
    memcpy(&p->eb,pc+0x60,8);
    memcpy(&p->sm,eb+0x48,8);
    memcpy(&p->sm_desc,o+(PO_SMD-PO_PC),8);
    if (pcs!=0xB8) return false;
    p->why="handprop";
    if (ebs!=0x70) return false;
    p->why="statemachine";
    if (sms!=0x30) return false;
    p->state=sm[0x28];
    memcpy(&p->enabled,pc+0x0C,4);
    p->locked=pc[0x10];
    p->closing=pc[0x52];
    memcpy(&p->period,pc+0xB0,4);
    p->latch=pc[0xB8];
    p->open_req=eb[0x3D];
    p->suspended=eb[0x3E];
    p->alt=eb[0x3F];
    p->wanted=eb[0x41];
    memcpy(&p->mode,eb+0x44,4);
    p->why=NULL;
    return true;
}

bool ufo_phone_probe(UfoNative *n, UfoPhone *p) {
    enum { O=S_CHASE_OUT };
    memset(p,0,sizeof *p);
    p->step=-1;
    // Stage 1: the context of the pinned thread, its script id and root program.
    const UfoChase s1[]={
        RD(0,CHASE_CTX,0,O+PO_CTX), RD(0,CHASE_CTX,0x28,O+PO_CTX+8),
        RD(0x350,O+PO_CTX+0x10,4,O+PO_SID), RD(0x10,O+PO_CTX+0x28,4,O+PO_HASH),
        RD(0x118,O+PO_CTX+0x28,0x38,O+PO_ROOT),
    };
    uint8_t h[PO_ROOT+0x38];
    p->why="ctx";
    p->step=chase(n,"phone_ctx",s1,5);
    if (p->step<2 || !chase_out(n,0,h,sizeof h)) return false;
    memcpy(&p->ctx,h+PO_CTX,8);
    memcpy(&p->gblk,h+PO_CTX+0x20,8);
    memcpy(&p->root,h+PO_CTX+0x28,8);
    p->why="sid";
    if (p->step<3) return false;
    memcpy(&p->sid,h+PO_SID,4);
    if (p->sid!=n->sid) return false;
    p->why="root";
    if (p->step<5 || !ph_ptr(p->gblk)) return false;
    memcpy(&p->root_hash,h+PO_HASH,4);
    if (p->root_hash!=PH_ROOT_STORY) return false;
    uint32_t size;
    uint64_t table;
    memcpy(&size,h+PO_ROOT,4);
    memcpy(&p->count,h+PO_ROOT+0x2C,4);
    memcpy(&table,h+PO_ROOT+0x30,8);
    // The same thread and global block as the last full walk: start from its controller.
    uint64_t probe;
    if (n->ph_pc && n->ph_sid==p->sid && n->ph_gblk==p->gblk && n->ph_root==p->root) {
        p->pc=n->ph_pc;
        p->cached=true;
        if (ufo_read(n,p->pc,&probe,8) && ph_objects(n,p)) return true;
        n->ph_pc=0;
        p->cached=false;
    }
    // Stage 2: the root program's imports, 24-byte entries {+0 program, +8 hash, +0xC base}.
    p->why="imports";
    if (!p->count || p->count>64 || !ph_ptr(table)) return false;
    UfoChase s2[7];
    int records=0;
    for (uint32_t at=0;at<p->count*24;at+=240) {
        uint32_t len=p->count*24-at<240 ? p->count*24-at : 240;
        s2[records++]=RD(table+at,CHASE_ABS,len,O+PO_TABLE+at);
    }
    static uint8_t t[64*24];
    p->step=chase(n,"phone_imports",s2,records);
    if (p->step!=records || !chase_out(n,PO_TABLE,t,p->count*24)) return false;
    uint32_t k=1;
    uint64_t prog=0;
    for (;k<p->count;k++) {
        uint32_t hash;
        memcpy(&prog,t+k*24,8);
        memcpy(&hash,t+k*24+8,4);
        if (hash==PH_SHARED && ph_ptr(prog)) break;
    }
    if (k>=p->count) return false;
    memcpy(&p->base,t+k*24+0xC,4);
    // Stage 3: Shared's own hash and Global_5540 in this thread's global block.
    p->why="global";
    if ((uint64_t)p->base+PH_G5540+8>size) return false;
    const UfoChase s3[]={
        RD(prog+0x10,CHASE_ABS,4,O+PO_OWN), RD(p->gblk+p->base+PH_G5540,CHASE_ABS,8,O+PO_SVC),
    };
    uint32_t own=0;
    p->step=chase(n,"phone_global",s3,2);
    if (p->step!=2 || !chase_out(n,PO_OWN,&own,4) || !chase_out(n,PO_SVC,&p->svc,8)) return false;
    if (own!=PH_SHARED) { p->why="imports"; return false; }
    if (!ph_ptr(p->svc) || !ufo_read(n,p->svc+0xB8,&probe,8)) return false;
    // Stage 4: the controller pointer; it must be mapped before the thread follows it.
    const UfoChase s4[]={ RD(p->svc+0xB8,CHASE_ABS,8,O+PO_PC) };
    p->why="controller";
    p->step=chase(n,"phone_controller",s4,1);
    if (p->step!=1 || !chase_out(n,PO_PC,&p->pc,8) || !ph_ptr(p->pc) || !ufo_read(n,p->pc,&probe,8))
        return false;
    if (!ph_objects(n,p)) return false;
    n->ph_pc=p->pc;
    n->ph_sid=p->sid;
    n->ph_gblk=p->gblk;
    n->ph_root=p->root;
    return true;
}

// The managed lights' engine task, run here because the frame graph does not run it in free
// roam (ufo_natives.h UFO_VL_FLUSH). The thunk reads H on the script thread and calls it only
// if H is set and not in photo mode.
int ufo_vl_flush(UfoNative *n) {
    if (!n->flush_ok || !n->vl_ok) return 0;
    uint64_t args[3]={UFO_OP_VL_FLUSH,UFO_VL_FLUSH,UFO_VL_MGR}, ret[3]={0};
    if (!invoke_thunk(n,"vl_flush",args,3,ret)) return -1;
    return (int)ret[1];
}

// The carrier to the player, then the task, in the same script-thread call (ufo_natives.h
// UFO_VL_POOL): the thunk checks again what the payload read (manager, not photo mode, the
// carrier's handle and pool slot, no deferred entry, exactly live rows not deleted, each of them
// dirty, one with +80 == 1) and writes nothing unless all of it holds.
int ufo_vl_move(UfoNative *n, uint32_t carrier, uint32_t live, const uint8_t at[16]) {
    if (!n->move_ok || !n->flush_ok || !n->vl_ok) return 0;
    uint64_t args[8]={UFO_OP_VL_MOVE,UFO_VL_FLUSH,UFO_VL_MGR,UFO_VL_POOL,carrier,live,0,0}, ret[3]={0};
    memcpy(args+6,at,16);
    if (!invoke_thunk(n,"vl_move",args,8,ret)) return -1;
    return (int)ret[1];
}

int ufo_phone_latch(UfoNative *n, const UfoPhone *p) {
    uint64_t args[5]={UFO_OP_PHONE_LATCH,p->pc,p->pc_desc,p->sm,p->sm_desc}, ret[3]={0};
    if (p->why || !invoke_thunk(n,"phone_latch",args,5,ret)) return -1;
    return ret[1]==2 && ret[0]==p->pc ? 2 : (int)ret[1];
}

// One zero byte over the latch, on the script thread (OP_READ_VM copies scratch -> pc+0xB8).
bool ufo_phone_unlatch(UfoNative *n, const UfoPhone *p) {
    uint8_t zero=0;
    uint64_t args[4]={UFO_OP_READ_VM,n->scratch+S_PHONE,p->pc+0xB8,1}, ret[3]={0};
    return !p->why && ph_ptr(p->pc) && ufo_write(n,S_PHONE,&zero,1) &&
           invoke_thunk(n,"phone_unlatch",args,4,ret) && ret[0]==1;
}

// 1 if the pinned thread's root program is story000, 0 another root (or a context that names
// another thread), -1 if the round trip failed.
static int story_thread(UfoNative *n) {
    enum { O=S_CHASE_OUT };
    const UfoChase r[]={
        RD(0,CHASE_CTX,0x28,O+PO_CTX+8), RD(0x350,O+PO_CTX+0x10,4,O+PO_SID),
        RD(0x10,O+PO_CTX+0x28,4,O+PO_HASH),
    };
    uint32_t sid=0, hash=0;
    int step=chase(n,"pin_root",r,3);
    if (step<0) return -1;
    if (step<3 || !chase_out(n,PO_SID,&sid,4) || !chase_out(n,PO_HASH,&hash,4)) return 0;
    if (sid!=n->sid) return 0;
    return hash==PH_ROOT_STORY;
}
