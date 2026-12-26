#!/usr/bin/env python3
"""Generates the drawing set of the 11/0.433 kV, 500 kVA distribution substation.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    python3 projects/37-substation-11kv-earthing-acade/tools/make_drawings.py

drawings/SS-500-01.dxf ... (AutoCAD 2018 DXF), images/*.png, data/*.csv.
All values come from tools/calc.py; tools/check_drawings.py reads them back.
"""
import csv
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE.parent.parent / "tools" / "cad"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import acadlib as A          # noqa: E402
import calc                  # noqa: E402

R = calc.run()
S, SC, RL, EA, AP = R["site"], R["sc"], R["relay"], R["earthing"], R["apfc"]
P = A.Project("SS-500", "11/0.433 kV 500 kVA DISTRIBUTION SUBSTATION", "Pradip Subedi (sprasapradip)",
              "REV 0  2026-12  ISSUED FOR REVIEW", "IEC 61936-1 / IEEE 80 / IEC 60909")

RATING = {
    "TX1": f"{S['tx_kVA']:.0f} kVA, 11/0.433 kV, {S['vector']}, uk {S['uk'] * 100:.2f} %",
    "Q1": f"VCB 630 A, 20 kA 3 s",
    "F51": (f"I> {RL['Is']} A TMS {RL['tms']:.2f} IEC {RL['curve']}; I>> {RL['Ihs']} A; "
            f"Ie> {RL['Ie']:.0f} A TMS {RL['tms_e']:.2f}"),
    "Q0": f"ACB 800 A, Ir {R['acb']['Ir']} A, tr {R['acb']['tr']} s, Isd {R['acb']['Isd']} A, tsd {R['acb']['tsd']} s",
    "FA1": "9 kV, 10 kA (MOV, class DH)",
    "CT1": f"{RL['ct']}/1 A, 5P10",
    "CT2": "800/5 A, cl.1",
    "C1": f"{AP['Qc']} kvar, {len(AP['steps'])} steps, 7 % detuned",
}


def col(x):
    return min(8, max(1, int((x - 10) / ((A.W - 20) / 8)) + 1))


def sld_dev(sh, block, x, y, tag, desc, rating, desc2=""):
    ref = sh.insert(block, (x, y), {"TAG1": tag, "DESC1": desc, "RATING": rating, "DESC2": desc2})
    P.place(sh, ref, tag, "sld", f"{sh.no:02d}/{col(x)}")
    return ref


# site layout, metres from the earth-grid corner (shared by the earthing sheet and the GA)
EQUIP = {"TX1": (5.6, 5.6, 2.2, 1.6, "TRANSFORMER 500 kVA ON PLINTH"),
         "RMU": (3.2, 8.4, 1.6, 1.0, "11 kV VCB / RMU PANEL"),
         "LT": (8.8, 8.8, 2.6, 0.9, "LT PANEL (ACB + 4 MCCB)"),
         "C1": (12.0, 4.4, 1.2, 0.9, "APFC PANEL")}

cover = P.sheet("COVER SHEET AND DRAWING INDEX", "cover")

