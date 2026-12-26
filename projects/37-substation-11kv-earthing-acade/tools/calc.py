#!/usr/bin/env python3
"""Design calculations for the 11/0.433 kV, 500 kVA distribution substation (projects/37).

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    python3 projects/37-substation-11kv-earthing-acade/tools/calc.py

Covers
  * Short circuit (IEC 60909-0) at 11 kV and at the 433 V busbar
  * HV protection: IDMT relay (IEC 60255-151 standard inverse) on CT 50/1 A,
    graded with the LV main ACB; checks against transformer inrush and the
    IEC 60076-5 thermal withstand (2 s at In/uk)
  * Earthing grid to IEEE Std 80-2013: tolerable touch/step (70 kg), Sverak
    grid resistance, mesh and step voltages, conductor size (Eq. 37), with
    the grid designed by iteration (conductor spacing, rods)
  * Power factor correction: kvar, detuned 7 % reactors, capacitor voltage,
    resonance with and without reactors, step switchgear (IEC 60831 1.43 x Ic)
  * LV main ACB and outgoing MCCB breaking capacity

The IEEE 80 functions are validated against IEEE 80 Annex B, Example 1
(test: `python3 calc.py --validate`).
"""
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
SQ3 = math.sqrt(3)

SITE = dict(
    hv_kV=11.0, Sk_MVA=250.0, hv_xr=10.0, i0x3_A=3000.0, fault_s=0.5, split_factor=1.0,
    tx_kVA=500.0, lv_V=433.0, uk=0.0475, Pk_kW=5.5, vector="Dyn11",
    soil_ohm_m=100.0, gravel_ohm_m=3000.0, gravel_m=0.10, grid_depth_m=0.6,
    grid_Lx=16.0, grid_Ly=12.0, rod_len_m=3.0, conductor_mm2=70.0,
    load_kVA=400.0, load_pf=0.80, target_pf=0.95, detune=0.07, cap_V=525.0,
)


# ---------------------------------------------------------------------------
#  IEEE Std 80-2013
# ---------------------------------------------------------------------------
def ieee80_tolerable(rho, rho_s, hs, ts, body=70):
    cs = 1 - 0.09 * (1 - rho / rho_s) / (2 * hs + 0.09)
    k = 0.157 if body == 70 else 0.116
    et = (1000 + 1.5 * cs * rho_s) * k / math.sqrt(ts)
    es = (1000 + 6.0 * cs * rho_s) * k / math.sqrt(ts)
    return cs, et, es


def ieee80_grid(rho, Lx, Ly, D_x, D_y, h, d, n_rods, rod_len, IG, rods_on_perimeter=True):
    """Rectangular grid with conductors every D_x (along y) and D_y (along x)."""
    nx = int(round(Lx / D_x)) + 1          # conductors running along y
    ny = int(round(Ly / D_y)) + 1          # conductors running along x
    LC = nx * Ly + ny * Lx
    LR = n_rods * rod_len
    LT = LC + LR
    A = Lx * Ly
    Lp = 2 * (Lx + Ly)
    D = (D_x + D_y) / 2
    # Sverak (Eq. 52)
    Rg = rho * (1 / LT + 1 / math.sqrt(20 * A) * (1 + 1 / (1 + h * math.sqrt(20 / A))))
    # geometry factor n (Eq. 84-88)
    na = 2 * LC / Lp
    nb = math.sqrt(Lp / (4 * math.sqrt(A)))
    nc = (Lx * Ly / A) ** (0.7 * A / (Lx * Ly))
    n = na * nb * nc
    Kii = 1.0 if (n_rods and rods_on_perimeter) else 1 / (2 * n) ** (2 / n)
    Kh = math.sqrt(1 + h / 1.0)
    Km = (1 / (2 * math.pi)) * (math.log(D ** 2 / (16 * h * d) + (D + 2 * h) ** 2 / (8 * D * d) - h / (4 * d))
                                + Kii / Kh * math.log(8 / (math.pi * (2 * n - 1))))
    Ki = 0.644 + 0.148 * n
    if n_rods and rods_on_perimeter:
        LM = LC + (1.55 + 1.22 * (rod_len / math.sqrt(Lx ** 2 + Ly ** 2))) * LR
    else:
        LM = LC + LR
    Em = rho * Km * Ki * IG / LM
    Ks = (1 / math.pi) * (1 / (2 * h) + 1 / (D + h) + (1 / D) * (1 - 0.5 ** (n - 2)))
    LS = 0.75 * LC + 0.85 * LR
    Es = rho * Ks * Ki * IG / LS
    return dict(nx=nx, ny=ny, LC=LC, LR=LR, LT=LT, A=A, D=D, Rg=Rg, n=n, Kii=Kii, Kh=Kh, Km=Km, Ki=Ki,
                LM=LM, Em=Em, Ks=Ks, LS=LS, Es=Es, GPR=IG * Rg)


