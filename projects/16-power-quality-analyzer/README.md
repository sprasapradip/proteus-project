# Power quality analyzer (single phase)

A class-S style power quality meter on an Arduino Uno. It measures true RMS, active, reactive and apparent power, true and displacement power factor, frequency, voltage and current THD with every harmonic up to the 15th, and energy. It also logs sags, swells and interruptions with their depth and duration. I built it to see what the mains in a Nepali house really looks like: LED lamps, phone chargers and inverter fridges put a lot of 3rd and 5th harmonic current on the line, and the voltage sags every time a motor starts.

![wiring](images/wiring.png)

## What it measures

| Quantity | How | Accuracy in the simulator test |
|---|---|---|
| Vrms, Irms | √(Σx²/N) over every cycle, averaged over 1 s | ±0.2 %, ±0.3 % |
| P | Σ v·i / N, with V interpolated to the I sampling instant | ±0.6 % |
| S, Q | S = Vrms·Irms, Q = √(S² − P²), sign from the fundamental | ±0.5 % |
| Q₁ | Fundamental reactive power from the DFT (IEEE 1459) | |
| PF, DPF | PF = P/S, DPF = cos(φv₁ − φi₁) | ±0.002 |
| f | Interpolated positive zero crossings | ±0.005 Hz |
| THD-V, THD-I | √(Σ₂¹⁵ Xh²) / X₁ from a 64-point DFT | ±0.05 % |
| Harmonics 1..15 | Same DFT, as % of the fundamental (send `h`) | ±0.05 % |
| Sag / swell / interruption | Per-cycle RMS against 90 % / 110 % / 10 % of 230 V | depth ±0.5 %, duration ±1 cycle |
| Wh, varh | P and Q₁ integrated every second | ±0.2 % |

## How it works

**Sampling locked to the mains.** Timer1 interrupts at 128·f. Each interrupt reads the conversion that just finished and starts the next one on the other channel, so V and I each get exactly N = 64 samples per cycle. After every cycle the firmware measures the period from the zero crossings and retunes Timer1 (OCR1A = F_CPU / (2·N·f) − 1, a resolution of 0.02 Hz). The DFT therefore always covers one whole cycle. At 49.5 Hz a fixed 3200 Hz sampler would leak about 1 % of the fundamental into every harmonic bin. With the retuning, THD on a clean sine reads 0.08 %.

**Skew correction.** One ADC means I is sampled half a sample period (156 µs, 2.8° at 50 Hz) after V. For active power the firmware multiplies each I sample by the average of the V samples on either side of it, which is V at the instant I was taken. In the DFT, every current harmonic is rotated back by πh/N for the same reason.

**Nothing is missed.** RMS and power sums are done in the interrupt and handed to `loop()` through a 4-cycle queue. The DFT, about 60 ms of floating-point maths, is spread over loop passes one harmonic at a time. A cycle boundary starts each capture, so the DFT never sees a cut-up cycle. The `lost=` field in the output counts cycles that didn't fit in the queue. It stays at 0.

**DFT.** For harmonic h of one cycle:

  Xh = Σₙ x[n] · e^(−j2πhn/N),  rms_h = |Xh| · √2 / N

Harmonic power is averaged over all DFTs in the 1 s window before THD is worked out.

**Events.** Each cycle's RMS is compared with 90 % and 110 % of 230 V and with 10 %. An event starts on the first cycle outside the band and ends on the first cycle back inside. The record keeps the worst value (depth) and the number of cycles. IEC 61000-4-30 class A uses half-cycle refreshed RMS. With per-cycle RMS a sag that starts mid-cycle is counted from the cycle it starts in, so the duration can read up to one cycle long. The test sees 120 ms for a 100 ms sag.

## Front end