# ---------------------------------------------------------------------------
#  02 single-line diagram
# ---------------------------------------------------------------------------
sld = P.sheet("SINGLE-LINE DIAGRAM 11 kV / 433 V", "sld")
x = 70
sld.text("11 kV OVERHEAD FEEDER (NEA)", (x - 20, 278), 2.2, "NOTES")
sld.text(f"Sk = {S['Sk_MVA']:.0f} MVA, Ik\" = {SC['Ik_hv_kA']:.2f} kA, 3I0 = {S['i0x3_A']:.0f} A", (x - 20, 273), 1.8, "NOTES")
sld.line((x, 270), (x, 262), "POWER")
sld.line((x, 266), (x + 50, 266), "POWER")
sld_dev(sld, "S_SA", x + 50, 266, "FA1", "SURGE ARRESTERS", RATING["FA1"])
sld.insert("S_EARTH", (x + 50, 253), {})
sld_dev(sld, "S_DS", x, 262, "Q2", "EARTHING SWITCH / ISOLATOR", "630 A")
sld_dev(sld, "S_VCB", x, 246, "Q1", "HV CIRCUIT BREAKER", RATING["Q1"])
sld_dev(sld, "S_CT", x, 230, "CT1", "", "")
sld.line((x + 2.4, 222), (x + 30, 222), "POWER")
sld_dev(sld, "S_RELAY", x + 30, 222, "F51", "50/51 50N/51N SELF-POWERED, CT " + RATING["CT1"], RATING["F51"])
sld.line((x, 214), (x, 206), "POWER")
sld_dev(sld, "S_TX", x, 206, "TX1", "DISTRIBUTION TRANSFORMER", RATING["TX1"], "ONAN, outdoor, plinth")
sld.line((x, 180), (x, 172), "POWER")
sld.text("BUSDUCT 1000 A, 8 m", (x + 3, 176), 1.6, "NOTES")
sld_dev(sld, "S_CB", x, 172, "Q0", "LV MAIN ACB", RATING["Q0"])
sld_dev(sld, "S_CT", x, 156, "CT2", "", "")
sld.line((x + 2.4, 148), (x + 26, 148), "POWER")
sld_dev(sld, "S_METER", x + 26, 148, "PM1", "TARIFF / POWER METER, CT2 " + RATING["CT2"], "kWh kVArh kVA MD")
sld.line((x, 140), (x, 132), "POWER")
YB = 132
sld.line((40, YB), (380, YB), "BUS", lineweight=100)
sld.text(f"433 V BUSBAR 3P+N, Cu 1000 A, Ik\" = {SC['Ik_lv_kA']:.2f} kA, ip = {SC['ip_lv_kA']:.1f} kA", (120, YB + 3), 2.2, "NOTES")
for i, o in enumerate(R["outgoing"]):
    xx = 110 + 52 * i
    sld.line((xx, YB), (xx, YB - 6), "POWER")
    sld_dev(sld, "S_CB", xx, YB - 6, o["tag"], "MCCB", f"{o['In']} A, 36 kA")
    sld_dev(sld, "S_LOAD", xx, YB - 22, f"F{i + 1}", o["desc"], "ABC overhead")
xx = 330
sld.line((xx, YB), (xx, YB - 6), "POWER")
sld_dev(sld, "S_CB", xx, YB - 6, "Q20", "APFC INCOMER MCCB", "400 A, 36 kA")
sld_dev(sld, "S_CAP", xx, YB - 22, "C1", "APFC PANEL", RATING["C1"])
# earthing symbols: HV protective earth E1 (grid) and separate LV neutral E2
sld.text("E1 HV PROTECTIVE EARTH GRID", (180, 230), 2.0, "NOTES")
sld.text(f"{EA['Lx']:.0f} x {EA['Ly']:.0f} m, mesh {EA['D_x']:.1f} m, {EA['rods']} rods, Rg {EA['Rg']:.2f} ohm", (180, 225), 1.8, "NOTES")
sld.text("E2 LV NEUTRAL EARTH (SEPARATE, >= 20 m)", (180, 212), 2.0, "NOTES")
sld.text(f"GPR {EA['GPR']:.0f} V > 1200 V: no common earth (EN 50522)", (180, 207), 1.8, "NOTES")
sld.text("NOTES", (24, 70), 2.6, "NOTES")
for i, t in enumerate([
        "1. Transformer tank, HV switchgear frames, surge arresters, fence and gate: bonded to E1.",
        "2. LV neutral (star point) earthed only at E2, insulated from E1; LV system TN-C-S.",
        f"3. Relay F51 graded with Q0: margin {RL['margin']:.2f} s at the max LV fault (sheet 04).",
        "4. Fault levels from IEC 60909-0 (c = 1.10). Values in docs/design_calculations.md."]):
    sld.text(t, (24, 64 - i * 5), 2.0, "NOTES")

# ---------------------------------------------------------------------------
#  03 HV protection three-line
# ---------------------------------------------------------------------------
hv = P.sheet("HV PROTECTION AND TRIP CIRCUIT (THREE-LINE)", "power")
for i, ph in enumerate(("L1", "L2", "L3")):
    hv.wire((40 + 8 * i, 270), (40 + 8 * i, 250))
    hv.wireno(ph, (40 + 8 * i - 1, 266), A.MR)
ref = hv.insert("V3CB", (40, 250), {"TAG1": "Q1", "DESC1": "VCB 11 kV", "RATING": RATING["Q1"],
                                    "TERM01": "", "TERM02": "", "TERM03": "", "TERM04": "", "TERM05": "", "TERM06": ""})
P.place(hv, ref, "Q1", "sld", f"{hv.no:02d}/{col(40)}")
for i in range(3):
    hv.wire((40 + 8 * i, 234), (40 + 8 * i, 220))
ref = hv.insert("V3CT", (40, 220), {"TAG1": "CT1", "DESC1": "PROTECTION CTs", "RATING": RATING["CT1"]})
P.place(hv, ref, "CT1", "sld", f"{hv.no:02d}/{col(40)}")
for i in range(3):
    hv.wire((40 + 8 * i, 204), (40 + 8 * i, 186))
