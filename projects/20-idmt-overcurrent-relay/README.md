# Numerical overcurrent relay (ANSI 50 / 51 / 51N)

A numerical overcurrent and earth-fault relay of the kind on every 11 kV feeder panel in an NEA substation: inverse definite minimum time (IDMT) phase protection, an instantaneous high-set element, and an earth-fault element. Every curve in IEC 60255-151 and IEEE C37.112 is built in. The simulator test checks each trip time against the standard's formula, including with harmonics and a fully offset fault current.

![wiring](images/wiring.png)

## Elements

| ANSI | Element | Setting range | Default |
|---|---|---|---|
| 51 | Phase IDMT | Any curve below, TMS/TD, pick-up Is | IEC SI, TMS 0.1, Is 100 A |
| 50 | Phase high-set, instantaneous | Primary amps | 1500 A (15 × Is) |
| 51N | Earth fault, IDMT or definite time | Same curves + DT | DT 0.5 s, 20 A |

Curves, with M = I / Is:

| Curve | Formula | Constants |
|---|---|---|
| IEC SI / VI / EI / LTI | t = TMS · k / (M^α − 1) | k, α = 0.14, 0.02 / 13.5, 1 / 80, 2 / 120, 1 |
| IEEE MI / VI / EI | t = TD · (A / (M^p − 1) + B) | A, p, B = 0.0515, 0.02, 0.114 / 19.61, 2, 0.491 / 28.2, 2, 0.1217 |
| DT | t = setting | |

Pick-up is at 1.0 × Is and drop-off at 0.95 × Is, with instantaneous reset.

## How it works

**Measurement.** A0 (phase CT) and A1 (residual CT) are each sampled 32 times per cycle: Timer1 runs at 3200 conversions/s, alternating the two channels. The phasor of the fundamental comes from a recursive full-cycle DFT:

  Re ← Re + (x_new − x_old)·cos(2πn/N),  Im ← Im + (x_new − x_old)·(−sin(2πn/N))

where x_old is the sample from one cycle ago in the same slot. This runs in integers with a Q14 table, so it equals the direct sum exactly and never drifts, and it costs two multiplies per sample. Like a real numerical relay it removes harmonics completely and most of a decaying DC offset. A peak or plain-RMS relay would over-reach on an offset fault, and the test shows this one doesn't.

**Integrating timer.** Every 5 ms the IDMT element adds dt / t(M) to an accumulator and trips at 1.0. With a constant current this gives exactly the curve time. With a current that changes during the fault (a motor starting, a fault evolving) it follows the dynamic behaviour IEC 60255-151 describes.

**High-set.** It is checked every 5 ms against the DFT magnitude, which still rises during the first cycle. At 20 × Is the trip comes 17 ms after inception, well inside one cycle.

**Event record.** The last 4 trips (element, current, multiple, time) are stored in EEPROM. Send `e` to print them.

## Front end

| Input | Parts |
|---|---|
| Phase CT | Line CT 100/1 A → interposing CT 1/0.05 A → 1 Ω burden. 1 A secondary is 50 mV rms. Bias at 2.5 V (two 10k + 10 µF). |
| Residual CT | The same, from the residual connection of three phase CTs or a core-balance CT |

Full scale is ±2.45 V peak = 34 A secondary rms, so a 25 × Is fault on a 1 A pick-up still doesn't clip. Change `CT_RATIO` and `A_PER_COUNT` for your CTs.

| Pin | Use |
|---|---|
| D7 | Trip relay (latched): a transistor drives the auxiliary relay, whose contact goes to the breaker trip coil |
| D8 / D9 | Pick-up LED / trip LED |
| D10 / D11 | Phase flag / earth flag |
| D2 | Reset button |

## Settings (serial 115200)

| Send | Sets |
|---|---|
| `c0`..`c7` / `C0`..`C7` | Phase / earth curve: 0 SI, 1 VI, 2 EI, 3 LTI, 4 IEEE MI, 5 IEEE VI, 6 IEEE EI, 7 DT |
| `t0.1` / `T0.5` | TMS (or DT seconds) |
| `p100` / `P20` | Pick-up, primary amps |
| `h1500` | High-set, primary amps |
| `s` / `e` / `r` | Show settings / events / reset |

Settings are kept in EEPROM.

## Files

| File | What it is |
|---|---|
| `firmware/overcurrent_relay/overcurrent_relay.ino` | Firmware (uses EEPROM, see `libs.txt`) |
| `firmware/build/overcurrent_relay.hex` | HEX |
| `test/sim_test.c` | Trip-time test against the curve formulas |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. Phase current: a `VSINE` on A0 with offset 2.5 V and 50 Hz. Amplitude = I_primary / 100 × 0.0707 V. So 100 A (1 × Is) is 70.7 mV, and 500 A is 354 mV.
3. To make a fault, put two `VSINE` sources in series (load and fault), with the fault one switched in by a `SWITCH` or set to start later (its delay). Or change the amplitude and restart.
4. Earth current: the same on A1.
5. `LED`s on D8 to D11, a `RELAY` with a driver transistor on D7, and a button on D2.
6. Time the trip with a `COUNTER TIMER` started by the fault switch and stopped by D7. With SI, TMS 0.1, 500 A you should see 0.43 s.

## Tested

Real trip times from the test. Each tolerance is IEC 60255-151 class 5, which is ±5 % or ±40 ms, whichever is larger:

| Element | Fault | Curve says | Relay tripped |
|---|---|---|---|
| IEC SI TMS 0.1 | 2 × / 5 × / 10 × | 1.003 / 0.428 / 0.297 s | 1.013 / 0.436 / 0.303 s |
| IEC VI TMS 0.1 | 2 × / 5 × | 1.350 / 0.338 s | 1.362 / 0.350 s |
| IEC EI TMS 0.2 | 5 × / 10 × | 0.667 / 0.162 s | 0.679 / 0.176 s |
| IEEE MI TD 1 | 5 × | 1.688 s | 1.698 s |
| SI, 2 × with 30 % 3rd harmonic | | 1.003 s | 1.016 s |
| SI, 5 × with full DC offset (τ 60 ms) | | 0.428 s | 0.436 s |
| 50 high-set | 20 × | < 40 ms | 17 ms |
| 51N DT 0.5 s | 40 A | 0.500 s | 0.510 s |

The relay is consistently 6–14 ms slower than the formula: that's the DFT window filling (up to one cycle) plus the 5 ms timer step, the same as a real numerical relay's measuring time. Also checked: no pick-up at 0.95 × Is, pick-up at 1.08 × Is, the trip stays latched after the fault clears, reset, and the event record. All 21 checks pass.

## Coordination example

Feeder relay: IEC SI, Is = 100 A, TMS 0.1. Incomer above it: IEC SI, Is = 300 A. For a 2000 A fault on the feeder:
- Feeder: M = 20, t = 0.1 × 0.14 / (20^0.02 − 1) = 0.227 s, and its 50 element trips faster still.
- Incomer: M = 6.67. For a grading margin of 0.3 s it must take at least 0.527 s, so TMS ≥ 0.527 × (6.67^0.02 − 1) / 0.14 = 0.146. Use 0.15.

## References

- IEC 60255-151:2009, Functional requirements for over/under current protection
- IEEE C37.112-2018, Inverse-time characteristics for overcurrent relays
- A. G. Phadke, J. S. Thorp, *Computer Relaying for Power Systems*, ch. 3 (DFT phasor estimation)
