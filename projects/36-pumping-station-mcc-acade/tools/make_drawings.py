#!/usr/bin/env python3
"""Generates the AutoCAD Electrical style drawing set of the pumping-station MCC.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    pip install ezdxf matplotlib
    python3 projects/36-pumping-station-mcc-acade/tools/make_drawings.py

Outputs
  drawings/PS-MCC-01.dxf ... (one DXF per sheet, AutoCAD 2018 format)
  images/PS-MCC-01.png ...   (previews)
  data/bom.csv, data/cable_schedule.csv, data/terminal_plan.csv, data/wire_list.csv
Every rating comes from tools/calc.py.
"""
import csv
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE.parent.parent / "tools" / "cad"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acadlib as A                     # noqa: E402
from acadlib import E, Par              # noqa: E402
import calc                             # noqa: E402

R = calc.run()
FD = {f["tag"]: f for f in R["feeders"]}
SC = R["short_circuit"]
P = A.Project("PS-MCC", "WATER PUMPING STATION - 400 V MCC-01", "Pradip Subedi (sprasapradip)",
              "REV 0  2026-12  ISSUED FOR REVIEW", "IEC 60617 / IEC 61082 / IEC 81346")

# ---------------------------------------------------------------------------
#  Devices (catalogue data decides the contact numbers)
# ---------------------------------------------------------------------------
ADD22 = "3RH2911-1HA22"                     # front aux block 2NO+2NC: 53-54 61-62 71-72 83-84
KM_NO, KM_NC = ["13-14", "53-54", "83-84"], ["21-22", "61-62", "71-72"]
SEL3 = ["13-14", "23-24", "33-34"]          # HAND / AUTO / AUTO (to PLC)
MS = "Siemens"


def contactor(tag, desc, amps):
    t = calc.CONTACTOR_TYPE[amps]
    # size S00 (3RT201x) has one built-in auxiliary contact: 13-14 (1NO variant);
    # S0 and larger have 1NO + 1NC built in (13-14, 21-22)
    nc = [p for p in KM_NC if not (t.startswith("3RT201") and p == "21-22")]
    P.device(tag, desc, mfg=MS, cat=f"{t} + {ADD22}", rating=f"AC-3 {amps} A",
             no_pool=list(KM_NO), nc_pool=nc)


def ib(tag):
    return FD[tag]["Ib"]


P.device("Q0", "INCOMER MCCB", mfg=MS, cat="3VA2 400 A frame, ETU320", rating=f"400 A, Icu 25 kA")
P.device("PM1", "MULTIFUNCTION METER", mfg=MS, cat="7KM PAC3200", rating="V, A, kW, kWh")
P.device("CT1", "CURRENT TRANSFORMERS (3)", mfg="-", cat="400/5 A cl.1 5 VA", rating="400/5 A", qty=3)
P.device("S0", "EMERGENCY STOP", mfg=MS, cat="3SU1 mushroom + 2NC", nc_pool=["11-12", "21-22"])
P.device("S01", "E-STOP RESET", mfg=MS, cat="3SU1 blue + 1NO", no_pool=["13-14"])
P.device("K0", "E-STOP RELAY", mfg=MS, cat="3RH2122 + 3RH2911-1FA40", rating="230 V AC",
         no_pool=["13-14", "43-44", "53-54", "63-64", "73-74", "83-84"], nc_pool=["21-22", "31-32"])
P.device("LS1", "SUMP LEVEL SWITCH (WATER OK)", mfg="-", cat="float switch 1 C/O", no_pool=["C-NO"])
P.device("LS2", "RESERVOIR HIGH LEVEL", mfg="-", cat="float switch 1 C/O", no_pool=["C-NO"])
P.device("LS3", "RESERVOIR LOW LEVEL", mfg="-", cat="float switch 1 C/O", no_pool=["C-NO"])
P.device("K1L", "SUMP LEVEL RELAY", mfg=MS, cat="3RH2131", rating="230 V AC",
         no_pool=["13-14", "23-24", "33-34"], nc_pool=["41-42"])
P.device("A1", "PLC CPU 1214C AC/DC/RLY", mfg=MS, cat="6ES7214-1BG40-0XB0", rating="14 DI / 10 DO / 2 AI")
P.device("A2", "PLC SIGNAL BOARD 1 AO", mfg=MS, cat="6ES7232-4HA30-0XB0", rating="1 AO 4-20 mA")
P.device("H90", "COMMON ALARM LAMP", mfg=MS, cat="3SU1 LED red 230 V")
P.device("PT1", "OUTLET PRESSURE TRANSMITTER", mfg="-", cat="0-10 bar, 0-10 V, 24 V DC", rating="0-10 bar")

for n, ptag in ((1, "P1"), (2, "P2")):
    f = FD[ptag]
    P.device(f"Q{n}1", f"{ptag} MCCB", mfg=MS, cat="3VA1 160 A frame, motor protection",
             rating=f"{f['breaker']['In']} A, Im {f['breaker']['Im']} A")
    contactor(f"KM{n}1", f"{ptag} LINE CONTACTOR", f["KM_line"])
    contactor(f"KM{n}2", f"{ptag} DELTA CONTACTOR", f["KM_delta"])
    contactor(f"KM{n}3", f"{ptag} STAR CONTACTOR", f["KM_star"])
    P.device(f"F{n}1", f"{ptag} OVERLOAD RELAY", mfg=MS, cat="3RU2136-4FB0",
             rating=f"{f['OL_range']}, set {f['OL_setting']} A", no_pool=["97-98"], nc_pool=["95-96"])
    P.device(f"KT{n}1", f"{ptag} STAR-DELTA TIMER", mfg=MS, cat="3RP2560-1SW30", rating="t = 8 s, 50 ms dead time",
             no_pool=["17-18", "17-28"])
    P.device(f"S{n}1", f"{ptag} HAND-OFF-AUTO", mfg=MS, cat="3SU1 3-pos + 3 x 1NO", no_pool=list(SEL3))
    P.device(f"S{n}2", f"{ptag} START", mfg=MS, cat="3SU1 green + 1NO", no_pool=["13-14"])
    P.device(f"S{n}3", f"{ptag} STOP", mfg=MS, cat="3SU1 red + 1NC", nc_pool=["11-12"])
    P.device(f"H{n}1", f"{ptag} RUNNING", mfg=MS, cat="3SU1 LED green 230 V")
    P.device(f"H{n}2", f"{ptag} OVERLOAD TRIP", mfg=MS, cat="3SU1 LED amber 230 V")
    P.device(f"K{n}1", f"{ptag} AUTO RUN (PLC)", mfg="Phoenix Contact", cat="PLC-RSC-230UC/21",
             no_pool=["11-14"], nc_pool=["11-12"])
    P.device(f"M{n}1", f"{ptag} MOTOR", mfg="-", cat="IE3 4-pole, 6 terminals",
             rating=f"37 kW, {f['Ib']:.1f} A", bom=False)