hv.text("TO TRANSFORMER TX1 HV BUSHINGS", (36, 182), 1.8, "NOTES")
# relay box with inputs IA IB IC IN and trip output
RX, RY = 160, 196
hv.rect(RX, RY, 70, 50, "SYMS")
hv.text("F51", (RX + 35, RY + 44), 3.0, "TAGS", A.MID)
hv.text("50/51 + 50N/51N, self-powered (CT supplied)", (RX + 35, RY + 39), 1.7, "DESC", A.MID)
for i, lab in enumerate(("IA", "IB", "IC")):
    hv.text(lab, (RX + 2, RY + 32 - 7 * i), 1.8, "TERMS", A.ML)
wn = 301
# CT secondaries drawn apart from the primaries (residual / Holmgreen connection):
# S1 of each CT -> IA, IB, IC; S2 of the three CTs commoned (star point), earthed at
# one point, and returned through the relay's residual element IN.
hv.text("CT1 SECONDARIES (5P10, 50/1 A)", (96, 252), 1.9, "NOTES")
for i, ph in enumerate(("L1", "L2", "L3")):
    y = RY + 32 - 7 * i
    cx = 112
    hv.circle((cx, y), 2.2, "SYMS")
    hv.text(f"CT1-{ph}", (cx, y + 3.2), 1.6, "TAGS", A.BC)
    hv.text("S1", (cx + 3.0, y + 0.6), 1.4, "TERMS", A.BL)
    hv.text("S2", (cx - 3.0, y + 0.6), 1.4, "TERMS", TL := A.TextEntityAlignment.BOTTOM_RIGHT)
    hv.wire((cx + 2.2, y), (RX, y))
    hv.wireno(str(wn), (140, y + 0.6)); wn += 1
    hv.wire((cx - 2.2, y), (100, y))
hv.wire((100, RY + 32), (100, RY + 4))                       # S2 star point bus
hv.wireno(str(wn), (100.0, RY + 33.0))
star = wn; wn += 1
hv.wire((100, RY + 11), (RX, RY + 11))                       # residual return through IN
hv.text("IN (residual)", (RX + 2, RY + 11), 1.8, "TERMS", A.ML)
hv.insert("S_EARTH", (100, RY + 4), {})
hv.text("star point earthed at one point only", (88, RY - 2), 1.7, "NOTES")
hv.text(f"CT1 rings on the primaries at left; wire {star} = S2 star point", (96, RY - 7), 1.7, "NOTES")
# trip circuit: relay trip output -> VCB low-energy trip coil Y1 (24 V, from the relay's capacitor)
hv.text("TRIP", (RX + 68, RY + 25), 1.8, "TERMS", A.MR)
hv.wire((RX + 70, RY + 25), (300, RY + 25))
hv.wireno(str(wn), (275, RY + 25.6)); wn += 1
ref = hv.insert("HCOIL", (300, RY + 25), {"TAG1": "Y1", "DESC1": "Q1 TRIP COIL 24 V (low energy)",
                                          "TERM01": "C1", "TERM02": "C2"})
P.place(hv, ref, "Y1", "sld", f"{hv.no:02d}/{col(300)}")
hv.wire((310, RY + 25), (330, RY + 25)); hv.wire((330, RY + 25), (330, RY + 13)); hv.wire((330, RY + 13), (RX + 70, RY + 13))
hv.wireno(str(wn), (275, RY + 13.6))
hv.text("TRIP RETURN", (RX + 68, RY + 13), 1.8, "TERMS", A.MR)
hv.text("SETTINGS", (160, 170), 2.4, "NOTES")
CURVE_NAME = {"SI": "standard inverse", "VI": "very inverse", "EI": "extremely inverse"}[RL["curve"]]
for i, t in enumerate((f"I>   {RL['Is']} A primary ({RL['Is'] / RL['ct']:.2f} x In CT), IEC {CURVE_NAME}, TMS {RL['tms']:.2f}",
                       f"I>>  {RL['Ihs']} A, instantaneous (above 1.4 x LV through-fault {SC['Ik_lv_ref_A']:.0f} A)",
                       f"Ie>  {RL['Ie']:.0f} A primary (0.2 x In CT), standard inverse, TMS {RL['tms_e']:.2f}",
                       "Low-energy trip: 24 V / 0.1 Ws pulse from the relay's own capacitor; no battery needed")):
    hv.text(t, (160, 164 - i * 5), 1.9, "NOTES")

