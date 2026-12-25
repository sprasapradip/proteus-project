# 11 kV feeder fault locator (single-ended impedance): research baseline

**Status: open research project.** Three working methods, tested against a circuit model of a feeder, and an honest list of where they still go wrong.

When an 11 kV feeder trips in Nepal, the line crew patrols it, often on foot through hills and fields, to find the fault. A distance estimate from the substation relay can cut that patrol from hours to minutes. The relay only has one voltage and one current, measured at the substation end. This project implements and compares the three classical single-ended methods:
- the reactance method
- Takagi's method
- a load-compensated iterative method

It then lists every place on a branched feeder that matches the estimate, which is the problem nobody has fully solved.

![wiring](images/wiring.png)

## The feeder

| | |
|---|---|
| Voltage | 11 kV, 6350 V per phase |
| Source | Z_s = 0.2 + j1.5 Ω behind the substation bus |
| Conductor | ACSR Dog, z₁ = 0.27 + j0.36 Ω/km |
| Topology | Main line 20 km. Lateral A tees off at 6 km (5 km long). Lateral B at 12 km (4 km) |
| Load | 2 MVA at 0.9 pf at the end of the main line: 91 A |

This is the positive-sequence loop (three-phase faults). For a phase-to-earth loop, use V and I + k₀·I₀ with k₀ = (z₀ − z₁)/3z₁.

## Methods

With V and I during the fault, I_pre before it, and ΔI = I − I_pre:

| Method | Distance | Assumes |
|---|---|---|
| Reactance | d = Im(V/I) / x₁ | No fault resistance, or a fault current in phase with I |
| Takagi (1982) | d = Im(V·ΔI*) / Im(z₁·I·ΔI*) | The fault current is in phase with ΔI, i.e. a homogeneous network |
| Load-compensated | Iterate: I_F = I − (V − d·z₁·I)/((L − d)·z₁ + Z_load), then d = Im(V·I_F*) / Im(z₁·I·I_F*) | The load is lumped at the feeder end. Z_load comes from the pre-fault apparent impedance: V_pre/I_pre − L·z₁ |

Fault resistance is what hurts. The voltage at the relay is V = d·z₁·I + R_f·I_F, and the R_f·I_F term has an imaginary part relative to I whenever I_F and I differ in phase. On a radial feeder they do, because the load beyond the fault draws part of the current. The reactance method reads that as extra distance. Takagi uses ΔI, which removes the load current but assumes the two sides of the fault share one impedance angle. The compensated method models the remote side explicitly, starting from Takagi's estimate. Six iterations are enough.

After the distance comes the candidates. A distance of 9 km is on the main line and also 3 km into lateral A. The locator lists every branch where that electrical distance falls.

**Measurement.**
- A0 is voltage (6350 V = 1 V rms) and A1 is current (3000 A = 1 V rms), with 32-sample sliding DFTs.
- Fault detection: |I| > 200 A and more than twice the current two cycles earlier.
- Pre-fault phasors are taken from 60 ms before detection, fault phasors 40 ms after.

## Files

| File | What it is |
|---|---|
| `firmware/feeder_fault_locator/feeder_fault_locator.ino` | Firmware (feeder table in `FEEDER[]`) |
| `firmware/build/feeder_fault_locator.hex` | HEX |
| `test/sim_test.c` | Circuit solution of the feeder for faults anywhere, any R_f |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. A0, `VSINE`: offset 2.5 V, amplitude 1.41 V, 50 Hz.
3. A1: a `VSINE` at 2.5 V offset whose amplitude jumps from 0.043 V (91 A load) to the fault value, using two sources and an analog switch. For a bolted fault at 8 km: 1274 A → 0.60 V peak at −53° relative to the voltage, with the voltage source dropping to 0.65 V peak (2.9 kV).
4. The `FAULT` line appears 40 ms after the step.

## Output

Real lines from the test:

