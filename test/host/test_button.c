/*
 * Automated host test of the button library (button/button.c, button_obj.cpp),
 * compiled unchanged against the simulation in sim.c.
 * Virtual buttons on simulated GPIOs; the test drives the levels and checks
 * which callbacks arrive and when.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#include "include/sim.h"
#include "iot_button.h"

/* ---------- event log ---------- */
typedef struct { uint32_t t; const char* what; } ev_t;
static ev_t s_ev[4096];
static int s_nev;
static void cb(void* arg) { if (s_nev < 4096) { s_ev[s_nev].t = sim_now; s_ev[s_nev].what = (const char*) arg; s_nev++; } }
static void ev_clear(void) { s_nev = 0; }
static int ev_count(const char* w) { int n = 0; for (int i = 0; i < s_nev; i++) if (!strcmp(s_ev[i].what, w)) n++; return n; }
static int ev_time(const char* w, int k) { int n = 0; for (int i = 0; i < s_nev; i++) if (!strcmp(s_ev[i].what, w) && n++ == k) return (int) s_ev[i].t; return -1; }
static void ev_dump(void)
{
    printf("      events:");
    if (!s_nev) printf(" (none)");
    for (int i = 0; i < s_nev; i++) printf(" %s@%u", s_ev[i].what, s_ev[i].t);
    printf("\n");
}

/* ---------- results ---------- */
static int s_pass, s_fail, s_find;
static void check(int ok, const char* name)
{
    printf("  %s  %s\n", ok ? "PASS   " : "FAIL   ", name);
    if (ok) s_pass++; else { s_fail++; ev_dump(); }
}
static void finding(int present, const char* name)
{
    printf("  %s  %s\n", present ? "KNOWN  " : "CHANGED", name);
    if (present) s_find++;
}

/* ---------- helpers ---------- */
#define SET 4      /* a push button, active low */
#define SENS 10    /* a contact sensor, active high = closed */
static void level(int pin, int lvl) { sim_set_level(pin, lvl); }
static void hold(int pin, int active, uint32_t ms) { level(pin, active); sim_advance(ms); level(pin, !active); }
static void bounce(int pin, int to, int edges, uint32_t gap)
{   /* contact chatter ending at level `to` */
    for (int i = 0; i < edges; i++) { level(pin, (i % 2 == 0) ? to : !to); sim_advance(gap); }
    level(pin, to);
}
static button_handle_t make(int pin, button_active_t act, int initialLevel)
{
    sim_set_level(pin, initialLevel);
    return iot_button_create((gpio_num_t) pin, act);
}
static void fresh(void) { sim_reset(); ev_clear(); }

/* A multi-gesture button: TAP + a callback on release after 4 s + a callback at 9 s while held */
static button_handle_t make_multi(int initialLevel)
{
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, initialLevel);
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    iot_button_add_on_release_cb(b, 4, cb, "REL4");
    iot_button_add_on_press_cb(b, 9, cb, "PRESS9");
    return b;
}
/* A contact (door) sensor: PUSH = closed, RELEASE = open */
static button_handle_t make_contact(int initialLevel)
{
    button_handle_t b = make(SENS, BUTTON_ACTIVE_HIGH, initialLevel);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "CLOSED");
    iot_button_set_evt_cb(b, BUTTON_CB_RELEASE, cb, "OPEN");
    return b;
}

