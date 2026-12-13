/*
 * Host simulation of the ESP-IDF / FreeRTOS services used by the button library.
 *
 * Model of the FreeRTOS timer service (as in FreeRTOS timers.c):
 *  - every timer API call is a command posted to the timer queue (length 10,
 *    the ESP-IDF default CONFIG_FREERTOS_TIMER_QUEUE_LENGTH);
 *  - FromISR calls never wait: a full queue drops the command (pdFAIL);
 *  - task calls with a wait time block until there is room; a call made by the
 *    timer task itself (a timer callback) on a full queue can never return:
 *    counted as a deadlock and dropped so the run can go on;
 *  - the timer task first runs an expired timer, then reads one command, and
 *    loops (prvProcessTimerOrBlockTask before prvProcessReceivedCommands);
 *  - Reset/Start take the time at which the command was SENT as the start of
 *    the period; ChangePeriod starts the timer from the time it is processed.
 * Time is virtual (1 tick = 1 ms); the timer task runs after every interrupt
 * and every millisecond, unless "starved" (a higher-priority task is busy).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "include/sim.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"

uint32_t sim_now;
int sim_isr_cmd_lost, sim_deadlocks, sim_null_timer_use;
int sim_queues_live, sim_timers_live, sim_isr_installs, sim_log_errors;
int sim_cfg_hys, sim_cfg_pull_up, sim_cfg_pull_down;
int sim_fail_alloc_at;
static int s_allocs;
static bool alloc_fails(void) { ++s_allocs; return sim_fail_alloc_at && s_allocs == sim_fail_alloc_at; }
uint64_t sim_cfg_mask;

static bool s_starved, s_in_timer_task, s_in_isr;

struct sim_timer {
    const char* name;
    TickType_t period;
    UBaseType_t autoReload;
    void* id;
    TimerCallbackFunction_t cb;
    bool active;
    uint32_t expiry;
    bool deleted;
};

enum { CMD_RESET, CMD_STOP, CMD_CHANGE, CMD_DELETE };
typedef struct { int kind; TimerHandle_t t; uint32_t sentAt; TickType_t period; } cmd_t;
static cmd_t s_q[SIM_TIMER_QUEUE_LEN];
static int s_qHead, s_qLen;

#define MAX_TIMERS 64
static TimerHandle_t s_all[MAX_TIMERS];
static int s_nAll;

/* ---------------- GPIO ---------------- */
#define NPINS 32
static int s_level[NPINS];
static bool s_intrEn[NPINS];
static gpio_isr_t s_isr[NPINS];
static void* s_isrArg[NPINS];
static gpio_int_type_t s_intrType[NPINS];

void sim_reset(void)
{
    sim_now = 0;
    sim_isr_cmd_lost = sim_deadlocks = sim_null_timer_use = 0;
    sim_queues_live = sim_timers_live = 0;
    sim_isr_installs = 0;
    sim_log_errors = 0;
    sim_fail_alloc_at = 0;
    s_allocs = 0;
    s_starved = s_in_timer_task = s_in_isr = false;
    s_qHead = s_qLen = 0;
    for (int i = 0; i < s_nAll; i++) {
        free(s_all[i]);
    }
    s_nAll = 0;
    memset(s_level, 0, sizeof s_level);
    memset(s_intrEn, 0, sizeof s_intrEn);
    memset(s_isr, 0, sizeof s_isr);
    memset(s_intrType, 0, sizeof s_intrType);
}

static bool q_push(cmd_t c)
{
    if (s_qLen == SIM_TIMER_QUEUE_LEN) {
        return false;
    }
    s_q[(s_qHead + s_qLen) % SIM_TIMER_QUEUE_LEN] = c;
    s_qLen++;
    return true;
}

static void process_cmd(cmd_t c)
{
    TimerHandle_t t = c.t;
    if (t->deleted) {
        return;
    }
    switch (c.kind) {
        case CMD_RESET:
            t->active = true;
            t->expiry = c.sentAt + t->period;
            break;
        case CMD_STOP:
            t->active = false;
            break;
        case CMD_CHANGE:
            t->period = c.period;
            t->active = true;
            t->expiry = sim_now + t->period;
            break;
        case CMD_DELETE:
            t->active = false;
            t->deleted = true;
            sim_timers_live--;
            break;
    }
}

void sim_run_timer_task(void)
{
    if (s_starved || s_in_timer_task || s_in_isr) {
        return;
    }
    s_in_timer_task = true;
    for (;;) {
        /* 1. the earliest expired timer, if any (FreeRTOS: expired timers first) */
        TimerHandle_t due = NULL;
        for (int i = 0; i < s_nAll; i++) {
            TimerHandle_t t = s_all[i];
            if (t->active && !t->deleted && (int32_t) (t->expiry - sim_now) <= 0) {
                if (!due || (int32_t) (t->expiry - due->expiry) < 0) {
                    due = t;
                }
            }
        }
        if (due) {
            if (due->autoReload) {
                due->expiry += due->period;
            } else {
                due->active = false;
            }
            due->cb(due);
            continue;
        }
        /* 2. one command from the queue */
        if (s_qLen) {
            cmd_t c = s_q[s_qHead];
            s_qHead = (s_qHead + 1) % SIM_TIMER_QUEUE_LEN;
            s_qLen--;
            process_cmd(c);
            continue;
        }
        break;
    }
    s_in_timer_task = false;
}