# ---------------------------------------------------------------------------
#  04 time-current coordination (log-log)
# ---------------------------------------------------------------------------
tcc = P.sheet("PROTECTION COORDINATION (TIME-CURRENT, HV AMPS)", "tcc")
X0, Y0, DX, DY = 60.0, 70.0, 68.0, 38.0           # 1 decade = 68 mm (current), 38 mm (time)
I_MIN, T_MIN = 10.0, 0.01                          # axes: 10 A .. 100 kA, 0.01 .. 1000 s
tcc.doc.header.custom_vars.append("TCC", f"{X0},{Y0},{DX},{DY},{I_MIN},{T_MIN}")


def tx(i):
    return X0 + DX * math.log10(i / I_MIN)


def ty(t):
    return Y0 + DY * math.log10(t / T_MIN)


for k in range(5):                                  # grid
    for m in range(1, 10):
        i = I_MIN * 10 ** k * m
        if i <= I_MIN * 1e4:
            tcc.line((tx(i), Y0), (tx(i), ty(1000)), "LADDER" if m > 1 else "TABLE")
    tcc.text(f"{int(I_MIN * 10 ** k)} A", (tx(I_MIN * 10 ** k), Y0 - 4), 2.0, "NOTES", A.MID)
for k in range(6):
    for m in range(1, 10):
        t = T_MIN * 10 ** k * m
        if t <= 1000:
            tcc.line((X0, ty(t)), (tx(1e5), ty(t)), "LADDER" if m > 1 else "TABLE")
    tcc.text(f"{T_MIN * 10 ** k:g} s", (X0 - 2, ty(T_MIN * 10 ** k)), 2.0, "NOTES", A.MR)
tcc.text("CURRENT (A, referred to 11 kV)", (tx(1000), Y0 - 10), 2.4, "NOTES", A.MID)
tcc.text("TIME (s)", (X0 - 18, ty(10)), 2.4, "NOTES", A.MID, rot=90)

# HV relay curve (51 + 50)
pts, i = [], RL["Is"] * 1.05
while i < RL["Ihs"]:
    t = calc.t_iec(i, RL["Is"], RL["tms"], RL["curve"])
    if t <= 1000:
        pts.append((tx(i), ty(t)))
    i *= 1.05
t_hs = 0.04
pts += [(tx(RL["Ihs"]), ty(calc.t_iec(RL["Ihs"], RL["Is"], RL["tms"], RL["curve"]))), (tx(RL["Ihs"]), ty(t_hs)),
        (tx(1e5), ty(t_hs))]
tcc.poly(pts, "TAGS", lineweight=50)
tcc.doc.header.custom_vars.append("TCC_RELAY_VERTICES", str(len(pts)))
tcc.text(f"F51: I> {RL['Is']} A, IEC {RL['curve']}, TMS {RL['tms']:.2f}, I>> {RL['Ihs']} A", (tx(40), ty(400)), 2.2, "TAGS")
# LV ACB (LSI) referred to HV: long-time class (I2t), short-time tsd, no instantaneous
ratio = S["lv_V"] / (S["hv_kV"] * 1e3)
Ir, Isd, tsd = R["acb"]["Ir"] * ratio, R["acb"]["Isd"] * ratio, R["acb"]["tsd"]
acb_pts, i = [], Ir * 1.2
while i < Isd:
    t = R["acb"]["tr"] * (6 * Ir / i) ** 2            # long-time band tr at 6 x Ir
    if t <= 1000:
        acb_pts.append((tx(i), ty(t)))
    i *= 1.05
acb_pts += [(tx(Isd), ty(R["acb"]["tr"] * (6 * Ir / Isd) ** 2)), (tx(Isd), ty(tsd + 0.06)),
            (tx(SC["Ik_lv_ref_A"]), ty(tsd + 0.06))]
tcc.poly(acb_pts, "XREF", lineweight=50)
tcc.text(f"Q0 ACB (LV, referred): Ir {R['acb']['Ir']} A, tr {R['acb']['tr']} s, Isd {R['acb']['Isd']} A, tsd {tsd} s"
         " (+60 ms opening)", (tx(40), ty(250)), 2.2, "XREF")
tcc.text(f"Minimum grading margin over the whole range: {RL['margin_min']:.2f} s (first issue graded only at the max "
         "fault and lost discrimination for overloads)", (X0, Y0 - 16), 2.0, "NOTES")
