#!/usr/bin/env python3
"""Checks the 500 kVA substation drawing set by reading the DXF files back.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    python3 projects/37-substation-11kv-earthing-acade/tools/check_drawings.py
    python3 projects/37-substation-11kv-earthing-acade/tools/check_drawings.py --selftest

What is read from the drawings (not from the generator):
  * earthing sheet: every EARTH conductor line and rod block, converted to
    metres with the scale stored in the file -> conductor positions, spacing,
    grid extent, total conductor length, rod count; then IEEE 80 Em, Es, Rg
    are recomputed from that geometry (functions validated against IEEE 80
    Annex B Example 1) and compared with the tolerable voltages
  * the separate LV electrode E2: distance from the grid edge >= 20 m
  * relay F51 and ACB Q0 settings parsed from their RATING attributes on the
    single-line diagram -> grading margin recomputed over the whole current
    range, transformer withstand and inrush checks
  * the time-current sheet: every vertex of the drawn relay curve converted
    back to (current, time) on the log axes and compared with the IEC
    equation for the parsed settings
  * general arrangement: equipment rectangles and the fence -> clearances,
    fence inside the earth grid
  * single-line ratings against calc.py, sheet numbering and index
"""
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE.parent.parent / "tools" / "cad"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import dxfcheck as D          # noqa: E402
import calc as C              # noqa: E402

CLEARANCE_M = 1.0


def iec(I, Is, tms, curve):
    k, a = {"SI": (0.14, 0.02), "VI": (13.5, 1.0), "EI": (80.0, 2.0)}[curve]
    m = I / Is
    return math.inf if m <= 1 else tms * k / (m ** a - 1)


def acb_time(I_lv, Ir, tr, Isd, tsd):
    if I_lv <= 1.05 * Ir:
        return math.inf
    return tr * (6 * Ir / I_lv) ** 2 if I_lv < Isd else tsd + 0.06


def cv(sheet, key):
    return {k: v for k, v in sheet.doc.header.custom_vars}.get(key)


