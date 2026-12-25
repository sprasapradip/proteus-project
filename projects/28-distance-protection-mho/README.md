# Distance protection relay, mho characteristic (ANSI 21)

Distance protection is the main protection of every transmission line in Nepal's 132 kV and 220 kV grid. Instead of looking at current alone, it measures the impedance from the relay to the fault, Z = V/I. Because the line's impedance is proportional to its length, that tells it how far away the fault is, so it can trip instantly for a fault on its own line and wait for one further on. This relay has three mho zones in the classical phase-comparator form, memory polarisation for close-in faults, and a load blinder. The test checks reach, timing, directionality and the effect of fault resistance.

![wiring](images/wiring.png)

## The line

| | |
|---|---|
| Line | 132 kV, 50 km, 0.4 Ω/km at 75°: Z_L = 20 Ω primary |
| CT / PT | 600/1 A, 132 kV / 110 V |
| Secondary impedance | Z_sec = Z_prim × CT ratio / PT ratio = 20 × 600 / 1200 = **10 Ω ∠75°** |

This is one measuring loop. A full relay has six (three phase-to-earth with zero-sequence compensation k₀ = (Z₀ − Z₁)/3Z₁, and three phase-to-phase), each the same as this one with a different V and I.

## How it works

**Measurement.** A0 is voltage (63.5 V secondary = 1.0 V rms at the ADC) and A1 is current (60 mV per secondary amp, 20 A full range). 32 samples per cycle per channel, sliding DFT phasors, with the current phasor rotated back π/32 for its later sampling instant. Every 5 ms, Z = V/I.

**Zones**, along the line angle:

| Zone | Reach | Delay | Purpose |
|---|---|---|---|
| 1 | 80 % of the line | Instantaneous | Not 100 %: CT/PT and line-data errors could make it overreach into the next line |
| 2 | 120 % | 300 ms | Covers the last 20 % of this line, and backs up the next bus |
| 3 | 200 % | 1 s | Remote back-up for the next line |

**Mho comparator.** A mho is a circle through the origin, with diameter Z_r along the line angle. The relay implements it the way real relays do, as a phase comparison:

  operate when Re[(I·Z_r − V)·conj(V_pol)] > 0

With V_pol = V, this is exactly "Z inside the circle with diameter Z_r".

**Memory polarisation.** V_pol is the healthy voltage phasor from 50 ms before the fault, held for 500 ms. For a bolted fault right at the relay V ≈ 0, so self-polarisation has nothing to compare and no direction. With memory, the characteristic grows backwards towards the source for forward faults (a close-in fault still trips Zone 1), while a reverse fault, whose current flows back into the bus, stays out. The test checks both.

**One cycle before judging.** For one cycle after a fault the DFT window holds a mix of load and fault samples, so the apparent impedance sweeps across the R-X plane and can pass through Zone 1 for a fault that is really in Zone 2. That's transient overreach. Zones are judged from 20 ms after the fault detector (|I| > 2 A) picks up.

**Load blinder.** Heavy load can reach into Zone 3 on a long line. Any impedance above the minimum load impedance (0.9·V_n / I_max = 28.6 Ω) within ±30° of the resistive axis is treated as load. Setting it from the real load limit matters: my first version used "angle < 45° and |Z| > 5 Ω", which also hid a 5 Ω resistive fault. The test caught it.

| Pin | Use |
|---|---|
| A0 / A1 | V / I from the PT and CT secondaries through isolating transformers, on a 2.5 V bias |
| D7 | Trip (latched) |
| D8, D9, D10 | Zone 1, 2, 3 flags |
| D2 | Reset |

## Files

| File | What it is |
|---|---|
| `firmware/distance_relay_mho/distance_relay_mho.ino` | Firmware |
| `firmware/build/distance_relay_mho.hex` | HEX |
| `test/sim_test.c` | Test with a source, the line and faults at any distance and resistance |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. Voltage: a `VSINE` on A0, offset 2.5 V, amplitude 1.41 V (63.5 V), 50 Hz, phase 0.
3. Current: a `VSINE` on A1, offset 2.5 V, 50 Hz. For a fault at 50 % of the line (Z = 5 Ω∠75°), fed from 63.5 V behind 4 Ω∠85°, the voltage source's amplitude becomes 0.79 V (35.4 V) and the current's 0.60 V (7.08 A) with a 4.17 ms delay (75°).
4. Switch from load to fault values with `PWLIN` or switched sources, and Zone 1 trips in about 30 ms.
5. To plot an R-X diagram, export the `Z,` lines (magnitude, angle) to a spreadsheet.

## Output

Real trip lines from the test:

```
TRIP,zone=1,Z=5.00,ang=75.0,m=50%,after_ms=22
TRIP,zone=2,Z=9.98,ang=75.0,m=100%,after_ms=324
TRIP,zone=3,Z=17.01,ang=75.1,m=170%,after_ms=1024
TRIP,zone=1,Z=0.10,ang=74.9,m=1%,after_ms=22
TRIP,zone=2,Z=7.94,ang=37.6,m=63%,after_ms=323
```

## Tested

Faults come from a 63.5 V source behind Z_s = 4 Ω∠85°: I = V_s / (Z_s + m·Z_L + R_f) and V = I·(m·Z_L + R_f). Trip time is measured from the instant the fault waveform starts.

| Fault | Result |
|---|---|
| Load: 0.8 A at 25.8° | Measured 79.47 Ω∠25.7°, no trip |
| 50 % of the line | Zone 1, 30 ms, measured 5.00 Ω = 50 % |
| 100 % | Zone 2, 334 ms |
| 170 % | Zone 3, 1040 ms |
| 250 % | No trip |
| 1 % bolted (V = 1.55 V) | Zone 1, 29 ms, through memory polarisation |
| Reverse fault behind the relay | No trip |
| 50 % through R_f = 5 Ω | Zone 2: seen as 7.9 Ω∠37.6°, the relay thinks 63 % |
| Heavy load, 3 A at 30° | No trip |

All 11 checks pass.

The last fault shows the mho's known weakness. Fault resistance adds a real part, the apparent impedance swings towards the R axis, and the relay under-reaches: a fault at 50 % is seen at 63 % and only Zone 2 trips it. Quadrilateral characteristics, with a separate resistive reach, are the usual answer, and that's where project 32 (fault location) continues.

## References

- A. G. Phadke, J. S. Thorp, *Computer Relaying for Power Systems*, ch. 5 (distance protection, phase comparators)
- G. Ziegler, *Numerical Distance Protection: Principles and Applications*, Siemens, 4th ed.
- IEEE C37.113-2015, Guide for protective relay applications to transmission lines
