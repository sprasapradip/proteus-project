# Battery management system, 4S LiFePO4

A BMS for a 12.8 V, 4-cell LiFePO₄ pack: the kind now replacing lead-acid in home solar and inverter systems across Nepal. It measures every cell, protects against over/under-voltage, over-current, short circuit and temperature, balances the cells at the top of charge, and keeps a state of charge with capacity learning, so the pack reports its own state of health.

![wiring](images/wiring.png)

## Hardware

```
 Cell 4 + ── tap 4 ── 30k/10k ── A3        Pack + ──────────────── load / charger +
 Cell 3 + ── tap 3 ── 20k/10k ── A2
 Cell 2 + ── tap 2 ── 10k/10k ── A1        each cell: 33 Ω bleed resistor via
 Cell 1 + ── tap 1 ── 100R ───── A0        AO3400 MOSFET from D4..D7
 Cell 1 − ── 0.5 mΩ shunt ── INA240A1 (×20, REF 2.5 V) ── A4
            └── back-to-back MOSFETs: discharge FET (D3) + charge FET (D2)
 NTC 10k B3950 on the cells, 10k to 5 V ── A5
```

| Pin | Use |
|---|---|
| A0..A3 | Cell taps 1..4, dividers 1:1, 1:2, 1:3, 1:4. Cell k = tap k − tap k−1 |
| A4 | Pack current, 10 mV/A around 2.5 V (+ = charging), ±125 A |
| A5 | Cell temperature |
| D2 / D3 | Charge / discharge FET gate drivers (low-side, back to back) |
| D4..D7 | Balancing bleeders, cells 1..4 (about 100 mA each) |
| D8 | Alarm buzzer |
| D13 | Status: slow blink OK, fast blink when a FET is off |

## How it works

**Cell voltages with a 10-bit ADC.** Tap 4 needs a 1:4 divider, so one ADC count is 19.5 mV there, and cell 4 is a difference of two readings. Each tap is averaged over 64 conversions. With about 1 LSB of noise on the input (any real ADC has it, and the test adds ±3 mV), averaging gives roughly 3 extra bits. In the test the worst cell error is 3 mV. For production, a dedicated AFE (BQ76920, LTC6811) measures each cell differentially to ±2 mV and needs no oversampling.

**Two loops.** Every 10 ms: current, protection and coulomb counting. Every 100 ms: cells and temperature, with the bleeders switched off for the measurement because they pull the tap voltages. The ADC clock runs at 500 kHz (26 µs per conversion) to fit both.

**Zero-current calibration.** At reset both FETs are off, so no current can flow. The BMS measures the current sensor's output then and uses it as zero. Without it, half an ADC count of offset is 0.24 A on this sensor. The coulomb counter would drift 0.24 % SoC per hour on a 100 Ah pack (almost 6 % a day), and the "resting" test never passed, so balancing never ran. The test caught this.

**Protection.**

| Fault | Trip | Release | Opens |
|---|---|---|---|
| Cell over-voltage | > 3.65 V for 2 s | < 3.40 V | Charge FET |
| Cell under-voltage | < 2.50 V for 2 s | > 2.90 V, or when charging | Discharge FET |
| Discharge over-current | > 100 A for 1 s | 30 s later | Both |
| Short circuit | > 200 A, next 10 ms scan | 30 s later | Both |
| Charge over-current | > 50 A for 1 s | 30 s later | Both |
| Charge temperature | Outside 0..45 °C | Back inside | Charge FET |
| Discharge temperature | Outside −20..60 °C | Back inside | Discharge FET |

Back-to-back FETs mean one direction can be blocked while the other still works: an empty pack can still be charged, and a full one can still be used. A real short-circuit protection also needs a hardware comparator that switches the FETs off in microseconds. The firmware check is the back-up.

**Balancing (passive, top).** When the highest cell is above 3.40 V, the spread is more than 15 mV, and the pack is charging or resting, every cell more than 10 mV above the lowest bleeds through 33 Ω. LiFePO₄'s voltage only shows the SoC difference near the top of charge (below about 90 % the curve is almost flat), so the charger should hold about 3.40 V per cell (13.6 V) for a while, which is a "balance hold". In the test, with the charger at 14.6 V, the weak cell hit over-voltage before balancing could do anything. With a 13.6 V hold, three cycles cut the top-of-charge SoC spread from 5.3 % to 0.5 %.

