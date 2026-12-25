# Under-frequency load shedding relay with ROCOF (ANSI 81U / 81R / 81O)

When a big generator trips, the frequency of the whole grid falls. If it falls far enough, the remaining generators' own under-frequency protection trips them too and the grid collapses. Nepal's grid has gone dark exactly like this. An under-frequency load shedding (UFLS) scheme disconnects feeders in stages to balance load and generation before that happens, then reconnects them one by one. This relay does both. It also uses the rate of change of frequency (ROCOF) to shed early when the fall is fast.

![wiring](images/wiring.png)

## What it does

| Element | Setting (example, edit `STAGES[]`) | Action |
|---|---|---|
| 81U stage 1 | f < 49.0 Hz for 200 ms | Shed feeder group 1 (D4) |
| 81U stage 2 | f < 48.7 Hz for 200 ms | Shed group 2 (D5) |
| 81U stage 3 | f < 48.4 Hz for 200 ms | Shed group 3 (D6) |
| 81U stage 4 | f < 48.0 Hz for 100 ms | Shed group 4 (D7) |
| 81R anticipatory | f < 49.5 Hz and df/dt < −1.0 Hz/s for 100 ms | Shed groups 1 and 2 together, before 49.0 Hz |
| 81O | f > 51.5 Hz for 500 ms | Alarm output (D8), for generator rejection |
| Restoration | f > 49.8 Hz and df/dt ≥ −0.05 Hz/s for 30 s | Reconnect one group, last shed first, then one every 30 s |
| Blocking | Bus voltage < 70 %, or no zero crossing for 100 ms | No shedding, D9 on |

The settings are examples. The real ones come from a system study by the grid operator (NEA's system operation department for the INPS), matched to the generation mix and the governor response.

## How it works

**Frequency.** A zero-crossing detector on the bus PT gives a square wave on D2 (INT0). Each rising edge is time-stamped from Timer1 running freely at 0.5 µs per tick, extended to 32 bits by counting overflows. The ISR checks for an overflow that is pending but not yet counted, which is the classic bug in this kind of time-stamping. The frequency is the average of the last 5 periods (100 ms), refreshed every cycle:

  f = 5 / Σ T_i,  with T_i in seconds = ticks × 0.5 µs

Resolution at 50 Hz is 0.5 µs in 100 ms, which is 0.00025 Hz.

**ROCOF.** The least-squares slope of the last 10 frequency values (200 ms):

  df/dt = (n·Σxy − Σx·Σy) / (n·Σx² − (Σx)²)

A two-point difference (f_now − f_prev)/Δt amplifies measurement noise. The regression averages it out. In the test the steady-state ROCOF reads ±0.013 Hz/s.

**Why anticipatory shedding helps.** After losing generation ΔP, the initial ROCOF is −ΔP·f₀ / (2H·S). Shedding the same amount at 49.24 Hz rather than 48.8 Hz leaves less of the fall to arrest, so the frequency nadir is higher.

**Blocking.** A fault near the relay depresses the voltage and distorts zero crossings, which can look like a frequency excursion. Below 70 % voltage, or with no edges for 100 ms, nothing is shed.

## Hardware

| Pin | Connection |
|---|---|
| D2 | Zero-crossing detector: 230/6 V transformer, then LM393 comparator with hysteresis (or an H11AA1 optocoupler) |
| A0 | Bus voltage: the same transformer, rectified and filtered, 230 V reads 2.30 V |
| D4..D7 | Stage relays, each driving its feeder breaker's trip circuit |
| D8 | Over-frequency alarm |
| D9 | Blocked / loss-of-signal indication |
| D13 | Heartbeat |

## Files

| File | What it is |
|---|---|
| `firmware/ufls_rocof_relay/ufls_rocof_relay.ino` | Firmware |
| `firmware/build/ufls_rocof_relay.hex` | Real time (30 s restoration) |
| `firmware/build/ufls_rocof_relay_sim_x10.hex` | Restoration delays 10× shorter, for Proteus |
| `test/sim_test.c` | Test that drives D2 with frequency disturbance profiles |

## Building it in Proteus

1. `ARDUINO UNO` with the `_sim_x10` HEX. A `VIRTUAL TERMINAL` at 115200.
2. On D2, a `CLOCK` generator at 50 Hz (or a `VSINE` into a comparator). Change its frequency while running to 48.9 Hz and watch stage 1 shed after 200 ms. Set it back to 50 Hz and stage 1 comes back 3 s later.
3. A0: a `POT-HG` set to 2.30 V. Turn it below 1.61 V to see blocking.
4. Proteus's `CLOCK` can't ramp its frequency smoothly, so test the ROCOF element with the simulator test. Or use a `VCO`-style source driven from a `PWLIN` ramp.

## Tested

The test plays the grid. It places every edge on D2 at its exact time for a frequency that follows a scripted profile, running the AVR to absolute cycle counts so the clocks can't drift apart. Real event lines:

```
SHED,stage=1,f=48.962,rocof=-0.20,by=81U,t=8.967
RESTORE,stage=1,f=50.000,t=16.230
SHED,stage=1,f=49.349,rocof=-1.49,by=81R,t=17.773
SHED,stage=2,f=49.349,rocof=-1.49,by=81R,t=17.775
RESTORE,stage=2,f=50.000,t=23.075
RESTORE,stage=1,f=50.000,t=26.074
SHED,stage=1,f=48.838,rocof=-0.82,by=81U,t=29.649
SHED,stage=4,f=47.929,rocof=-0.80,by=81U,t=30.788
```

| Scenario | Result |
|---|---|
| 50 Hz / 50.2 Hz | Measured 50.0000 / 50.2010 Hz |
| −0.2 Hz/s down to 48.85 Hz | Stage 1 sheds 5.269 s after the start (5.25 expected). Stage 2 doesn't (stays above 48.7). Steady ROCOF 0.013 Hz/s |
| Recovery | Not restored 2.5 s after 49.8 Hz, restored at 3 s (scaled 30 s) |
| −1.5 Hz/s (generator trip) | Stages 1 and 2 shed by 81R at 49.24 Hz, before 49.0. Restored in reverse order |
| −0.8 Hz/s down to 47.8 Hz | All four stages shed, then all restored one by one |
| Under-voltage, loss of signal | Blocked, nothing shed, unblocks when cleared |
| 51.7 Hz | 81O alarm, clears below 51.5 |

All 26 checks pass.

The test also caught two real bugs. The first was in the loss-of-signal check: an edge stamped after `now` was read made `now − edge` wrap to 49 days. That flagged a false loss of signal and restarted the restoration timer, so restoration could be delayed forever. The fix is a signed comparison. The second was in the test harness: running the AVR to "current cycle + step" let its clock fall 0.09 % behind the signal. It now uses absolute cycle targets.

## Ideas to continue (thesis topics)

- **Adaptive UFLS.** Estimate ΔP from the initial ROCOF and the system inertia H, and shed just enough load in one step.
- **Inertia estimation online.** As solar and wind replace synchronous machines in the INPS, H falls and ROCOF gets steeper. Measure H from each event.
- **PMU-based wide-area shedding.** Several relays on GPS time, sharing ROCOF over a network.

## References

- IEEE C37.117-2007, Guide for the application of protective relays used for abnormal frequency load shedding and restoration
- P. Kundur, *Power System Stability and Control*, ch. 11 (frequency response, inertia, swing equation)
- ENTSO-E, *Frequency stability evaluation criteria for the synchronous zone*, on ROCOF withstand