# transformer: inrush point, 2 s thermal withstand point and I2t line, max LV fault
tcc.circle((tx(RL["inrush_A"]), ty(0.1)), 1.2, "WIRENO")
tcc.text(f"INRUSH 12 x In ({RL['inrush_A']:.0f} A, 0.1 s)", (tx(RL["inrush_A"]) + 2, ty(0.1)), 1.9, "WIRENO", A.ML)
iw = RL["I_withstand"]
dmg = [(tx(iw * f), ty(2.0 / f ** 2)) for f in (0.5, 0.7, 1.0, 1.5, 2.0) if 2.0 / f ** 2 <= 1000]
tcc.poly(dmg, "BUS")
tcc.circle((tx(iw), ty(2.0)), 1.2, "BUS")
tcc.text(f"TX1 WITHSTAND In/uk = {iw:.0f} A, 2 s (IEC 60076-5)", (tx(iw) + 2, ty(2.6)), 1.9, "BUS", A.ML)
tcc.line((tx(SC["Ik_lv_ref_A"]), Y0), (tx(SC["Ik_lv_ref_A"]), ty(1000)), "DIM")
tcc.text(f"MAX LV FAULT {SC['Ik_lv_kA']:.1f} kA = {SC['Ik_lv_ref_A']:.0f} A HV", (tx(SC["Ik_lv_ref_A"]) + 1, ty(600)), 1.9,
         "DIM", A.ML)
tcc.line((tx(SC["Ik_lv_ref_A"]), ty(RL["t_acb"])), (tx(SC["Ik_lv_ref_A"]), ty(RL["t_hv_at_lv"])), "DIM")
tcc.text(f"MARGIN {RL['margin']:.2f} s", (tx(SC["Ik_lv_ref_A"]) + 1.5, ty(math.sqrt(RL["t_acb"] * RL["t_hv_at_lv"]))), 2.0,
         "DIM", A.ML)

# ---------------------------------------------------------------------------
#  05 earthing layout (scale 1:150)
# ---------------------------------------------------------------------------
ea = P.sheet("EARTHING LAYOUT (SCALE 1:150)", "earthing")
SCL = 1000 / 150.0                                   # mm per metre
GX, GY = 40.0, 110.0
ea.doc.header.custom_vars.append("SCALE_MM_PER_M", f"{SCL}")
ea.doc.header.custom_vars.append("GRID_ORIGIN", f"{GX},{GY}")
Lx, Ly, D = EA["Lx"], EA["Ly"], EA["D_x"]
for k in range(EA["nx"]):                             # conductors along y
    xx = GX + k * D * SCL
    ea.line((xx, GY), (xx, GY + Ly * SCL), "EARTH", lineweight=35)
for k in range(EA["ny"]):                             # conductors along x
    yy = GY + k * D * SCL
    ea.line((GX, yy), (GX + Lx * SCL, yy), "EARTH", lineweight=35)
rod_blk = ea.doc.blocks.new("EROD")
rod_blk.add_circle((0, 0), 1.3)
rod_blk.add_line((-1.3, -1.3), (1.3, 1.3)); rod_blk.add_line((-1.3, 1.3), (1.3, -1.3))
perim = []                                             # rods spread evenly along the perimeter
Lp = 2 * (Lx + Ly)
for k in range(EA["rods"]):
    s_ = k * Lp / EA["rods"]
    if s_ < Lx:
        p = (s_, 0)
    elif s_ < Lx + Ly:
        p = (Lx, s_ - Lx)
    elif s_ < 2 * Lx + Ly:
        p = (Lx - (s_ - Lx - Ly), Ly)
    else:
        p = (0, Ly - (s_ - 2 * Lx - Ly))
    # snap to the nearest grid crossing on the perimeter
    p = (round(p[0] / D) * D, round(p[1] / D) * D)
    perim.append(p)
if len(set(perim)) != len(perim):
    raise ValueError("rods collide after snapping")
for k, (px, py) in enumerate(perim):
    ea.insert("EROD", (GX + px * SCL, GY + py * SCL), {}, layer="EARTH")
ea.text(f"{EA['rods']} RODS 16 mm x {S['rod_len_m']:.0f} m Cu-bonded (X)", (GX, GY - 8), 2.0, "NOTES")
fx0, fy0 = GX + 2 * SCL, GY + 2 * SCL                # fence 2 m inside the grid edge
FW, FH = Lx - 4, Ly - 4
ea.rect(fx0, fy0, FW * SCL, FH * SCL, "DIM", linetype="DASHED")
ea.text("FENCE", (fx0 + 1, fy0 + FH * SCL + 1.5), 1.8, "DIM")
risers = {t: (e[0] + e[2] / 2, e[1] + e[3] / 2) for t, e in EQUIP.items()}
risers.update({"GATE": (10.5, 2.0), "FA1": (5.0, 7.6)})
for tag, (ex, ey) in risers.items():
    cx, cy = GX + ex * SCL, GY + ey * SCL
    ea.circle((cx, cy), 0.9, "EARTH")
    ea.text(tag, (cx + 1.5, cy + 1.2), 1.6, "TAGS")