def ieee80_conductor_mm2(I_kA, tc, Tm=250.0, Ta=40.0):
    """Eq. 37, annealed soft-drawn copper; Tm 250 C for bolted joints."""
    alpha_r, K0, rho_r, TCAP = 0.00393, 234.0, 1.72, 3.42
    return I_kA / math.sqrt(TCAP * 1e-4 / (tc * alpha_r * rho_r) * math.log((K0 + Tm) / (K0 + Ta)))


def validate_annex_b1():
    """IEEE 80-2013 Annex B, Example 1: 70 x 70 m, D = 7 m, no rods, rho 400, IG 1908 A."""
    cs, et, es = ieee80_tolerable(400, 2500, 0.102, 0.5)
    g = ieee80_grid(400, 70, 70, 7, 7, 0.5, 0.01, 0, 0, 1908, rods_on_perimeter=False)
    ref = dict(Cs=0.74, Etouch=838.2, Rg=2.78, Km=0.89, Ki=2.272, Em=1002.4)
    got = dict(Cs=cs, Etouch=et, Rg=g["Rg"], Km=g["Km"], Ki=g["Ki"], Em=g["Em"])
    rows = [(k, ref[k], got[k], abs(got[k] - ref[k]) / ref[k] * 100) for k in ref]
    return rows


# ---------------------------------------------------------------------------
#  IEC 60255-151 standard inverse
# ---------------------------------------------------------------------------
CURVES = {"SI": (0.14, 0.02), "VI": (13.5, 1.0), "EI": (80.0, 2.0)}   # IEC 60255-151: k, alpha


def t_iec(I, Is, tms, curve="SI"):
    k, a = CURVES[curve]
    m = I / Is
    return math.inf if m <= 1.0 else tms * k / (m ** a - 1)


def t_si(I, Is, tms):
    return t_iec(I, Is, tms, "SI")


def t_acb(I_lv, Ir, tr, Isd, tsd):
    """LV ACB (LSI, no I): long-time I2t band (tr at 6 x Ir), short-time definite tsd. +60 ms opening."""
    if I_lv <= 1.05 * Ir:
        return math.inf
    if I_lv < Isd:
        return tr * (6 * Ir / I_lv) ** 2
    return tsd + 0.06


