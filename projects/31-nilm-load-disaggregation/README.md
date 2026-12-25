# Non-intrusive load monitoring (NILM): research baseline

**Status: open research project.** The baseline works and is tested. The interesting part, what it can't do yet, is laid out under "Open problems" for anyone who wants to carry it further: a final-year project, a master's thesis or a lab assignment.

NILM answers "which appliances are on in this house, and how much does each one use?" from a single meter at the service entrance, with no sensor on each appliance. Each appliance that switches changes the total current in a way that is partly its own: a kettle adds pure real power, a fridge adds lagging reactive power, a TV's rectifier adds a large 3rd harmonic. This baseline follows Hart's event-based approach (1992). It detects steady-state changes, measures the change in (P, Q, I₃) and matches it with a library of appliance signatures.

For Nepal this matters because NEA's smart meter rollout gives exactly the one-point measurement NILM needs, and per-appliance feedback is one of the few proven ways to cut household consumption.

![wiring](images/wiring.png)

## How the baseline works

**Measurement.**
- A0 is voltage (230 V = 1.0 V rms on a 2.5 V bias) and A1 is current (60 mV/A).
- 32 samples per cycle per channel, with sliding DFTs for V at k = 1 and I at k = 1, 3, 5.
- The current channel is sampled one tick after the voltage, so harmonic k is rotated back by kπ/N.
- Each cycle gives P and Q of the fundamental, plus **I₃ as a phasor referred to the voltage**, rotated by −3θ_V.

Referring I₃ to the voltage is what makes it a usable feature. The absolute phase of I₃ changes every cycle, but relative to V³ it is fixed by the load. The current pulses of a capacitor-input rectifier (TV, laptop, charger) give a large I₃ in phase with V³.

**Events.** The load counts as steady when the last 8 cycles' P lie within 8 W + 1 %. When it becomes steady after a change, the signature is new steady state minus previous steady state: (ΔP, ΔQ, ΔI₃re, ΔI₃im). An event needs |ΔP| or |ΔQ| > 25. Since the reference is updated in every steady state, slow drift doesn't make events.

**Classification.**
- Nearest neighbour in the library, with each feature divided by its own tolerance:
  - P: 6 % or 20 W
  - Q: 10 % of P or 20 var
  - I₃: 15 % or 0.04 A
- An event with ΔP < 0 is matched as an appliance switching off.
- A distance below 2 is a match. Two matches below 2 is reported as "ambiguous". No match below 2 is "unknown".
- `L<name>` on the serial port learns the last event as a new appliance, stored in EEPROM, up to 6.

**Bookkeeping.** It tracks which appliances it believes are on, and reports the power they don't explain. That number is the most useful diagnostic: if it grows, something was missed.

## Files

| File | What it is |
|---|---|
| `firmware/nilm_baseline/nilm_baseline.ino` | Firmware |
| `firmware/build/nilm_baseline.hex` | HEX |
| `test/sim_test.c` | A simulated house with ten appliances |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. A0: `VSINE`, offset 2.5 V, amplitude 1.41 V, 50 Hz.
3. A1: the current. Sum several `VSINE` sources through a summing amplifier (or series sources), one per appliance, each with a switch: a kettle is 6.52 A → 0.553 V peak in phase with the voltage, and a fridge is 0.66 A at −38°. A 150 Hz source in phase gives a rectifier load's I₃.
4. Close and open the switches and watch the `EVENT` lines.

## Output

Real lines from the test:

```
EVENT,t=1.7,dP=119,dQ=99,dI3=0.05/0.02,ON fridge,d=0.51
EVENT,t=4.7,dP=93,dQ=-15,dI3=0.29/0.01,ON tv,d=0.31
EVENT,t=6.2,dP=60,dQ=-10,dI3=0.22/-0.01,ON laptop,d=0.15
EVENT,t=20.9,dP=-53,dQ=-559,dI3=-0.09/0.01,OFF unknown,d=15.49
EVENT,t=22.4,dP=-696,dQ=-1,dI3=0.00/-0.00,OFF ricecook (was not on),d=0.16
NILM,P=299,Q=76,on=fridge+tv+laptop,unexplained=-2
```

## Tested

The test is a house with a 30 W standby load always on, and appliances whose current is built from P, Q and I₃ at 230 V.

| Case | Result |
|---|---|
| Fridge, kettle, TV, laptop, kettle off, pump, TV off | All seven right, distances 0.13–0.51 |
| Power accounting | 4 W unexplained |
| 9 W LED lamp | No event (below 25 W). Shows only as 13 W unexplained |
| A second 1500 W heater | Reported as "ON kettle": identical signatures can't be separated |
| Pump off and rice cooker on, 60 ms apart | One merged "unknown" event, then "OFF ricecook (was not on)" when the cooker goes off |
| Hair dryer (not in the library) | "unknown". After `Ldryer` it is learned (995 W) and recognised every time after |
| 40 W slow drift over 10 s | No event |

All 18 checks pass. 11 of 14 switching events got the right answer (79 %). The three misses are the documented limits, not bugs.

## Open problems

These are where the research is. Each could be a thesis chapter.

1. **Identical signatures.** Two resistive loads of the same power are the same vector. Ways in: the switch-on transient (a kettle element's resistance rises as it heats, so its inrush is a few % above steady state; a heater's isn't), the duration and time-of-day prior (a kettle runs for 3 minutes), or a hidden Markov model of usage.
2. **Simultaneous events.** Two switchings inside one steady-state window add up into one vector. Ideas: shorter windows with change-point detection, or decompose the merged Δ as a sum of two library vectors (a small subset-sum or integer program).
3. **Small loads.** A 25 W threshold hides LED lamps and chargers, which are now a large share of the load in Nepali houses. A better ADC front end (16-bit, or a metering chip like the ATM90E26) and a noise model would lower it.
4. **Multi-state and variable loads.** A washing machine (motor, heater, pump), an inverter air conditioner or an inverter fridge have no fixed Δ. They need finite-state machines per appliance (Hart's original paper) or sequence models.
5. **High-frequency features.** Switch-mode supplies emit conducted noise in the 10–150 kHz range that identifies them individually (Patel et al., 2007). It needs an MHz-rate front end, not an Arduino.
6. **Learning without labels.** Clustering the events of a week (DBSCAN on the Δ vectors) and asking the user to name only the clusters.
7. **Evaluation.** Test on public datasets (REDD, UK-DALE, PLAID, WHITED) and report energy-weighted F1, not only event accuracy. Recording a small Nepali dataset with a rice cooker, a water pump and an inverter UPS would be a contribution in itself.

## References

- G. W. Hart, "Nonintrusive appliance load monitoring," *Proc. IEEE*, vol. 80, no. 12, 1992
- S. N. Patel et al., "At the flick of a switch: detecting and classifying unique electrical events on the residential power line," UbiComp 2007
- J. Z. Kolter, M. J. Johnson, "REDD: A public data set for energy disaggregation research," 2011
- J. Kelly, W. Knottenbelt, "The UK-DALE dataset," *Scientific Data*, 2015
