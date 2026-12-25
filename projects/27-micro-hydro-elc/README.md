# Micro-hydro electronic load controller (ELC)

Nepal has thousands of micro-hydro plants, from 5 to 100 kW, lighting villages the grid doesn't reach. Most of them have no speed governor: the turbine always produces the same power. Something has to hold the frequency at 50 Hz while the village switches lights, mills and TVs on and off. That's the electronic load controller. It measures the frequency and sends whatever power the village isn't using into ballast heaters (often immersion heaters in a water tank, so the surplus becomes hot water):

  P_turbine = P_consumers + P_ballast

This one uses triac phase-angle control with a linearised power curve, a PI loop, and the protections a real plant needs.

![wiring](images/wiring.png)

## Hardware

| Pin | Connection |
|---|---|
| D2 | Zero-crossing detector on the generator output (transformer + LM393, or H11AA1), both edges |
| D9 | Gate pulse: 200 µs through a MOC3021 optotriac to a BTA41-600 triac with an RC snubber, driving the ballast heaters |
| D8 | Alarm (overload or no voltage) |
| D13 | Heartbeat |

For a 10 kW plant, the ballast is 12 kW of heaters (1.2 × the turbine power, so it can absorb everything with margin), split across 3 triacs for a three-phase set.

## How it works

**Timing.** Timer1 runs freely at 0.5 µs per tick. Every zero crossing (D2 interrupt, both edges) re-arms compare A for α after the crossing. Compare A raises the gate, and compare B ends the pulse 200 µs later. So the firing angle is re-timed to the actual crossing every half cycle, even as the frequency moves.

**Linearising the triac.** The power a resistor takes with firing angle α is

  P(α)/P_max = 1 − α/π + sin(2α)/(2π)

This is very non-linear: near α = 0 and α = π, big angle changes barely change the power, while around α = π/2 small ones change it a lot. A PI loop that drives α directly would have a gain that varies about 3:1 with load. This controller works in power instead. The PI output is the ballast power wanted, and a 33-point table of P(α), inverted by interpolation, gives α. The test checks this: at α = 90.0°, the ballast power measured from the actual firing angle matches the demanded power within 0.01 pu.

**Frequency.** The period between rising crossings, averaged over 2 cycles, valid from 25 to 100 Hz. The ELC has to keep measuring during a runaway or an overload, which is exactly when it matters. An earlier version accepted only 40–66 Hz and lost control after a runaway. The test caught it.

**Control.** Every cycle (20 ms):
- Proportional term 0.3 pu/Hz and integral term 0.6 pu/(Hz·s), on e = f − 50 Hz (positive means too fast, so more ballast).
- Output 0..1 of the ballast rating, with the integral clamped.

From the swing equation, (2H/f₀)·df/dt = ΔP. With H = 1.5 s the plant is an integrator of 16.7 Hz/s per pu, and Kp = 0.3 gives a closed-loop time constant of about 0.2 s.

**Protection.**

| Condition | Action |
|---|---|
| f > 53 Hz | Ballast full on at once (`DUMP`): the turbine must never run away |
| f < 47 Hz for 3 s | Overload alarm: the village is drawing more than the turbine makes, so shed consumers |
| No zero crossing for 100 ms | Gate off, alarm |

## Files

| File | What it is |
|---|---|
| `firmware/micro_hydro_elc/micro_hydro_elc.ino` | Firmware |
| `firmware/build/micro_hydro_elc.hex` | HEX |
| `test/sim_test.c` | Closed-loop test: swing equation + triac ballast |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. On D2, a `CLOCK` at 50 Hz (each edge is a zero crossing). Put D2 and D9 on the `OSCILLOSCOPE`. The gate pulse sits at a fixed delay after each edge.
3. Change the clock to 51 Hz: the gate pulses move closer to the edges (more ballast). At 49 Hz they move away, and below about 49.5 Hz they stop.
4. For the power side, Proteus has `TRIAC` (BTA41 model), `MOC3021` and a resistive load on an `ALTERNATOR` / `VSINE` 230 V source. Scope the load voltage to see the chopped sine.
5. Proteus can't model the turbine's inertia, so the closed loop is in the simulator test.

## Output

Real lines from the test:

```
ELC,t=6.0,f=50.000,ballast=50.0,alpha_deg=90.0,alarm=0
ELC,t=10.0,f=51.361,ballast=87.4,alpha_deg=50.8,alarm=0
DUMP,f=53.05
OVERLOAD,f=31.87
```

## Tested

The test is the plant: the turbine-generator swing equation with H = 1.5 s, the turbine at 1.0 pu and the ballast at 1.2 pu. It watches every gate pulse and computes each half-cycle's ballast power from the observed firing angle.

| Case | Result |
|---|---|
| Start-up, village at 0.4 pu | 49.998 Hz, ballast 0.610 pu (0.6 expected) |
| Linearisation | α = 90.0° gives 0.610 pu, demand 0.599 pu |
| Evening peak, 0.4 → 0.8 pu | Dip to 49.10 Hz, back to 49.98 Hz within 1.5 s, ballast 0.201 pu |
| Load drop, 0.8 → 0.1 pu | Rise to 51.57 Hz, back to 50.002 Hz within 2 s |
| Ballast heater open | Runaway past 53 Hz: DUMP at minimum angle. Back to 50.002 Hz when the heater returns |
| Village draws 1.3 pu | Overload alarm, no ballast. Recovers and clears at 0.5 pu |
| No generator voltage | Alarm, no gate pulses |

All 16 checks pass.

## Ideas to continue

- Binary-weighted ballast (e.g. 1:2:4 kW switched at zero crossing) instead of phase control. It makes no harmonics and no flicker, a real issue on small isolated grids.
- An induction generator ELC (IGC), where the voltage also depends on the load and the capacitors.
- Use the ballast energy for something useful (a water heater, a cooker, agro-processing) and measure how much is diverted.

## References

- Practical Action / ITDG, *Micro-Hydro Design Manual* (A. Harvey), ch. 11 on load controllers
- Alternative Energy Promotion Centre (AEPC) Nepal, *Micro-Hydro Standards*
- P. Kundur, *Power System Stability and Control*, ch. 11 (swing equation, inertia constant)
