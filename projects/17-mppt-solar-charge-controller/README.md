# MPPT solar charge controller

A maximum power point tracking charge controller for a 12 V lead-acid battery, with a synchronous buck power stage. It runs both classic MPPT algorithms (perturb and observe, and incremental conductance) and adds a global scan, so a partly shaded string with two power peaks doesn't sit on the small one. Charging is three-stage with temperature compensation. Off-grid solar is everywhere in Nepal, and most of the cheap "MPPT" controllers sold there are PWM controllers with a new label. This is the real thing, and the test shows how close it gets to the true maximum.

![wiring](images/wiring.png)

## Power stage

```
PV+ ──┬── Q1 (high side, D9) ──┬── L 47 µH ──┬── battery +
      │                        │             │
     Cin 3×470 µF            Q2 (low side,  Cout 2×1000 µF
      │                       D10)           │
PV− ──┴────────────────────────┴─────────────┴── battery −
```

- Q1, Q2: IRFZ44N (or IRF3205 for 30 A) driven by an IR2104 half-bridge driver. D9 drives IN and D8 drives SD (enable). D10 drives a second driver input for the synchronous rectifier.
- PWM: Timer1 phase-correct, TOP = 320, so 25 kHz. Each duty step is 0.31 %. The low-side output is OC1B inverted, with OCR1B = OCR1A + 4, which leaves 250 ns of dead time at both edges.
- Inductor: for a 20 % ripple at 15 A, with Vin = 37 V and Vout = 13 V, L = Vout (1 − D) / (ΔI · f) = 13 × 0.65 / (3 × 25 000) ≈ 113 µH. 47 µH gives about 48 % ripple, which is fine with the synchronous rectifier. Use 100 µH for a smoother current.
- Below 0.5 A the low-side switch is turned off and the buck runs asynchronously through Q2's body diode, so current can never flow back from the battery into the converter.

## Sensing

| Pin | Signal | Scale |
|---|---|---|
| A0 | PV voltage, 100k / 6k8 | 78.5 V full scale, 77 mV per count |
| A1 | PV current, ACS712-20A | 100 mV/A around 2.5 V |
| A2 | Battery voltage, 100k / 22k | 27.7 V full scale |
| A3 | Battery current, ACS712-20A | 100 mV/A |
| A4 | Battery NTC 10k B3950, 10k to 5 V | Steinhart–Hart (β form) |

Every reading is the average of 8 conversions.

## Control

**Perturb and observe.** Every 50 ms the duty moves one step. If the power fell, the direction reverses. The step adapts between 1 and 6 counts depending on how much the power changed (|ΔP|/P up to 5 %): big steps when far from the peak, a 1-count dither at it.

**Incremental conductance.** At the peak, dP/dV = I + V·dI/dV = 0. The firmware uses the form normalised by I:

  n = 1 + (V/I)(dI/dV)

n > 0 means left of the peak (raise V, which means lowering the duty), n < 0 means right of it, and |n| < 0.05 means at it, with a 1-count dither. Two cases the textbook version gets wrong are handled:
- When the last step didn't move the operating point (dV ≈ 0), it probes again rather than reading "dI = 0, so I'm at the MPP". On the flat current-source part of the curve, the textbook version sticks at about 32 V instead of 37.6 V, and the test caught exactly that.
- At open circuit (I ≈ 0) both algorithms walk the duty up towards the knee.

**Global scan.** The duty sweeps from 20 % to 95 % in 2 % steps (1.9 s) and the best point is kept. This runs on wake-up, when power drops below 70 % of the recent best, and every 10 minutes. With a shaded module the string P-V curve has two peaks, and P&O alone stays on whichever one it was nearest.

**Charging.** The converter is a buck, so the duty sets the PV voltage: Vpv = Vbat / D. Lower duty means higher PV voltage and less power. The voltage loop holds the battery at the set point by lowering the duty, which moves towards Voc. If the panel can't hold the set point (a cloud), MPPT takes over again.

| Stage | Rule |
|---|---|
| BULK | MPPT. Goes to ABSORPTION at 14.4 V |
| ABSORPTION | Hold 14.4 V. FLOAT when current < 2 % of C (2 A for 100 Ah) or after 2 h |
| FLOAT | Hold 13.6 V. BULK again below 12.6 V |
| Temperature | Set points −5 mV/°C/cell, so −30 mV/°C for 12 V, from 25 °C |
| Faults (latched) | Battery > 15.5 V, battery > 50 °C |
| NIGHT | Converter off when Vpv < Vbat + 0.5 V. Wakes after Vpv > Vbat + 1 V for 5 s |

