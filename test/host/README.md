# Host test of the button library

`button.c` and `button_obj.cpp` are compiled **unchanged** on a Linux / macOS
host against a small simulation of the ESP-IDF and FreeRTOS pieces they use
(`include/`, `sim.c`): GPIO levels and the edge interrupt, FreeRTOS software
timers with the timer task and its 10-command queue, queues, and virtual time
(1 tick = 1 ms). Virtual buttons are driven by the test and the callbacks that
arrive, and when, are checked.

```sh
./run.sh            # tests ../../button
./run.sh <path>     # tests another copy of the library's button/ directory
```

`run.sh` builds and runs everything twice — the default (ESP-IDF) build and the
ESP8266 path (`CONFIG_IDF_TARGET_ESP8266`) — and exits non-zero on any failure.
Needs only `gcc` and `g++`. Nothing here is part of the component build.

## What is covered

| # | Area |
|---|---|
| 1–5 | PUSH / RELEASE / TAP, the 50 ms glitch filter, contact bounce, `add_on_press_cb`, `add_on_release_cb` |
| 6 | A button with TAP + a 4 s release callback + a 9 s press callback: taps, 5 s and 10 s holds |
| 7 | SERIAL (`set_evt_cb` and `set_serial_cb`): timing, stop on release, nothing without a press |
| 8 | Active-high contact sensor, closed or open at power-up (no ghost first event) |
| 9 | A button held at power-up |
| 10 | `gpio_config_t` fully initialised |
| 11 | `iot_button_delete` frees everything |
| 12 | `iot_button_rm_cb` for every type, unknown type, NULL handle |
| 13–15 | Timer task starved while the contact bounces; a timer expiring with a full timer queue (no deadlock); 1000 bouncy presses |
| 16 | Out of memory in `create`, `add_on_press_cb`, `add_on_release_cb`, `set_serial_cb` |
| C++ | `CButton` (`button_obj.cpp`) and its destructor |

## Known behaviours (documented, unchanged)

These are reported as `KNOWN` and do not fail the run:

- Held past both the release threshold and a press threshold (e.g. 4 s and
  9 s), the release callback also runs on release.
- A button held at power-up: its release counts as one tap.
- While the timer task cannot run, commands from the interrupt are dropped
  once the timer queue is full; the press still resolves on the next edges.

## Limits

The simulation follows the FreeRTOS timer service closely (command queue,
expired timers before commands, FromISR calls never wait), but it is not the
real kernel and not real hardware: test new behaviour on a device as well.