ea.text(f"GRID {Lx:.0f} x {Ly:.0f} m, MESH {D:.1f} m, {EA['nx']} + {EA['ny']} CONDUCTORS Cu {S['conductor_mm2']:.0f} mm2 "
        f"AT {S['grid_depth_m']} m", (GX, GY + Ly * SCL + 10), 2.2, "NOTES")
ea.text(f"Rg {EA['Rg']:.2f} ohm, GPR {EA['GPR']:.0f} V, Em {EA['Em']:.0f} V <= {EA['Etouch']:.0f} V, "
        f"Es {EA['Es']:.0f} V <= {EA['Estep']:.0f} V", (GX, GY + Ly * SCL + 5), 2.0, "NOTES")
ea.text(f"Surface: crushed rock {S['gravel_m'] * 1000:.0f} mm, {S['gravel_ohm_m']:.0f} ohm m, over the grid area",
        (GX, GY - 13), 1.9, "NOTES")
# separate LV neutral electrode E2, 20 m+ from the grid edge
e2x = GX + (Lx + 22) * SCL
ea.insert("EROD", (e2x, GY + Ly / 2 * SCL), {}, layer="EARTH")
ea.insert("EROD", (e2x + 3 * SCL, GY + Ly / 2 * SCL), {}, layer="EARTH")
ea.line((e2x, GY + Ly / 2 * SCL), (e2x + 3 * SCL, GY + Ly / 2 * SCL), "EARTH")
ea.text("E2 LV NEUTRAL (2 rods)", (e2x - 2, GY + Ly / 2 * SCL + 4), 2.0, "TAGS")
ea.doc.header.custom_vars.append("E2_X", f"{e2x}")
dim = ea.msp.add_linear_dim(base=(GX + Lx * SCL, GY + Ly / 2 * SCL - 10), p1=(GX + Lx * SCL, GY + Ly / 2 * SCL),
                            p2=(e2x, GY + Ly / 2 * SCL), dimstyle="EZDXF", text=f"{(e2x - GX - Lx * SCL) / SCL:.0f} m",
                            override={"dimtxt": 2.2, "dimasz": 2.0}, dxfattribs={"layer": "DIM"})
dim.render()
ea.text("Insulated LV neutral cable from TX1 star point to E2.", (e2x - 30, GY + Ly / 2 * SCL - 16), 1.8, "NOTES")
for txt, (xx, yy, rot) in ((f"{Lx:.0f} m", (GX + Lx * SCL / 2, GY - 3, 0)), (f"{Ly:.0f} m", (GX - 3, GY + Ly * SCL / 2, 90))):
    ea.text(txt, (xx, yy), 2.2, "DIM", A.MID, rot=rot)

# ---------------------------------------------------------------------------
#  06 general arrangement (scale 1:100)
# ---------------------------------------------------------------------------
ga = P.sheet("SUBSTATION GENERAL ARRANGEMENT (SCALE 1:100)", "layout")
G = 10.0                                              # mm per metre
OX, OY = 60.0, 80.0
ga.doc.header.custom_vars.append("SCALE_MM_PER_M", f"{G}")
ga.doc.header.custom_vars.append("GA_ORIGIN", f"{OX},{OY}")
ga.rect(OX, OY, Lx * G, Ly * G, "EARTH", linetype="DASHED")
ga.text("EARTH GRID E1 (EXTENT)", (OX + 1, OY + Ly * G + 2), 1.8, "EARTH")
ga.rect(OX + 2 * G, OY + 2 * G, FW * G, FH * G, "PANEL", lineweight=50)
ga.text(f"FENCE {FW:.0f} x {FH:.0f} m, 2.4 m HIGH CHAIN-LINK, BONDED TO E1", (OX + 2 * G, OY + 2 * G - 5), 2.0, "NOTES")
for tag, (ex, ey, w, h, desc) in EQUIP.items():
    ga.poly([(OX + ex * G, OY + ey * G), (OX + (ex + w) * G, OY + ey * G), (OX + (ex + w) * G, OY + (ey + h) * G),
             (OX + ex * G, OY + (ey + h) * G)], "SYMS", close=True)
    ga.text(tag, (OX + (ex + w / 2) * G, OY + (ey + h / 2) * G), 2.4, "TAGS", A.MID)
    ga.text(desc, (OX + ex * G, OY + ey * G - 3), 1.6, "DESC")
