// SPDX-License-Identifier: GPL-3.0-only
// The beam geometry of the volumetric laser (iteration 8, ufo_core.c vl_*): pure functions, no
// game access, unit-tested on the desktop (tests/test_ufo_core.c beam_math).
#pragma once
#include <math.h>
#include <stdbool.h>
#include "ufo_natives.h"

#define BEAM_MAX 8           // beamed targets at once: one spot each (the 8 hull lamps)
#define BEAM_OUT 0.15f       // m: the spot starts this far out of its lamp along the beam
#define BEAM_MIN 1.0f        // m: a shorter beam (or a non-finite one) is no beam

typedef struct {
    Vec a, b;          // from (lamp + BEAM_OUT along d) to the aim point
    Vec d, t;          // unit direction a -> b, a unit tangent orthogonal to it
    float dist;        // |b - a|
    int lamp;          // the hull lamp (0-7), -1: the belly
    int target;        // the volley index
} UfoBeam;

static inline float beam_len(Vec v) { return sqrtf(v.x*v.x+v.y*v.y+v.z*v.z); }
static inline float beam_d2(Vec a, Vec b) {
    float x=a.x-b.x, y=a.y-b.y, z=a.z-b.z;
    return x*x+y*y+z*z;
}

// d = normalize(b - a); t = normalize(Z x d) unless d is within ~11 deg of vertical (|d.z| >= 0.98),
// then normalize(X x d). False for a degenerate or non-finite segment.
static inline bool beam_frame(Vec a, Vec b, Vec *d, Vec *t, float *dist) {
    Vec v={b.x-a.x,b.y-a.y,b.z-a.z,0};
    float len=beam_len(v);
    if (!(len>=BEAM_MIN && len<2000.0f)) return false;   // NaN fails too
    *d=(Vec){v.x/len,v.y/len,v.z/len,0};
    Vec c=fabsf(d->z)<0.98f ? (Vec){-d->y,d->x,0,0} : (Vec){0,-d->z,d->y,0};
    float cl=beam_len(c);
    if (!(cl>1e-6f)) return false;
    *t=(Vec){c.x/cl,c.y/cl,c.z/cl,0};
    *dist=len;
    return true;
}

// The rotation (radians, the PTFX order Y->X->Z: Rz*Rx*Ry, re-codex-iter8 fx/angles.txt) that
// turns an effect's local +Z onto the unit vector d.
static inline Vec beam_rot(Vec d) {
    float h=sqrtf(d.x*d.x+d.y*d.y);
    return (Vec){atan2f(h,d.z),0,h>0 ? atan2f(d.x,-d.y) : 0,0};
}

// One beam from origin o (a lamp, or the belly) to aim point b.
static inline bool beam_make(Vec o, Vec b, int lamp, int target, UfoBeam *out) {
    Vec d, t;
    float dist;
    if (!beam_frame(o,b,&d,&t,&dist)) return false;
    Vec a={o.x+BEAM_OUT*d.x,o.y+BEAM_OUT*d.y,o.z+BEAM_OUT*d.z,0};
    if (!beam_frame(a,b,&d,&t,&dist)) return false;
    *out=(UfoBeam){a,b,d,t,dist,lamp,target};
    return true;
}

// One beam per aim point (at most BEAM_MAX, in priority order), each from the nearest hull lamp
// not yet taken (bit j of lamp_ok: lamps[j] valid), the belly once none is left. Then any two
// beams whose lamps, swapped, give a shorter total are swapped until none does: two converging
// beams never cross on their way to two targets. An aim point too close to its origin (or not
// finite) gets no beam. targets[i] (NULL: i) names the volley index. Returns the beams written.
static inline int beam_plan(const Vec lamps[8], int lamp_ok, Vec belly, const Vec *aims, const int *targets,
                            int n, UfoBeam out[BEAM_MAX]) {
    int lamp_of[BEAM_MAX], idx[BEAM_MAX], count=0, used=0;
    if (n>BEAM_MAX) n=BEAM_MAX;
    for (int i=0;i<n;i++) {
        int best=-1;
        float bd=0;
        for (int j=0;j<8;j++) {
            if (!(lamp_ok>>j&1) || (used>>j&1)) continue;
            float d2=beam_d2(lamps[j],aims[i]);
            if (best<0 || d2<bd) { best=j; bd=d2; }
        }
        if (best>=0) used|=1<<best;
        lamp_of[count]=best;
        idx[count++]=i;
    }
    // Uncross: a swap must shorten the pair; each swap shortens the total, so this ends.
    for (int pass=0;pass<64;pass++) {
        bool swapped=false;
        for (int p=0;p<count;p++) for (int q=p+1;q<count;q++) {
            int lp=lamp_of[p], lq=lamp_of[q];
            if (lp<0 || lq<0) continue;
            Vec bp=aims[idx[p]], bq=aims[idx[q]];
            float now=sqrtf(beam_d2(lamps[lp],bp))+sqrtf(beam_d2(lamps[lq],bq));
            float alt=sqrtf(beam_d2(lamps[lq],bp))+sqrtf(beam_d2(lamps[lp],bq));
            if (alt<now-1e-3f) { lamp_of[p]=lq; lamp_of[q]=lp; swapped=true; }
        }
        if (!swapped) break;
    }
    int made=0;
    for (int k=0;k<count;k++) {
        int j=lamp_of[k];
        Vec o=j>=0 ? lamps[j] : belly;
        if (beam_make(o,aims[idx[k]],j,targets ? targets[idx[k]] : idx[k],&out[made])) made++;
    }
    return made;
}