f3 = FD["P3"]
P.device("Q31", "P3 VFD INPUT MCCB", mfg=MS, cat="3VA1 100 A frame", rating=f"63 A, Im {f3['breaker']['Im']} A")
P.device("U31", "P3 VARIABLE FREQUENCY DRIVE", mfg="TBD", cat="22 kW 400 V, DC choke, C3 filter",
         rating="22 kW, 400 V", no_pool=["RO1A-RO1B", "RO2A-RO2B"])
P.device("S31", "P3 HAND-OFF-AUTO", mfg=MS, cat="3SU1 3-pos + 3 x 1NO", no_pool=list(SEL3))
P.device("S32", "P3 START", mfg=MS, cat="3SU1 green + 1NO", no_pool=["13-14"])
P.device("S33", "P3 STOP", mfg=MS, cat="3SU1 red + 1NC", nc_pool=["11-12"])
P.device("K3R", "P3 VFD RUN RELAY", mfg="Phoenix Contact", cat="PLC-RSC-230UC/21 (2 C/O version: /22)",
         no_pool=["11-14", "21-24"], nc_pool=["11-12", "21-22"])
P.device("K31", "P3 AUTO RUN (PLC)", mfg="Phoenix Contact", cat="PLC-RSC-230UC/21", no_pool=["11-14"], nc_pool=["11-12"])
P.device("M31", "P3 MOTOR", mfg="-", cat="IE3 4-pole", rating=f"22 kW, {f3['motor_FLC']:.1f} A", bom=False)
for n, ptag, kw in ((4, "P4", 7.5), (5, "P5", 2.2)):
    f = FD[ptag]
    b = f["breaker"]
    cat = {4: "3RV2021-4AA10", 5: "3RV2011-1FA10"}[n]
    P.device(f"Q{n}1", f"{ptag} MOTOR CB", mfg=MS, cat=f"{cat} + 3RV2901-1E",
             rating=f"{b['range']}, set {b['Ir']} A", no_pool=["13-14"], nc_pool=["21-22"])
    contactor(f"KM{n}1", f"{ptag} CONTACTOR", f["KM_line"])
    P.device(f"S{n}1", f"{ptag} HAND-OFF-AUTO", mfg=MS, cat="3SU1 3-pos + 3 x 1NO", no_pool=list(SEL3))
    P.device(f"S{n}2", f"{ptag} START", mfg=MS, cat="3SU1 green + 1NO", no_pool=["13-14"])
    P.device(f"S{n}3", f"{ptag} STOP", mfg=MS, cat="3SU1 red + 1NC", nc_pool=["11-12"])
    P.device(f"H{n}1", f"{ptag} RUNNING", mfg=MS, cat="3SU1 LED green 230 V")
    P.device(f"K{n}1", f"{ptag} AUTO RUN (PLC)", mfg="Phoenix Contact", cat="PLC-RSC-230UC/21",
             no_pool=["11-14"], nc_pool=["11-12"])
    P.device(f"M{n}1", f"{ptag} MOTOR", mfg="-", cat="IE3 4-pole", rating=f"{kw} kW, {f['Ib']:.1f} A", bom=False)
P.device("Q61", "DB1 FEEDER MCB", mfg=MS, cat="5SY4 C25 4P", rating="C25 4P, 10 kA")
P.device("Q71", "CONTROL TRANSFORMER MCB", mfg=MS, cat="5SY4 D6 2P", rating="D6 2P")
P.device("T71", "CONTROL TRANSFORMER", mfg=MS, cat="4AM 630 VA", rating="630 VA, 400/230 V")
P.device("F72", "CONTROL CIRCUIT MCB", mfg=MS, cat="5SY4 C4 1P+N", rating="C4")

RAT = {t: d.rating for t, d in P.devices.items()}

# ---------------------------------------------------------------------------
#  Helpers for power sheets
# ---------------------------------------------------------------------------
def col(x):
    return min(8, max(1, int((x - 10) / ((A.W - 20) / 8)) + 1))


def pdev(sh, block, x, y, tag, role, terms=True, pins="", extra=None):
    d = P.devices.get(tag)
    attrs = {"TAG1": tag, "DESC1": d.desc if d else "", "RATING": d.rating if d else ""}
    if d is not None and role == "parent":
        attrs.update({"MFG": d.mfg, "CAT": d.cat})
    if terms and block.startswith("V3"):
        attrs.update({"TERM01": "1", "TERM02": "3", "TERM03": "5", "TERM04": "2", "TERM05": "4", "TERM06": "6"})
    attrs.update(extra or {})
    ref = sh.insert(block, (x, y), attrs)
    P.place(sh, ref, tag, role, f"{sh.no:02d}/{col(x)}", pins)
    return ref


def bus(sh, y0=262, x0=24, x1=392, label="FROM MCC BUSBAR (SHEET 02)"):
    for i, ph in enumerate(("L1", "L2", "L3")):
        y = y0 - 6 * i
        sh.wire((x0, y), (x1, y))
        sh.wireno(ph, (x0 - 1, y), A.MR)
    sh.text(label, (x0, y0 + 5), 2.2, "NOTES")
    return [y0 - 6 * i for i in range(3)]


def drop(sh, x, ys, y_to):
    for i in range(3):
        sh.wire((x + 8 * i, ys[i]), (x + 8 * i, y_to))
        sh.circle((x + 8 * i, ys[i]), 0.7, "WIRES")


def vrun(sh, x, y_a, y_b, n=3):
    for i in range(n):
        sh.wire((x + 8 * i, y_a), (x + 8 * i, y_b))


def phase_labels(sh, x, y, labels):
    for i, lab in enumerate(labels):
        sh.wireno(lab, (x + 8 * i - 1.0, y), A.MR)


# ---------------------------------------------------------------------------
#  Sheet 01: cover and index (filled at the end)
# ---------------------------------------------------------------------------
cover = P.sheet("COVER SHEET AND DRAWING INDEX", "cover")

# ---------------------------------------------------------------------------
#  Sheet 02: single-line diagram
# ---------------------------------------------------------------------------
sld = P.sheet("SINGLE-LINE DIAGRAM MCC-01", "sld")


