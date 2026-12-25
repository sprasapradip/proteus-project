# Anti-islanding for a grid-tied inverter: passive protection and frequency drift

**Status: open research project.** The baseline detects islands with passive relays and two active methods (AFD and SFS). The test reproduces each method's non-detection zone (NDZ), the region where it fails, instead of hiding it.

When the 11 kV line feeding a village is switched off for maintenance, every grid-tied inverter on it (rooftop solar, a micro-hydro plant synchronised to the grid) must stop within 2 s (IEEE 1547). Otherwise it keeps the "dead" line live for the crew. An inverter that keeps running is islanding. If the local load happens to match the inverter's output in both real and reactive power, nothing changes when the grid goes: voltage and frequency stay put, and passive relays have nothing to see. Active methods deliberately push the frequency. With the grid present nothing moves, without it the frequency runs away. But they cost power quality, and they have their own blind spots.

![wiring](images/wiring.png)

## What the firmware does

The firmware is both the inverter's current-reference generator and its protection.

| Pin | Use |
|---|---|
| A0 | PCC voltage, 230 V = 1.0 V rms on the 2.5 V bias, 6400 samples/s |
| D11 | Current reference, Timer2 PWM 62.5 kHz, 128 = zero, ±127 = ±12.3 A (2 kW at 230 V). It feeds the inverter's current controller |
| D7 | Output relay, opened on a trip |

**Current reference.** Every voltage zero crossing (interpolated) starts a half sine. In active frequency drift (AFD), that half sine is a little faster than the voltage, lasting a fraction (1 − cf) of the half period, and then the current waits at zero until the next crossing. The fundamental of that current leads the voltage by about π·cf/2. With the grid there, the grid sets the frequency and nothing happens. In an island, the RLC load's phase must match the inverter's, so the frequency moves until it does.

**Sandia frequency shift (SFS)** adds positive feedback: cf = cf₀ + K·(f − 50). If the frequency rises, the current leads more and pushes it further.

**Latency compensation.** The first version let the current start at the detected crossing. Between the ADC conversion delay, the interpolation and the zero-order hold of each output value, the current lagged the voltage by about 1.5 samples (4°). That works exactly like a negative chopping fraction. With a balanced load and passive protection only, the island's frequency drifted *down* to 47.8 Hz, and the test reported a "detection" that was really an artefact. The half sine now starts at the phase it would have reached by then. Any real inverter with a zero-crossing-synchronised reference has the same issue. A PLL hides it, but doesn't remove it.

| Mode (serial) | cf₀ | K |
|---|---|---|
| `P` passive only | 0 | 0 |
| `A` AFD | 0.02 | 0 |
| `S` SFS | 0.02 | 0.08 per Hz |

**Protection**, in all modes:

| Element | Trips if |
|---|---|
| Voltage | Outside 0.88–1.10 pu for 0.5 s |
| Frequency | Outside 49.5–50.5 Hz for 0.5 s |
| ROCOF | Above 2.5 Hz/s for 0.2 s. Grid codes now require riding through 2 Hz/s, so it can't be set lower |

## Where each method can't see

Near 50 Hz, a parallel RLC load with quality factor Q_f has a phase angle of about 2·Q_f·Δf/f₀. The inverter's is π/2·(cf₀ + K·Δf). The island settles where they are equal:

  Δf = (π/2)·cf₀ / (2·Q_f/f₀ − π·K/2)

| Method | Detected if |
|---|---|
| Passive | Never, for a balanced load (Δf = 0) |
| AFD | Δf = 0.785/Q_f Hz > 0.5 Hz, so only for Q_f < 1.6 |
| SFS | The denominator turns negative (runaway) or Δf > 0.5 Hz: here Q_f < 4.7 |

IEEE 1547.1 tests at Q_f = 1.0. Older UL/IEEE 929 tests used 2.5. Real feeders with power-factor capacitors and motor loads can go higher. In the simulation the island settles somewhat further out than this first-order estimate (AFD at Q_f = 4: 0.32 Hz measured against 0.20 Hz). The discrete half-cycle length and the 128-step sine add some phase lead, which is a good exercise to quantify.

## Files

