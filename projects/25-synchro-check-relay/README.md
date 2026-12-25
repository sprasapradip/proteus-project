# Synchro-check relay and auto-synchroniser (ANSI 25)

Before a generator can be connected to the grid (paralleled), three things must match: voltage, frequency and phase. Close the breaker with the phases 120° apart and the machine is yanked into step with a torque that can shear a coupling or damage a winding. This relay does the job of the synchroscope and the operator's hand on a hydro or diesel set. It measures slip and phase angle every cycle, nudges the governor and AVR, and times the close command so the breaker's contacts touch at 0°, allowing for the breaker's own closing time. There are hundreds of small hydro plants in Nepal and every one of them does this every time it starts.

![wiring](images/wiring.png)

## What it measures (every bus cycle)

| Quantity | How |
|---|---|
| f_bus, f_gen | D2 (INT0) and D3 (INT1) zero crossings, time-stamped at 0.5 µs (Timer1 plus overflow count), 8 periods averaged |
| Slip s = f_gen − f_bus | Positive when the generator is faster |
| Phase angle δ | δ = −360°·(t_gen_edge − t_bus_edge) / T_bus, positive when the generator is ahead |
| V_bus, V_gen | A0 / A1 from precision rectifiers, 230 V = 2.30 V |

## When it closes

**Synchro-check window:** |ΔV| ≤ 5 %, 0 < s ≤ 0.20 Hz and |δ| ≤ 20°.

The slip must be positive: a generator slightly faster than the grid picks up a little load as soon as it's connected, whereas a slower one would motor and trip on reverse power.

**Breaker-time compensation.** A breaker takes T_CB (80 ms here, set from the breaker's test sheet) from the close command to its main contacts touching. In that time the angle moves 360·s·T_CB degrees, which is 2.9° at 0.1 Hz slip and 5.8° at 0.2 Hz. So the command goes out T_CB before the predicted zero crossing of the angle:

  t_zero = −δ / (360·s),  issue the command at t_zero − T_CB

This is scheduled with `micros()` within the current cycle. A plain synchro-check relay just closes "somewhere in the window" and the contacts can touch up to 20° + 5.8° off. This one aims for 0°.

**Auto mode** (D10 high). Every second:
- Governor RAISE/LOWER pulses (D4/D5) steer the slip to +0.10 Hz.
- AVR RAISE/LOWER pulses (D6/D7) bring ΔV inside 2 %.
- Pulse length is proportional to the error, 50 to 600 ms.

**Check-only mode** (D10 low) closes only when the operator has matched the machine, and never pulses.

**Dead bus.** If the bus is below 10 % with no zero crossings and the generator is healthy, it closes at once. That's for black start and an isolated mini-grid.

## Pins

| Pin | Use |
|---|---|
| D2 / D3 | Bus / generator zero-crossing detectors (transformer + LM393, or H11AA1) |
| A0 / A1 | Bus / generator voltage, precision rectifier |
| D4 / D5 | Governor raise / lower |
| D6 / D7 | AVR raise / lower |
| D8 | Breaker CLOSE (500 ms pulse) |
| D9 | In-window LED |
| D10 | Mode: high = auto, low = check only |
| D13 | Heartbeat |

## Files

| File | What it is |
|---|---|
| `firmware/synchro_check/synchro_check.ino` | Firmware |
| `firmware/build/synchro_check.hex` | HEX |
| `test/sim_test.c` | Test with a generator that answers the governor and AVR, and an 80 ms breaker |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. Bus: a `CLOCK` at 50.000 Hz on D2. Generator: a `CLOCK` at 50.15 Hz on D3. The angle walks through 360° every 6.7 s, which you can watch in the SYNC lines.
3. A0 and A1: `POT-HG` at 2.30 V. Set D10 low (check only).
4. D8 pulses about 80 ms before the two clocks line up. Put both clocks and D8 on the `OSCILLOSCOPE`: the rising edges coincide 80 ms after D8 rises.
5. Auto mode needs a generator model that responds, which Proteus clocks don't, so use the simulator test for that part.

## Output

Real lines from the test:

```
SYNC,fbus=50.000,fgen=50.594,slip=0.594,angle=161.3,Vbus=230,Vgen=215,win=0,mode=AUTO,closed=0
SYNC,fbus=50.000,fgen=50.157,slip=0.157,angle=-7.2,Vbus=230,Vgen=226,win=1,mode=AUTO,closed=0
CLOSE,by=sync,angle_at_command=-4.5,slip=0.157,predicted_at_contact=0.0,t=21.251
CLOSE,by=dead-bus,angle_at_command=0.0,slip=0.000,predicted_at_contact=0.0,t=0.160
```

## Tested

The test runs two phase accumulators, bus and generator, and drives both zero-crossing inputs edge by edge. The generator's speed changes at 0.1 Hz/s and its voltage at 10 V/s while a governor or AVR pulse is on. When CLOSE rises, the breaker's contacts touch 80 ms later, and the test records the true phase angle at that instant.

| Case | Result |
|---|---|
| Frequency and slip | 49.994 / 50.302 Hz, slip 0.308 Hz (the edges sit on a 20 µs grid, so ±0.006 Hz is the test's resolution) |
| Angle sign | 60° ahead reads 60.1°, 45° behind reads −45.0° |
| Auto mode: 50.6 Hz, 215 V onto 50.0 Hz, 230 V | Governor and AVR pulses used. Closed after 21 s at slip 0.156 Hz and ΔV −1.7 %. **Angle at contact 0.88°** |
| Check-only: 50.12 Hz, 228 V | No pulses. **Angle at contact −0.04°** |
| Slip 0.40 Hz / voltage 8 % low / generator slower | Not closed |
| Dead bus | Closed, reported as dead-bus |

All 17 checks pass.

## Ideas to continue

- Learn T_CB automatically: measure the time from CLOSE to the breaker's auxiliary contact, and average it.
- Acceleration compensation: if the slip is changing (a governor still acting), predict with s + ds/dt·t.
- Phase-locked synchronising for an islanded mini-grid that later reconnects to the INPS.

## References

- IEEE C37.2 (device 25), IEEE Std C50.12/C50.13 (synchronising limits for generators)
- P. Kundur, *Power System Stability and Control*, ch. 3 and 8 (synchronous machines, paralleling)
- M. Thompson, "Fundamentals and advancements in generator synchronizing systems", Schweitzer Engineering Laboratories, 2012