def sld_dev(block, x, y, tag, desc, rating, desc2=""):
    ref = sld.insert(block, (x, y), {"TAG1": tag, "DESC1": desc, "RATING": rating, "DESC2": desc2})
    P.place(sld, ref, tag, "sld", f"{sld.no:02d}/{col(x)}")
    return ref


x_in = 60
sld_dev("S_TX", x_in, 270, "TX1", "11/0.4 kV Dyn11 (NEA / owner)",
        f"{calc.SYSTEM['tx_kVA']:.0f} kVA, uk {calc.SYSTEM['tx_uk'] * 100:.0f} %")
sld.line((x_in, 244), (x_in, 236), "POWER")
sld.text(f"W01 {calc.SYSTEM['incomer']['cores']}, {calc.SYSTEM['incomer']['length']:.0f} m", (x_in + 4, 240), 1.8, "NOTES")
sld_dev("S_CB", x_in, 236, "Q0", "INCOMER", RAT["Q0"])
sld_dev("S_CT", x_in, 220, "CT1", "", "")
sld.line((x_in + 2.4, 212), (x_in + 26, 212), "POWER")
sld_dev("S_METER", x_in + 26, 212, "PM1", "METER, CT1 400/5 A cl.1", "V A kW kWh")
sld.text("11 kV from NEA feeder", (x_in + 4, 272), 1.8, "NOTES")
sld.line((x_in, 204), (x_in, 196), "POWER")
YB = 196
sld.line((30, YB), (392, YB), "BUS", lineweight=100)
sld.text(f"MCC-01 BUSBAR 400 V 3P+N+PE 50 Hz, Cu 400 A, Icw >= {SC['Ik_bus_kA']:.1f} kA 1 s", (100, YB + 3), 2.4, "NOTES")
feeders = [("P1", 52), ("P2", 98), ("P3", 144), ("P4", 190), ("P5", 236), ("DB1", 282), ("T71", 328), ("SP", 370)]
for tag, x in feeders:
    sld.line((x, YB), (x, YB - 6), "POWER")
    y = YB - 6
    if tag in ("P1", "P2"):
        n = tag[1]
        sld_dev("S_CB", x, y, f"Q{n}1", "MCCB", RAT[f"Q{n}1"])
        sld_dev("S_SD", x, y - 16, f"KM{n}1", "Y/D STARTER", f"KM{n}1-{n}3, F{n}1")
        sld.line((x, y - 36), (x, y - 52), "POWER")
        sld.text(FD[tag]["cable"], (x + 2, y - 44), 1.6, "NOTES", rot=0)
        sld.text(f"{FD[tag]['length']:.0f} m", (x + 2, y - 47.5), 1.6, "NOTES")
        sld_dev("S_MOT", x, y - 52, f"M{n}1", FD[tag]["desc"][:16], RAT[f"M{n}1"])
    elif tag == "P3":
        sld_dev("S_CB", x, y, "Q31", "MCCB", RAT["Q31"])
        sld_dev("S_VFD", x, y - 16, "U31", "VFD", RAT["U31"])
        sld.line((x, y - 36), (x, y - 52), "POWER")
        sld.text(FD[tag]["cable"][:18], (x + 2, y - 44), 1.6, "NOTES")
        sld.text(f"{FD[tag]['length']:.0f} m", (x + 2, y - 47.5), 1.6, "NOTES")
        sld_dev("S_MOT", x, y - 52, "M31", "BOOSTER PUMP", RAT["M31"])
    elif tag in ("P4", "P5"):
        n = tag[1]
        sld_dev("S_CB", x, y, f"Q{n}1", "MPCB", RAT[f"Q{n}1"])
        sld_dev("S_KM", x, y - 16, f"KM{n}1", "CONTACTOR", RAT[f"KM{n}1"])
        sld.line((x, y - 32), (x, y - 52), "POWER")
        sld.text(FD[tag]["cable"][:16], (x + 2, y - 42), 1.6, "NOTES")
        sld.text(f"{FD[tag]['length']:.0f} m", (x + 2, y - 45.5), 1.6, "NOTES")
        sld_dev("S_MOT", x, y - 52, f"M{n}1", FD[tag]["desc"][:16], RAT[f"M{n}1"])
    elif tag == "DB1":
        sld_dev("S_CB", x, y, "Q61", "MCB", RAT["Q61"])
        sld.line((x, y - 16), (x, y - 40), "POWER")
        sld.text(FD[tag]["cable"], (x + 2, y - 30), 1.6, "NOTES")
        sld_dev("S_LOAD", x, y - 40, "DB1", "LIGHTING / SMALL POWER", "15 kVA")
    elif tag == "T71":
        sld_dev("S_CB", x, y, "Q71", "MCB", RAT["Q71"])
        sld_dev("S_TX", x, y - 16, "T71", "CONTROL", RAT["T71"])
        sld.line((x, y - 42), (x, y - 48), "POWER")
        sld_dev("S_LOAD", x, y - 48, "F72", "230 V CONTROL", RAT["F72"])
    else:
        sld_dev("S_CB", x, y, "SPARE", "SPARE WAY", "100 A frame")
sld.text("NOTES", (24, 64), 2.6, "NOTES")
for i, t in enumerate([
        f"1. Prospective fault current at the busbar Ik\" = {SC['Ik_bus_kA']:.2f} kA, ip = {SC['ip_bus_kA']:.1f} kA "
        "(IEC 60909-0, see docs/design_calculations.md). All devices Icu >= 25 kA.",
        "2. Feeder cables Cu/XLPE on one perforated tray, 40 C ambient: derating 0.91 x 0.72 = 0.655.",
        "3. P1 / P2 run duty / standby (PLC alternates the duty pump weekly). P2 never runs with P1.",
        "4. Earthing system TN-S. PE conductor in every cable equal to the phase conductor.",
        "5. Type 2 coordination of MCCB + contactors + overload to IEC 60947-4-1: confirm from the maker's tables."]):
    sld.text(t, (24, 58 - i * 5), 2.0, "NOTES")

# ---------------------------------------------------------------------------
#  Sheet 03: power circuits of the star-delta pumps
# ---------------------------------------------------------------------------
pw1 = P.sheet("POWER CIRCUIT P1 / P2 STAR-DELTA", "power")
ys = bus(pw1)