/* ================= tests ================= */
static void t_basic(void)
{
    printf("\n[1] PUSH / RELEASE / TAP, active low, a clean 200 ms tap\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "PUSH");
    iot_button_set_evt_cb(b, BUTTON_CB_RELEASE, cb, "RELEASE");
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_advance(100); ev_clear();
    uint32_t t0 = sim_now;
    hold(SET, 0, 200); sim_advance(200);
    check(ev_count("PUSH") == 1 && ev_time("PUSH", 0) == (int) t0 + 50, "PUSH once, 50 ms after the press (glitch filter)");
    check(ev_count("TAP") == 1 && ev_count("RELEASE") == 1 && ev_time("RELEASE", 0) == (int) t0 + 250, "TAP and RELEASE once, 50 ms after the release");
}

static void t_glitch(void)
{
    printf("\n[2] Glitch shorter than the 50 ms filter\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "PUSH");
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_advance(100); ev_clear();
    hold(SET, 0, 20); sim_advance(300);
    check(s_nev == 0, "a 20 ms pulse gives no event");
}

static void t_bounce(void)
{
    printf("\n[3] Contact bounce (10 edges, 3 ms apart) on press and on release\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "PUSH");
    iot_button_set_evt_cb(b, BUTTON_CB_RELEASE, cb, "RELEASE");
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_advance(100); ev_clear();
    bounce(SET, 0, 10, 3); sim_advance(300);
    bounce(SET, 1, 10, 3); sim_advance(300);
    check(ev_count("PUSH") == 1 && ev_count("RELEASE") == 1 && ev_count("TAP") == 1, "one PUSH, one RELEASE, one TAP");
    check(sim_isr_cmd_lost == 0, "no timer command lost (timer task free to run)");
}

static void t_hold_press(void)
{
    printf("\n[4] add_on_press_cb(3 s): fires while still held\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    iot_button_set_evt_cb(b, BUTTON_CB_RELEASE, cb, "RELEASE");
    iot_button_add_on_press_cb(b, 3, cb, "PRESS3");
    sim_advance(100); ev_clear();
    uint32_t t0 = sim_now;
    level(SET, 0); sim_advance(3500);
    check(ev_count("PRESS3") == 1 && ev_time("PRESS3", 0) == (int) t0 + 3000, "PRESS3 at 3.000 s, button still down");
    level(SET, 1); sim_advance(200);
    check(ev_count("TAP") == 0 && ev_count("RELEASE") == 1, "no TAP after a long press; RELEASE still comes");
}

static void t_hold_release(void)
{
    printf("\n[5] add_on_release_cb(4 s): fires on release, only after >= 4 s\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    iot_button_add_on_release_cb(b, 4, cb, "REL4");
    sim_advance(100); ev_clear();
    hold(SET, 0, 5000); uint32_t tr = sim_now; sim_advance(200);
    check(ev_count("REL4") == 1 && ev_time("REL4", 0) == (int) tr + 50 && ev_count("TAP") == 0, "held 5 s: REL4 50 ms after the release, no TAP");
    ev_clear();
    hold(SET, 0, 2000); sim_advance(200);
    check(ev_count("REL4") == 0 && ev_count("TAP") == 1, "held 2 s: no REL4, a TAP");
}

static void t_multi_gesture(void)
{
    printf("\n[6] Multi-gesture button (TAP + release 4 s + press 9 s), all its gestures\n");
    fresh();
    make_multi(1);
    sim_advance(100); ev_clear();
    for (int i = 0; i < 3; i++) { hold(SET, 0, 120); sim_advance(180); }
    sim_advance(500);
    check(ev_count("TAP") == 3 && ev_count("REL4") == 0 && ev_count("PRESS9") == 0, "3 quick taps -> 3 TAPs");
    ev_clear();
    hold(SET, 0, 5000); sim_advance(200);
    check(ev_count("REL4") == 1 && ev_count("PRESS9") == 0 && ev_count("TAP") == 0, "hold 5 s -> the 4 s release callback only");
    ev_clear();
    uint32_t t0 = sim_now;
    level(SET, 0); sim_advance(9500);
    check(ev_count("PRESS9") == 1 && ev_time("PRESS9", 0) == (int) t0 + 9000, "hold -> the 9 s callback at 9.000 s, still held");
    level(SET, 1); sim_advance(200);
    finding(ev_count("REL4") == 1, "documented, unchanged: hold >= 9 s -> the 4 s release callback also fires on release");
}

static void t_serial(void)
{
    printf("\n[7] SERIAL callbacks\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_SERIAL, cb, "SER");
    sim_advance(100); ev_clear();
    uint32_t t0 = sim_now;
    hold(SET, 0, 3500); sim_advance(1500);
    check(ev_count("SER") == 3 && ev_time("SER", 0) == (int) t0 + 1050 && ev_time("SER", 2) == (int) t0 + 3050,
          "set_evt_cb(SERIAL): 50 ms filter + 1 s, then every 1 s while held; stops on release");
    fresh();
    b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_serial_cb(b, 2, 500, cb, "SER");
    sim_advance(100); ev_clear();
    t0 = sim_now;
    hold(SET, 0, 3200); sim_advance(1500);
    check(ev_count("SER") == 3 && ev_time("SER", 0) == (int) t0 + 2050 && ev_time("SER", 1) == (int) t0 + 2550,
          "set_serial_cb(2 s, 500 ms): filter + 2.0 / 2.5 / 3.0 s");
    fresh();
    b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_SERIAL, cb, "SER");
    ev_clear();
    sim_advance(5000);
    printf("      SERIAL callbacks in 5 s without any press: %d\n", ev_count("SER"));
    check(ev_count("SER") == 0, "SERIAL never fires without a press");
    hold(SET, 0, 200); sim_advance(100);
    ev_clear();
    sim_advance(5000);
    check(ev_count("SER") == 0, "after one short press the spurious SERIAL stops");
}

static void t_contact_sensor(void)
{
    printf("\n[8] Contact sensor (active high): closed at power-up\n");
    fresh();
    make_contact(1);
    check(sim_cfg_pull_down == 1 && sim_cfg_pull_up == 0, "active high -> pull-down on, pull-up off");
    sim_advance(500);
    check(s_nev == 0, "no ghost CLOSED at start (ignore_first_push)");
    ev_clear();
    level(SENS, 0); sim_advance(200);
    check(ev_count("OPEN") == 1, "door opens -> OPEN");
    level(SENS, 1); sim_advance(200);
    check(ev_count("CLOSED") == 1, "door closes -> CLOSED");
    printf("  ...door open at power-up\n");
    fresh();
    make_contact(0);
    sim_advance(500);
    check(s_nev == 0, "nothing at start");
    level(SENS, 1); sim_advance(200);
    check(ev_count("CLOSED") == 1, "first close after start is reported");
}

static void t_set_at_powerup(void)
{
    printf("\n[9] Button held at power-up (no PUSH callback set)\n");
    fresh();
    make_multi(0);         /* button down while the device starts */
    sim_advance(1000);
    level(SET, 1); sim_advance(300);
    finding(ev_count("TAP") == 1, "documented, unchanged: a release after power-up counts as one tap");
    ev_clear();
    hold(SET, 0, 120); sim_advance(700);
    check(ev_count("TAP") == 1, "the next real tap is counted");
}

static void dirty_stack(void) { volatile unsigned char junk[512]; memset((void*) junk, 0xA5, sizeof junk); }
static void t_pl11(void)
{
    printf("\n[10] gpio_config_t fully initialised\n");
    fresh();
    dirty_stack();
    make(SET, BUTTON_ACTIVE_LOW, 1);
    printf("      gpio_config saw: pin mask 0x%llx, extra field (hysteresis) = %d\n", (unsigned long long) sim_cfg_mask, sim_cfg_hys);
    check(sim_cfg_mask == (1ULL << SET), "pin mask correct for GPIO 4");
    check(sim_cfg_hys == 0, "fields not set by the library are zero (no stack garbage)");
}

static void t_delete(void)
{
    printf("\n[11] iot_button_delete\n");
    fresh();
    button_handle_t b = make_multi(1);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "PUSH");
    iot_button_set_evt_cb(b, BUTTON_CB_SERIAL, cb, "SER");
    sim_advance(100);
    check(iot_button_delete(b) == ESP_OK, "delete returns ESP_OK");
    sim_advance(10);
    printf("      after delete: queues %d, timers %d\n", sim_queues_live, sim_timers_live);
    check(sim_timers_live == 0 && sim_queues_live == 0, "all timers and both queues freed");
    check(iot_button_delete(NULL) == ESP_ERR_INVALID_ARG, "delete(NULL) -> ESP_ERR_INVALID_ARG");
}

static void t_rm_cb(void)
{
    printf("\n[12] iot_button_rm_cb\n");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_PUSH, cb, "PUSH");
    iot_button_set_evt_cb(b, BUTTON_CB_RELEASE, cb, "RELEASE");
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_advance(100);
    check(iot_button_rm_cb(b, BUTTON_CB_RELEASE) == ESP_OK, "rm_cb(RELEASE) -> ESP_OK");
    sim_advance(10); ev_clear();
    hold(SET, 0, 200); sim_advance(300);
    check(sim_null_timer_use == 0 && ev_count("PUSH") == 1 && ev_count("TAP") == 1 && ev_count("RELEASE") == 0,
          "after rm_cb(RELEASE): no NULL timer, PUSH and TAP still work, no RELEASE");
    iot_button_rm_cb(b, BUTTON_CB_PUSH);
    sim_advance(10); ev_clear();
    bounce(SET, 0, 6, 3); sim_advance(200); bounce(SET, 1, 6, 3); sim_advance(300);
    check(ev_count("PUSH") == 0 && ev_count("TAP") == 1, "after rm_cb(PUSH): no PUSH, the glitch filter still works (one TAP)");
    iot_button_rm_cb(b, BUTTON_CB_TAP);
    sim_advance(10); ev_clear();
    hold(SET, 0, 200); sim_advance(300);
    check(s_nev == 0, "after rm_cb(TAP): nothing");
    check(iot_button_rm_cb(b, (button_cb_type_t) 7) == ESP_ERR_INVALID_ARG, "unknown type -> ESP_ERR_INVALID_ARG (no crash)");
    check(iot_button_rm_cb(NULL, BUTTON_CB_TAP) == ESP_ERR_INVALID_ARG, "rm_cb(NULL) -> ESP_ERR_INVALID_ARG");

    fresh();
    b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_SERIAL, cb, "SER");
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_advance(100);
    int t0 = sim_timers_live;
    iot_button_rm_cb(b, BUTTON_CB_SERIAL);
    sim_advance(10); ev_clear();
    hold(SET, 0, 3500); sim_advance(300);
    check(ev_count("SER") == 0 && sim_timers_live == t0 - 1, "rm_cb(SERIAL): no SERIAL, its timer freed");
    iot_button_set_serial_cb(b, 1, 1000, cb, "SER");
    ev_clear();
    hold(SET, 0, 2500); sim_advance(300);
    check(ev_count("SER") == 2, "SERIAL set again after rm_cb works");
}

static void t_oom(void)
{
    printf("\n[16] Out of memory: each creation failing in turn\n");
    int ok = 1;
    for (int n = 1; n <= 4; n++) {   /* create: taskq, argq, release timer, push timer */
        fresh();
        sim_set_level(SET, 1);
        sim_fail_alloc_at = n;
        button_handle_t b = iot_button_create((gpio_num_t) SET, BUTTON_ACTIVE_LOW);
        sim_advance(10);
        if (b != NULL || sim_queues_live || sim_timers_live) ok = 0;
    }
    check(ok, "create: any failed queue / timer -> NULL, nothing left allocated");
    fresh();
    button_handle_t b = make(SET, BUTTON_ACTIVE_LOW, 1);
    iot_button_set_evt_cb(b, BUTTON_CB_TAP, cb, "TAP");
    sim_fail_alloc_at = 5;
    check(iot_button_add_on_press_cb(b, 3, cb, "P3") == ESP_ERR_NO_MEM, "add_on_press_cb without a timer -> ESP_ERR_NO_MEM");
    sim_fail_alloc_at = 6;
    check(iot_button_add_on_release_cb(b, 3, cb, "R3") == ESP_ERR_NO_MEM, "add_on_release_cb without a timer -> ESP_ERR_NO_MEM");
    sim_fail_alloc_at = 7;
    check(iot_button_set_serial_cb(b, 1, 1000, cb, "SER") == ESP_ERR_NO_MEM, "set_serial_cb without a timer -> ESP_ERR_NO_MEM");
    sim_fail_alloc_at = 0;
    sim_advance(100); ev_clear();
    hold(SET, 0, 3500); sim_advance(300);
    hold(SET, 0, 150); sim_advance(300);
    check(ev_count("TAP") == 2 && ev_count("P3") == 0 && ev_count("R3") == 0 && ev_count("SER") == 0,
          "the button keeps working (with no hold callback a 3.5 s press is a TAP); the failed callbacks never fire");
}

static void t_pl12_loss(void)
{
    printf("\n[13] Timer task starved (a higher-priority task busy), bouncing button\n");
    fresh();
    make_multi(1);
    sim_advance(100); ev_clear();
    sim_starve(true);
    bounce(SET, 0, 6, 2);           /* a bouncy press while the timer task cannot run */
    sim_advance(200);
    int lost = sim_isr_cmd_lost;
    sim_starve(false);
    sim_advance(300);
    level(SET, 1); sim_advance(700);
    printf("      timer commands lost: %d\n", lost);
    finding(lost > 0, "documented, unchanged: commands from the interrupt are dropped while the timer queue (10) is full");
    check(ev_count("TAP") == 1, "this press still ends as one TAP");
    ev_clear();
    hold(SET, 0, 120); sim_advance(700);
    check(ev_count("TAP") == 1, "the next tap works normally");
}

static void t_pl12_deadlock(void)
{
    printf("\n[14] A timer expires while the starved timer queue is full\n");
    fresh();
    make_multi(1);
    sim_advance(100); ev_clear();
    level(SET, 0);                  /* clean press: the 50 ms filter timer is running */
    sim_advance(10);
    sim_starve(true);               /* the main task gets busy */
    bounce(SET, 0, 6, 3);           /* chatter fills the timer queue */
    sim_advance(100);               /* the filter timer has expired meanwhile */
    sim_starve(false);              /* the timer task runs: expired timer first */
    sim_advance(500);
    level(SET, 1); sim_advance(700);
    printf("      deadlocks: %d, commands lost: %d\n", sim_deadlocks, sim_isr_cmd_lost);
    check(sim_deadlocks == 0, "the timer task never blocks on its own queue");
    ev_clear();
    hold(SET, 0, 120); sim_advance(700);
    hold(SET, 0, 5000); sim_advance(300);
    check(ev_count("TAP") == 1 && ev_count("REL4") == 1, "afterwards the button works normally (tap, 5 s hold)");
}

static void t_pl12_realistic(void)
{
    printf("\n[15] No starvation: 1000 bouncy presses (2-12 edges, 1-4 ms)\n");
    fresh();
    make_multi(1);
    sim_advance(100); ev_clear();
    srand(1);
    int presses = 1000;
    for (int i = 0; i < presses; i++) {
        bounce(SET, 0, 2 + rand() % 11, 1 + rand() % 4);
        sim_advance(80 + rand() % 200);
        bounce(SET, 1, 2 + rand() % 11, 1 + rand() % 4);
        sim_advance(700);
    }
    printf("      TAPs %d of %d, commands lost %d, deadlocks %d\n", ev_count("TAP"), presses, sim_isr_cmd_lost, sim_deadlocks);
    check(ev_count("TAP") == presses && sim_isr_cmd_lost == 0 && sim_deadlocks == 0, "every press counted, nothing lost, no deadlock");
}

int main(void)
{
    printf("Button library host test (button.c compiled unchanged)\n");
    t_basic();
    t_glitch();
    t_bounce();
    t_hold_press();
    t_hold_release();
    t_multi_gesture();
    t_serial();
    t_contact_sensor();
    t_set_at_powerup();
    t_pl11();
    t_delete();
    t_rm_cb();
    t_pl12_loss();
    t_pl12_deadlock();
    t_pl12_realistic();
    t_oom();
    printf("\nResult: %d pass, %d fail, %d known behaviours\n", s_pass, s_fail, s_find);
    return s_fail ? 1 : 0;
}
