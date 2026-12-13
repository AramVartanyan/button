/* Host simulation of the ESP-IDF / FreeRTOS pieces the button library uses. */
#ifndef SIM_H
#define SIM_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef unsigned long UBaseType_t;
#define portBASE_TYPE long
#define pdFALSE 0
#define pdTRUE 1
#define pdPASS 1
#define pdFAIL 0
#define portMAX_DELAY ((TickType_t) 0xffffffffUL)
#define portTICK_PERIOD_MS 1
#define portYIELD_FROM_ISR() do {} while (0)
typedef struct sim_timer* TimerHandle_t;
typedef void (*TimerCallbackFunction_t)(TimerHandle_t);
typedef struct sim_queue* QueueHandle_t;

/* simulator control (used by the tests) */
#define SIM_TIMER_QUEUE_LEN 10
extern uint32_t sim_now;                 /* virtual time, ms */
void sim_reset(void);
void sim_advance(uint32_t ms);           /* run time forward; the timer task runs unless starved */
void sim_set_level(int pin, int level);  /* drive a pin; fires the GPIO interrupt on a change */
void sim_starve(bool on);                /* timer task cannot run (a higher-priority task is busy) */
void sim_run_timer_task(void);
/* counters */
extern int sim_isr_cmd_lost;             /* FromISR commands dropped: timer queue full */
extern int sim_deadlocks;                /* timer task blocked on its own full queue */
extern int sim_null_timer_use;           /* a timer API called with a NULL handle */
extern int sim_queues_live, sim_timers_live;
extern int sim_isr_installs;
extern int sim_fail_alloc_at;           /* n-th timer/queue creation after sim_reset() returns NULL (0 = never) */
extern int sim_cfg_hys;                  /* the extra gpio_config_t field as gpio_config saw it */
extern uint64_t sim_cfg_mask;
extern int sim_cfg_pull_up, sim_cfg_pull_down;
#ifdef __cplusplus
}
#endif
#endif