def run():
    s = SITE
    res = {"site": s, "checks": []}
    chk = lambda name, val, ok: res["checks"].append((name, val, bool(ok)))

    # ---------------- short circuit
    c = 1.10
    In_hv = s["tx_kVA"] * 1e3 / (SQ3 * s["hv_kV"] * 1e3)
    In_lv = s["tx_kVA"] * 1e3 / (SQ3 * s["lv_V"])
    Ik_hv = s["Sk_MVA"] * 1e6 / (SQ3 * s["hv_kV"] * 1e3)
    U = s["lv_V"]
    zq = c * U ** 2 / (s["Sk_MVA"] * 1e6)
    zq = complex(zq / math.sqrt(1 + s["hv_xr"] ** 2), zq * s["hv_xr"] / math.sqrt(1 + s["hv_xr"] ** 2))
    zn = U ** 2 / (s["tx_kVA"] * 1e3)
    rt = s["Pk_kW"] * 1e3 * U ** 2 / (s["tx_kVA"] * 1e3) ** 2
    xt = math.sqrt((s["uk"] * zn) ** 2 - rt ** 2)
    kt = 0.95 * c / (1 + 0.6 * xt / zn)
    zt = complex(rt, xt) * kt
    zbus = zq + zt + complex(0.25e-3, 0.6e-3)            # 8 m of busduct / links
    Ik_lv = c * U / (SQ3 * abs(zbus))
    rx = zbus.real / zbus.imag
    kappa = 1.02 + 0.98 * math.exp(-3 * rx)
    ip_lv = kappa * math.sqrt(2) * Ik_lv
    Ik_lv_ref = Ik_lv * s["lv_V"] / (s["hv_kV"] * 1e3)    # 3-phase LV fault seen on HV
    res["sc"] = dict(In_hv=In_hv, In_lv=In_lv, Ik_hv_kA=Ik_hv / 1e3, Ik_lv_kA=Ik_lv / 1e3, ip_lv_kA=ip_lv / 1e3,
                     Ik_lv_ref_A=Ik_lv_ref, rx=rx, kappa=kappa)
    chk("LV ACB Icu >= Ik\" at the LV busbar", f"50 kA >= {Ik_lv / 1e3:.2f} kA", 50e3 >= Ik_lv)
    chk("LV ACB Icm >= ip", f"105 kA >= {ip_lv / 1e3:.1f} kA", 105e3 >= ip_lv)
    chk("Outgoing MCCB Icu >= Ik\"", f"36 kA >= {Ik_lv / 1e3:.2f} kA", 36e3 >= Ik_lv)
    chk("HV VCB breaking >= Ik\" at 11 kV", f"20 kA >= {Ik_hv / 1e3:.2f} kA", 20e3 >= Ik_hv)

    # ---------------- LV main ACB settings (LSI)
    acb = dict(In=800, Ir=round(math.ceil(In_lv / 800 * 20) / 20 * 800), Isd_x=6, tsd=0.2, Ii="OFF", tr=10.0)
    acb["Isd"] = acb["Isd_x"] * acb["Ir"]
    res["acb"] = acb
    chk("ACB Ir >= transformer LV In", f"{acb['Ir']} >= {In_lv:.0f} A", acb["Ir"] >= In_lv)
    chk("ACB Ir <= ACB In", f"{acb['Ir']} <= 800 A", acb["Ir"] <= 800)

    # ---------------- HV relay (CT 50/1 A), graded with the ACB over the WHOLE current range.
    # The first version graded only at the maximum LV fault: the time-current plot showed the
    # relay below the ACB long-time curve for LV overloads (whole substation tripping on a
    # feeder overload). Now: search curve, pickup, TMS and the ACB long-time band so that the
    # margin is >= 0.3 s from the relay pickup up to the maximum LV fault.
    ct = 50
    ratio = s["lv_V"] / (s["hv_kV"] * 1e3)
    inrush = 12 * In_hv
    I_withstand = In_hv / s["uk"]                          # IEC 60076-5: 2 s

    def margin_min(curve, Is, tms, tr):
        worst, i = math.inf, Is * 1.02
        while i <= Ik_lv_ref * 1.0001:
            ta = t_acb(i / ratio, acb["Ir"], tr, acb["Isd"], acb["tsd"])
            if ta < math.inf:
                worst = min(worst, t_iec(i, Is, tms, curve) - ta)
            i *= 1.01
        return worst

    best = None
    for curve in ("SI", "VI", "EI"):
        for Is in (33, 35, 40, 45, 50):
            for tr in (2.5, 5.0, 10.0):
                for tms in [x / 100 for x in range(5, 101)]:            # TMS 0.05 .. 1.00
                    if margin_min(curve, Is, tms, tr) >= 0.35:         # design 0.35 s, check 0.30 s
                        t_w = t_iec(I_withstand, Is, tms, curve)
                        t_in = t_iec(inrush, Is, tms, curve)
                        if t_w < 2.0 and t_in > 0.1:
                            cand = (t_w, curve, Is, tms, tr)
                            best = min(best, cand) if best else cand
                        break                                  # smallest TMS for this combination
    if best is None:
        raise SystemExit("no relay setting coordinates with the ACB")
    _, curve, Is, tms, tr = best
    acb["tr"] = tr
    relay = dict(ct=ct, Is=Is, tms=tms, curve=curve)
    relay["Ihs"] = math.ceil(max(1.4 * Ik_lv_ref, 1.2 * inrush) / 50) * 50     # 40 % margin, 50 A steps
    relay["Ie"] = 0.2 * ct
    relay["tms_e"] = 0.10
    t_acb_max = t_acb(Ik_lv_ref / ratio, acb["Ir"], tr, acb["Isd"], acb["tsd"])
    t_hv_at_lv = t_iec(Ik_lv_ref, Is, tms, curve)
    margin = t_hv_at_lv - t_acb_max
    mmin = margin_min(curve, Is, tms, tr)
    t_at_withstand = t_iec(I_withstand, Is, tms, curve) if I_withstand < relay["Ihs"] else 0.05
    t_inrush = t_iec(inrush, Is, tms, curve)
    res["relay"] = dict(relay, inrush_A=inrush, t_hv_at_lv=t_hv_at_lv, t_acb=t_acb_max, margin=margin,
                        margin_min=mmin, I_withstand=I_withstand, t_at_withstand=t_at_withstand, t_inrush=t_inrush)
    chk("ACB long-time band", f"tr = {tr} s at 6 x Ir", True)
    chk("Grading margin >= 0.3 s over the whole range (pickup .. max LV fault)",
        f"minimum {mmin:.2f} s", mmin >= 0.3 - 1e-9)
    chk("Relay pickup above transformer HV In", f"I> {relay['Is']} A > {In_hv:.1f} A", relay["Is"] > In_hv)
    chk("Grading margin at the max LV fault >= 0.3 s",
        f"{t_hv_at_lv:.2f} - {t_acb_max:.2f} = {margin:.2f} s", margin >= 0.3 - 1e-9)
    chk("High-set above 1.4 x LV through-fault (referred to HV)",
        f"I>> {relay['Ihs']} >= {1.4 * Ik_lv_ref:.0f} A", relay["Ihs"] >= 1.4 * Ik_lv_ref)
    chk("High-set above magnetising inrush (12 x In)", f"{relay['Ihs']} >= {inrush:.0f} A", relay["Ihs"] >= inrush)
    chk("No trip on inrush within 0.1 s", f"t = {t_inrush:.2f} s at {inrush:.0f} A", t_inrush > 0.1)
    chk("Relay clears transformer through-fault before 2 s withstand (IEC 60076-5)",
        f"t = {t_at_withstand:.2f} s at {I_withstand:.0f} A", t_at_withstand < 2.0)
    chk("High-set below HV fault level at the transformer", f"{relay['Ihs']} < {Ik_hv:.0f} A", relay["Ihs"] < Ik_hv)
    t_ef = t_iec(s["i0x3_A"], relay["Ie"], relay["tms_e"], "SI")
    res["relay"]["t_ef"] = t_ef
    chk("Earth fault cleared within the earthing design time", f"{t_ef:.2f} s <= {s['fault_s']} s", t_ef <= s["fault_s"])

    # ---------------- earthing grid (IEEE 80)
    Ta = s["hv_xr"] / (2 * math.pi * 50)
    tf = s["fault_s"]
    Df = math.sqrt(1 + Ta / tf * (1 - math.exp(-2 * tf / Ta)))
    IG = s["split_factor"] * s["i0x3_A"] * Df
    cs, et, es = ieee80_tolerable(s["soil_ohm_m"], s["gravel_ohm_m"], s["gravel_m"], tf)
    d = 2 * math.sqrt(s["conductor_mm2"] / math.pi) / 1000          # equivalent diameter, m
    a_min = ieee80_conductor_mm2(s["i0x3_A"] / 1000, 1.0)
    # search: smallest copper for Em and Es at least 10 % below the limits. Grid sizes: the
    # fenced yard 14 x 10 m plus 1 m outside the fence (16 x 12), or 2 m outside (18 x 14).
    design, MARGIN = None, 0.90
    cands = []
    for Lx, Ly in ((16.0, 12.0), (18.0, 14.0)):
        for D in (4.0, 3.0, 2.0, 1.5):
            if abs(Lx / D - round(Lx / D)) > 1e-9 or abs(Ly / D - round(Ly / D)) > 1e-9:
                continue                             # conductors must land on the grid edges
            for rods in (4, 8, 12, 16):
                g = ieee80_grid(s["soil_ohm_m"], Lx, Ly, D, D, s["grid_depth_m"], d, rods, s["rod_len_m"], IG)
                if g["Em"] <= MARGIN * et and g["Es"] <= MARGIN * es:
                    cands.append(dict(g, Lx=Lx, Ly=Ly, D_x=D, D_y=D, rods=rods))
    if cands:
        design = min(cands, key=lambda c: c["LC"] + c["LR"])       # least copper
    s["grid_Lx"], s["grid_Ly"] = (design["Lx"], design["Ly"]) if design else (s["grid_Lx"], s["grid_Ly"])
    res["earthing"] = dict(Ta=Ta, Df=Df, IG=IG, Cs=cs, Etouch=et, Estep=es, d=d, A_min_mm2=a_min,
                           **(design or {}))
    chk("Earth conductor >= IEEE 80 Eq. 37 minimum (1 s, 250 C joints)",
        f"{s['conductor_mm2']:.0f} >= {a_min:.1f} mm2", s["conductor_mm2"] >= a_min)
    if design:
        chk("Mesh voltage Em <= 0.9 x tolerable touch (70 kg)", f"{design['Em']:.0f} <= 0.9 x {et:.0f} V",
            design["Em"] <= MARGIN * et)
        chk("Step voltage Es <= 0.9 x tolerable step (70 kg)", f"{design['Es']:.0f} <= 0.9 x {es:.0f} V",
            design["Es"] <= MARGIN * es)
        chk("Grid resistance <= 5 ohm (distribution substation practice)", f"{design['Rg']:.2f} ohm", design["Rg"] <= 5)
        sep = design["GPR"] > 1200
        res["earthing"]["lv_separate"] = sep
        chk("LV neutral earthing: GPR > 1200 V, so a separate LV electrode >= 20 m away (IEC 61936-1 / EN 50522)",
            f"GPR {design['GPR']:.0f} V -> {'separate E2' if sep else 'combined allowed'}", True)
    else:
        chk("A grid design meeting Em and Es was found", "none", False)

    # ---------------- power factor correction
    P = s["load_kVA"] * s["load_pf"]
    Qc_need = P * (math.tan(math.acos(s["load_pf"])) - math.tan(math.acos(s["target_pf"])))
    steps = [25, 25, 50, 50]
    Qc = sum(steps)
    Uc = s["lv_V"] / (1 - s["detune"])
    f_tune = 50 / math.sqrt(s["detune"])
    Sk_lv = SQ3 * s["lv_V"] * Ik_lv / 1e6 * 1e3                    # kVA
    h_res_plain = math.sqrt(Sk_lv / Qc)
    pf_after = math.cos(math.atan((P * math.tan(math.acos(s["load_pf"])) - Qc) / P))
    step_I = [q * 1e3 / (SQ3 * s["lv_V"]) for q in steps]
    step_mccb = [max(1.43 * i, 0) for i in step_I]
    mccb_sel = [next(r for r in (40, 50, 63, 80, 100, 125, 160) if r >= m) for m in step_mccb]
    res["apfc"] = dict(P_kW=P, Qc_need=Qc_need, steps=steps, Qc=Qc, Uc=Uc, f_tune=f_tune, Sk_lv_kVA=Sk_lv,
                       h_res_plain=h_res_plain, pf_after=pf_after, step_I=step_I, step_mccb=mccb_sel)
    chk("Capacitor bank >= kvar needed for pf 0.95", f"{Qc} >= {Qc_need:.0f} kvar", Qc >= Qc_need)
    chk("Power factor after correction >= target", f"{pf_after:.3f}", pf_after >= s["target_pf"])
    chk("Capacitor rated voltage >= U/(1-p) with 7 % reactor", f"{s['cap_V']:.0f} >= {Uc:.0f} V", s["cap_V"] >= Uc)
    chk("Detuned frequency below the 5th harmonic (250 Hz)", f"{f_tune:.0f} Hz", f_tune < 250)
    chk("Step MCCB >= 1.43 x capacitor current (IEC 60831)",
        ", ".join(f"{m} >= {1.43 * i:.0f}" for m, i in zip(mccb_sel, step_I)), all(m >= 1.43 * i for m, i in zip(mccb_sel, step_I)))
    res["outgoing"] = [dict(tag="Q11", In=250, desc="Feeder 1, village N"), dict(tag="Q12", In=160, desc="Feeder 2"),
                       dict(tag="Q13", In=160, desc="Feeder 3"), dict(tag="Q14", In=100, desc="Feeder 4, streetlights")]
    chk("Sum of outgoing MCCB below ACB Ir x 1.25 (diversity)",
        f"{sum(o['In'] for o in res['outgoing'])} <= {1.25 * acb['Ir']:.0f} A",
        sum(o["In"] for o in res["outgoing"]) <= 1.25 * acb["Ir"])
    return res


