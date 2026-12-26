# 11/0.433 kV 500 kVA distribution substation: AutoCAD Electrical drawing set with IEEE 80 earthing design

The drawing set for a village distribution substation on an 11 kV feeder of the Nepal Electricity Authority (NEA), the kind found all over Nepal's Terai and hill towns. It has a 500 kVA transformer, a vacuum circuit breaker (VCB) with a self-powered overcurrent / earth-fault relay, an LV main ACB with four outgoing feeders, and a 150 kvar detuned APFC panel. The core of the project is the engineering behind three questions:
- **Earthing (IEEE Std 80-2013):** is it safe to stand in the yard during an earth fault?
- **Coordination:** does the 11 kV relay stay out of the way of the LV breaker?
- **Power factor correction:** is the APFC bank safe against harmonic resonance?

It's 8 A3 sheets of AutoCAD 2018 DXF. A checker reads the geometry back and recomputes each of these.

![earthing layout](images/SS-500-05.png)

## The sheets

| Sheet | Content |
|---|---|
| 01 | Cover, drawing index, basis of design |
| 02 | Single-line diagram 11 kV / 433 V with ratings, relay settings and earthing arrangement |
| 03 | HV protection three-line: VCB, CTs, CT secondary circuit (residual connection), relay, low-energy trip |
| 04 | Protection coordination: time-current plot on log axes (relay, ACB referred to 11 kV, transformer withstand, inrush) |
| 05 | Earthing layout 1:150: 18 × 14 m grid, rods, equipment risers, separate LV neutral electrode |
| 06 | Substation general arrangement 1:100: fence, equipment, gate, trenches, grid extent |
| 07 | APFC power circuit: 4 steps with MCCB, capacitor contactor, 7 % detuning reactor, capacitors |
| 08 | Equipment schedule and design-check summary |

| Single-line | Coordination | General arrangement | APFC |
|---|---|---|---|
| ![](images/SS-500-02.png) | ![](images/SS-500-04.png) | ![](images/SS-500-06.png) | ![](images/SS-500-07.png) |

## Design

Full report: [`docs/design_calculations.md`](docs/design_calculations.md) (27 checks, all pass).

**Short circuit (IEC 60909-0).** 250 MVA at 11 kV gives 13.1 kA there. At the 433 V busbar Ik" = 14.05 kA and ip = 29.8 kA, so the ACB is rated 50 kA and the MCCBs 36 kA.

**Earthing (IEEE 80-2013).**

| Input | Value |
|---|---|
| Soil | 100 Ω·m |
| Crushed rock | 3000 Ω·m, 100 mm (Cs = 0.70) |
| Earth fault current | 3I0 = 3000 A for 0.5 s, split factor 1.0 (no overhead earth wire), Df = 1.031: IG = 3094 A |
| Tolerable, 70 kg body | Touch 921 V, step 3020 V |

The design is searched for the least copper with Em and Es at least 10 % below the limits:

| Result | Value |
|---|---|
| Grid | 18 × 14 m (2 m outside the 14 × 10 m fence), 2.0 m mesh, Cu 70 mm² at 0.6 m |
| Rods | 16 × 3 m, at the perimeter |
| Rg | 2.91 Ω |
| Mesh voltage | Em = 811 V |
| Step voltage | Es = 1305 V |
| Conductor | IEEE 80 Eq. 37 needs 17.7 mm² (1 s, bolted joints at 250 °C); 70 mm² for mechanical strength |

**Separate LV neutral earth.** The grid potential rise is 9.0 kV, far above the 1200 V allowed for bonding the LV neutral to the HV earth (IEC 61936-1 / EN 50522). Bonding them would export several kV into every house on the LV network during an 11 kV earth fault. So the LV neutral gets its own electrode E2, 22 m away.

**Validation.** The IEEE 80 functions reproduce IEEE 80 Annex B, Example 1 (`python3 tools/calc.py --validate`):

| Quantity | IEEE 80 | This code |
|---|---|---|
| Cs | 0.74 | 0.743 |
| Tolerable touch | 838.2 V | 840.5 V |
| Rg | 2.78 Ω | 2.776 Ω |
| Km | 0.89 | 0.890 |
| Ki | 2.272 | 2.272 |
| Em | 1002.4 V | 1001.6 V |

**Protection (IEC 60255-151).**

| Setting | Value |
|---|---|
| CT | 50/1 A |
| HV relay | I> 50 A, extremely inverse, TMS 0.92; I>> 800 A instantaneous; Ie> 10 A, standard inverse, TMS 0.10 |
| LV ACB | Ir 680 A, long-time band 2.5 s, Isd 4080 A, tsd 0.2 s |

