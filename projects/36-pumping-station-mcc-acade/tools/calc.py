#!/usr/bin/env python3
"""Design calculations for the pumping-station MCC (projects/36).

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    python3 projects/36-pumping-station-mcc-acade/tools/calc.py

Writes docs/design_calculations.md and data/calc.json. Every number on the
drawings (breaker sizes, settings, contactor ratings, cable sizes) comes from
here, and tools/check_drawings.py recomputes the pass/fail conditions.

Standards and data used
  * IEC 60364-5-52:2009 Table B.52.5 (method E, multicore XLPE, Cu, 3 loaded
    conductors), B.52.14 (ambient temperature), B.52.20 (grouping, single
    layer on a perforated tray)
  * IEC 60228 class 2 copper, max. DC resistance at 20 C
  * IEC 60909-0 short-circuit currents (c_max = 1.10, c_min = 0.95, K_T)
  * IEC 60364-4-41 automatic disconnection in TN systems: Zs x Ia <= U0
  * IEC 60364-5-54 k = 143 for copper/XLPE (adiabatic check S >= sqrt(I2t)/k)
  * IEC 60034-30-1 IE3 minimum efficiencies, 4 pole, 50 Hz
  * Star-delta: line contactor and delta contactor carry In/sqrt3, star
    contactor In/3; the overload relay sits in the winding branch at In/sqrt3
"""
import json
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
U, U0, F = 400.0, 230.0, 50.0
SQ3 = math.sqrt(3)

# --- IEC 60364-5-52 B.52.5, method E, Cu XLPE multicore, 3 loaded (A) ---
AMP_E = {1.5: 26, 2.5: 36, 4: 49, 6: 63, 10: 86, 16: 115, 25: 149, 35: 185, 50: 225, 70: 289,
         95: 352, 120: 410, 150: 473, 185: 542, 240: 641, 300: 741}
# --- IEC 60228 class 2 Cu, R20 (ohm/km) ---
R20 = {1.5: 12.1, 2.5: 7.41, 4: 4.61, 6: 3.08, 10: 1.83, 16: 1.15, 25: 0.727, 35: 0.524, 50: 0.387,
       70: 0.268, 95: 0.193, 120: 0.153, 150: 0.124, 185: 0.0991, 240: 0.0754, 300: 0.0601}
X_KM = 0.08                        # ohm/km, multicore cable, typical
K_T40 = 0.91                       # B.52.14, XLPE, 40 C air
GROUP_TRAY = {1: 1.00, 2: 0.88, 3: 0.82, 4: 0.77, 5: 0.75, 6: 0.73, 7: 0.73, 8: 0.72, 9: 0.72}
K_ADIA = 143.0
ALPHA = 0.00393
SIZES = sorted(AMP_E)
# AC-3 ratings at 400 V of one contactor range (Siemens 3RT2), smallest first
CONTACTORS = [(7, "3RT2015"), (9, "3RT2016"), (12, "3RT2017"), (16, "3RT2018"), (17, "3RT2025"),
              (25, "3RT2026"), (32, "3RT2027"), (38, "3RT2028"), (40, "3RT2035"), (50, "3RT2036"),
              (65, "3RT2037"), (80, "3RT2038")]
CONTACTOR_AC3 = [r for r, _ in CONTACTORS]
CONTACTOR_TYPE = dict(CONTACTORS)

SYSTEM = dict(
    source_Sk_MVA=250.0, source_kV=11.0,
    tx_kVA=250.0, tx_uk=0.04, tx_Pk_kW=3.25, tx_vector="Dyn11",
    incomer=dict(tag="W01", size=240, pe=120, length=25.0, cores="4C x 240 + 1C x 120 PE"),
    ambient_C=40, tray_cables=8,
)

# motors: IE3 4-pole minimum efficiency (IEC 60034-30-1) and typical pf
LOADS = [
    dict(tag="P1", desc="Raw water pump 1 (duty)", kW=37.0, eta=0.940, pf=0.86, start="SD", ist=7.0,
         length=35.0, cables=["W11", "W12"]),
    dict(tag="P2", desc="Raw water pump 2 (standby)", kW=37.0, eta=0.940, pf=0.86, start="SD", ist=7.0,
         length=38.0, cables=["W21", "W22"]),
    dict(tag="P3", desc="Booster pump (VFD)", kW=22.0, eta=0.930, pf=0.85, start="VFD", ist=1.0,
         length=50.0, cables=["W31"], vfd_eta=0.97, vfd_pf=0.95),
    dict(tag="P4", desc="Backwash blower", kW=7.5, eta=0.904, pf=0.82, start="DOL", ist=7.0,
         length=25.0, cables=["W41"]),
    dict(tag="P5", desc="Chlorine dosing pump", kW=2.2, eta=0.867, pf=0.79, start="DOL", ist=6.5,
         length=20.0, cables=["W51"]),
    dict(tag="DB1", desc="Lighting and small power DB", kVA=15.0, pf=0.90, start="FDR",
         length=30.0, cables=["W61"]),
]
LIMITS = dict(dv_run_pct=5.0, dv_start_motor_pct=15.0, dip_bus_pct=10.0)


