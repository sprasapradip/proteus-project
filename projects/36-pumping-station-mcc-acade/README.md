# Water pumping station 400 V MCC: AutoCAD Electrical drawing set

A complete electrical drawing set for the motor control centre of a municipal drinking-water pumping station:
- two 37 kW raw-water pumps on star-delta starters (duty / standby)
- a 22 kW booster pump on a variable frequency drive (VFD)
- two direct-on-line motors
- a lighting and small power board
- PLC control

It's 14 A3 sheets of AutoCAD 2018 DXF with AutoCAD Electrical attribute names, plus the design calculations behind every rating. An independent checker reads the DXF files back, rebuilds the wiring netlist from the drawing geometry and fails if anything is wrong.

The drawings and data are generated from code, so a change of one motor rating flows through to the breaker, contactor, overload, cable, cross-references, BOM and cable schedule.

![control sheet](images/PS-MCC-05.png)

## The sheets

| Sheet | Content |
|---|---|
| 01 | Cover, drawing index, reference legend |
| 02 | Single-line diagram: transformer, incomer, busbar, 8 feeders with ratings and cables |
| 03 | Power circuit P1 / P2 star-delta: MCCB, line / delta / star contactors, overload in the winding branch, 6-terminal motors |
| 04 | Power circuit P3 VFD, P4 / P5 direct-on-line (MPCB + contactor), DB1 feeder, control transformer |
| 05 | Control: emergency stop relay, hardwired dry-run protection, P1 star-delta logic with HAND-OFF-AUTO |
| 06 | Control: P2 star-delta |
| 07 | Control: P3 VFD run command, P4 / P5 DOL |
| 08 | PLC digital inputs (24 V DC), 14 points |
| 09 | PLC relay outputs, interposing relays, analog loops (pressure transmitter 0-10 V, VFD speed 4-20 mA) |
| 10 | Terminal plan X1 |
| 11 | Panel general arrangement 1:10: door layout, two mounting plates with every device to scale |
| 12-13 | Bill of materials |
| 14 | Cable schedule |

| Single-line | Star-delta power | PLC + analog | Panel GA |
|---|---|---|---|
| ![](images/PS-MCC-02.png) | ![](images/PS-MCC-03.png) | ![](images/PS-MCC-09.png) | ![](images/PS-MCC-11.png) |

## AutoCAD Electrical conventions used

- **Attributes** on every component: `TAG1`, `DESC1`, `DESC2`, `MFG`, `CAT`, `RATING`, `XREF`, `TERM01`…`TERM06`.
- **Layers:** `WIRES`, `WIRENO`, `LADDER`, `SYMS`, `TAGS`, `DESC`, `XREF`, `TERMS`.
- **Ladder references:** `05.07` is sheet 05, line 07. Zone references are `03/2`.
- **Coil cross-references** list their contacts grouped as MAIN / NO / NC. Each contact shows where its coil is.
- **Wire numbers** are sheet × 100 + n. Rails are L / N (230 V AC) and L+ / M (24 V DC).
- **Contact terminal numbers** follow IEC 60947 (13-14, 21-22, 95-96 / 97-98, timer 17-18 / 17-28). They're taken from each device's real contact complement, e.g. a 3RT2 contactor with a 3RH2911-1HA22 auxiliary block.
- **Symbols** follow IEC 60617 shapes, and device letters follow IEC 81346 (Q, KM, F, K, S, H, M, U, T, X, A).

I couldn't open the files in AutoCAD Electrical here, so the ACADE integration is untested. To use them, open each DXF in AutoCAD or AutoCAD Electrical and `SAVEAS` DWG. In AutoCAD Electrical, create a project and add the drawings. The blocks carry the attribute names ACADE's reports and tag tools read, but the symbol block names are this project's own, so ACADE may need its symbol mapping before it treats them as native catalogue symbols.

## Design basis and calculations

Full report: [`docs/design_calculations.md`](docs/design_calculations.md) (54 checks, all pass).

| Item | Method | Result |
|---|---|---|
| Fault level at the busbar | IEC 60909-0: 250 MVA source, 250 kVA uk 4 % transformer with K_T, 25 m of 4C 240 | Ik" = 8.65 kA, ip = 16.3 kA. All devices Icu ≥ 25 kA |
| Motor currents | P / (√3·U·η·pf), IE3 minimum efficiency (IEC 60034-30-1) | 37 kW: 66.1 A. 22 kW: 40.2 A. 7.5 kW: 14.6 A. 2.2 kW: 4.6 A |
| Star-delta sizing | Line and delta contactors In/√3, star In/3, overload in the winding branch at In/√3 | KM1/KM2 40 A, KM3 25 A, overload 28–40 A set 38.1 A |
| Cables | IEC 60364-5-52 method E, 40 °C (0.91), 8 cables on one tray (0.72): Ib ≤ In ≤ Iz | e.g. P1: 2 × (4C × 10 mm²), Iz 56 A for 38.1 A per cable |
| Voltage drop | From IEC 60228 conductor resistance at 90 °C, running and starting | All ≤ 1.7 % running, ≤ 6.5 % during starting |
| Disconnection | IEC 60364-4-41, TN-S: Ik1 at the far end ≥ 1.2 × magnetic trip | e.g. P1: 1846 A ≥ 1080 A |
| Thermal withstand | Adiabatic S ≥ √(I²t)/k, k = 143 (Cu/XLPE) | Smallest cable 2.5 mm² ≥ 2.2 mm² |
| Panel ventilation | IEC 60890 simplified: airflow ≥ 3.1·P/ΔT | 244 m³/h needed, 300 m³/h fan |