| Check | Result |
|---|---|
| Grading margin | At least 0.35 s over the **whole** current range, from relay pickup to the maximum LV fault |
| Transformer through-fault withstand (In/uk = 552 A, 2 s, IEC 60076-5) | Cleared in 0.61 s |
| 12 × In magnetising inrush | No trip |
| High-set I>> | Above 1.4 × the LV through-fault |

**Power factor correction.**
- 400 kVA at pf 0.80 needs 135 kvar to reach 0.95. The bank is 150 kvar in 25 + 25 + 50 + 50 kvar steps, giving pf 0.963.
- Without reactors the bank would resonate with the 10.5 MVA network at harmonic 8.4, between the 7th and 11th. So it has 7 % reactors (tuned to 189 Hz), capacitors rated 525 V (≥ 433/(1 − 0.07) = 466 V), and step MCCBs ≥ 1.43 × Ic (IEC 60831).

## The checker

`tools/check_drawings.py` reads the DXF files back:

| Group | What it verifies, from the drawing itself |
|---|---|
| Earthing | Converts every grid conductor and rod to metres with the scale stored in the file: uniform mesh, total conductor length equal to the design, rods on the perimeter. Then recomputes IEEE 80 Em, Es and Rg **from the drawn geometry**, and measures the distance to the LV electrode (≥ 20 m because GPR > 1200 V) |
| Protection | Parses the relay and ACB settings from their attributes, recomputes the grading margin over the full current range, the transformer withstand, inrush, high-set and earth-fault time. Converts every vertex of the drawn relay curve back to (current, time) on the log axes and compares it with the IEC equation |
| Layout | Equipment rectangles and fence from the GA: working clearance ≥ 1.0 m between equipment and to the fence; fence inside the earth grid by ≥ 1 m; grid extent equal on the GA and earthing sheets |
| Ratings | Transformer, ACB, APFC kvar total and step MCCBs against the calculation |
| Sheets | Numbering, title blocks, index |

Result: [`docs/check_report.md`](docs/check_report.md), **32 of 32 checks pass**.

`--selftest` injects six errors and confirms each is caught: 10 rods removed, the relay TMS lowered, the RMU moved 1 m towards the fence, the mesh made coarser, the drawn relay curve bent, and the LV electrode moved to 12 m.

## What the checks found and I corrected

1. **Lost discrimination for overloads.** The first relay setting (standard inverse, graded only at the maximum LV fault) met that check, but the time-current plot showed the relay curve **below** the ACB long-time curve for LV overloads. An overload on one feeder would have tripped the whole substation at 11 kV. The calculation now checks the margin over the whole range, and searches curve type, pickup, TMS and the ACB long-time band. The result is the extremely inverse curve and a 2.5 s ACB band.
2. **Earthing margin too thin.** The first grid passed with 1.7 % margin on touch voltage. The design now requires 10 % and extends the grid 2 m outside the fence.
3. **Missing LV earthing arrangement.** With a 9 kV GPR, a common HV/LV earth would be dangerous. The design now has a separate LV neutral electrode, shown on the SLD, earthing layout and schedule.
4. **High-set margin.** I>> was 1 A above 1.3 × the LV through-fault. It's now ≥ 1.4 × (800 A).
5. **Incomplete CT circuit.** The CT secondary drawing ran across the HV conductors and never showed the S2 star point. Redrawn as a proper residual connection, earthed at one point.

## Files

| Path | What it is |
|---|---|
| `drawings/SS-500-01.dxf` … `08.dxf` | Drawing set, AutoCAD 2018 DXF |
| `images/` | PNG previews |
| `tools/calc.py` | Calculations (`--validate` runs the IEEE 80 Annex B comparison) |
| `tools/make_drawings.py` | Generates the drawings and the schedules |
| `tools/check_drawings.py` | Independent drawing checker (`--selftest`) |
| `data/` | Equipment schedule, site layout, calculation results |

```bash
pip install ezdxf matplotlib
python3 projects/37-substation-11kv-earthing-acade/tools/calc.py --validate
python3 projects/37-substation-11kv-earthing-acade/tools/calc.py
python3 projects/37-substation-11kv-earthing-acade/tools/make_drawings.py
python3 projects/37-substation-11kv-earthing-acade/tools/check_drawings.py --selftest
```

The same AutoCAD Electrical conventions as [project 36](../36-pumping-station-mcc-acade/) apply, including the note that I couldn't test the files in AutoCAD Electrical itself.

## Before using it for a real substation

Before construction, confirm these with measurements and NEA data:
- soil resistivity, by a Wenner survey to IEEE 81 (the 100 Ω·m is an assumption that drives the whole earthing design)
- the actual 11 kV earth-fault current and clearing time at the site
- the split factor
- the transformer test certificate (uk, losses)

Then re-run `calc.py`, which redesigns the grid and the settings, and `make_drawings.py`. Relay settings must be applied and tested by the commissioning engineer.