def star_delta_power(sh, x0, n):
    q, k1, k2, k3, f, m = (f"Q{n}1", f"KM{n}1", f"KM{n}2", f"KM{n}3", f"F{n}1", f"M{n}1")
    drop(sh, x0, ys, 236)
    pdev(sh, "V3CB", x0, 236, q, "parent")
    vrun(sh, x0, 220, 204)
    for i in range(3):                                  # tee to the delta contactor
        yt = 214 - 3 * i
        sh.wire((x0 + 8 * i, yt), (x0 + 60 + 8 * i, yt))
        sh.wire((x0 + 60 + 8 * i, yt), (x0 + 60 + 8 * i, 204))
        sh.circle((x0 + 8 * i, yt), 0.7, "WIRES")
    pdev(sh, "V3KM", x0, 204, k1, "child", pins="1-2 3-4 5-6")
    pdev(sh, "V3KM", x0 + 60, 204, k2, "child", pins="1-2 3-4 5-6")
    vrun(sh, x0, 188, 182)
    pdev(sh, "V3OL", x0, 182, f, "parent")
    vrun(sh, x0, 166, 140)
    phase_labels(sh, x0, 146, ("U1", "V1", "W1"))
    for i in range(3):                                  # delta contactor -> W2 U2 V2
        yb = 158 - 4 * i                                # below F11 and its labels
        sh.wire((x0 + 60 + 8 * i, 188), (x0 + 60 + 8 * i, yb))
        sh.wire((x0 + 60 + 8 * i, yb), (x0 + 28 + 8 * i, yb))
        sh.wire((x0 + 28 + 8 * i, yb), (x0 + 28 + 8 * i, 140))
        yt = 184 - 3 * i                                # tee to the star contactor
        sh.wire((x0 + 60 + 8 * i, yt), (x0 + 100 + 8 * i, yt))
        sh.wire((x0 + 100 + 8 * i, yt), (x0 + 100 + 8 * i, 170))
        sh.circle((x0 + 60 + 8 * i, yt), 0.7, "WIRES")
    phase_labels(sh, x0 + 28, 146, ("W2", "U2", "V2"))
    pdev(sh, "V3KM", x0 + 100, 170, k3, "child", pins="1-2 3-4 5-6")
    sh.wire((x0 + 100, 154), (x0 + 116, 154))            # star point
    sh.text("STAR POINT", (x0 + 100, 150), 1.8, "NOTES", A.ML)
    pdev(sh, "VMOT6", x0, 140, m, "parent")
    fd = FD[f"P{n}"]
    sh.text(f"{fd['cables'][0]}: U1 V1 W1, {fd['cables'][1]}: W2 U2 V2", (x0 - 6, 100), 1.8, "NOTES")
    sh.text(f"each 4C x {fd['size']} mm2 Cu/XLPE/SWA, {fd['length']:.0f} m", (x0 - 6, 96), 1.8, "NOTES")
    sh.text(f"Line/delta {calc.CONTACTOR_TYPE[fd['KM_line']]} ({fd['KM_line']} A),"
            f" star {calc.CONTACTOR_TYPE[fd['KM_star']]} ({fd['KM_star']} A)", (x0 - 6, 92), 1.8, "NOTES")
    sh.text(f"Overload in the winding branch: In/sqrt3 = {fd['OL_setting']} A", (x0 - 6, 88), 1.8, "NOTES")


star_delta_power(pw1, 40, 1)
star_delta_power(pw1, 220, 2)
pw1.text("Phase sequence of the delta: L1-U1/W2, L2-V1/U2, L3-W1/V2 (checked by tools/check_drawings.py).",
         (24, 70), 2.0, "NOTES")

# ---------------------------------------------------------------------------
#  Sheet 04: VFD, DOL feeders, DB feeder, control transformer
# ---------------------------------------------------------------------------
pw2 = P.sheet("POWER CIRCUIT P3 VFD, P4 / P5 DOL, DB1, T71", "power")
ys = bus(pw2)
x = 40                                                # P3 VFD
drop(pw2, x, ys, 236)
pdev(pw2, "V3CB", x, 236, "Q31", "parent")
vrun(pw2, x, 220, 206)
pdev(pw2, "VVFD", x, 206, "U31", "parent", terms=False)
vrun(pw2, x, 176, 150)
phase_labels(pw2, x, 156, ("U", "V", "W"))
pdev(pw2, "VMOT3", x, 150, "M31", "parent")
pw2.text(f"W31 {FD['P3']['cable']}", (x - 6, 104), 1.8, "NOTES")
pw2.text(f"{FD['P3']['length']:.0f} m, screen 360 deg at both ends", (x - 6, 100), 1.8, "NOTES")
for n, x in ((4, 120), (5, 190)):                     # DOL feeders
    drop(pw2, x, ys, 236)
    pdev(pw2, "V3MPCB", x, 236, f"Q{n}1", "parent")
    vrun(pw2, x, 220, 204)
    pdev(pw2, "V3KM", x, 204, f"KM{n}1", "child", pins="1-2 3-4 5-6")
    vrun(pw2, x, 188, 150)
    phase_labels(pw2, x, 156, ("U1", "V1", "W1"))
    pdev(pw2, "VMOT3", x, 150, f"M{n}1", "parent")
    pw2.text(f"W{n}1 {FD[f'P{n}']['cable']}", (x - 6, 104), 1.8, "NOTES")
    pw2.text(f"{FD[f'P{n}']['length']:.0f} m", (x - 6, 100), 1.8, "NOTES")
x = 262                                               # DB1
drop(pw2, x, ys, 236)
pdev(pw2, "V3CB", x, 236, "Q61", "parent")
vrun(pw2, x, 220, 190)
for i in range(3):
    pw2.line((x + 8 * i, 190), (x + 8 * i - 1.5, 193), "WIRES")
    pw2.line((x + 8 * i, 190), (x + 8 * i + 1.5, 193), "WIRES")
pw2.text(f"W61 {FD['DB1']['cable']} to DB1", (x - 6, 184), 1.8, "NOTES")
x = 330                                               # control transformer
pw2.wire((x, ys[0]), (x, 236)); pw2.circle((x, ys[0]), 0.7, "WIRES")
pw2.wire((x + 8, ys[1]), (x + 8, 236)); pw2.circle((x + 8, ys[1]), 0.7, "WIRES")
pdev(pw2, "V2CB", x, 236, "Q71", "parent", terms=False)
pw2.wire((x, 220), (x, 212)); pw2.wire((x + 8, 220), (x + 8, 212))
pdev(pw2, "VTX1", x, 212, "T71", "parent", terms=False)
pw2.wire((x, 190), (x, 180)); pw2.wire((x + 8, 190), (x + 8, 172))
pw2.insert("HFUSE", (x, 180), {"TAG1": "F72", "DESC1": "", "TERM01": "1", "TERM02": "2",
                               "MFG": P.devices["F72"].mfg, "CAT": P.devices["F72"].cat,
                               "RATING": P.devices["F72"].rating}, rot=-90)
