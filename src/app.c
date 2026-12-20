// SPDX-License-Identifier: GPL-3.0-only
#include "app_gen.h"
#include "ufo_core.h"
#include <pthread.h>
#include <stdio.h>
#include <time.h>

static struct {
    pthread_mutex_t lock;
    pthread_t thread;
    atomic_bool cancel, disarmed, call_pending;
    bool started, shown, dirty;
    int commands;
    double refocus_at;   // app_tick: 0 = schedule a second focus reset, >0 = due time, <0 = none
    UfoPrefs prefs;
    UfoView view;
} app={.lock=PTHREAD_MUTEX_INITIALIZER};

#ifndef UFO_DESKTOP
double ufo_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec+ts.tv_nsec*1e-9;
}
#endif

static void save(UfoPrefs p) {
    int rc=phone_pref_set_int("live_strike",p.live);
    rc|=phone_pref_set_int("radius_m",p.radius);
    rc|=phone_pref_set_int("max_rounds",p.rounds);
    rc|=phone_pref_set_int("toasts",p.toasts);
    rc|=phone_pref_set_int("auto_call",p.autocall);
    rc|=phone_pref_set_int("effect_mode",p.effect);
    if (rc) phone_log("UFO: settings write unavailable");
}

// The call button goes live before the idle radar scan finishes (ufo_core.c idle).
static void publish(Ufo *u) {
    pthread_mutex_lock(&app.lock);
    app.view=u->view;
    pthread_mutex_unlock(&app.lock);
}

static void *run(void *unused) {
    (void)unused;
    static Ufo core;
    ufo_init(&core,&app.cancel);
    core.disarmed=&app.disarmed;
    core.call_pending=&app.call_pending;
    core.publish=publish;
    for (;;) {
        pthread_mutex_lock(&app.lock);
        int cmd=app.commands;
        bool shown=app.shown, dirty=app.dirty;
        UfoPrefs p=app.prefs;
        app.commands=0;
        if (!core.view.active && (cmd&(CMD_CALL|CMD_AUTO))) atomic_store(&app.disarmed,!p.live);
        if (cmd&(CMD_CALL|CMD_AUTO)) atomic_store(&app.call_pending,false);
        app.dirty=false;
        atomic_store(&app.cancel,false);
        pthread_mutex_unlock(&app.lock);

        ufo_step(&core,p,cmd,shown);
        if (dirty) save(p);
        if (cmd&CMD_STOP) {
            phone_pref_save();
            return NULL;
        }
        pthread_mutex_lock(&app.lock);
        app.view=core.view;
        pthread_mutex_unlock(&app.lock);
        // Flight ticks are one batched round trip each: poll fast during a sortie.
        struct timespec delay={0,core.view.active ? 8000000 : 50000000};
        nanosleep(&delay,NULL);
    }
}

static void render(void) {
    pthread_mutex_lock(&app.lock);
    UfoView s=app.view;
    UfoPrefs p=app.prefs;
    pthread_mutex_unlock(&app.lock);
    char buf[32];
    phone_int(INT_CAN_CALL,s.can_call);
    phone_int(INT_ACTIVE,s.active);
    phone_int(INT_PROGRESS,s.progress);
    phone_int(INT_PROGRESS_MAX,100);
    phone_text(TXT_ENV_STATUS,s.env);
    phone_text(TXT_PHASE,s.phase);
    phone_text(TXT_RADAR,s.radar);
    phone_text(TXT_DETAIL,s.detail);
    phone_text(TXT_MODE,p.live ? "实弹打击" : "声光演习");
    snprintf(buf,sizeof buf,"%d 米",p.radius);
    phone_text(TXT_RADIUS,buf);
    if (p.rounds) snprintf(buf,sizeof buf,"%d 波",p.rounds);
    else snprintf(buf,sizeof buf,"清完再走");
    phone_text(TXT_ROUNDS,buf);
    phone_text(TXT_TOAST,p.toasts ? "开启" : "关闭");
    phone_text(TXT_AUTOCALL,p.autocall ? "开启" : "关闭");
    // 特效模式 (ufo_core.h UfoPrefs.effect): 0 随机, 1 激光天雷, 2 反重力, 3 双满贯, 4 剧情光束. An int
    // slot: layout.py shows the label of its value (every text slot of the SDK is taken).
    phone_int(INT_EFFECT,p.effect>=0 && p.effect<UFO_EFFECTS ? p.effect : 0);
    // Packed radius (0:60m, 1:80m, 2:100m) * 3 + rounds (0:清完再走, 1:4波, 2:8波) on PhoneExt2 int 6.
    int r_idx=p.radius==60 ? 0 : p.radius==100 ? 2 : 1;
    int w_idx=p.rounds==4 ? 1 : p.rounds==8 ? 2 : 0;
    phone_int(INT_RANGE_PACK,r_idx*3+w_idx);
}