| File | What it is |
|---|---|
| `firmware/anti_islanding/anti_islanding.ino` | Firmware |
| `firmware/build/anti_islanding.hex` | HEX |
| `test/sim_test.c` | Closed loop: grid, or the inverter driving an RLC island |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. A0: `VSINE`, offset 2.5 V, amplitude 1.41 V, 50 Hz (the grid).
3. D11 through an RC filter (1 kΩ, 100 nF) to the `OSCILLOSCOPE` with A0. Type `S` and see the current's flat spot at each zero crossing.
4. Change the source to 50.6 Hz: after 0.5 s the relay output on D7 drops (OF).
5. The island itself, an inverter feeding an RLC load, needs a power stage that Proteus can't co-simulate with this firmware. It is in the simulator test.

## Output

Real trip lines from the test:

```
TRIP,UV,V=0.769,f=50.000,rocof=0.00,t=3.32
TRIP,OF,V=0.997,f=51.583,rocof=2.09,t=3.31
TRIP,ROCOF,V=0.844,f=53.386,rocof=5.97,t=3.01
```

## Tested

The inverter current is read from OCR2A every 20 µs. With the grid, the PCC voltage is the grid's. After the breaker opens, the voltage comes from C·dv/dt = i − v/R − i_L and L·di_L/dt = v. R is set from the inverter's measured power, and L, C resonate at 50 Hz with the chosen Q_f.

| Case | Result |
|---|---|
| Grid connected, passive | No trip, 1999 W, current THD 1.9 % |
| Grid connected, SFS | No trip, 1968 W, current THD 4.2 %: the price of the active method |
| Island, load 30 % above the inverter | UV trip 0.56 s after the grid opens |
| Balanced island, passive, Q_f 1.0 | **Not detected**: runs on at 50.000 Hz, 1.000 pu |
| Balanced island, AFD, Q_f 1.0 | Trip after 0.54 s |
| Balanced island, AFD, Q_f 4.0 | **Not detected**: drift stops at 50.315 Hz |
| Balanced island, SFS, Q_f 2.5 / 4.0 | Trips after 0.24 / 0.26 s |
| Balanced island, SFS, Q_f 8.0 | **Not detected**: settles at 50.196 Hz |
| Grid falls 50 → 49.6 Hz at 1 Hz/s, SFS on | Rides through, no trip |

All 10 checks pass. AFD at Q_f = 2.5 sits right on the edge. In a longer run the island hovered between 50.48 and 50.60 Hz, so whether it trips depends on measurement noise. That is the boundary of the NDZ, seen in the simulation.

## Open problems

1. **The NDZ / power quality trade-off.** A larger K shrinks the NDZ but distorts the current more (4.2 % THD at K = 0.08 already) and destabilises weak grids. Map NDZ in the (ΔP, ΔQ) plane against THD for a range of K, a classic thesis chapter.
2. **Many inverters on one feeder.** Two SFS inverters with different K, or one SFS and one without, can cancel each other. A feeder with 20 rooftop systems from different makers is the real case in Nepal's cities.
3. **Grid-forming and weak grids.** Micro-hydro mini-grids are weak. Positive feedback that is harmless on the national grid may oscillate on a 100 kW village grid connected to it.
4. **Ride-through versus detection.** Grid codes now require riding through frequency and voltage events that look like islands. Methods based on impedance measurement (inject a small interharmonic, measure the grid's impedance) or communication (a transfer-trip signal over PLC or GSM from the substation breaker) avoid the conflict.
5. **Learning-based detectors.** Classifiers trained on features (ROCOF, vector shift, harmonic changes) report very small NDZs in papers, but generalisation to real feeders is barely tested.

## References

- IEEE Std 1547-2018 and IEEE Std 1547.1-2020 (islanding test circuit, Q_f = 1.0)
- W. Bower, M. Ropp, *Evaluation of Islanding Detection Methods for Utility-Interactive Inverters in Photovoltaic Systems*, Sandia report SAND2002-3591
- M. E. Ropp, M. Begovic, A. Rohatgi, "Analysis and performance assessment of the active frequency drift method of islanding prevention," *IEEE Trans. Energy Conversion*, 1999
- L. A. C. Lopes, H. Sun, "Performance assessment of active frequency drifting islanding detection methods," *IEEE Trans. Energy Conversion*, 2006