gx0 = OX + 9.0 * G
ga.line((gx0, OY + 2 * G), (gx0 + 3.0 * G, OY + 2 * G), "BUS", lineweight=70)
ga.text("GATE 3.0 m (DOUBLE LEAF)", (gx0, OY + 2 * G - 9), 1.8, "NOTES")
ga.poly([(OX + 4.0 * G, OY + 9.4 * G), (OX + 4.0 * G, OY + 6.4 * G), (OX + 5.6 * G, OY + 6.4 * G)], "DIM", linetype="DASHED")
ga.poly([(OX + 7.8 * G, OY + 7.2 * G), (OX + 9.6 * G, OY + 7.2 * G), (OX + 9.6 * G, OY + 8.8 * G)], "DIM", linetype="DASHED")
ga.text("CABLE TRENCHES (HV XLPE 3C 95 mm2, LV busduct)", (OX + 3 * G, OY + 12.5 * G), 1.8, "DIM")
ga.text("Working clearance >= 1.0 m around all equipment and to the fence; checked from the geometry.",
        (OX, OY - 14), 1.9, "NOTES")
ga.text("Crushed rock 100 mm over the whole fenced area and 2 m outside it (earthing touch/step limits).",
        (OX, OY - 19), 1.9, "NOTES")

# ---------------------------------------------------------------------------
#  07 APFC power schematic
# ---------------------------------------------------------------------------
apf = P.sheet("APFC PANEL C1 - POWER CIRCUIT (7 % DETUNED)", "power")
ys = []
for i, ph in enumerate(("L1", "L2", "L3")):
    y = 262 - 6 * i
    apf.wire((30, y), (390, y)); apf.wireno(ph, (29, y), A.MR); ys.append(y)
apf.text("FROM Q20 400 A (433 V BUSBAR)", (30, 270), 2.2, "NOTES")
for k, q in enumerate(AP["steps"]):
    x0 = 50 + 82 * k
    for i in range(3):
        apf.wire((x0 + 8 * i, ys[i]), (x0 + 8 * i, 236)); apf.circle((x0 + 8 * i, ys[i]), 0.7, "WIRES")
    tag_q, tag_k, tag_l, tag_c = f"Q2{k + 1}", f"KC{k + 1}", f"L{k + 1}", f"C{k + 1}"
    i_c = AP["step_I"][k]
    for blk, y, tag, desc, rat in (("V3CB", 236, tag_q, "STEP MCCB", f"{AP['step_mccb'][k]} A"),
                                   ("V3KM", 216, tag_k, "CAPACITOR CONTACTOR", f"AC-6b {q} kvar"),
                                   ("V3OL", 196, tag_l, "DETUNING REACTOR 7 %", f"{q} kvar, 189 Hz")):
        ref = apf.insert(blk, (x0, y), {"TAG1": tag, "DESC1": desc, "RATING": rat, "TERM01": "", "TERM02": "",
                                        "TERM03": "", "TERM04": "", "TERM05": "", "TERM06": ""})
        P.place(apf, ref, tag, "sld", f"{apf.no:02d}/{col(x0)}")
        for i in range(3):
            apf.wire((x0 + 8 * i, y - 16), (x0 + 8 * i, y - 20))
    # capacitor (delta) drawn as three plates
    for i in range(3):
        apf.wire((x0 + 8 * i, 176), (x0 + 8 * i, 168))
        apf.line((x0 + 8 * i - 2.5, 168), (x0 + 8 * i + 2.5, 168), "SYMS")
        apf.line((x0 + 8 * i - 2.5, 166), (x0 + 8 * i + 2.5, 166), "SYMS")
    apf.line((x0, 166), (x0, 160), "SYMS"); apf.line((x0 + 16, 166), (x0 + 16, 160), "SYMS")
    apf.line((x0, 160), (x0 + 16, 160), "SYMS"); apf.line((x0 + 8, 166), (x0 + 8, 160), "SYMS")
    ref = apf.insert("S_LOAD", (x0 + 30, 172), {"TAG1": tag_c, "DESC1": "CAPACITOR (DELTA)",
                                               "RATING": f"{q} kvar @ {S['cap_V']:.0f} V", "DESC2": f"Ic {i_c:.0f} A"})
    P.place(apf, ref, tag_c, "sld", f"{apf.no:02d}/{col(x0)}")