```
FAULT,I=490,Ipre=91,R=11.44,X=4.16,reactance_km=11.55,takagi_km=11.04,comp_km=9.96,candidates=main 10.0 km|lateral A 4.0 km past the tee
FAULT,I=355,Ipre=91,R=16.93,X=3.56,reactance_km=9.88,takagi_km=6.18,comp_km=4.80,candidates=main 4.8 km
FAULT,I=433,Ipre=94,R=12.51,X=5.77,reactance_km=16.03,takagi_km=16.17,comp_km=14.61,candidates=main 14.6 km|lateral B 2.6 km past the tee
```

## Tested

| Fault | Reactance | Takagi | Compensated |
|---|---|---|---|
| Bolted at 2, 8, 14, 19 km | Within 0.03 km | Within 0.03 km | |
| 10 km, 5 Ω | 10.39 (0.39 off) | 10.50 (0.50 off) | 9.94 (0.06 off) |
| 10 km, 10 Ω | 11.55 (1.55 off) | 11.04 (1.04 off) | 9.96 (0.04 off) |
| 15 km, 20 Ω | 19.68 (4.68 off) | 17.23 (2.23 off) | 14.62 (0.38 off) |
| 5 km, 20 Ω | 9.88 (4.88 off) | 6.18 (1.18 off) | 4.80 (0.20 off) |
| 15 km, 10 Ω, load split between 10 km and the end | 16.03 | 16.17 | 14.61: the model error is back |
| 3 km into lateral A | | | 8.92 km: candidates main 8.9 km and lateral A 2.9 km |
| 13 km on the main line | | | Main 13.0 km or lateral B 1.0 km, not lateral A |

All 14 checks pass. Three results are worth noticing:
- **Takagi is not always better than the reactance method.** At 10 km / 5 Ω it's worse. Textbooks present it as the fix for fault resistance, but on a loaded radial feeder its homogeneity assumption fails.
- **The compensated method is good until its model is wrong.** With the load spread along the feeder, its error comes back.
- **At 20 Ω its remaining error is measurement, not method.** 91 A of load is only 6 ADC counts rms, so the load estimate is coarse. And a 20 Ω fault at the far end draws only about 280 A. The first version, with a 400 A pickup, never saw it.

## Open problems

1. **Which branch?** Every method gives a distance, not a place. Ways in:
   - fault passage indicators on the laterals, reported over GSM;
   - a second measurement at a recloser or a feeder-end smart meter;
   - matching the measured fault current magnitude and voltage sag against a circuit model of each candidate;
   - probabilistic ranking with outage history and vegetation and lightning data.
2. **Distributed and unbalanced load.** A real 11 kV feeder has dozens of distribution transformers along it, unequally loaded per phase. Distributed-parameter load models (Girgis, Novosel) or a full feeder model solved per candidate are the next step.
3. **High-impedance faults.** A conductor on dry ground or a tree draws less than the load change of a village. They need harmonic or randomness-based detectors (third-harmonic angle, energy variance), not an overcurrent pickup.
4. **Phase-to-earth faults** with zero-sequence compensation on Nepal's mix of solidly and resistance-earthed substations, where k₀ is uncertain.
5. **Distributed generation.** Micro-hydro and rooftop solar on the feeder feed the fault from the far side, which breaks the radial assumption behind all three methods.
6. **A better front end.** 16-bit simultaneous sampling of three V and three I channels, and the method's sensitivity to CT error measured, not assumed.
7. **Travelling waves.** Time the fault-generated surge and its reflections at MHz sampling. This is accurate to a span but needs hardware far beyond an Arduino.

## References

- T. Takagi et al., "Development of a new type fault locator using the one-terminal voltage and current data," *IEEE Trans. PAS*, vol. 101, no. 8, 1982
- A. A. Girgis, C. M. Fallon, D. L. Lubkeman, "A fault location technique for rural distribution feeders," *IEEE Trans. Industry Applications*, 1993
- D. Novosel et al., "System for locating faults and estimating fault resistance in distribution networks with tapped loads," US Patent 5,839,093, 1998
- IEEE Std C37.114-2014, Guide for determining fault location on AC transmission and distribution lines