## Files

| File | What it is |
|---|---|
| `firmware/mppt_charge_controller/mppt_charge_controller.ino` | Firmware |
| `firmware/build/mppt_charge_controller.hex` | Real-time build, 100 Ah battery |
| `firmware/build/mppt_charge_controller_sim_x20.hex` | Timers 20× faster (5 s wake becomes 0.25 s, 10 min scan becomes 30 s) for Proteus |
| `test/sim_test.c` | Closed-loop test with a PV string, buck and battery model |

## Building it in Proteus

Proteus can simulate the buck at switching level, but at 25 kHz it runs very slowly. Two ways:

1. **Control-level (fast).** `ARDUINO UNO` with the `_sim_x20` HEX. Feed A0..A4 from `POT-HG` potentiometers set to the voltages in the sensing table, and watch D9/D10 on the `OSCILLOSCOPE` and the CSV in a `VIRTUAL TERMINAL` at 115200. Turn the PV-current pot down to make the tracker move. Check the dead time between D9 falling and D10 rising with the scope cursors.
2. **Switching-level.** Add the power stage above with `IRFZ44N`, `IR2104`, `INDUCTOR` and `CAP-ELEC`. For the panel, use a `CSOURCE` (6 A) in parallel with a diode string (36 × `1N4148`) for the PV knee, and a `BATTERY` model with 0.03 Ω internal resistance. Set the simulation step to 1 µs.

## Serial output

Real lines from the test:

```
MPPT,t=9.0,Vpv=37.61,Ipv=5.65,Ppv=212.3,Vbat=13.04,Ibat=15.62,T=25.0,D=34.4,mode=BULK,algo=PO,Wh=0.38
SCAN,start,power drop
SCAN,done,best_W=101.8,D=72.5
MODE,BULK->ABSORPTION
MPPT,t=50.2,Vpv=39.15,Ipv=5.30,Ppv=207.6,Vbat=14.42,Ibat=13.81,T=25.0,D=36.6,mode=ABSORPTION,algo=INC,Wh=2.25
```

Send `a` to switch algorithm and `s` for a manual scan.

## Tested

The test closes the loop. Every simulated millisecond it reads the duty from OCR1A/ICR1 and solves the circuit:
- **PV string:** two 100 W modules in series, each with a bypass diode. Single-diode model (Isc 6 A, Voc 22 V at STC). The string current is found by bisection on V(I).
- **Buck:** ideal, CCM, 96 % efficient. Vpv = Vbat / D.
- **Battery:** V = OCV(SoC) + R0·I + Vpol, where the polarisation RC (5 s) has a resistance that rises steeply near full charge. That's why the voltage climbs to 14.4 V under charge and relaxes when charging stops. It is 2 Ah, so a full charge takes about a minute.

Efficiency is the true PV power, averaged over 2 s, divided by the true global maximum of the model:

| Case | Result |
|---|---|
| 1000 W/m², P&O | 99.7 % (212.3 of 213.0 W) |
| Step to 500 W/m² | 98.6 % |
| One module shaded to 300 W/m² | 102.2 of 103.1 W, on the global peak at 18 V (the local peak at about 36 V gives about 58 W) |
| 800 W/m², incremental conductance | 99.8 % |
| Absorption | 14.41 V, power curtailed to 122 of 213 W |
| Float, 25 °C / 40 °C | 13.62 V / 13.19 V (target 13.15) |
| Night, over-voltage fault | Off, latched |

All 20 checks pass.

## Limits and next steps

- The duty resolution (0.31 %) sets the tracking ripple. A 16-bit timer with TOP = 640 at 12.5 kHz halves it.
- Lead-acid only. Lithium (LiFePO₄) needs CC/CV with no float, and a BMS handshake (see project 24).
- No input-capacitor dynamics in the model. On real hardware, add a 2–5 ms settling wait after each step if the input capacitance is large.

## References

- T. Esram, P. L. Chapman, "Comparison of photovoltaic array maximum power point tracking techniques", IEEE Trans. Energy Conversion, 2007.
- K. H. Hussein et al., "Maximum photovoltaic power tracking: an algorithm for rapidly changing atmospheric conditions" (incremental conductance), IEE Proc., 1995.
- IEEE 1013 / battery manufacturer data for lead-acid charge set points and temperature compensation.