apf.text(f"TOTAL {AP['Qc']} kvar ({' + '.join(str(q) for q in AP['steps'])}), p = 7 %, tuned {AP['f_tune']:.0f} Hz, "
         f"capacitors rated {S['cap_V']:.0f} V >= U/(1-p) = {AP['Uc']:.0f} V", (30, 140), 2.2, "NOTES")
apf.text(f"Without reactors: resonance at h = {AP['h_res_plain']:.1f} with the {AP['Sk_lv_kVA'] / 1000:.1f} MVA network "
         "-> detuning required.", (30, 134), 2.0, "NOTES")
apf.text("Discharge resistors to < 50 V in 1 min (IEC 60831-1); controller re-switch lockout 60 s (see project 23).",
         (30, 128), 2.0, "NOTES")

# ---------------------------------------------------------------------------
#  08 equipment schedule and calculation summary
# ---------------------------------------------------------------------------
eq = P.sheet("EQUIPMENT SCHEDULE AND DESIGN SUMMARY", "table")
rows = [["TX1", "Distribution transformer", RATING["TX1"]], ["Q2", "Isolator / earthing switch", "630 A, 12 kV"],
        ["Q1", "Vacuum circuit breaker", RATING["Q1"]], ["CT1", "Protection CTs (3)", RATING["CT1"]],
        ["F51", "Overcurrent / earth-fault relay", RATING["F51"][:60]], ["FA1", "Surge arresters (3)", RATING["FA1"]],
        ["Q0", "LV main ACB", RATING["Q0"][:60]], ["CT2", "Metering CTs (3)", RATING["CT2"]],
        ["PM1", "Tariff / power meter", "kWh kVArh kVA MD, cl. 0.5S"]]
rows += [[o["tag"], o["desc"], f"MCCB {o['In']} A, 36 kA"] for o in R["outgoing"]]
rows += [["Q20", "APFC incomer MCCB", "400 A, 36 kA"], ["C1", "APFC panel", RATING["C1"]],
         ["E1", "Earth grid", f"{Lx:.0f} x {Ly:.0f} m, {D:.1f} m mesh, Cu {S['conductor_mm2']:.0f} mm2, {EA['rods']} rods"],
         ["E2", "LV neutral electrode", "2 rods 3 m, >= 20 m from E1"]]
eq.table(20, 268, [("TAG", 18), ("EQUIPMENT", 70), ("RATING / DATA", 150)], rows, row_h=5.6, h=2.0)
summ = [[n, v, "PASS" if ok else "FAIL"] for n, v, ok in R["checks"]]
eq.table(20, 268 - 5.6 * (len(rows) + 2), [("DESIGN CHECK", 150), ("VALUE", 120), ("", 18)],
         summ, row_h=4.4, h=1.6)

# cover
cover.text(P.name, (30, 250), 5.4, "NOTES")
cover.text("ELECTRICAL DRAWING SET  -  AutoCAD Electrical style DXF (AC1032)", (30, 240), 3.2, "NOTES")
cover.text("Design example: village distribution substation on an NEA 11 kV feeder", (30, 232), 2.6, "NOTES")
cover.table(30, 220, [("SHEET", 18), ("DRAWING", 30), ("TITLE", 130)],
            [[f"{s.no:02d}", f"{P.code}-{s.no:02d}", s.title] for s in P.sheets], row_h=6.0, h=2.2)
for i, t in enumerate(["BASIS OF DESIGN", f"11 kV fault level {S['Sk_MVA']:.0f} MVA, earth fault 3I0 {S['i0x3_A']:.0f} A, "
                       f"{S['fault_s']} s", f"Soil {S['soil_ohm_m']:.0f} ohm m (to be measured, IEEE 81 Wenner)",
                       "Body weight 70 kg (IEEE 80), crushed rock 100 mm", f"Load {S['load_kVA']:.0f} kVA at pf {S['load_pf']}",
                       "", "Generated by tools/make_drawings.py", "Checked by tools/check_drawings.py"]):
    cover.text(t, (230, 214 - i * 6), 2.3 if i == 0 else 2.0, "NOTES")

files = P.save(HERE / "drawings", HERE / "images")
(HERE / "data").mkdir(exist_ok=True)
with open(HERE / "data" / "equipment_schedule.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["tag", "equipment", "rating"])
    w.writerows(rows)
with open(HERE / "data" / "site_layout.csv", "w", newline="") as fh:
    w = csv.writer(fh)
    w.writerow(["tag", "x_m", "y_m", "w_m", "h_m"])
    for tag, (ex, ey, wd, ht, _) in EQUIP.items():
        w.writerow([tag, ex, ey, wd, ht])
print(f"wrote {len(files)} sheets to {HERE / 'drawings'}")