def report(res):
    s, sc, r, e, a = res["site"], res["sc"], res["relay"], res["earthing"], res["apfc"]
    out = ["# 11/0.433 kV 500 kVA substation: design calculations", "",
           "Generated by `tools/calc.py`. The drawings and the checker take their values from here.", "",
           "## Short circuit (IEC 60909-0)", "",
           f"- 11 kV: fault level {s['Sk_MVA']} MVA, Ik\" = {sc['Ik_hv_kA']:.2f} kA; transformer In = {sc['In_hv']:.2f} A",
           f"- 433 V busbar: Ik\" = **{sc['Ik_lv_kA']:.2f} kA**, ip = {sc['ip_lv_kA']:.1f} kA (kappa {sc['kappa']:.2f}); "
           f"transformer In = {sc['In_lv']:.0f} A",
           f"- LV three-phase fault seen on the HV side: {sc['Ik_lv_ref_A']:.0f} A", "",
           "## Protection (IEC 60255-151, CT 50/1 A)", "",
           f"- ACB 800 A: Ir = {res['acb']['Ir']} A, tr = {res['acb']['tr']} s at 6 Ir, Isd = {res['acb']['Isd']} A, "
           f"tsd = {res['acb']['tsd']} s, Ii off",
           f"- HV relay: I> = {r['Is']} A, IEC {r['curve']} curve, TMS = {r['tms']:.2f}; I>> = {r['Ihs']} A instantaneous; "
           f"Ie> = {r['Ie']:.0f} A, TMS {r['tms_e']:.2f}",
           f"- At the max LV fault ({sc['Ik_lv_ref_A']:.0f} A on HV): relay {r['t_hv_at_lv']:.2f} s, ACB "
           f"{r['t_acb']:.2f} s, margin {r['margin']:.2f} s; minimum margin over the whole range {r['margin_min']:.2f} s",
           f"- Transformer withstand In/uk = {r['I_withstand']:.0f} A for 2 s: relay trips in {r['t_at_withstand']:.2f} s",
           f"- Inrush 12 x In = {r['inrush_A']:.0f} A: relay time {r['t_inrush']:.2f} s (> 0.1 s), below I>>", "",
           "## Earthing grid (IEEE Std 80-2013)", "",
           f"- Soil {s['soil_ohm_m']} ohm m, gravel {s['gravel_ohm_m']} ohm m x {s['gravel_m']} m: Cs = {e['Cs']:.3f}",
           f"- 3I0 = {s['i0x3_A']:.0f} A, Sf = {s['split_factor']}, tf = {s['fault_s']} s, X/R = {s['hv_xr']}: "
           f"Df = {e['Df']:.3f}, IG = {e['IG']:.0f} A",
           f"- Tolerable (70 kg): touch {e['Etouch']:.0f} V, step {e['Estep']:.0f} V",
           f"- Grid {s['grid_Lx']} x {s['grid_Ly']} m at {s['grid_depth_m']} m, spacing {e.get('D_x')} m "
           f"({e.get('nx')} x {e.get('ny')} conductors, LC = {e.get('LC', 0):.0f} m), {e.get('rods')} rods x "
           f"{s['rod_len_m']} m at the perimeter",
           f"- Rg = {e.get('Rg', 0):.2f} ohm, GPR = {e.get('GPR', 0):.0f} V, n = {e.get('n', 0):.2f}, Km = {e.get('Km', 0):.3f}, "
           f"Ki = {e.get('Ki', 0):.3f}, Ks = {e.get('Ks', 0):.3f}",
           f"- **Em = {e.get('Em', 0):.0f} V** (<= {e['Etouch']:.0f}), **Es = {e.get('Es', 0):.0f} V** (<= {e['Estep']:.0f})",
           f"- Conductor: Eq. 37 minimum {e['A_min_mm2']:.1f} mm2 (1 s, 250 C bolted joints); {s['conductor_mm2']:.0f} mm2 used", "",
           "IEEE 80 Annex B Example 1 (validation of these functions):", "",
           "| Quantity | IEEE 80 | This code | Difference |", "|---|---|---|---|"]
    for k, ref, got, dev in validate_annex_b1():
        out.append(f"| {k} | {ref} | {got:.3f} | {dev:.2f} % |")
    out += ["", "## Power factor correction", "",
            f"- Load {s['load_kVA']} kVA at pf {s['load_pf']}: P = {a['P_kW']:.0f} kW, need {a['Qc_need']:.0f} kvar for pf {s['target_pf']}",
            f"- Bank {a['Qc']} kvar in steps {a['steps']} with 7 % reactors: tuned to {a['f_tune']:.0f} Hz; capacitor voltage "
            f"U/(1-p) = {a['Uc']:.0f} V, rated {s['cap_V']:.0f} V",
            f"- Without reactors the bank would resonate with the network at h = sqrt(Sk/Qc) = {a['h_res_plain']:.1f} "
            f"(Sk = {a['Sk_lv_kVA'] / 1000:.1f} MVA): close to the 7th / 11th harmonics, so detuning is required",
            f"- pf after correction {a['pf_after']:.3f}", "",
            "## Checks", "", "| Check | Value | Result |", "|---|---|---|"]
    for n, v, ok in res["checks"]:
        out.append(f"| {n} | {v} | {'PASS' if ok else 'FAIL'} |")
    nf = sum(1 for c in res["checks"] if not c[2])
    out += ["", f"**{len(res['checks']) - nf} of {len(res['checks'])} checks pass.**", "",
            "To confirm on site: soil resistivity (Wenner test, IEEE 81), the actual 11 kV earth-fault current and "
            "clearing time from NEA, and the split factor (1.0 assumed: no overhead earth wire)."]
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    if "--validate" in sys.argv:
        ok = True
        for k, ref, got, dev in validate_annex_b1():
            print(f"{k:7s} IEEE {ref:9.3f}  code {got:9.3f}  {dev:5.2f} %")
            ok &= dev < 1.0
        raise SystemExit(0 if ok else 1)
    r = run()
    (HERE / "docs").mkdir(exist_ok=True)
    (HERE / "data").mkdir(exist_ok=True)
    (HERE / "docs" / "design_calculations.md").write_text(report(r))
    (HERE / "data" / "calc.json").write_text(json.dumps(r, indent=1, default=str))
    for n, v, ok in r["checks"]:
        print(("PASS " if ok else "FAIL ") + n + ": " + v)
    nf = [c for c in r["checks"] if not c[2]]
    print(f"\n{len(r['checks']) - len(nf)} of {len(r['checks'])} checks pass")
    raise SystemExit(1 if nf else 0)