void app_init(void) {
    static Ufo boot;
    ufo_init(&boot,&app.cancel);
    app.view=boot.view;
    app.prefs=ufo_prefs((UfoPrefs){
        phone_pref_int("live_strike",1),phone_pref_int("radius_m",80),
        phone_pref_int("max_rounds",0),phone_pref_int("toasts",1),
        phone_pref_int("scene7",0),phone_pref_int("auto_call",0),phone_pref_int("effect_mode",0)});
    app.refocus_at=-1;
    app.shown=phone_shown()==1;
    // PS5 secondary pthreads default to a 64 KiB stack; reserve 512 KiB for the worker loop.
    enum { WORKER_STACK=512*1024 };
    pthread_attr_t attr;
    int err=pthread_attr_init(&attr);
    if (!err) {
        err=pthread_attr_setstacksize(&attr,WORKER_STACK);
        if (!err) err=pthread_create(&app.thread,&attr,run,NULL);
        pthread_attr_destroy(&attr);
    }
    app.started=err==0;
    if (!app.started) {
        phone_log("UFO: worker thread start failed err=%d",err);
        snprintf(app.view.phase,sizeof app.view.phase,"空援线程启动失败");
    }
    render();
}

void app_tick(double now) {
    // The second focus reset after PHONE_EV_SHOWN: the host's own grid -> app focus write can
    // land after the first one (docs/NATIVES_VERIFIED.md "打开即呼叫").
    if (app.refocus_at==0) app.refocus_at=now+0.3;
    else if (app.refocus_at>0 && now>=app.refocus_at) {
        app.refocus_at=-1;
        phone_page(0);
    }
    render();
}

void app_event(int ev) {
    bool left=PHONE_EV_IS_LEFT(ev), refocus=false;
    if (left) ev&=~PHONE_EV_LEFT;
    if (ev==EV_UFO_BACK || ev==EV_UFO_SETTINGS) {
        app.refocus_at=-1;   // the user moved on: no second focus reset
        phone_page(ev==EV_UFO_SETTINGS ? PAGE_SETTINGS : 0);
        return;
    }
    pthread_mutex_lock(&app.lock);
    switch (ev) {
    case PHONE_EV_GAME:
        app.commands=CMD_RESET;
        atomic_store(&app.cancel,true);
        app.view.can_call=app.view.active=0;
        break;
    case PHONE_EV_SHOWN:
        // Opening the app: focus starts on the call button (page 0's first focusable): one
        // Cross calls. Only with auto call on (default off, PID 178 "我选一下再叫") an idle
        // saucer is called at once (ufo_step: IDLE only).
        app.shown=true;
        app.commands|=CMD_SCAN;
        if (app.prefs.autocall && !app.view.active) {
            app.commands|=CMD_AUTO;
            atomic_store(&app.call_pending,true);
        }
        refocus=true;
        break;
    case PHONE_EV_HIDDEN: app.shown=false; app.refocus_at=-1; break;
    case EV_UFO_CALL:
        if (!app.view.active) {
            app.commands|=CMD_CALL;
            atomic_store(&app.call_pending,true);
        }
        break;
    case EV_UFO_ABORT:
        app.commands=(app.commands&~CMD_CALL)|CMD_ABORT;
        atomic_store(&app.call_pending,false);
        atomic_store(&app.cancel,true);
        break;
    case EV_UFO_SCAN: app.commands|=CMD_SCAN; break;
    case EV_UFO_MODE:
        app.prefs.live^=1;
        if (!app.prefs.live) atomic_store(&app.disarmed,true);
        app.dirty=true;
        break;
    case EV_UFO_RADIUS:
        app.prefs.radius=60+(app.prefs.radius-60+(left?40:20))%60;
        app.commands|=CMD_SCAN;
        app.dirty=true;
        break;
    case EV_UFO_ROUNDS:
        // 清完再走 (0) -> 4 波 -> 8 波 -> 清完再走; Left goes back.
        app.prefs.rounds=left ? (app.prefs.rounds==0 ? 8 : app.prefs.rounds==8 ? 4 : 0)
                              : (app.prefs.rounds==0 ? 4 : app.prefs.rounds==4 ? 8 : 0);
        app.dirty=true;
        break;
    case EV_UFO_TOAST: app.prefs.toasts^=1; app.dirty=true; break;
    case EV_UFO_AUTO: app.prefs.autocall^=1; app.dirty=true; break;
    case EV_UFO_EFFECT:
        // 随机 -> 激光天雷 -> 反重力 -> 双满贯 -> 剧情光束 -> 随机; Left goes back. A sortie in
        // progress takes it from its next volley.
        app.prefs.effect=(app.prefs.effect+(left ? UFO_EFFECTS-1 : 1))%UFO_EFFECTS;
        app.dirty=true;
        break;
    }
    pthread_mutex_unlock(&app.lock);
    if (refocus) {
        phone_page(0);
        app.refocus_at=0;
    }
    render();
}

void app_stop(void) {
    if (!app.started) return;
    pthread_mutex_lock(&app.lock);
    app.commands=CMD_STOP;
    atomic_store(&app.cancel,true);
    pthread_mutex_unlock(&app.lock);
    pthread_join(app.thread,NULL);
    app.started=false;
}