P.place(pw2, pw2.msp.query("INSERT")[-1], "F72", "parent", f"{pw2.no:02d}/{col(x)}")
pw2.wire((x, 170), (x, 160))
pw2.wireno("L", (x - 1, 162), A.MR)
pw2.wire((x + 8, 172), (x + 8, 160))
pw2.wireno("N", (x + 9, 162), A.ML)
pw2.text("230 V CONTROL", (x - 8, 154), 1.8, "NOTES")
pw2.text("L, N to sheets 05-07, 09", (x - 8, 150), 1.8, "NOTES")
pw2.text("N bonded to PE at T71", (x - 8, 146), 1.8, "NOTES")
pw2.line((x + 8, 166), (x + 16, 166), "WIRES")
pw2.insert("S_EARTH", (x + 16, 166), {}, rot=0)

# ---------------------------------------------------------------------------
#  Control sheets
# ---------------------------------------------------------------------------
def hoa(n, start_tag, stop_tag, sel_tag, seal_tag, auto_tag):
    return Par([[E("SEL", sel_tag, "HAND", "13-14"), E("PB_NC", stop_tag, "STOP"),
                 Par([[E("PB_NO", start_tag, "START")], [E("NO", seal_tag)]])],
                [E("SEL", sel_tag, "AUTO", "23-24"), E("NO", auto_tag)]])


def star_delta_control(sh, lad, n):
    k1, k2, k3, kt, f = f"KM{n}1", f"KM{n}2", f"KM{n}3", f"KT{n}1", f"F{n}1"
    lad.rung([E("NO", "K0"), E("NO", "K1L"), E("OL_NC", f),
              hoa(n, f"S{n}2", f"S{n}3", f"S{n}1", k1, f"K{n}1"),
              E("COIL", k1, "LINE CONTACTOR")], comment=f"P{n} START / RUN", gap=0)
    lad.rung([E("NO", k1),
              Par([[E("TCOIL", kt, "Y/D TIMER")],
                   [E("TNO", kt, "STAR", "17-18"), E("NC", k2), E("COIL", k3, "STAR CONTACTOR")],
                   [E("TNO", kt, "DELTA", "17-28"), E("NC", k3), E("COIL", k2, "DELTA CONTACTOR")]])],
             comment=f"P{n} STAR / DELTA", gap=1)
    lad.rung([E("NO", k2), E("LAMP", f"H{n}1", "RUNNING")], comment=f"P{n} RUNNING")
    lad.rung([E("OL_NO", f), E("LAMP", f"H{n}2", "TRIPPED")], comment=f"P{n} OVERLOAD")


c1 = P.sheet("CONTROL: E-STOP, SUMP LEVEL, P1 STAR-DELTA", "ladder")
lad = A.Ladder(c1)
c1.text("L, N: 230 V from T71 / F72 (sheet 04)", (40, 274), 2.0, "NOTES")
lad.rung([E("ESTOP", "S0", "E-STOP"),
          Par([[E("PB_NO", "S01", "RESET")], [E("NO", "K0")]]), E("COIL", "K0", "E-STOP RELAY")],
         comment="EMERGENCY STOP", gap=1)
lad.rung([E("TRM", "X1", "SUMP", "1"), E("LS", "LS1", "SUMP OK"), E("TRM", "X1", "", "2"),
          E("COIL", "K1L", "SUMP LEVEL RELAY")], comment="DRY-RUN PROTECTION (HARDWIRED)", gap=1)
star_delta_control(c1, lad, 1)
lad.number_wires()

c2 = P.sheet("CONTROL: P2 STAR-DELTA", "ladder")
lad = A.Ladder(c2)
star_delta_control(c2, lad, 2)
lad.number_wires()

c3 = P.sheet("CONTROL: P3 VFD, P4 / P5 DIRECT-ON-LINE", "ladder")
lad = A.Ladder(c3)
lad.rung([E("NO", "K0"), hoa(3, "S32", "S33", "S31", "K3R", "K31"), E("COIL", "K3R", "VFD RUN RELAY")],
         comment="P3 RUN COMMAND (VFD DI1, SHEET 09)", gap=1)
for n in (4, 5):
    lad.rung([E("NO", "K0"), E("NO", f"Q{n}1"),
              hoa(n, f"S{n}2", f"S{n}3", f"S{n}1", f"KM{n}1", f"K{n}1"), E("COIL", f"KM{n}1", "CONTACTOR")],
             comment=f"P{n} START / RUN", gap=0)
    lad.rung([E("NO", f"KM{n}1"), E("LAMP", f"H{n}1", "RUNNING")], comment=f"P{n} RUNNING", gap=1)
lad.number_wires()

di = P.sheet("PLC DIGITAL INPUTS (24 V DC)", "ladder")
lad = A.Ladder(di, rail_l="L+", rail_r="M", nlines=14, sp=15.0)
DI = [(E("NC", "K0"), "I0.0", "E-STOP ACTIVE"), (E("SEL", "S11", "AUTO", "33-34"), "I0.1", "P1 IN AUTO"),
      (E("NO", "KM12"), "I0.2", "P1 RUNNING"), (E("SEL", "S21", "AUTO", "33-34"), "I0.3", "P2 IN AUTO"),
      (E("NO", "KM22"), "I0.4", "P2 RUNNING"), (E("NO", "U31", "RO1 RUN"), "I0.5", "P3 RUNNING"),
      (E("NO", "U31", "RO2 FAULT"), "I0.6", "P3 VFD FAULT"), (E("NO", "KM41"), "I0.7", "P4 RUNNING"),
      (E("NO", "KM51"), "I1.0", "P5 RUNNING"), (E("NO", "K1L"), "I1.1", "SUMP LEVEL OK"),
      ([E("TRM", "X1", "", "3"), E("LS", "LS2", "HIGH"), E("TRM", "X1", "", "4")], "I1.2", "RESERVOIR HIGH"),
      ([E("TRM", "X1", "", "5"), E("LS", "LS3", "LOW"), E("TRM", "X1", "", "6")], "I1.3", "RESERVOIR LOW"),
      (E("NC", "Q41"), "I1.4", "P4 MPCB OFF/TRIPPED"), (E("NC", "Q51"), "I1.5", "P5 MPCB OFF/TRIPPED")]