def run(sheets, rep, res):
    n = len(sheets)
    rep.check("sheets", "sheet numbers 1..N", [s.no for s in sheets] == list(range(1, n + 1)), f"{n} sheets")
    for s in sheets:
        rep.check("sheets", f"{s.no:02d} title block", any(t == f"SHEET {s.no} OF {n}" for _, t, *_ in s.texts) and
                  any(t == f"SS-500-{s.no:02d}" for _, t, *_ in s.texts), s.title)
    cov = {t for _, t, *_ in sheets[0].texts}
    rep.check("sheets", "cover index lists every sheet", all(s.title in cov for s in sheets))

    sld = next(s for s in sheets if s.kind == "sld")
    tags = {i.tag: i for i in sld.inserts if i.tag}
    need = ["Q2", "Q1", "CT1", "F51", "TX1", "Q0", "CT2", "PM1", "FA1", "Q20", "C1", "Q11", "Q12", "Q13", "Q14"]
    missing = [t for t in need if t not in tags]
    rep.check("sld", "all main equipment on the single-line diagram", not missing, ", ".join(missing))

    # ------------------------------------------------------------- protection (from the DXF text)
    f51 = tags["F51"].attrs["RATING"]
    q0 = tags["Q0"].attrs["RATING"]
    m = re.search(r"I> (\d+) A TMS ([\d.]+) IEC (SI|VI|EI); I>> (\d+) A; Ie> (\d+) A TMS ([\d.]+)", f51)
    k = re.search(r"Ir (\d+) A, tr ([\d.]+) s, Isd (\d+) A, tsd ([\d.]+) s", q0)
    rep.check("protection", "relay and ACB settings readable from the drawing", bool(m and k), f"{f51} | {q0}")
    if m and k:
        Is, tms, curve, Ihs, Ie, tmse = int(m[1]), float(m[2]), m[3], int(m[4]), int(m[5]), float(m[6])
        Ir, tr, Isd, tsd = int(k[1]), float(k[2]), int(k[3]), float(k[4])
        site, sc = res["site"], res["sc"]
        ratio = site["lv_V"] / (site["hv_kV"] * 1e3)
        ik_ref = sc["Ik_lv_ref_A"]
        worst, at, i = math.inf, None, Is * 1.02
        while i <= ik_ref:
            ta = acb_time(i / ratio, Ir, tr, Isd, tsd)
            if ta < math.inf:
                mg = iec(i, Is, tms, curve) - ta
                if mg < worst:
                    worst, at = mg, i
            i *= 1.01
        rep.check("protection", "grading margin >= 0.3 s from pickup to the max LV fault", worst >= 0.3 - 1e-6,
                  f"minimum {worst:.3f} s at {at:.0f} A")
        in_hv = site["tx_kVA"] * 1e3 / (math.sqrt(3) * site["hv_kV"] * 1e3)
        iw = in_hv / site["uk"]
        tw = iec(iw, Is, tms, curve) if iw < Ihs else 0.05
        rep.check("protection", "relay clears In/uk before the 2 s transformer withstand", tw < 2.0, f"{tw:.2f} s at {iw:.0f} A")
        rep.check("protection", "no trip on 12 x In inrush within 0.1 s, high-set above it",
                  iec(12 * in_hv, Is, tms, curve) > 0.1 and Ihs > 12 * in_hv)
        rep.check("protection", "high-set >= 1.4 x LV through-fault", Ihs >= 1.4 * ik_ref, f"{Ihs} >= {1.4 * ik_ref:.0f} A")
        rep.check("protection", "earth fault cleared within the earthing design time",
                  iec(site["i0x3_A"], Ie, tmse, "SI") <= site["fault_s"])
        rep.check("protection", "ACB Ir >= transformer LV In", Ir >= res["sc"]["In_lv"])
        # the drawn curve must be the curve of these settings
        tcc = next(s for s in sheets if s.kind == "tcc")
        X0, Y0, DX, DY, IMIN, TMIN = (float(v) for v in cv(tcc, "TCC").split(","))
        poly = [e for e in tcc.doc.modelspace().query("LWPOLYLINE[layer=='TAGS']")]
        pts = [(p[0], p[1]) for p in poly[0].get_points()] if poly else []
        bad = 0
        for x, y in pts:
            I = IMIN * 10 ** ((x - X0) / DX)
            t = TMIN * 10 ** ((y - Y0) / DY)
            if I < Ihs * 0.999:
                want = iec(I, Is, tms, curve)
                if abs(math.log10(t) - math.log10(want)) > math.log10(1.02):
                    bad += 1
        rep.check("protection", "drawn relay curve = IEC equation of the drawn settings (within 2 %)",
                  pts and bad == 0, f"{len(pts)} vertices, {bad} off")

    # ------------------------------------------------------------- earthing (from geometry)
    ea = next(s for s in sheets if s.kind == "earthing")
    scl = float(cv(ea, "SCALE_MM_PER_M"))
    gx, gy = (float(v) for v in cv(ea, "GRID_ORIGIN").split(","))
    lines = [((e.dxf.start.x, e.dxf.start.y), (e.dxf.end.x, e.dxf.end.y))
             for e in ea.doc.modelspace().query("LINE[layer=='EARTH']")]
    grid = [l for l in lines if min(l[0][0], l[1][0]) >= gx - 0.01 and max(l[0][0], l[1][0]) <= gx + 30 * scl
            and min(l[0][1], l[1][1]) >= gy - 0.01 and max(l[0][0], l[1][0]) <= gx + 25 * scl]
    vert = sorted({round((l[0][0] - gx) / scl, 3) for l in grid if abs(l[0][0] - l[1][0]) < 1e-6})
    horz = sorted({round((l[0][1] - gy) / scl, 3) for l in grid if abs(l[0][1] - l[1][1]) < 1e-6})
    Lx, Ly = max(vert) - min(vert), max(horz) - min(horz)
    dxs = {round(b - a, 3) for a, b in zip(vert, vert[1:])}
    dys = {round(b - a, 3) for a, b in zip(horz, horz[1:])}
    LC = sum(math.dist(*l) for l in grid) / scl
    rods_in = [i for i in ea.inserts if i.name == "EROD" and gx - 0.1 <= i.x <= gx + Lx * scl + 0.1]
    rods_e2 = [i for i in ea.inserts if i.name == "EROD" and i.x > gx + Lx * scl + 0.1]
    rep.check("earthing", "uniform mesh in both directions", len(dxs) == 1 and len(dys) == 1 and dxs == dys,
              f"spacing {dxs} x {dys} m")
    D_ = next(iter(dxs))
    rep.check("earthing", "conductor length from the drawing = LC of the calculation",
              abs(LC - res["earthing"]["LC"]) < 0.5, f"{LC:.1f} m drawn, {res['earthing']['LC']:.1f} m calc")
    rods_on_perim = all(min(abs(i.x - gx), abs(i.x - gx - Lx * scl)) < 0.1 or
                        min(abs(i.y - gy), abs(i.y - gy - Ly * scl)) < 0.1 for i in rods_in)
    rep.check("earthing", "rods on the grid perimeter", rods_on_perim, f"{len(rods_in)} rods")
    site = res["site"]
    e = res["earthing"]
    g = C.ieee80_grid(site["soil_ohm_m"], Lx, Ly, D_, D_, site["grid_depth_m"], e["d"], len(rods_in),
                      site["rod_len_m"], e["IG"])
    cs, et, es = C.ieee80_tolerable(site["soil_ohm_m"], site["gravel_ohm_m"], site["gravel_m"], site["fault_s"])
    rep.check("earthing", "IEEE 80 Em from the drawn grid <= 0.9 x tolerable touch", g["Em"] <= 0.9 * et,
              f"Em {g['Em']:.0f} V, limit {et:.0f} V ({len(rods_in)} rods, {Lx:.0f} x {Ly:.0f} m, D {D_} m)")
    rep.check("earthing", "IEEE 80 Es from the drawn grid <= 0.9 x tolerable step", g["Es"] <= 0.9 * es,
              f"Es {g['Es']:.0f} V, limit {es:.0f} V")
    rep.check("earthing", "grid resistance <= 5 ohm", g["Rg"] <= 5, f"{g['Rg']:.2f} ohm")
    rep.check("earthing", "IEEE 80 functions reproduce Annex B Example 1 within 1 %",
              all(dev < 1.0 for *_x, dev in C.validate_annex_b1()))
    e2x = min((i.x for i in rods_e2), default=None)
    dist = (e2x - (gx + Lx * scl)) / scl if e2x else 0
    need_sep = g["GPR"] > 1200
    rep.check("earthing", "LV neutral electrode E2 >= 20 m from E1 (needed: GPR > 1200 V)",
              (not need_sep) or (rods_e2 and dist >= 20), f"GPR {g['GPR']:.0f} V, distance {dist:.1f} m")

    # ------------------------------------------------------------- general arrangement
    ga = next(s for s in sheets if s.kind == "layout")
    G = float(cv(ga, "SCALE_MM_PER_M"))
    ox, oy = (float(v) for v in cv(ga, "GA_ORIGIN").split(","))
    rects = []
    for pl in ga.doc.modelspace().query("LWPOLYLINE"):
        pts = [(p[0], p[1]) for p in pl.get_points()]
        if len(pts) < 4:
            continue
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        rects.append((pl.dxf.layer, (min(xs) - ox) / G, (min(ys) - oy) / G, (max(xs) - ox) / G, (max(ys) - oy) / G))
    grid_r = next(r for r in rects if r[0] == "EARTH")
    fence = next(r for r in rects if r[0] == "PANEL")
    equip = []
    for r in rects:
        if r[0] != "SYMS":
            continue
        cx, cy = (r[1] + r[3]) / 2 * G + ox, (r[2] + r[4]) / 2 * G + oy
        tag = next((t for lay, t, x, y, h in ga.texts if lay == "TAGS" and abs(x - cx) < 1 and abs(y - cy) < 1), "?")
        equip.append((tag, r[1:]))
    margin = min(fence[1] - grid_r[1], fence[2] - grid_r[2], grid_r[3] - fence[3], grid_r[4] - fence[4])
    rep.check("layout", "fence inside the earth grid by >= 1 m", margin >= 1.0, f"{margin:.1f} m")
    rep.check("layout", "earth grid extent in the GA = earthing sheet", abs(grid_r[3] - grid_r[1] - Lx) < 0.01 and
              abs(grid_r[4] - grid_r[2] - Ly) < 0.01, f"{grid_r[3] - grid_r[1]:.1f} x {grid_r[4] - grid_r[2]:.1f} m")

    def gap(a, b):
        dx = max(0.0, max(a[0], b[0]) - min(a[2], b[2]))
        dy = max(0.0, max(a[1], b[1]) - min(a[3], b[3]))
        return math.hypot(dx, dy)

    worst = []
    for i_, (ta, ra) in enumerate(equip):
        to_fence = min(ra[0] - fence[1], ra[1] - fence[2], fence[3] - ra[2], fence[4] - ra[3])
        if to_fence < CLEARANCE_M:
            worst.append(f"{ta}-fence {to_fence:.2f} m")
        for tb, rb in equip[i_ + 1:]:
            if gap(ra, rb) < CLEARANCE_M:
                worst.append(f"{ta}-{tb} {gap(ra, rb):.2f} m")
    rep.check("layout", f"working clearance >= {CLEARANCE_M} m (equipment and fence)", not worst,
              ", ".join(worst) or f"{len(equip)} items")

    # ------------------------------------------------------------- ratings vs calculation
    bad = []
    if f"{res['site']['tx_kVA']:.0f} kVA" not in tags["TX1"].attrs["RATING"]:
        bad.append("TX1")
    if f"Ir {res['acb']['Ir']} A" not in q0:
        bad.append("Q0")
    caps = [i for s in sheets for i in s.inserts if i.name == "S_LOAD" and re.fullmatch(r"C\d", i.tag or "")]
    qsum = sum(int(re.match(r"(\d+) kvar", i.attrs["RATING"])[1]) for i in caps)
    if qsum != res["apfc"]["Qc"] or f"{qsum} kvar" not in tags["C1"].attrs["RATING"]:
        bad.append(f"APFC {qsum} kvar")
    mccbs = {i.tag: int(i.attrs["RATING"].split()[0]) for s in sheets for i in s.inserts
             if i.name == "V3CB" and re.fullmatch(r"Q2\d", i.tag or "")}
    for k_, (tag, In) in enumerate(sorted(mccbs.items())):
        if In < 1.43 * res["apfc"]["step_I"][k_]:
            bad.append(f"{tag} {In} A < 1.43 Ic")
    rep.check("ratings", "drawing ratings equal calc.py (TX1, Q0, APFC kvar, step MCCB >= 1.43 Ic)", not bad,
              ", ".join(bad) or "ok")
    fails = [c for c in res["checks"] if not c[2]]
    rep.check("ratings", "design calculation checks (calc.py)", not fails,
              f"{len(res['checks']) - len(fails)} of {len(res['checks'])}")