static BaseType_t send_cmd(TimerHandle_t t, int kind, TickType_t period, TickType_t wait)
{
    if (!t) {
        sim_null_timer_use++;
        fprintf(stderr, "    !! timer API called with a NULL handle (configASSERT on a real device)\n");
        return pdFAIL;
    }
    cmd_t c = { kind, t, sim_now, period };
    if (q_push(c)) {
        return pdPASS;
    }
    if (s_in_isr || wait == 0) {
        if (s_in_isr) {
            sim_isr_cmd_lost++;
        }
        return pdFAIL;
    }
    if (s_in_timer_task) {
        sim_deadlocks++;
        fprintf(stderr, "    !! DEADLOCK: the timer task waits (portMAX_DELAY) on its own full queue\n");
        return pdFAIL;
    }
    /* an ordinary task waits; the timer task makes room (if it may run) */
    bool was = s_starved;
    s_starved = false;
    sim_run_timer_task();
    s_starved = was;
    return q_push(c) ? pdPASS : pdFAIL;
}

TimerHandle_t xTimerCreate(const char* name, TickType_t period, UBaseType_t autoReload, void* id, TimerCallbackFunction_t cb)
{
    if (alloc_fails()) {
        return NULL;
    }
    TimerHandle_t t = calloc(1, sizeof *t);
    t->name = name;
    t->period = period;
    t->autoReload = autoReload;
    t->id = id;
    t->cb = cb;
    s_all[s_nAll++] = t;
    sim_timers_live++;
    return t;
}
void* pvTimerGetTimerID(TimerHandle_t t) { return t->id; }
BaseType_t xTimerStart(TimerHandle_t t, TickType_t w) { return send_cmd(t, CMD_RESET, 0, w); }
BaseType_t xTimerReset(TimerHandle_t t, TickType_t w) { return send_cmd(t, CMD_RESET, 0, w); }
BaseType_t xTimerStop(TimerHandle_t t, TickType_t w) { return send_cmd(t, CMD_STOP, 0, w); }
BaseType_t xTimerChangePeriod(TimerHandle_t t, TickType_t p, TickType_t w) { return send_cmd(t, CMD_CHANGE, p, w); }
BaseType_t xTimerDelete(TimerHandle_t t, TickType_t w) { return send_cmd(t, CMD_DELETE, 0, w); }
BaseType_t xTimerStopFromISR(TimerHandle_t t, BaseType_t* w) { (void) w; return send_cmd(t, CMD_STOP, 0, 0); }
BaseType_t xTimerResetFromISR(TimerHandle_t t, BaseType_t* w) { (void) w; return send_cmd(t, CMD_RESET, 0, 0); }

/* ---------------- queues (only length 1 / overwrite is used) ---------------- */
struct sim_queue { UBaseType_t item; int count; unsigned char buf[16]; };
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t item)
{
    (void) len;
    if (alloc_fails()) {
        return NULL;
    }
    QueueHandle_t q = calloc(1, sizeof *q);
    q->item = item;
    sim_queues_live++;
    return q;
}
BaseType_t xQueueOverwrite(QueueHandle_t q, const void* item) { memcpy(q->buf, item, q->item); q->count = 1; return pdPASS; }
BaseType_t xQueueReceive(QueueHandle_t q, void* buf, TickType_t w)
{
    (void) w;
    if (!q->count) {
        return pdFAIL;
    }
    memcpy(buf, q->buf, q->item);
    q->count = 0;
    return pdPASS;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { return q->count; }
void vQueueDelete(QueueHandle_t q) { free(q); sim_queues_live--; }

/* ---------------- tasks / time ---------------- */
void sim_starve(bool on) { s_starved = on; if (!on) sim_run_timer_task(); }
void sim_advance(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        sim_now++;
        sim_run_timer_task();
    }
}
void vTaskDelay(TickType_t t) { sim_advance(t); }

/* ---------------- GPIO ---------------- */
esp_err_t gpio_config(const gpio_config_t* c)
{
    sim_cfg_mask = c->pin_bit_mask;
    sim_cfg_hys = c->hys_ctrl_mode;
    sim_cfg_pull_up = c->pull_up_en;
    sim_cfg_pull_down = c->pull_down_en;
    for (int p = 0; p < NPINS; p++) {
        if (c->pin_bit_mask & (1ULL << p)) {
            s_intrType[p] = c->intr_type;
            s_intrEn[p] = c->intr_type != GPIO_INTR_DISABLE;
        }
    }
    return ESP_OK;
}
int gpio_get_level(gpio_num_t pin) { return s_level[pin]; }
esp_err_t gpio_install_isr_service(int f) { (void) f; sim_isr_installs++; return ESP_OK; }
esp_err_t gpio_isr_handler_add(gpio_num_t p, gpio_isr_t h, void* a) { s_isr[p] = h; s_isrArg[p] = a; return ESP_OK; }
esp_err_t gpio_isr_handler_remove(gpio_num_t p) { s_isr[p] = NULL; return ESP_OK; }
esp_err_t gpio_set_intr_type(gpio_num_t p, gpio_int_type_t t) { s_intrType[p] = t; s_intrEn[p] = t != GPIO_INTR_DISABLE; return ESP_OK; }
esp_err_t gpio_intr_enable(gpio_num_t p) { s_intrEn[p] = s_intrType[p] != GPIO_INTR_DISABLE; return ESP_OK; }
esp_err_t gpio_intr_disable(gpio_num_t p) { s_intrEn[p] = false; return ESP_OK; }

void sim_set_level(int pin, int level)
{
    if (s_level[pin] == level) {
        return;
    }
    s_level[pin] = level;
    if (s_intrEn[pin] && s_isr[pin] && s_intrType[pin] == GPIO_INTR_ANYEDGE) {
        s_in_isr = true;
        s_isr[pin](s_isrArg[pin]);
        s_in_isr = false;
    }
    sim_run_timer_task();
}