def cplx_tx():
    """Transformer impedance referred to 400 V, with IEC 60909 K_T."""
    s = SYSTEM
    zn = U ** 2 / (s["tx_kVA"] * 1e3)
    zt = s["tx_uk"] * zn
    rt = s["tx_Pk_kW"] * 1e3 * U ** 2 / (s["tx_kVA"] * 1e3) ** 2
    xt = math.sqrt(zt ** 2 - rt ** 2)
    kt = 0.95 * 1.10 / (1 + 0.6 * xt / zn)
    return complex(rt, xt) * kt, complex(rt, xt)


def z_source():
    zq = 1.10 * U ** 2 / (SYSTEM["source_Sk_MVA"] * 1e6)
    return complex(0.1 * zq / math.sqrt(1.01), 0.995 * zq)        # X/R = 10


def z_cable(size, length_m, temp_c=20.0, parallel=1):
    r = R20[size] * (1 + ALPHA * (temp_c - 20)) * length_m / 1000
    return complex(r, X_KM * length_m / 1000) / parallel


def next_size(min_mm2):
    for s in SIZES:
        if s >= min_mm2 - 1e-9:
            return s
    raise ValueError(min_mm2)


def pick_contactor(i):
    for r in CONTACTOR_AC3:
        if r >= i:
            return r
    raise ValueError(i)


