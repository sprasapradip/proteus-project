# Series arc-fault detection (AFDD): research baseline

**Status: open research project.** The baseline detects series arcs within the IEC 62606 time limits and ignores the common masking loads. The tests also reproduce two documented failures: a false trip and a missed arc. Arc-fault detection is still an active research area, and those two failures are why.

A loose screw in a socket, a cable crushed under furniture, or an aluminium-copper joint that has crept loose arcs *in series* with the load. The current is lower than normal, so no MCB trips. The current is balanced, so no RCD trips. The arc runs at thousands of degrees and starts a fire. In Nepal, with its many old and overloaded house wirings, electrical faults are among the most common causes of house fires. Arc-fault detection devices (AFDDs) are mandatory for some circuits in Europe (IEC 62606, BS 7671) and the US (UL 1699, AFCIs), but almost unknown here.

![wiring](images/wiring.png)

## The arc's signature

| Feature | Arc | Why |
|---|---|---|
| Shoulders | Current stays at zero near every zero crossing | The arc goes out when the supply falls below its arc voltage (tens of volts) and only re-strikes once the supply exceeds it again |
| HF noise | Broadband, 1–20 MHz | The arc column is unstable |
| Randomness | Each half cycle is different | The arc re-strikes at a different voltage every time |

Each masking load has some of these, but not all three:

| Load | Shoulders | HF noise | Randomness |
|---|---|---|---|
| Triac dimmer | Yes, long | Small spike | No |
| Vacuum cleaner, drill (universal motor) | No | Yes, brush arcing | Little |
| SMPS (TV, laptop, phone charger) | Yes, most of the half cycle | Some, switching | No |

## How the baseline works

**Front end.** A0 is current (60 mV/A on a 2.5 V bias). A1 is the HF channel: the output of an analog band-pass filter and envelope detector, in mV. A real AFDD looks at MHz frequencies that an Arduino can't sample, so the analog stage does that and the MCU reads its slowly varying envelope. The two are sampled alternately at 12.8 kHz, giving 64 current samples per half cycle.

**Half cycles.** Polarity with hysteresis (8 % of the last peak, at least 0.3 A) splits the half cycles. For each one it records:
- flat samples (|i| below the threshold)
- area
- rms
- mean HF

**Arcing half cycle.** All three must hold:
- flat ≥ 7 samples (about 1 ms)
- HF ≥ 300 mV
- the area changed by more than 4 %, or flat by 2 samples or more, since the previous half cycle

**Trip.** 8 arcing half cycles within the IEC 62606 break-time limit for the measured current, interpolated on a log scale:

| Arc current | 2.5 A | 5 A | 10 A | 16 A | 32 A |
|---|---|---|---|---|---|
| Limit | 1 s | 0.5 s | 0.25 s | 0.15 s | 0.12 s |

| Pin | Use |
|---|---|
| D7 | Trip (latched), to the breaker's shunt release |
| D2 | Reset |

## Files

| File | What it is |
|---|---|
| `firmware/afdd_baseline/afdd_baseline.ino` | Firmware |
| `firmware/build/afdd_baseline.hex` | HEX |
| `test/sim_test.c` | Arc model and masking loads, random per half cycle |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. A0: the current. A `VSINE` (2.5 V offset, 0.85 V amplitude = 10 A) is a normal heater. For an arc, clip it: put the sine through a dead-zone circuit (two diodes and a resistor network) so it stays at 2.5 V while |v| is small.
3. A1: a `DC` source. 50 mV is quiet, 600 mV is an arc's noise.
4. With the clipped sine and 600 mV on A1, the shoulders are there but the randomness isn't (Proteus repeats the waveform exactly), so it **won't trip**. Add a noise source in series with the dead-zone threshold to make each half cycle different, and it trips. That is the randomness criterion doing its job.

## Output

Real lines from the test:

```
TRIP,Irms=2.12,window_s=1.000,8 arcing half cycles in 0.070 s,flat=11,hf=579
AFD,Irms=1.37,flat=35,hf=117,arcing_half_cycles=34,trip=0
AFD,Irms=5.97,flat=3,hf=436,arcing_half_cycles=34,trip=0
```

The second line is the dimmer: long shoulders, but no HF. The third is the vacuum cleaner: HF, but no shoulders.

## Tested

The arc model re-strikes at a random arc voltage (40–90 V) every half cycle and conducts i = (v − V_arc·sign v)/R only while |v| > V_arc, with an HF envelope of 400–900 mV while it burns. Trip times are measured from the instant the arc starts.

| Case | Result |
|---|---|
| Arc, 2.5 A | Trip after 0.082 s (limit 1 s) |
| Arc, 5 A | Trip after 0.092 s (limit 0.5 s) |
| Arc, 10 A | Trip after 0.113 s (limit 0.25 s) |
| Arc, 16 A | Trip after 0.093 s (limit 0.15 s) |
| Heater 10 A, dimmer with a 2 A lamp, vacuum cleaner 6 A, SMPS 1 A | No trip in 2 s each |
| **Drill on a dimmer** | **False trip** after 0.096 s: shoulders from the triac, HF from the brushes, and a varying mechanical load that makes every half cycle different |
| **Arc in series with an SMPS** | **Missed**: the supply's EMI filter capacitor shunts the arc's HF noise before it reaches the sensor |

All 10 checks pass. The last two rows are the baseline's documented limits.

## Open problems

1. **Combined loads.** The drill-on-dimmer false trip is the classic case, and nuisance tripping is the main reason electricians remove AFDDs. Ideas: the *position* of the HF burst within the half cycle (a triac's turn-on spike is at a fixed angle, an arc's noise is spread over the conduction time), or the correlation between the HF burst and current steps.
2. **Masking by EMI filters.** Modern loads all have X-capacitors. Ways in: look for the arc's effect on current *shape* (the rectifier's pulse timing shifts with V_arc) instead of HF, or measure HF upstream of the load's filter, i.e. at the breaker.
3. **Real data.** Build the UL 1699 / IEC 62606 test rigs (a carbonised cable sample and a moving electrode) and record arcs at 1–10 MHz on a USB oscilloscope. A public dataset of arcs with Nepali loads (pressure cooker on an induction plate, water pump, rice cooker) would be new.
4. **Classifiers.** With labelled half cycles, compare the hand-made rule with a small decision tree or a 1-D CNN that fits on a microcontroller (TinyML), and report false-trip and miss rates separately. In safety, one number hides the trade-off.
5. **Parallel arcs** (line to neutral or line to earth through carbonised insulation) carry high current for a few half cycles. That's a different detector, and IEC 62606 tests it separately.

## References

- IEC 62606:2013+A1:2017, General requirements for arc fault detection devices
- UL 1699, Standard for arc-fault circuit-interrupters
- G. D. Gregory, G. W. Scott, "The arc-fault circuit interrupter: an emerging product," *IEEE Trans. Industry Applications*, 1998
- J. C. Gomez, "Review of series arc fault detection," and later reviews on AFDD in *IEEE Access*, 2019–2022