for item, addr, desc in DI:
    items = item if isinstance(item, list) else [item]
    lad.rung(items + [E("DI", "A1", desc, addr)])
lad.number_wires()

do = P.sheet("PLC OUTPUTS, ANALOG SIGNALS, VFD CONTROL", "ladder")
lad = A.Ladder(do, nlines=6, sp=15.0)
for addr, tag, desc in (("Q0.0", "K11", "P1 AUTO RUN"), ("Q0.1", "K21", "P2 AUTO RUN"), ("Q0.2", "K31", "P3 AUTO RUN"),
                        ("Q0.3", "K41", "P4 AUTO RUN"), ("Q0.4", "K51", "P5 AUTO RUN")):
    lad.rung([E("DO", "A1", desc, addr), E("COIL", tag, desc)])
lad.rung([E("DO", "A1", "COMMON ALARM", "Q0.5"), E("LAMP", "H90", "COMMON ALARM")])
lad.number_wires()
# block diagram below the ladder: VFD control terminals and analog loops
yb0 = 170
do.text("VFD U31 CONTROL TERMINALS AND ANALOG LOOPS (24 V DC / 4-20 mA / 0-10 V, screened cables)", (40, yb0), 2.4, "NOTES")
do.rect(250, 86, 70, 72, "SYMS")
do.text("U31  VFD 22 kW", (285, 152), 2.6, "TAGS", A.MID)
for i, (lab, y) in enumerate((("+24V", 140), ("DI1 RUN", 130), ("AI1+ (4-20 mA)", 116), ("AI1-", 108),
                               ("RO1 RUN -> I0.5", 96), ("RO2 FAULT -> I0.6", 90))):
    do.text(lab, (252, y), 1.9, "TERMS", A.ML)
do.line((200, 140), (250, 140), "MISC"); do.line((200, 130), (250, 130), "MISC")
ref = do.insert("HNO", (200, 140), {"TAG1": "K3R", "DESC1": "VFD RUN", "TERM01": "", "TERM02": ""}, rot=-90)
pins = P.take_pins("K3R", "NO")
ref.get_attrib("TERM01").dxf.text, ref.get_attrib("TERM02").dxf.text = pins.split("-")
P.place(do, ref, "K3R", "child", f"{do.no:02d}/{col(200)}", pins)
do.rect(70, 80, 60, 64, "SYMS")
do.text("A1/A2 PLC", (100, 138), 2.6, "TAGS", A.MID)
do.text("A2 AQ0+ 4-20 mA", (130 - 2, 116), 1.9, "TERMS", A.MR)
do.text("A2 AQ0 M", (130 - 2, 108), 1.9, "TERMS", A.MR)
do.line((130, 116), (250, 116), "MISC"); do.line((130, 108), (250, 108), "MISC")
do.text("speed reference 0-100 % = 4-20 mA, cable W75 2 x 0.75 mm2 screened", (140, 119), 1.8, "NOTES")
do.text("PT1 0-10 bar = 0-10 V", (24, 110), 2.0, "NOTES")
PT_WIRES = {}
for i, (t, plc, wn) in enumerate((("7", "L+ 24 V", "951"), ("8", "AI0", "952"), ("9", "M", "953"))):
    y = 100 - 9 * i
    ref = do.insert("HTRM", (44, y), {"TAG1": "X1", "DESC1": "", "TERM01": t})
    P.place(do, ref, "X1", "term", f"{do.no:02d}/{col(44)}", t)
    do.wire((54, y), (70, y)); do.wireno(wn, (62, y + 0.6))
    do.text(plc, (72, y), 1.9, "TERMS", A.ML)
    do.line((30, y), (44, y), "MISC"); do.text(f"W74/{i + 1}", (29, y), 1.8, "NOTES", A.MR)
    PT_WIRES[t] = wn
do.text("W74 3 x 0.75 mm2 screened to PT1 (screen earthed at the panel end only)", (24, 70), 1.8, "NOTES")

P.fill_xrefs()

# ---------------------------------------------------------------------------
#  Terminal plan, BOM, cable schedule (data + sheets)
# ---------------------------------------------------------------------------
terms = []
for pl in P.placements:
    if pl.role == "term":
        wires = P.wire_names(pl) if pl.wires and pl.wires[0] else (PT_WIRES[pl.pins],) * 2
        terms.append((int(pl.pins), pl.loc, wires[0], wires[1], pl.ref.get_attrib("DESC1").dxf.text))
terms.sort()
FIELD = {1: ("W71", "1", "LS1 C"), 2: ("W71", "2", "LS1 NO"), 3: ("W72", "1", "LS2 C"), 4: ("W72", "2", "LS2 NO"),
         5: ("W73", "1", "LS3 C"), 6: ("W73", "2", "LS3 NO"), 7: ("W74", "1", "PT1 +"), 8: ("W74", "2", "PT1 OUT"),
         9: ("W74", "3", "PT1 0 V")}
term_rows = []
for t, loc, w_in, w_out, d in terms:
    cab, core, fld = FIELD[t]
    term_rows.append([f"X1:{t}", w_in if t % 2 or t > 6 else w_out, loc, cab, core, fld])

tp = P.sheet("TERMINAL PLAN X1", "table")
tp.text("TERMINAL STRIP X1 (Phoenix Contact UT 2.5, 9 ways + end plate, DIN rail TS35)", (30, 268), 3.0, "NOTES")
tp.table(30, 260, [("TERMINAL", 26), ("PANEL WIRE", 26), ("SCHEMATIC", 26), ("CABLE", 22), ("CORE", 16),
                   ("FIELD DEVICE", 40)], term_rows)
for i, row in enumerate(term_rows):                    # strip graphic
    x = 230
    y = 255 - i * 9
    tp.rect(x, y - 3.5, 18, 7, "SYMS")
    tp.text(row[0].split(":")[1], (x + 9, y), 2.2, "SYMS", A.MID)
    tp.line((x - 20, y), (x, y), "MISC"); tp.text(row[1], (x - 21, y), 1.9, "WIRENO", A.MR)
    tp.line((x + 18, y), (x + 38, y), "MISC"); tp.text(f"{row[3]}/{row[4]} {row[5]}", (x + 40, y), 1.9, "NOTES", A.ML)
tp.text("Panel side left, field side right. Terminal numbers and wire numbers are read back from the schematics "
        "by tools/check_drawings.py.", (30, 150), 2.0, "NOTES")