**State of charge.**
- Coulomb counting at 99.5 % charge efficiency, ignoring currents under the sensor's noise floor.
- **Full:** the highest cell ≥ 3.55 V, and either the charge has tapered below 0.05 C or the over-voltage protection has just ended it. SoC is set to 100 %, and the Ah counted since the last empty becomes the learned capacity, so SoH = learned / nominal.
- **Empty:** the lowest cell < 2.80 V while discharging. SoC is set to 0 %.
- **OCV correction** only at the ends of the curve after 30 minutes of rest. LiFePO₄'s flat middle makes the OCV useless there.

## Files

| File | What it is |
|---|---|
| `firmware/bms_4s_lifepo4/bms_4s_lifepo4.ino` | Firmware (`CAP_AH` = nominal capacity, default 100) |
| `firmware/build/bms_4s_lifepo4.hex` | HEX for a 100 Ah pack, real-time delays |
| `test/sim_test.c` | Test with four cell models |

## Building it in Proteus

1. `ARDUINO UNO` with the HEX, `VIRTUAL TERMINAL` at 115200.
2. Cells: four `BATTERY` models (3.3 V, 0.005 Ω) in series, or four `POT-HG` dividers from a 14 V supply to set each tap. Put the dividers on A0..A3 as in the table.
3. Current: a `POT-HG` on A4 around 2.5 V. Turn it to 1.5 V (−100 A) for 1 s and D3 drops. Turn it to 0.4 V for a short.
4. Temperature: a `NTC` model, or a pot, on A5.
5. Set one tap so that its cell reads 3.70 V: after 2 s D2 (the charge FET) goes low and D8 sounds.

## Output

Real lines from the test:

```
current zero=2.4982 V
BMS,t=2.0,c1=3.278,c2=3.280,c3=3.277,c4=3.278,V=13.11,I=-0.07,T=25.0,SoC=49.9,chg=1,dsg=1,bal=0000
BMS,t=106.5,c1=3.365,c2=3.375,c3=3.478,c4=3.375,V=13.59,I=-0.01,T=25.0,SoC=98.2,chg=1,dsg=1,bal=0010
FULL,learned_Ah=0.044,SoH=87.4
```

The `bal=0010` line is cell 3 bleeding during the balance hold.

## Tested

The test models four cells, each with its own capacity and SoC: a real LFP OCV curve (flat middle, steep ends), 5 mΩ resistance, and bleed resistors that really drain their cell. Cell 3 has 8 % less capacity. A CC/CV charger or a load flows only through the FET that's on. Time is compressed 100×: the pack is 0.05 Ah charged at 5 A (100C), and the test build divides the protection delays by 100 (`TIME_SCALE_PERCENT=1`) to keep them in proportion. The short-circuit response isn't scaled.

| Check | Result |
|---|---|
| Cell measurement with ±3 mV ADC noise | Worst error 3.0 mV |
| Charger set too high (14.6 V) | Bleeders active near the top, charge FET opened, max cell 3.632 V |
| Three cycles with a 13.6 V balance hold | Top-of-charge SoC spread 5.33 % → 0.53 % |
| Discharge to empty | The weak cell 3 goes low first, discharge FET opens, EMPTY reported, charging still allowed |
| Full charge from empty | FULL, learned capacity 0.044 Ah (weak cell 0.046 Ah), SoC 99.9 % |
| 120 A | Tolerated for less than the delay, then off, back after the latch |
| 250 A short circuit | Both FETs off within 25 ms |
| 50 °C / 65 °C / 25 °C | Charge blocked / both blocked / normal |

All 19 checks pass.

## Ideas to continue

- **SoC with an extended Kalman filter** on a 1-RC equivalent circuit. See project 34, which continues this one.
- **Active balancing** (switched-capacitor or inductor) moves charge from high cells to low ones instead of burning it.
- **CAN or RS485** so a hybrid inverter can read the BMS (Pylontech or Victron protocol).

## References

- G. Plett, *Battery Management Systems, Vol. I: Battery Modeling* and *Vol. II: Equivalent-Circuit Methods*, Artech House, 2015
- Texas Instruments SLUA924, Cell balancing basics; BQ76920 data sheet (AFE design)
- A123 / CATL LiFePO₄ cell data sheets (OCV curve, voltage and temperature limits)