def selftest():
    res = C.run()
    cases = []

    def mutate(desc, fn, group):
        sheets = D.load_set(HERE / "drawings")
        fn(sheets)
        r = D.Report("selftest")
        try:
            run(sheets, r, res)
        except Exception as ex:
            cases.append((desc, False, f"crash: {ex}"))
            return
        cases.append((desc, any(g == group for g, *_ in r.failed), "; ".join(f"{g}: {n}" for g, n, *_ in r.failed[:2])))

    def fewer_rods(sheets):
        ea = next(s for s in sheets if s.kind == "earthing")
        msp = ea.doc.modelspace()
        rods = [e for e in msp.query("INSERT") if e.dxf.name == "EROD"][:10]
        for e in rods:
            msp.delete_entity(e)
        ea.inserts = [i for i in ea.inserts if i.entity not in rods]

    def tms_low(sheets):
        sld = next(s for s in sheets if s.kind == "sld")
        i = next(i for i in sld.inserts if i.tag == "F51")
        i.attrs["RATING"] = re.sub(r"TMS [\d.]+ IEC", "TMS 0.30 IEC", i.attrs["RATING"], count=1)

    def tx_near_fence(sheets):
        ga = next(s for s in sheets if s.kind == "layout")
        msp = ga.doc.modelspace()
        for pl in msp.query("LWPOLYLINE[layer=='SYMS']"):
            pts = [(p[0], p[1]) for p in pl.get_points()]
            if abs(min(p[0] for p in pts) - (float(cv(ga, "GA_ORIGIN").split(",")[0]) + 3.2 * 10)) < 0.01:
                pl.set_points([(x - 10.0, y) for x, y in pts])           # RMU moved 1 m towards the fence

    def coarse_grid(sheets):
        ea = next(s for s in sheets if s.kind == "earthing")
        msp = ea.doc.modelspace()
        gx = float(cv(ea, "GRID_ORIGIN").split(",")[0])
        scl = float(cv(ea, "SCALE_MM_PER_M"))
        for e in list(msp.query("LINE[layer=='EARTH']")):
            x = (e.dxf.start.x - gx) / scl
            if abs(e.dxf.start.x - e.dxf.end.x) < 1e-6 and 0.1 < x < 17.9 and round(x) % 4 == 2:
                msp.delete_entity(e)                                    # drop every other inner conductor

    def bent_curve(sheets):
        tcc = next(s for s in sheets if s.kind == "tcc")
        pl = next(iter(tcc.doc.modelspace().query("LWPOLYLINE[layer=='TAGS']")))
        pts = [(p[0], p[1]) for p in pl.get_points()]
        pts[10] = (pts[10][0], pts[10][1] - 3.0)
        pl.set_points(pts)

    def e2_close(sheets):
        ea = next(s for s in sheets if s.kind == "earthing")
        scl = float(cv(ea, "SCALE_MM_PER_M"))
        for e in ea.doc.modelspace().query("INSERT"):
            if e.dxf.name == "EROD" and e.dxf.insert.x > float(cv(ea, "E2_X")) - 0.1:
                e.dxf.insert = (e.dxf.insert.x - 10 * scl, e.dxf.insert.y)
        for i in ea.inserts:
            if i.name == "EROD" and i.x > float(cv(ea, "E2_X")) - 0.1:
                i.x -= 10 * scl

    for desc, fn, grp in (("10 rods removed", fewer_rods, "earthing"), ("relay TMS lowered to 0.30", tms_low, "protection"),
                          ("RMU 1 m closer to the fence", tx_near_fence, "layout"),
                          ("mesh made coarser (conductors removed)", coarse_grid, "earthing"),
                          ("drawn relay curve bent", bent_curve, "protection"),
                          ("LV electrode only 12 m away", e2_close, "earthing")):
        mutate(desc, fn, grp)
    print("selftest: errors injected into the DXF data must be caught")
    for d, ok, det in cases:
        print(f"  {'caught' if ok else 'MISSED'}  {d}   [{det}]")
    return all(ok for _, ok, _ in cases)


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        raise SystemExit(0 if selftest() else 1)
    sheets = D.load_set(HERE / "drawings")
    rep = D.Report("500 kVA substation: drawing check report")
    run(sheets, rep, C.run())
    (HERE / "docs").mkdir(exist_ok=True)
    (HERE / "docs" / "check_report.md").write_text(rep.markdown())
    for g, name, ok, det in rep.rows:
        if not ok:
            print(f"FAIL [{g}] {name}: {det}")
    print(f"{len(rep.rows) - len(rep.failed)} of {len(rep.rows)} checks pass")
    raise SystemExit(1 if rep.failed else 0)