# panel layout (GA), scale 1:10
ga = P.sheet("PANEL GENERAL ARRANGEMENT (SCALE 1:10)", "layout")
S = 0.1
X0, Y0 = 30, 60
ga.rect(X0, Y0, 1600 * S, 2000 * S, "PANEL", lineweight=50)
ga.line((X0 + 800 * S, Y0), (X0 + 800 * S, Y0 + 2000 * S), "PANEL")
ga.text("FRONT VIEW", (X0, Y0 + 2000 * S + 6), 2.6, "NOTES")
for txt, xy in (("SECTION 1: INCOMER, P1, P2", (X0 + 400 * S, Y0 + 2000 * S - 8)),
                ("SECTION 2: P3-P5, DB1, PLC", (X0 + 1200 * S, Y0 + 2000 * S - 8))):
    ga.text(txt, xy, 2.0, "NOTES", A.MID)
door = [("Q0", 120, 1700), ("PM1", 400, 1700), ("S0", 650, 1700), ("S01", 720, 1700)]
for n, xx in ((1, 150), (2, 470)):
    door += [(f"H{n}1", xx, 1350), (f"H{n}2", xx + 70, 1350), (f"S{n}1", xx, 1250), (f"S{n}2", xx + 70, 1250),
             (f"S{n}3", xx + 140, 1250)]
for n, xx in ((3, 880), (4, 1110), (5, 1340)):
    door += [(f"S{n}1", xx, 1250), (f"S{n}2", xx + 70, 1250), (f"S{n}3", xx + 140, 1250)]
    if n != 3:
        door.append((f"H{n}1", xx, 1350))
door.append(("H90", 1450, 1700))
for tag, xx, yy in door:
    r = 25 if tag.startswith(("H", "S")) else 60
    if tag == "Q0":
        ga.rect(X0 + (xx - 70) * S, Y0 + (yy - 120) * S, 140 * S, 240 * S, "PANEL")
    elif tag == "PM1":
        ga.rect(X0 + (xx - 48) * S, Y0 + (yy - 48) * S, 96 * S, 96 * S, "PANEL")
    else:
        ga.circle((X0 + xx * S, Y0 + yy * S), r * S, "PANEL")
    ga.text(tag, (X0 + xx * S, Y0 + yy * S - (r + 30) * S), 1.6, "TAGS", A.MID)
ga.rect(X0 + 1250 * S, Y0 + 150 * S, 250 * S, 250 * S, "PANEL")
ga.text("FAN 300 m3/h + FILTER", (X0 + 1375 * S, Y0 + 120 * S), 1.6, "NOTES", A.MID)
ga.rect(X0 + 100 * S, Y0 + 150 * S, 250 * S, 250 * S, "PANEL")
ga.text("OUTLET FILTER", (X0 + 225 * S, Y0 + 120 * S), 1.6, "NOTES", A.MID)
DOV = {"dimtxt": 2.5, "dimasz": 2.0, "dimexo": 1.0, "dimexe": 1.5, "dimgap": 0.8}
dim = ga.msp.add_linear_dim(base=(X0, Y0 - 8), p1=(X0, Y0), p2=(X0 + 1600 * S, Y0), dimstyle="EZDXF",
                            text="1600", override=DOV, dxfattribs={"layer": "DIM"})
dim.render()
dim = ga.msp.add_linear_dim(base=(X0 - 8, Y0), p1=(X0, Y0), p2=(X0, Y0 + 2000 * S), angle=90, dimstyle="EZDXF",
                            text="2000", override=DOV, dxfattribs={"layer": "DIM"})
dim.render()

# mounting plates: footprints in real mm, packed in rows; checker verifies no overlaps
PX, PY = 220, 60
ga.text("MOUNTING PLATES (2 x 700 x 1800 mm)", (PX, PY + 1800 * S + 6), 2.6, "NOTES")
FOOT = {"Q0": (140, 255), "Q11": (76, 130), "Q21": (76, 130), "KM11": (55, 114), "KM12": (55, 114),
        "KM13": (45, 85), "F11": (55, 100), "KT11": (23, 100), "KM21": (55, 114), "KM22": (55, 114),
        "KM23": (45, 85), "F21": (55, 100), "KT21": (23, 100), "CT1": (110, 60), "K0": (45, 85), "K1L": (45, 85),
        "Q31": (76, 130), "U31": (250, 520), "Q41": (45, 97), "KM41": (45, 85), "Q51": (45, 97), "KM51": (45, 73),
        "Q61": (72, 85), "Q71": (36, 85), "T71": (120, 110), "F72": (18, 85), "A1": (110, 100), "A2": (40, 100),
        "K11": (7, 80), "K21": (7, 80), "K31": (7, 80), "K41": (7, 80), "K51": (7, 80), "K3R": (7, 80),
        "X1": (60, 60)}
plates = {1: [["Q0", "CT1"], ["Q11", "KM11", "KM12", "KM13", "F11", "KT11"],
              ["Q21", "KM21", "KM22", "KM23", "F21", "KT21"], ["K0", "K1L", "T71", "Q71", "F72"]],
          2: [["Q31", "U31"], ["Q41", "KM41", "Q51", "KM51", "Q61"],
              ["A1", "A2", "K11", "K21", "K31", "K41", "K51", "K3R", "X1"]]}
ga_fp = []
for pn, rows in plates.items():
    px = PX + (pn - 1) * 82
    ga.rect(px, PY, 700 * S, 1800 * S, "PANEL")
    y_top = 1800 - 60
    for row in rows:
        hmax = max(FOOT[t][1] for t in row)
        xx = 40
        for t in row:
            w, h = FOOT[t]
            x_mm, y_mm = xx, y_top - h
            ga.poly([(px + x_mm * S, PY + y_mm * S), (px + (x_mm + w) * S, PY + y_mm * S),
                     (px + (x_mm + w) * S, PY + (y_mm + h) * S), (px + x_mm * S, PY + (y_mm + h) * S)],
                    "PANEL", close=True)
            ga.text(t, (px + (x_mm + w / 2) * S, PY + (y_mm + h / 2) * S), 1.3, "TAGS", A.MID)
            ga_fp.append((t, pn, x_mm, y_mm, w, h))
            xx += w + 12
        if xx - 12 + 40 > 700:
            raise ValueError(f"plate {pn} row {row} too wide: {xx}")
        y_top -= hmax + 90                                # 60 mm duct + clearances
        ga.rect(px + 20 * S, PY + (y_top + 15) * S, 660 * S, 60 * S, "HATCH")
    if y_top < 0:
        raise ValueError(f"plate {pn} too full")
ga.text("Footprints to scale. 60 mm cable ducts between rows. Spacing >= 12 mm between devices.",
        (PX, PY - 8), 1.8, "NOTES")