| Channel | Parts | Scale |
|---|---|---|
| A0 voltage | 230/9 V PT, 10k/2k2 divider, two 100k to 5 V / GND for 2.5 V bias, 100 nF | 325 V peak → ±1.8 V around 2.5 V, so 0.882 V per count |
| A1 current | SCT-013-030 (30 A → 1 V rms, built-in burden), 2.5 V bias as above | 30 A rms → ±1.41 V, so 0.146 A per count |

Keep the PT and CT phasing the same: with a resistive load P must read positive. Change `KV`, `KI` and `V_NOMINAL` at the top of the sketch for other sensors.

## Files

| File | What it is |
|---|---|
| `firmware/power_quality_analyzer/power_quality_analyzer.ino` | Firmware |
| `firmware/build/power_quality_analyzer.hex` | HEX for Proteus or a real Uno |
| `test/sim_test.c` | Simulator test with a mains model |

## Building it in Proteus

1. Place `ARDUINO UNO` and set Program File to `firmware/build/power_quality_analyzer.hex`, clock 16 MHz.
2. Voltage channel: a `VSINE` source with offset 2.5 V, amplitude 1.8 V, 50 Hz into A0. For harmonics, put a second `VSINE` in series (0 V offset, 90 mV, 150 Hz, which is 5 % of the 3rd) and a third (54 mV, 250 Hz) for the 5th.
3. Current channel: a `VSINE` with offset 2.5 V, amplitude 0.471 V (10 A rms), 50 Hz, delay set for a 30° lag (1.667 ms), into A1.
4. `VIRTUAL TERMINAL` on TX/RX at 115200 baud. Type `h` for the harmonic table and `e` for the event list.
5. For a sag, drive the voltage source amplitude from a `PWLIN` or switch in a divider for a few cycles.

Proteus's own `VSINE` models are exact sines, so a clean run should show THD-V under 0.2 %.

## Serial output

```
PQ,t=3.0,V=229.74,I=9.979,P=1981.4,Q=1153.1,Q1=1145.7,S=2292.6,PF=0.864,DPF=0.866,f=50.000,THDV=0.08,THDI=0.34,Wh=1.6548,varh=0.9569,lost=0
H,3,5.01,19.97
EVENT,SAG,depth_pct=59.8,duration_ms=120,at_ms=13007
EVENT,INTERRUPTION,depth_pct=4.9,duration_ms=79,at_ms=14302
```

These are real lines from the simulator test.

## Tested

`test/sim_test.c` drives both inputs with an exact model of the mains: every conversion gets the waveform value at its own instant. It checks a clean 230 V / 10 A load at 30° lag, then 5 % 3rd and 3 % 5th on V with 20 % 3rd on I, then 49.5 Hz, a 100 ms sag to 60 %, a 60 ms interruption and 5 s of energy. All 20 checks pass:

| Check | Expected | Measured |
|---|---|---|
| Vrms | 230 V | 229.74 V |
| P | 1991.9 W | 1981.4 W |
| DPF | 0.866 | 0.866 |
| THD-V with harmonics | 5.83 % | 5.83 % |
| THD-I | 20.0 % | 19.97 % |
| Frequency at 49.5 Hz | 49.50 | 49.502 |
| THD-V at 49.5 Hz, clean | ≈0 | 0.08 % |
| Sag depth | 60 % | 59.8 % |

## Limits and next steps

- Single phase. Three phase needs six channels: 3 × 64 × 2 conversions per cycle is 19 200 conversions/s, which is more than the Uno's ADC can do at full accuracy. An STM32 or an ADE7880 metering IC is the right next step.
- 10-bit ADC: harmonics under about 0.3 % of the fundamental sit in the quantisation noise.
- Flicker (Pst) and interharmonics are not measured.

## References

- IEC 61000-4-30, Power quality measurement methods
- IEC 61000-4-7, Harmonics and interharmonics measurement
- IEEE 1459-2010, Definitions for power quantities under sinusoidal, nonsinusoidal, balanced or unbalanced conditions
