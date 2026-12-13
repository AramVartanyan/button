// CButton (button_obj.cpp) through the same simulation.
#include <cstdio>
#include "include/sim.h"
#include "iot_button.h"
static int taps, presses;
static void tap(void*) { taps++; }
static void press(void*) { presses++; }
int main()
{
    int pass = 0, fail = 0;
    sim_reset();
    sim_set_level(4, 1);
    {
        CButton b(GPIO_NUM_4, BUTTON_ACTIVE_LOW);
        b.set_evt_cb(BUTTON_CB_TAP, tap, nullptr);
        b.add_on_press_cb(2, press, nullptr);
        sim_advance(100);
        sim_set_level(4, 0); sim_advance(150); sim_set_level(4, 1); sim_advance(300);
        sim_set_level(4, 0); sim_advance(2500); sim_set_level(4, 1); sim_advance(300);
        bool ok = taps == 1 && presses == 1;
        std::printf("  %s  CButton: tap -> TAP, hold 2.5 s -> on_press(2)\n", ok ? "PASS   " : "FAIL   ");
        ok ? pass++ : fail++;
    } // destructor -> iot_button_delete
    sim_advance(10);
    bool freed = sim_queues_live == 0 && sim_timers_live == 0;
    std::printf("  %s  CButton destructor: everything freed (queues %d, timers %d)\n",
                freed ? "PASS   " : "FAIL   ", sim_queues_live, sim_timers_live);
    freed ? pass++ : fail++;
    std::printf("C++ wrapper: %d pass, %d fail\n", pass, fail);
    return fail;
}