def run():
    res = {"system": SYSTEM, "limits": LIMITS, "feeders": [], "checks": []}
    zq = z_source()
    zt_k, zt = cplx_tx()
    inc = SYSTEM["incomer"]
    z_inc_sc = z_cable(inc["size"], inc["length"], 20)
    z_bus_max = zq + zt_k + z_inc_sc
    ik_bus = 1.10 * U / (SQ3 * abs(z_bus_max))
    rx = z_bus_max.real / z_bus_max.imag
    kappa = 1.02 + 0.98 * math.exp(-3 * rx)
    ip_bus = kappa * math.sqrt(2) * ik_bus
    tx_in = SYSTEM["tx_kVA"] * 1e3 / (SQ3 * U)
    res["short_circuit"] = dict(Zq=abs(zq), Zt=abs(zt_k), Zinc=abs(z_inc_sc), Ik_bus_kA=ik_bus / 1e3,
                                R_over_X=rx, kappa=kappa, ip_bus_kA=ip_bus / 1e3, tx_In_A=tx_in)

    ktg = K_T40 * GROUP_TRAY[SYSTEM["tray_cables"]]
    # incomer: carries the whole running load; breaker 400 A for the 361 A transformer
    iz_inc = AMP_E[inc["size"]] * K_T40           # alone on its own tray
    res["incomer"] = dict(In=400, Iz=iz_inc, Ib=tx_in, size=inc["size"], ok=tx_in <= 400 <= iz_inc)
    res["checks"].append(("Incomer W01: Ib <= In <= Iz", f"{tx_in:.0f} <= 400 <= {iz_inc:.0f} A",
                          tx_in <= 400 <= iz_inc))

    # running current of the whole MCC (duty pump only; standby P2 off) for the incomer drop
    run_currents = []
    for L in LOADS:
        if "kW" in L:
            fl = L["kW"] * 1e3 / (SQ3 * U * L["eta"] * L["pf"])
            if L["start"] == "VFD":
                fl = L["kW"] * 1e3 / (SQ3 * U * L["eta"] * L["vfd_eta"] * L["vfd_pf"])
        else:
            fl = L["kVA"] * 1e3 / (SQ3 * U)
        L["Ib"] = fl
        if L["tag"] != "P2":
            run_currents.append((fl, L.get("pf", 0.9) if L["start"] != "VFD" else L["vfd_pf"]))
    i_tot = sum(c for c, _ in run_currents)
    pf_avg = sum(c * p for c, p in run_currents) / i_tot
    z_inc_run = z_cable(inc["size"], inc["length"], 90)
    phi = math.acos(pf_avg)
    dv_inc = SQ3 * i_tot * (z_inc_run.real * pf_avg + z_inc_run.imag * math.sin(phi)) / U * 100
    res["incomer"].update(I_run=i_tot, pf=pf_avg, dv_pct=dv_inc)

    z_up_loop = zq + zt + z_cable(inc["size"], inc["length"], 20) * 1.5 + z_cable(inc["pe"], inc["length"], 20) * 1.5

    for L in LOADS:
        f = dict(tag=L["tag"], desc=L["desc"], start=L["start"], length=L["length"], cables=L["cables"])
        ib = L["Ib"]
        f["Ib"] = ib
        if L["start"] == "SD":
            i_br = ib / SQ3                                      # each cable / winding branch
            f["I_branch"] = i_br
            f["KM_line"] = pick_contactor(i_br)
            f["KM_delta"] = pick_contactor(i_br)
            f["KM_star"] = pick_contactor(ib / 3)
            f["OL_setting"] = round(i_br, 1)
            f["OL_range"] = "28-40 A" if 28 <= i_br <= 40 else "?"
            f["breaker"] = dict(type="MCCB, motor protection (magnetic only)", In=100,
                                Im=math.ceil(13 * ib / 50) * 50, i2t=7.6e5)   # 13 x FLC, rounded up
            i_design = f["OL_setting"]                           # what protects each cable
            parallel_paths = 2
        elif L["start"] == "VFD":
            f["breaker"] = dict(type="MCCB (VFD input, per drive manual)", In=63, Im=630, i2t=4.0e5)
            f["motor_FLC"] = L["kW"] * 1e3 / (SQ3 * U * L["eta"] * L["pf"])
            i_design = 63
            parallel_paths = 1
        elif L["start"] == "DOL":
            rng = [(1.4, 2.0), (1.8, 2.5), (2.2, 3.2), (2.8, 4.0), (3.5, 5.0), (4.5, 6.3), (5.5, 8.0),
                   (7.0, 10.0), (9.0, 12.5), (11.0, 16.0), (14.0, 20.0), (17.0, 22.0), (20.0, 25.0)]
            lo, hi = next(r for r in rng if r[0] <= ib <= r[1])
            f["breaker"] = dict(type="MPCB (thermal-magnetic)", range=f"{lo}-{hi} A", Ir=round(ib, 1),
                                Im=13 * hi, i2t=1.0e5)
            f["KM_line"] = pick_contactor(ib)
            i_design = f["breaker"]["Ir"]
            parallel_paths = 1
        else:
            f["breaker"] = dict(type="MCB C-curve 4P", In=25, Im=10 * 25, i2t=1.0e5)
            i_design = 25
            parallel_paths = 1
        f["I_design"] = i_design

        # cable size: ampacity, then voltage drop (running and starting), then adiabatic
        size = next_size(1.5)
        while True:
            iz = AMP_E[size] * ktg
            zr = z_cable(size, L["length"], 90, parallel=parallel_paths)
            pf = L.get("pf", 0.90)
            if L["start"] == "VFD":
                pf_run, i_run = 0.85, f["motor_FLC"]          # motor side cable
            else:
                pf_run, i_run = pf, ib
            sphi = math.sin(math.acos(pf_run))
            dv_run = SQ3 * i_run * (zr.real * pf_run + zr.imag * sphi) / U * 100 + dv_inc
            if L["start"] in ("SD", "DOL"):
                ist_line = L["ist"] * ib / (3 if L["start"] == "SD" else 1)
                z_path = z_cable(size, L["length"], 90) * (2 if L["start"] == "SD" else 1)
                cs, ss = 0.35, math.sqrt(1 - 0.35 ** 2)
                z_up = zq + zt + z_inc_run
                dv_bus = SQ3 * ist_line * (z_up.real * cs + z_up.imag * ss) / U * 100
                dv_start = dv_bus + SQ3 * ist_line * (z_path.real * cs + z_path.imag * ss) / U * 100
            else:
                dv_bus = dv_start = 0.0
            s_adia = math.sqrt(f["breaker"]["i2t"]) / K_ADIA
            ok = (iz >= i_design and dv_run <= LIMITS["dv_run_pct"] and dv_start <= LIMITS["dv_start_motor_pct"]
                  and size >= s_adia)
            if ok or size == SIZES[-1]:
                break
            size = SIZES[SIZES.index(size) + 1]
        f.update(size=size, Iz=iz, dv_run_pct=dv_run, dv_start_pct=dv_start, dip_bus_pct=dv_bus,
                 S_adiabatic=s_adia, k_temp_group=ktg)
        # TN disconnection at the far end: L-PE loop, conductors at 1.5 x R20
        zc = z_cable(size, L["length"], 20) * 1.5
        zs = z_up_loop + 2 * zc / (2 if L["start"] == "SD" else 1)
        ik1 = 0.95 * U0 / abs(zs)
        ia = 1.2 * f["breaker"]["Im"]
        f.update(Zs=abs(zs), Ik1_min=ik1, Ia=ia)
        # cable designation
        if L["start"] == "SD":
            f["cable"] = f"2 x (4C x {size}) Cu/XLPE/SWA"
        elif L["start"] == "VFD":
            f["cable"] = f"4C x {size} Cu/XLPE screened (VFD rated)"
        else:
            f["cable"] = f"4C x {size} Cu/XLPE/SWA"
        res["feeders"].append(f)
        t = L["tag"]
        res["checks"] += [
            (f"{t}: In or Ir <= Iz", f"{i_design:.1f} <= {iz:.1f} A", i_design <= iz),
            (f"{t}: voltage drop running <= {LIMITS['dv_run_pct']} %", f"{dv_run:.2f} %", dv_run <= LIMITS["dv_run_pct"]),
            (f"{t}: voltage at motor during start >= 85 %", f"drop {dv_start:.2f} %",
             dv_start <= LIMITS["dv_start_motor_pct"]),
            (f"{t}: busbar dip during start <= {LIMITS['dip_bus_pct']} %", f"{dv_bus:.2f} %",
             dv_bus <= LIMITS["dip_bus_pct"]),
            (f"{t}: adiabatic S >= sqrt(I2t)/k", f"{size} >= {s_adia:.1f} mm2", size >= s_adia),
            (f"{t}: TN disconnection Ik1min >= 1.2 Im", f"{ik1:.0f} >= {ia:.0f} A", ik1 >= ia),
            (f"{t}: breaker Icu >= Ik at busbar", f"Icu 25 kA >= {ik_bus / 1e3:.2f} kA", 25e3 >= ik_bus),
        ]
        if L["start"] == "SD":
            res["checks"] += [
                (f"{t}: line/delta contactor AC-3 >= In/sqrt3", f"{f['KM_line']} >= {ib / SQ3:.1f} A",
                 f["KM_line"] >= ib / SQ3),
                (f"{t}: star contactor AC-3 >= In/3", f"{f['KM_star']} >= {ib / 3:.1f} A", f["KM_star"] >= ib / 3),
                (f"{t}: overload range covers In/sqrt3", f"{f['OL_setting']} A in {f['OL_range']}",
                 f["OL_range"] != "?"),
                (f"{t}: MCCB Im above 12 x FLC (transition peak)", f"{f['breaker']['Im']} >= {12 * ib:.0f} A",
                 f["breaker"]["Im"] >= 12 * ib),
            ]
        if L["start"] == "DOL":
            res["checks"].append((f"{t}: contactor AC-3 >= FLC", f"{f['KM_line']} >= {ib:.1f} A", f["KM_line"] >= ib))

    # panel heat (IEC 60890 simplified airflow) for the ventilation fan
    p_loss = 0.025 * 22000 + 2 * 3 * 4.5 + 2 * 3 * 2.5 + 15 + 120 + 60   # VFD 2.5 %, contactors, OL, PLC, busbar
    dT = 10.0
    airflow = 3.1 * p_loss / dT
    fan = 300          # first pass used a 170 m3/h fan: this check failed (244 needed)
    res["panel"] = dict(P_loss_W=p_loss, dT_K=dT, airflow_m3h=airflow, fan_m3h=fan)
    res["checks"].append(("Panel fan airflow >= 3.1 P/dT", f"{fan} >= {airflow:.0f} m3/h", fan >= airflow))
    return res


