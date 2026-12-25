# DSP filter lab: FIR, IIR notch, Butterworth and moving average on an 8-bit MCU

A bench for a digital signal processing course. Four textbook filters run in fixed point on an Arduino Uno at 1 kHz, and the chip measures each one's gain itself. Every number in the design is traceable: a Python script designs the filters from first principles (numpy only, no scipy), prints the fixed-point coefficients that go into the firmware, and prints the ideal response the measured one is compared with. It's useful for a lab session on quantisation, filter structures, aliasing and CPU budgets, and as a base for power-system filtering (the 50 Hz notch and the moving average are exactly what relays and meters use).

![wiring](images/wiring.png)

## The filters

| Mode | Filter | Design | Fixed point |
|---|---|---|---|
| 0 | Bypass | y = x | |
| 1 | FIR low-pass | 31 taps, windowed sinc with a Hamming window, f_c = 100 Hz, unity gain at DC | Q15 taps in flash, 32-bit accumulator |
| 2 | IIR notch | 50 Hz, Q = 10, RBJ biquad (bilinear transform with pre-warping) | Q14, direct form I, error feedback |
| 3 | Butterworth low-pass | 4th order, 100 Hz, as two biquads with Q = 0.5412 and 1.3066 | Q14, two cascaded sections |
| 4 | Moving average | 20 points = one 50 Hz cycle: zeros at 50, 100, 150… Hz | Running sum |

**Why these.** The FIR has exact linear phase but needs 31 multiplies. The IIR gets a sharper response from 5 multiplies, but its poles sit close to the unit circle (r = 0.985 for the notch), which makes it sensitive to coefficient rounding and prone to limit cycles. Error feedback fixes that cheaply: the remainder of each `>> 14` is carried into the next sample, so the quantisation error is shaped away from DC. The moving average is the cheapest of all. It's a comb filter, a sinc response with zeros at every multiple of fs/N, which is why so many energy meters use it.

**Butterworth as biquads.** A 4th-order filter in one direct-form section would need coefficients with far more dynamic range than Q14. Splitting it into second-order sections, each with its own Q (the poles of a Butterworth are spread evenly on a circle: Q = 1/(2 cos θ) for θ = 22.5° and 67.5°), keeps every section well conditioned.

## Signal path

| Stage | What happens |
|---|---|
| A0 | Input, 0–5 V. A 1 V sine on a 2.5 V bias in the test |
| Sampling | Timer1 compare at exactly 1000 Hz starts each conversion |
| Scaling | x = (adc − 512) << 3: 3 bits of headroom for the Butterworth section with Q = 1.3 |
| Output | D11, Timer2 fast PWM 62.5 kHz, 8 bit. Add an RC low-pass (1 kΩ + 1 µF) for an analog signal |
| Gain | Over each 1000-sample block: AC rms of x and y, dB = 20·log₁₀(y_rms / x_rms) |
| Budget | Worst ISR duration in CPU cycles (16 000 available per sample) |

Serial at 115200: send `0`–`4` to choose the mode, or press the button on D2 to step through them.

## Designing the coefficients

```
python3 projects/29-dsp-filter-lab/tools/design_filters.py
```

It prints the C block that is pasted into the firmware, then the ideal gains:

```
    10 Hz  FIR   -0.00  notch   -0.00  LPF    0.00  MA   -0.58
    25 Hz  FIR   -0.01  notch   -0.02  LPF   -0.00  MA   -3.91
    50 Hz  FIR   -0.10  notch -180.00  LPF   -0.01  MA -180.00
   100 Hz  FIR   -6.05  notch   -0.02  LPF   -3.01  MA -180.00
   200 Hz  FIR  -70.64  notch   -0.00  LPF  -27.97  MA -180.00
```

Change a cut-off or a Q, run it, paste the block, rebuild.

## Files

| File | What it is |
|---|---|
| `tools/design_filters.py` | Filter design and coefficient quantisation |
| `firmware/dsp_filter_lab/dsp_filter_lab.ino` | Firmware |
| `firmware/build/dsp_filter_lab.hex` | HEX |
| `test/sim_test.c` | Frequency sweep against the design, aliasing, CPU budget |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. `VSINE` on A0: offset 2.5 V, amplitude 1 V, any frequency up to 500 Hz.
3. On D11, a 1 kΩ resistor and 1 µF capacitor to ground. Put the source and the capacitor on the `OSCILLOSCOPE`.
4. Type `2` in the terminal, set the source to 50 Hz: the output goes flat. Set 45 Hz: it comes back at about 0.9× amplitude.
5. Type `1` and set 950 Hz. The output is a 50 Hz sine. That's aliasing, and it's the reason a real ADC input needs an analog anti-alias filter in front of it.

## Output

Real lines from the test:

```
GAIN,mode=FIR,x_rms=144.77,y_rms=72.131,dB=-6.05,isr_cycles=4057
GAIN,mode=NOTCH,x_rms=144.36,y_rms=65.815,dB=-6.82,isr_cycles=1988
GAIN,mode=NOTCH,x_rms=144.58,y_rms=0.672,dB=-46.66,isr_cycles=1988
```

## Tested

The chip's own measured gain is compared with the ideal floating-point response from the design script. In the stop band the check is a bound, because the 10-bit ADC's quantisation noise sets a floor (an ideal 10-bit quantiser gives about −60 dB relative to this signal).

| Filter | Frequency → measured (design) |
|---|---|
| FIR | 10 Hz −0.00 (−0.00), 50 Hz −0.09 (−0.10), 100 Hz −6.05 (−6.05), 200/300/400 Hz −66.6/−59.7/−66.6 |
| Notch | 10 Hz 0.00 (0.00), 25 Hz −0.01 (−0.02), 45 Hz −0.83 (−0.86), **50 Hz −46.7**, 100 Hz −0.02 (−0.02) |
| Butterworth | 10 Hz −0.00, 50 Hz −0.01 (−0.01), 100 Hz −3.01 (−3.01), 200 Hz −27.94 (−27.97), 400 Hz −88.3 |
| Moving average | 10 Hz −0.58 (−0.58), 25 Hz −3.92 (−3.92), 50 Hz −121, 150 Hz −78 |
| Aliasing | 900 Hz through the FIR: −6.05 dB, the same as 100 Hz. 950 Hz through the notch: −45.3 dB, removed as if it were 50 Hz |
| CPU | FIR 3994 cycles (25 %), notch 1930 (12 %), Butterworth 2586 (16 %), MA 1970 (12 %) |

All 30 checks pass. About 1700 cycles of each ISR are the float statistics for the gain measurement, not the filter.

## Exercises

1. Remove the error feedback (`b.err`) from the biquad and measure the notch's depth and the output with no input. Then try Q = 50.
2. Quantise the FIR taps to Q7 in the design script. How much stop-band attenuation is left?
3. Replace the Hamming window with a rectangular one. Where does the first side lobe go?
4. Make the moving average follow the measured frequency (as project 16 does with its sample rate) and measure its rejection at 49 Hz with and without tracking.
5. Implement the same Butterworth in direct form II transposed and compare the noise floor.

## References

- A. V. Oppenheim, R. W. Schafer, *Discrete-Time Signal Processing*, 3rd ed., ch. 6 (structures) and 7 (filter design)
- R. Bristow-Johnson, *Cookbook formulae for audio EQ biquad filter coefficients* (the RBJ notch and low-pass)
- R. G. Lyons, *Understanding Digital Signal Processing*, 3rd ed., ch. 13 (error feedback, fixed-point tricks)
