# Automatic power factor correction relay (APFC)

An APFC controller for a 400 V three-phase LT panel with a 6-step capacitor bank (85 kvar). It measures the fundamental P and Q, works out how much compensation is missing, and switches steps in and out to hold the power factor near 0.98 lagging. Like a commercial APFC relay, it handles the things that destroy capacitor banks: reclosing before the capacitors have discharged, hunting, over-voltage, and harmonic resonance. NEA charges industrial consumers a penalty for low power factor, and every factory panel in Nepal has one of these boxes.

![wiring](images/wiring.png)

## Measurement

| Input | Parts | Scale |
|---|---|---|
| A0, L1–N voltage | 230/9 V PT, divider, 2.5 V bias | 325 V peak = 1.8 V peak |
| A1, L1 current | CT 200/5 A, 0.2 Ω burden (via a 5/0.1 A interposing CT for a 1 W resistor), 2.5 V bias | 5 A secondary = 1.0 V rms |

32 samples per cycle per channel, with sliding DFTs on the V fundamental, the 3rd, 5th and 7th harmonics of V, and the I fundamental. For a balanced load:

  P = 3·V·I·cos φ,  Q = 3·V·I·sin φ  (fundamental only, IEEE 1459)

I is converted one tick (312.5 µs) after V, which is 5.6° at 50 Hz, so the I phasor is rotated back by π/32. Without that, a true 0.98 reads as 0.975 and a true 0.80 reads as 0.86. The test checks 0.800 against 0.800.

Many commercial relays measure L1 current against L2–L3 voltage, which is 90° apart, so that one CT and one voltage connection serve a three-phase panel. To use that wiring, add 90° to φ.

## Control

Steps are 5, 10, 10, 20, 20 and 20 kvar at 400 V, on D2..D7 (contactor coils through relays). Capacitor-duty contactors with pre-charge resistors (the "AC-6b" type) limit the inrush.

Every switching interval (10 s), using a 1 s average that was measured entirely after the last operation:

1. Target Q_t = P·tan(acos 0.98) = 0.203·P.
2. If Q − Q_t > 0.65 × smallest step: add the largest free step that is not bigger than Q − Q_t. If all free steps are bigger, add the smallest one, but only if the result won't be leading by more than half a step.
3. If Q < −0.5 × smallest step (leading): remove the largest connected step not bigger than Q_t − Q, or else the smallest connected one.
4. Between equal steps, circular (FIFO) switching: switch in the one that has rested longest, switch out the one that has been on longest.
5. A step that has just been switched off is locked for 60 s, so its capacitors discharge below 10 % through the discharge resistors (IEC 60831-1) before it can close again. Closing onto a charged capacitor in antiphase can double the inrush and weld the contacts.
6. Nothing for the first 30 s after power-on.

## Protection

| Condition | Action |
|---|---|
| V > 1.10 × 230 V for 1 s | All steps off. Back below 1.06 × |
| THD-V (3rd + 5th + 7th) > 8 % for 5 s | All steps off, locked for 5 minutes. A capacitor bank with the supply's inductance forms a resonance, and with harmonics present it can amplify them, overheating the capacitors. The real fix is detuned reactors (7 % or 14 %) |
| P < 1 kW for 30 s | All steps off: at no load, capacitors only push the PF leading |

D8 is the alarm, D9 is the leading indicator and D13 is the heartbeat.

## Files

| File | What it is |
|---|---|
| `firmware/apfc_relay/apfc_relay.ino` | Firmware |
| `firmware/build/apfc_relay.hex` | Real time (10 s switching, 60 s discharge) |
| `firmware/build/apfc_relay_sim_x10.hex` | All timers 10× faster, for Proteus |
| `test/sim_test.c` | Closed-loop test: load + switched capacitors → V, I waveforms |

## Building it in Proteus

1. `ARDUINO UNO` with the `_sim_x10` HEX. `VIRTUAL TERMINAL` at 115200. `LED`s on D2..D9.
2. Voltage on A0: a `VSINE` with offset 2.5 V, amplitude 1.8 V, 50 Hz.
3. Current on A1: a `VSINE` with offset 2.5 V, amplitude 0.77 V (109 A, 60 kW at PF 0.8), delayed by 2.05 ms (36.9° lag).
4. Run it. After 3 s steps 4 and 2 come in. Proteus can't close the loop by itself, so to see the PF improve, shorten the current's delay by hand: 1.26 ms for PF 0.92, then 0.78 ms for PF 0.97.
5. For THD, put a second `VSINE` (250 Hz, 0.18 V) in series with the voltage source. After 5 s every step drops out.

## Output

Real lines from the test:

```
APFC,V=229.8,I=108.7,P=59.99,Q=44.95,PF=0.800lag,THDV=0.1,kvar_on=0,steps=000000,alarm=-
STEP,on,4,kvar=20,P=60.0,Q=44.9,PF=0.800
STEP,on,2,kvar=10,P=59.9,Q=25.0,PF=0.923
APFC,V=229.8,I=89.5,P=59.88,Q=15.01,PF=0.970lag,THDV=0.1,kvar_on=30,steps=010100,alarm=-
```

The current falls from 108.7 A to 89.5 A (18 % less copper loss in the cable, by I²).

## Tested

The test closes the loop. Each step's kvar (scaled by (V/230)²) is subtracted from the load's Q, and the L1 voltage and current are generated from that. All 21 checks pass:

| Check | Result |
|---|---|
| Measurement, 60 kW / 45 kvar | P 59.99, Q 44.95, PF 0.800 |
| Correction | 20 kvar then 10 kvar (32.8 needed), true PF 0.970 lagging |
| Steady load for 20 s | No operations (no hunting) |
| Load drops to 20 kW / 10 kvar | Steps removed, PF 1.000, not leading |
| Discharge lock-out | The step just opened is not reclosed within its lock-out. Corrected with other steps: PF 1.000 |
| Six load changes | 20 kvar steps used evenly (4, 3, 2 operations) |
| 255 V | All off, alarm, back in when normal |
| THD-V 10 % | All off, still locked 10 s later, back after the lock |
| No load | All off |

The test found four real control flaws, each fixed before this version:
1. Deciding on a 1 s average that straddled the last operation. It removed four steps in a row on one stale reading.
2. Refusing a 20 kvar step that would have given PF 0.997, because the check compared the step with the target gap instead of asking whether the result would lead.
3. Wear levelling by operation count, which let one step stay on forever. Replaced by FIFO circular switching.
4. No power-on delay.

## Sizing a bank (worked example)

A 60 kW load at PF 0.80, target 0.98: Q_c = P·(tan φ₁ − tan φ₂) = 60·(0.750 − 0.203) = 32.8 kvar. Choose steps so the smallest is about 10 % of the total and the larger ones are multiples of it (1:2:2:4:4:4 here). That reaches every value from 0 to 85 kvar in 5 kvar steps.

## References

- IEC 60831-1, Shunt power capacitors of the self-healing type (discharge: to 75 V within 3 minutes)
- IEEE 1036, Guide for the application of shunt power capacitors
- IEEE 1459-2010, Power definitions (fundamental reactive power)
- IEEE 519, Harmonic control (resonance with capacitor banks)
