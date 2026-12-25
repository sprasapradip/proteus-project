# Battery state estimation: EKF for SoC and sensor offset, online R0 and capacity

**Status: open research project, continuing [project 24](../24-bms-4s-lifepo4/).** The baseline estimates state of charge with an extended Kalman filter, tracks internal resistance and capacity, and is tested against a cell model. The tests also show plainly where it fails: on LFP cells with hysteresis, which are most of the batteries being installed in Nepal.

Project 24's BMS counts coulombs. That's accurate over a day, but it drifts with any current-sensor offset and never knows its starting point after a reset or a new pack. The usual fix is to correct it from the cell voltage through a battery model, the extended Kalman filter Plett described in 2004. How well that works depends entirely on how much the open-circuit voltage changes with SoC, and that is where chemistry decides everything.

![wiring](images/wiring.png)

## Model and filter

Equivalent circuit, current positive when charging:

  V = OCV(SoC) + V₁ + R₀·I,  dV₁/dt = (R₁·I − V₁)/τ, τ = 60 s

| State | Meaning |
|---|---|
| SoC | 0..1 |
| V₁ | Polarisation voltage |
| b | Current sensor offset (A): the thing that makes coulomb counting drift |

**Predict:** SoC += (I_meas − b)·dt/(3600·C). V₁ relaxes towards R₁·(I − b). b is a random walk.

**Update:** with H = [dOCV/dSoC, 1, −R₀], measurement noise (2 mV)². The filter can only correct SoC in proportion to dOCV/dSoC.

**R₀ online:** every current step larger than 10 A gives ΔV/ΔI. The first three are averaged, then an exponential average follows. The filter uses the current estimate, and R₀ growth is the usual power-fade indicator of state of health.

**Capacity from rest points:** after every 10 minutes at rest, V₁ has decayed and the terminal voltage *is* the OCV, so the SoC can be read straight off the curve. Between two rest points at least 40 % apart, C = Ah counted / ΔSoC. The average current read during the rest is the sensor's zero offset, which corrects the Ah count.

I first used the EKF's own SoC for this, and it doesn't work. With the wrong capacity in its model, the EKF's SoC lags the truth, and the estimate came out at 96 Ah for an 85 Ah cell. The bias state also absorbs the capacity error: it reached +7 A, which is meaningless. Capacity and offset are hard to separate with one filter. That's an open problem below.

**Front end.** A difference amplifier gives (V_cell − 2.5)·2 on A0, so the 2.5–5 V range fills the ADC (2.44 mV of cell per count). Both channels are oversampled about 40 times per step. Current is 20 mV/A on a 2.5 V bias (±100 A).

| Build | File |
|---|---|
| LFP, 100 Ah, real time | `firmware/build/battery_ekf_lfp.hex` |
| NMC, 100 Ah, real time | `firmware/build/battery_ekf_nmc.hex` (`-DCHEM_NMC`) |
| Test builds | `-DSIM_X=200`: 200 battery seconds per real second |

## The OCV curves

| SoC % | 0 | 10 | 20 | 30 | 40 | 50 | 60 | 70 | 80 | 90 | 100 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| NMC (V) | 3.00 | 3.45 | 3.55 | 3.62 | 3.68 | 3.75 | 3.84 | 3.93 | 4.02 | 4.10 | 4.20 |
| LFP (V) | 2.90 | 3.20 | 3.255 | 3.28 | 3.29 | 3.30 | 3.305 | 3.32 | 3.33 | 3.34 | 3.45 |

Between 30 % and 90 %, NMC changes by about 8 mV per %. LFP changes by 0.5–1.5 mV per %, smaller than its own hysteresis (10–30 mV between charge and discharge, depending on the cell).

## Files

| File | What it is |
|---|---|
| `firmware/battery_ekf/battery_ekf.ino` | Firmware |
| `test/sim_test.c` | Cell model with noise, offset and optional hysteresis |

## Building it in Proteus