def report(res):
    sc = res["short_circuit"]
    out = ["# Pumping station MCC: design calculations", "",
           "Generated by `tools/calc.py`. All values feed the drawings and the checker.", "",
           "## Supply and short circuit (IEC 60909-0)", "",
           f"- 11 kV source fault level {SYSTEM['source_Sk_MVA']} MVA: Zq = {sc['Zq'] * 1e3:.2f} mOhm (at 400 V)",
           f"- Transformer {SYSTEM['tx_kVA']:.0f} kVA {SYSTEM['tx_vector']}, uk {SYSTEM['tx_uk'] * 100:.1f} %, "
           f"Pk {SYSTEM['tx_Pk_kW']} kW: Zt (with K_T) = {sc['Zt'] * 1e3:.2f} mOhm, In = {sc['tx_In_A']:.0f} A",
           f"- Incomer cable {SYSTEM['incomer']['cores']}, {SYSTEM['incomer']['length']:.0f} m: "
           f"{sc['Zinc'] * 1e3:.2f} mOhm",
           f"- **Ik\" at the MCC busbar = {sc['Ik_bus_kA']:.2f} kA**, R/X = {sc['R_over_X']:.2f}, kappa = "
           f"{sc['kappa']:.2f}, ip = {sc['ip_bus_kA']:.1f} kA", "",
           "## Incomer", "",
           f"- MCCB 400 A, cable Iz = {res['incomer']['Iz']:.0f} A (method E, 40 C)",
           f"- Running load {res['incomer']['I_run']:.0f} A at pf {res['incomer']['pf']:.2f}: "
           f"voltage drop {res['incomer']['dv_pct']:.2f} %", "",
           "## Feeders", "",
           "| Feeder | Ib (A) | Protection | Starter | Cable | Iz (A) | dV run | dV start | Ik1min / 1.2 Im (A) |",
           "|---|---|---|---|---|---|---|---|---|"]
    for f in res["feeders"]:
        b = f["breaker"]
        prot = f"{b['type']}, " + (f"{b['In']} A" if "In" in b else f"{b['range']} set {b['Ir']} A") + f", Im {b['Im']} A"
        if f["start"] == "SD":
            st = f"KM1/KM2 {f['KM_line']} A, KM3 {f['KM_star']} A, OL {f['OL_setting']} A ({f['OL_range']})"
        elif f["start"] == "DOL":
            st = f"KM {f['KM_line']} A"
        elif f["start"] == "VFD":
            st = f"VFD 22 kW (motor FLC {f['motor_FLC']:.1f} A)"
        else:
            st = "-"
        out.append(f"| {f['tag']} {f['desc']} | {f['Ib']:.1f} | {prot} | {st} | {f['cable']} | {f['Iz']:.0f} | "
                   f"{f['dv_run_pct']:.2f} % | {f['dv_start_pct']:.2f} % | {f['Ik1_min']:.0f} / {f['Ia']:.0f} |")
    p = res["panel"]
    out += ["", f"Derating for every feeder cable: 40 C ambient (0.91) x 8 cables on one perforated tray (0.72) = "
            f"{res['feeders'][0]['k_temp_group']:.3f}.", "",
            "## Panel ventilation (IEC 60890, simplified)", "",
            f"Losses {p['P_loss_W']:.0f} W, allowed rise {p['dT_K']:.0f} K: airflow >= 3.1 P / dT = "
            f"{p['airflow_m3h']:.0f} m3/h. Fan + filter {p['fan_m3h']} m3/h (the first selection, 170 m3/h, failed this check).", "",
            "## Checks", "", "| Check | Value | Result |", "|---|---|---|"]
    for name, val, ok in res["checks"]:
        out.append(f"| {name} | {val} | {'PASS' if ok else 'FAIL'} |")
    n_fail = sum(1 for c in res["checks"] if not c[2])
    out += ["", f"**{len(res['checks']) - n_fail} of {len(res['checks'])} checks pass.**", "",
            "Assumptions to confirm with the selected manufacturer: let-through I2t of the breakers "
            "(7.6e5 A2s for the 100 A MCCB, 4.0e5 for 63 A, 1.0e5 for MPCB/MCB at the busbar fault level), "
            "type 2 coordination of breaker + contactor + overload (use the manufacturer's tables), "
            "and the VFD input protection required by the drive manual."]
    return "\n".join(out) + "\n"


if __name__ == "__main__":
    r = run()
    (HERE / "docs").mkdir(exist_ok=True)
    (HERE / "data").mkdir(exist_ok=True)
    (HERE / "docs" / "design_calculations.md").write_text(report(r))
    (HERE / "data" / "calc.json").write_text(json.dumps(r, indent=1, default=str))
    fails = [c for c in r["checks"] if not c[2]]
    for c in r["checks"]:
        print(("PASS " if c[2] else "FAIL ") + c[0] + ": " + c[1])
    print(f"\n{len(r['checks']) - len(fails)} of {len(r['checks'])} checks pass")
    raise SystemExit(1 if fails else 0)
