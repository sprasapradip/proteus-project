# Transformer differential relay (ANSI 87T)

Differential protection for a distribution transformer: it compares the current going into the transformer with the current coming out, and trips when they don't match. The hard part isn't the comparison. It's staying stable when they don't match for innocent reasons: CT ratio errors on a heavy through fault, the magnetising inrush when the transformer is switched on, and overexcitation. This relay has the four defences every commercial 87T has: a biased dual-slope characteristic, 2nd-harmonic restraint, 5th-harmonic blocking and an unrestrained high-set element.

![wiring](images/wiring.png)

## The transformer

One phase of the scheme for an 11/0.4 kV, 500 kVA distribution transformer (three phases are three copies):

| | HV | LV |
|---|---|---|
| Rated current | 500 kVA / (√3 × 11 kV) = 26.24 A | 500 kVA / (√3 × 0.4 kV) = 721.7 A |
| CT | 50/1 A | 1000/1 A |
| Rated secondary current | 0.5249 A | 0.7217 A |
| Burden on the 2.5 V bias | 160 mV/A | 120 mV/A |
| 1 pu at the ADC | 84 mV rms, 24 counts peak | 87 mV rms, 25 counts peak |

**Ratio matching is in software.** Each channel is divided by its own rated secondary current, so both sides are in per unit. There are no auxiliary CT taps, as in a modern numerical relay. Vector-group compensation (Dyn11) is not needed for a single-phase scheme: in a three-phase version, subtract the phase currents on the delta side as (I_a − I_b)/√3 before matching.

**Why the burdens matter.** A 10-bit ADC has to cover a 1 pu load and a 20 pu fault. With the first burden I tried (50 mV/A), 1 pu was only 7.6 counts, and quantisation alone gave 0.17 pu of false differential at full load and made the 5th-harmonic ratio wobble around its threshold. The test caught both. At 160/120 mV/A, 1 pu is about 25 counts and 20 pu still fits.

## How it works

Timer1 samples HV (A0) and LV (A1) alternately at 3200 conversions/s, so 32 samples per cycle each. Sliding DFTs run in integers with a Q14 table:

- the fundamental of HV and of LV, giving the magnitudes for the bias current
- the fundamental, 2nd harmonic and 5th harmonic of the **differential sample** i_d[n] = i_HV[n]·k_HV + i_LV[n]·k_LV (per unit × 128)

**Skew correction.** HV is converted one tick, 312.5 µs (5.6° at 50 Hz), before LV. Each differential sample uses the newest HV sample and LV interpolated to that instant (the average of the LV samples either side). Without it, every through current shows a false differential. A version where I paired the wrong samples gave 0.2 pu at full load, which the test caught.

**Characteristic, in per unit:**

  Id = |I_HV + I_LV|,  Ib = (|I_HV| + |I_LV|) / 2

| Region | Operate when |
|---|---|
| Minimum pick-up | Id > Is1 = 0.2 |
| Slope 1 (Ib ≤ 2) | Id > 0.25·Ib |
| Slope 2 (Ib > 2) | Id > 0.5 + 0.6·(Ib − 2) |
| 2nd-harmonic restraint | Blocked while Id₂/Id₁ > 15 % (inrush) |
| 5th-harmonic block | Blocked while Id₅/Id₁ > 35 % (overexcitation) |
| Unrestrained high-set | Id > 8 pu trips regardless (a saturated CT can make 2nd harmonic in a real fault) |

A trip needs two evaluations in a row, 5 ms apart.

**Why each part exists:**
- **Slope 1** covers CT ratio error and on-load tap-changer range. A ±10 % tap range on its own gives up to 10 % differential at any load.
- **Slope 2** covers CT saturation on heavy through faults: the differential grows faster than linearly with the current.
- **2nd harmonic:** inrush current flows only in the HV winding (so all of it is differential) and is one-sided and gapped, so it is rich in 2nd harmonic. A fault current isn't.
- **5th harmonic:** an overfluxed core (high voltage, low frequency) draws magnetising current with a strong 5th.

## Pins

| Pin | Use |
|---|---|
| A0, A1 | HV and LV CT burdens, 2.5 V bias |
| D7 | Trip (latched) |
| D9 | 87T trip LED |
| D10 | Inrush block LED |
| D11 | Overexcitation block LED |
| D12 | High-set LED |
| D2 | Reset |

## Files

| File | What it is |
|---|---|
| `firmware/transformer_diff_relay/transformer_diff_relay.ino` | Firmware |
| `firmware/build/transformer_diff_relay.hex` | HEX |
| `test/sim_test.c` | Test with load, through faults, internal faults, inrush, saturation and overexcitation |

## Building it in Proteus

1. `ARDUINO UNO`, HEX, `VIRTUAL TERMINAL` at 115200.
2. HV current: a `VSINE` on A0, offset 2.5 V, 50 Hz. 1 pu = 119 mV amplitude.
3. LV current: a `VSINE` on A1, offset 2.5 V, 1 pu = 122 mV amplitude, phase 180° (through current).
4. **Through load:** both at 1 pu. `DIFF` shows Id ≈ 0. **Internal fault:** set LV to 0 V amplitude and HV to 3 pu (357 mV), and D7 trips in about 25 ms.
5. **Inrush:** feed A0 through a `DIODE` from a 714 mV sine (6 pu) so only half-cycles pass, and put a 2.5 V offset after it with LV at 0. D10 lights and nothing trips.

## Tested

| Event | Result |
|---|---|
| Full load, 1 pu through | HV 1.005 pu, LV 1.005 pu, Id 0.019 pu |
| External fault, 8 pu through, LV CT 5 % low | Id 0.445 pu (8 × 5 %) against a threshold of 3.97 pu: stable |
| Internal fault 3 pu | 87T trip in 24 ms |
| Internal fault 0.45 pu under 1 pu load | Trip in 28 ms |
| Inrush, 6 pu peak, gapped, τ 1 s | 2nd harmonic far above 15 %: blocked for the whole 1.5 s |
| Internal fault 12 pu with 20 % 2nd (CT saturation) | High-set trip in 19 ms |
| Overexcitation, 40 % 5th | Blocked, no trip |
| Latch and reset | Correct |

All 17 checks pass.

## Ideas to continue

- Three-phase version with Dyn11 vector compensation and zero-sequence removal on the star side.
- Cross-blocking versus per-phase blocking for inrush, the classic trade-off between security and speed.
- Waveform-based inrush detection (dead-angle or wave-shape) instead of 2nd harmonic. Modern low-loss cores can have inrush with under 15 % 2nd harmonic, which is an open problem in the literature.

## References

- IEEE C37.91-2021, Guide for protecting power transformers
- A. G. Phadke, J. S. Thorp, *Computer Relaying for Power Systems*, ch. 7 (transformer protection)
- S. H. Horowitz, A. G. Phadke, *Power System Relaying*, ch. 8