1. `ARDUINO UNO` with `battery_ekf_nmc.hex`, `VIRTUAL TERMINAL` at 115200.
2. A0: a `DC` source of 2.5 V means a 3.75 V cell (50 % on NMC). A1: 2.5 V is zero current, 1.9 V is 30 A discharging.
3. The firmware starts believing 80 %. Within a minute the `SOC` line's `soc_ekf` moves towards 50 % while `soc_cc` stays at 80.
4. Step A1 between 2.5 and 1.7 V (40 A) and adjust A0 by R₀·ΔI to see the `R0` lines.

## Output

Real lines from the test:

```
SOC,t_min=2,V=3.6951,I=-29.68,soc_ekf=48.08,sigma=0.34,soc_cc=79.05,bias=-1.378,R0_mohm=0.964,cap=100.0
R0,1.026 mohm step, estimate 0.985
REST,ocv_soc=94.7,offset_A=0.246
REST,ocv_soc=34.6,offset_A=0.241
CAP,dAh=-50.1,dSoC=-60.0,capacity_Ah=83.4
```

## Tested

The cell model in the test has the same OCV table, R₀, R₁ with τ = 60 s, and a true capacity. The current sensor reads 0.5 A high (0.24 A once the ADC's own transfer error is included, as the rest calibration measures). There is Gaussian noise on both channels (1.5 mV of cell, 0.3 A). The firmware always starts believing 80 %.

| Case | Result |
|---|---|
| NMC, really at 50 %, 1 h of 30 A pulses | EKF 34.68 % against a true 35.00 %. Coulomb counting says 65.50 % (30.5 % off, forever) |
| NMC sensor offset | EKF estimate 0.371 A, against 0.24 A seen by the chain: weakly observable, rough |
| NMC aged, R₀ 1.0 → 1.5 mΩ, 40 A steps | R₀ = 1.440 mΩ: 44 % growth seen |
| NMC capacity faded to 85 Ah, firmware assumes 100 | 83.4 Ah from a 60 % swing between two rests |
| LFP, no hysteresis, same as the first case | EKF 32.90 % against 35.00 %: 2.1 % off |
| LFP with 15 mV hysteresis (not in the model) | EKF 21.19 % against 35.00 %: **13.8 % off, with sigma 0.13 %**. Wrong and confident |

All 7 checks pass.

The last row is the lesson. The filter isn't just inaccurate on real LFP. It is confidently wrong, because its covariance only knows about the noise it was told about, not about the 15 mV the model is missing. A BMS that trusts that sigma will cut off a pack it thinks is at 21 % when it's really at 35 %, or worse the other way round.

## Open problems

1. **Hysteresis models for LFP.** A one-state hysteresis model (Plett's) or a Preisach model, added as a fourth EKF state. Then measure how far it gets on a real LFP cell. This is the single most useful contribution for Nepal's solar and e-rickshaw batteries.
2. **Capacity and offset together.** A dual or joint EKF, or recursive total least squares (Plett 2011), which handles noise on both the Ah and the SoC axis. The test here shows why naive coupling fails.
3. **Temperature.** OCV, R₀ and capacity all move with temperature. Nepal spans from Terai summers to winters in the hills. Add an NTC per cell and temperature-dependent parameters.
4. **Pack level.** Run the filter on every cell of project 24's 4S pack, or once on the pack with a cell-difference model (a "bar-delta" filter), and compare cost and accuracy on an ATmega.
5. **Consistency checks.** Normalised innovation squared (NIS) tests to detect when the model is wrong (like the hysteresis case) and fall back to coulomb counting with a widened uncertainty, instead of trusting the filter.
6. **Field data.** Log a few weeks of a real solar home system (current, voltage, temperature) and replay it through the filter in the simulator.

## References

- G. L. Plett, "Extended Kalman filtering for battery management systems of LiPB-based HEV battery packs," parts 1–3, *J. Power Sources*, vol. 134, 2004
- G. L. Plett, "Recursive approximate weighted total least squares estimation of battery cell total capacity," *J. Power Sources*, vol. 196, 2011
- G. L. Plett, *Battery Management Systems, Vol. II: Equivalent-Circuit Methods*, Artech House, 2015
- M. A. Roscher, D. U. Sauer, "Dynamic electric behavior and open-circuit-voltage modeling of LiFePO4-based lithium ion secondary batteries," *J. Power Sources*, 2011