## The checker

`tools/check_drawings.py` doesn't import the generator. It knows symbol pin positions and manufacturer contact data. From the DXF alone it rebuilds the netlist: two wires join only at shared end points or a T-junction (a crossing isn't a connection, the same rule AutoCAD Electrical uses), and a symbol pin joins every wire it touches. Then it checks:

| Group | What it verifies |
|---|---|
| Sheets | Numbering, title blocks, every title in the cover index |
| Netlist | One wire number per net, each number on one net only, every connection numbered, no short between the rails, every load on the right rail, no contact across the rails |
| Cross-references | Every contact points at its coil. Every coil lists exactly its contacts, including the main contacts on the power sheets |
| Contacts | Terminal numbers exist on that device (from catalogue data), none used twice, change-over commons on one net (the star-delta timer's terminal 17) |
| Power | Star-delta phase sequence traced through the closed contacts: delta L1-U1/W2, L2-V1/U2, L3-W1/V2; in star, W2 U2 V2 joined and floating. DOL and VFD feeders |
| Interlock | Star and delta contactors each blocked by the other's NC contact (closing both would short the supply, which the checker also shows) |
| PLC | Addresses unique, I- and Q-points of the right kind |
| Terminals | X1 unique. The terminal plan sheet and CSV match the wire numbers read from the schematics |
| BOM | Every device drawn is on the BOM, and every BOM item appears on a drawing |
| Ratings | Single-line ratings equal schematic ratings. Ratings and cable sizes equal the re-run calculation |
| Layout | Footprints inside the plates, no overlaps, at least 10 mm apart, every panel device placed |

Result: [`docs/check_report.md`](docs/check_report.md), **81 of 81 checks pass**.

`--selftest` injects six errors into the DXF data and confirms each one is caught: a wrong cross-reference, contact pins the device doesn't have, a wire number on two nets, a missing star-point wire, a wrong delta phase sequence, and a cut wire that splits the timer's common terminal.

## What the checks found and I corrected

1. **Ventilation fan too small.** 170 m³/h against 244 m³/h needed. Now 300 m³/h.
2. **Thin margins.** The star-delta MCCB magnetic setting was 800 A against 793 A needed (now 13 × FLC = 900 A), and the DB1 feeder had a 32 A MCB on a 32.1 A cable (now C25).
3. **Duplicate device.** Control MCB F72 was drawn as a full device on two sheets.
4. **Ambiguous reference.** A contact placed below a short ladder was referenced by zone in one place and by ladder line in another. The ladder length is now stored in each DXF.
5. **Unwired terminals.** The pressure transmitter terminals X1:7–9 were drawn as plain lines, not wires, so they had no wire numbers.
6. **Wrong analog wiring.** A PLC analog input was drawn into the VFD's speed-reference return. Corrected to the AQ0+ / M pair.
7. **Wrong contact complement.** The S00 contactors were given a built-in NC contact (21-22) they don't have. The catalogue check would reject its use.

## Files

| Path | What it is |
|---|---|
| `drawings/PS-MCC-01.dxf` … `14.dxf` | The drawing set, AutoCAD 2018 DXF |
| `images/` | PNG previews of every sheet |
| `tools/calc.py` | Design calculations, writes `docs/design_calculations.md` and `data/calc.json` |
| `tools/make_drawings.py` | Generates the drawings, BOM, cable schedule, terminal plan and panel footprints |
| `tools/check_drawings.py` | Independent drawing checker (`--selftest` to test the checker) |
| `data/*.csv` | BOM, cable schedule, terminal plan, panel footprints |
| `../../tools/cad/` | Shared CAD library (`acadlib.py`) and DXF reader / netlist builder (`dxfcheck.py`) |

```bash
pip install ezdxf matplotlib
python3 projects/36-pumping-station-mcc-acade/tools/calc.py
python3 projects/36-pumping-station-mcc-acade/tools/make_drawings.py
python3 projects/36-pumping-station-mcc-acade/tools/check_drawings.py
python3 projects/36-pumping-station-mcc-acade/tools/check_drawings.py --selftest
```

## Before using it for a real station

This is a complete design example, not an approved design. Before construction, confirm:
- the motor nameplate data
- the cable routes and lengths
- the manufacturer's type 2 coordination tables and let-through energy (the I²t values are stated assumptions in the report)
- the VFD maker's input protection

It then needs approval by the owner and the Nepal Electricity Authority (NEA) where the supply connection is concerned.