# BOM
bom_rows, bom_csv = [], []
for i, (tag, d) in enumerate(sorted(((t, d) for t, d in P.devices.items() if d.bom), key=lambda x: x[0]), 1):
    bom_rows.append([str(i), tag, str(d.qty), d.desc[:34], d.mfg[:14], d.cat[:34], d.rating[:22]])
    bom_csv.append([i, tag, d.qty, d.desc, d.mfg, d.cat, d.rating])
extra = [("ENC", 1, "FLOOR STANDING ENCLOSURE 2000x1600x600 IP54", MS, "8MF 2-section", "2000x1600x600"),
         ("FAN1", 1, "FILTER FAN + OUTLET FILTER", "-", "300 m3/h 230 V", "300 m3/h"),
         ("BB1", 1, "BUSBAR SYSTEM 3P+N, Cu", "-", "400 A, Icw 25 kA 1 s", "400 A")]
for j, (tag, q, d, m, c, r) in enumerate(extra, len(bom_rows) + 1):
    bom_rows.append([str(j), tag, str(q), d[:34], m[:14], c[:34], r[:22]])
    bom_csv.append([j, tag, q, d, m, c, r])
cols = [("#", 8), ("TAG", 16), ("QTY", 10), ("DESCRIPTION", 82), ("MFG", 30), ("CATALOGUE", 82), ("RATING", 48)]
chunks = [bom_rows[i:i + 46] for i in range(0, len(bom_rows), 46)]
for k, chunk in enumerate(chunks, 1):
    bomsh = P.sheet(f"BILL OF MATERIALS ({k}/{len(chunks)})", "table")
    bomsh.table(14, 272, cols, chunk, row_h=4.6, h=1.75)

# cable schedule
cab_rows = [["W01", "TX1 LV", "Q0", calc.SYSTEM["incomer"]["cores"], f"{calc.SYSTEM['incomer']['length']:.0f}",
             f"{SC['tx_In_A']:.0f}", f"{R['incomer']['Iz']:.0f}", f"{R['incomer']['dv_pct']:.2f}"]]
for f in R["feeders"]:
    to = {"DB1": "DB1"}.get(f["tag"], f"M{f['tag'][1]}1")
    frm = {"P1": "F11/KM12", "P2": "F21/KM22", "P3": "U31", "P4": "KM41", "P5": "KM51", "DB1": "Q61"}[f["tag"]]
    for c in f["cables"]:
        cab_rows.append([c, frm, to, f["cable"].replace("2 x (", "").replace(")", "") if f["start"] == "SD" else f["cable"],
                         f"{f['length']:.0f}", f"{f.get('I_branch', f['Ib']):.1f}", f"{f['Iz']:.1f}",
                         f"{f['dv_run_pct']:.2f}"])
for c, to, typ, ln in (("W71", "LS1", "2 x 1.5 mm2 Cu/PVC/SWA", 40), ("W72", "LS2", "2 x 1.5 mm2 Cu/PVC/SWA", 120),
                       ("W73", "LS3", "2 x 1.5 mm2 Cu/PVC/SWA", 120), ("W74", "PT1", "3 x 0.75 mm2 screened", 60),
                       ("W75", "U31 AI1", "2 x 0.75 mm2 screened (internal)", 3)):
    cab_rows.append([c, "X1" if c != "W75" else "A2", to, typ, f"{ln}", "-", "-", "-"])
cs = P.sheet("CABLE SCHEDULE", "table")
cs.table(20, 262, [("CABLE", 16), ("FROM", 30), ("TO", 22), ("TYPE", 100), ("LENGTH m", 20), ("Ib A", 18),
                   ("Iz A", 18), ("dV %", 16)], cab_rows, row_h=6.0, h=2.0)
cs.text("Iz = IEC 60364-5-52 method E x 0.91 (40 C) x 0.72 (8 cables, perforated tray). dV includes the incomer "
        "drop. Star-delta cables carry In/sqrt3 each.", (20, 262 - 6 * (len(cab_rows) + 2)), 2.0, "NOTES")

# cover sheet content
cover.text(P.name, (30, 250), 6.0, "NOTES")
cover.text("ELECTRICAL DRAWING SET  -  AutoCAD Electrical style DXF (AC1032)", (30, 240), 3.2, "NOTES")
cover.text("Design example for a municipal drinking-water pumping station, 400 V 50 Hz TN-S", (30, 232), 2.6, "NOTES")
cover.table(30, 220, [("SHEET", 18), ("DRAWING", 30), ("TITLE", 120)],
            [[f"{s.no:02d}", f"{P.code}-{s.no:02d}", s.title] for s in P.sheets], row_h=6.0, h=2.2)
legend = ["REFERENCES", "05.07 = sheet 05, ladder line 07 (control sheets)", "03/2  = sheet 03, zone column 2",
          "Coil XREF lists its contacts (pins + location); a contact XREF shows its coil.",
          "Wire numbers: sheet x 100 + n (e.g. 501). Rails: L / N 230 V AC, L+ / M 24 V DC.",
          "Contact numbers per IEC 60947 (13-14 NO, 21-22 NC, 95-96 / 97-98 overload).",
          "", "ATTRIBUTES (AutoCAD Electrical names)",
          "TAG1, DESC1, DESC2, MFG, CAT, RATING, XREF, TERM01..TERM06",
          "", "Generated by tools/make_drawings.py, checked by tools/check_drawings.py"]
for i, t in enumerate(legend):
    cover.text(t, (230, 214 - i * 6), 2.4 if t.isupper() else 2.1, "NOTES")

# ---------------------------------------------------------------------------
#  Save
# ---------------------------------------------------------------------------
files = P.save(HERE / "drawings", HERE / "images")
(HERE / "data").mkdir(exist_ok=True)
with open(HERE / "data" / "bom.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["item", "tag", "qty", "description", "manufacturer", "catalogue", "rating"])
    w.writerows(bom_csv)
with open(HERE / "data" / "cable_schedule.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["cable", "from", "to", "type", "length_m", "Ib_A", "Iz_A", "dV_pct"])
    w.writerows(cab_rows)
with open(HERE / "data" / "terminal_plan.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["terminal", "panel_wire", "schematic", "cable", "core", "field_device"])
    w.writerows(term_rows)
with open(HERE / "data" / "panel_footprints.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["tag", "plate", "x_mm", "y_mm", "w_mm", "h_mm"])
    w.writerows(ga_fp)
print(f"wrote {len(files)} sheets to {HERE / 'drawings'}")
