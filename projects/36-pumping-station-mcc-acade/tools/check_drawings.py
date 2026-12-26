#!/usr/bin/env python3
"""Checks the pumping-station MCC drawing set by reading the DXF files back.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

    python3 projects/36-pumping-station-mcc-acade/tools/check_drawings.py           # check
    python3 projects/36-pumping-station-mcc-acade/tools/check_drawings.py --selftest  # prove it catches errors

It does not import the generator. It knows symbol pins and manufacturer
contact data, rebuilds the netlist from the wire geometry, and checks:
  sheets      numbering, title blocks, drawing index on the cover
  netlist     wire numbers (one per net, unique per sheet, every multi-pin
              net numbered), no short between the rails, loads on the right rail
  xref        every contact points at its coil; every coil lists exactly its
              contacts (main contacts on the power sheets included)
  contacts    terminal numbers exist on the device (catalogue), none used
              twice, change-over commons on one net (star-delta timer 17)
  power       motor phase sequence in delta and star (L1-U1/W2, L2-V1/U2,
              L3-W1/V2; star point floating), DOL and VFD feeders
  interlock   star and delta contactors locked against each other
  plc         I/O addresses unique and on the right rail
  terminals   X1 terminals unique, terminal plan sheet and CSV match the
              schematic wire numbers
  bom         every device on the drawings is on the BOM and the reverse
  ratings     single-line ratings equal the schematic ratings; ratings and
              cable sizes equal the calculation (calc.py re-run)
  layout      panel footprints inside the plates, no overlaps, spacing
"""
import copy
import csv
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE.parent.parent / "tools" / "cad"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import dxfcheck as D          # noqa: E402

# ---------------------------------------------------------------------------
#  Manufacturer data the checker relies on (independent of the generator)
# ---------------------------------------------------------------------------
def catalogue(cat):
    """Available (NO, NC, changeover commons) for a catalogue string."""
    c = cat or ""
    if c.startswith("3RT20"):                          # contactor + 3RH2911-1HA22 (53 61 71 83)
        s00 = c.startswith("3RT201")
        no = {"13-14", "53-54", "83-84"}
        nc = {"61-62", "71-72"} | (set() if s00 else {"21-22"})
        if "3RH2911-1HA22" not in c:
            no, nc = {"13-14"}, (set() if s00 else {"21-22"})
        return no, nc, {}
    if c.startswith("3RH2122"):
        no, nc = {"13-14", "43-44"}, {"21-22", "31-32"}
        if "3RH2911-1FA40" in c:
            no |= {"53-54", "63-64", "73-74", "83-84"}
        return no, nc, {}
    if c.startswith("3RH2131"):
        return {"13-14", "23-24", "33-34"}, {"41-42"}, {}
    if c.startswith("3RU21"):
        return {"97-98"}, {"95-96"}, {}
    if c.startswith("3RV2") and "3RV2901-1E" in c:
        return {"13-14"}, {"21-22"}, {}
    if c.startswith("3RP2560"):
        return {"17-18", "17-28"}, set(), {"17": ["17-18", "17-28"]}
    if c.startswith("PLC-RSC-230UC/21"):
        if "/22" in c:
            return {"11-14", "21-24"}, {"11-12", "21-22"}, {"11": ["11-14", "11-12"], "21": ["21-24", "21-22"]}
        return {"11-14"}, {"11-12"}, {"11": ["11-14", "11-12"]}
    if c.startswith("3SU1 3-pos"):
        return {"13-14", "23-24", "33-34"}, set(), {}
    if c.startswith("3SU1") and "2NC" in c:
        return set(), {"11-12", "21-22"}, {}
    if c.startswith("3SU1") and "1NO" in c:
        return {"13-14"}, set(), {}
    if c.startswith("3SU1") and "1NC" in c:
        return set(), {"11-12"}, {}
    if c.startswith("float switch"):
        return {"C-NO"}, {"C-NC"}, {}
    if c.startswith("22 kW 400 V"):                     # VFD relay outputs
        return {"RO1A-RO1B", "RO2A-RO2B"}, set(), {}
    return None


PARENT_BLOCKS = D.LOAD_BLOCKS | {"V3CB", "V3MPCB", "V3OL", "VMOT3", "VMOT6", "VVFD", "VTX1", "V2CB", "HFUSE"}
SLD_SKIP = {"S_SD", "S_LOAD"}


def run(sheets, rep):
    by_no = {s.no: s for s in sheets}
    n = len(sheets)
    # ------------------------------------------------------------- sheets
    rep.check("sheets", "sheet numbers 1..N without gaps", [s.no for s in sheets] == list(range(1, n + 1)),
              f"{n} sheets")
    for s in sheets:
        ok = any(t == f"SHEET {s.no} OF {n}" for _, t, *_ in s.texts) and \
            any(t == f"PS-MCC-{s.no:02d}" for _, t, *_ in s.texts)
        rep.check("sheets", f"{s.no:02d} title block number", ok, s.title)
    cover_text = {t for _, t, *_ in sheets[0].texts}
    missing = [s.title for s in sheets if s.title not in cover_text]
    rep.check("sheets", "cover index lists every sheet title", not missing, ", ".join(missing) or f"{n} titles")

    # ------------------------------------------------------------- collect symbols
    parents, children = {}, []
    for s in sheets:
        if s.kind in ("ladder", "power"):
            for ins in s.inserts:
                if not ins.tag or ins.name.startswith("S_") or ins.name in ("HTRM", "HDO") or \
                        (ins.name == "HDI"):
                    continue
                if ins.attrs.get("CAT"):
                    if ins.tag in parents:
                        rep.check("xref", f"{ins.tag}: one parent symbol", False,
                                  f"{parents[ins.tag][1].loc} and {ins.loc}")
                    parents[ins.tag] = (s, ins)
                else:
                    children.append((s, ins))
    rep.check("xref", "every child has a parent symbol", all(c.tag in parents for _, c in children),
              ", ".join(sorted({c.tag for _, c in children if c.tag not in parents})) or f"{len(children)} children")
    # contact -> coil
    bad = [f"{c.tag}@{c.loc}: '{c.attrs.get('XREF')}' should be {parents[c.tag][1].loc}"
           for _, c in children if c.tag in parents and D.locs(c.attrs.get("XREF")) != [parents[c.tag][1].loc]]
    rep.check("xref", "contact XREF points at its parent", not bad, "; ".join(bad[:4]) or f"{len(children)} contacts")
    # coil -> contacts
    bad = []
    for tag, (s, p) in parents.items():
        kids = sorted(c.loc for _, c in children if c.tag == tag)
        if kids or p.attrs.get("XREF"):
            if D.locs(p.attrs.get("XREF")) != kids:
                bad.append(f"{tag}: '{p.attrs.get('XREF')}' vs {kids}")
    rep.check("xref", "parent XREF lists exactly its contacts", not bad, "; ".join(bad[:4]) or f"{len(parents)} parents")

    # ------------------------------------------------------------- contacts vs catalogue
    used = {}
    for s in sheets:
        for ins in s.inserts:
            if ins.name in D.NC_BLOCKS | D.NO_BLOCKS and ins.tag:
                pins = f"{ins.attrs.get('TERM01', '')}-{ins.attrs.get('TERM02', '')}"
                used.setdefault(ins.tag, []).append((pins, ins.name in D.NC_BLOCKS, s, ins))
    bad, dup, cocheck = [], [], []
    for tag, lst in used.items():
        cat = parents[tag][1].attrs.get("CAT") if tag in parents else ""
        data = catalogue(cat)
        if data is None:
            bad.append(f"{tag}: unknown catalogue '{cat}'")
            continue
        no, nc, commons = data
        seen = set()
        for pins, is_nc, s, ins in lst:
            if pins not in (nc if is_nc else no):
                bad.append(f"{tag} {pins} ({'NC' if is_nc else 'NO'}) not on {cat}")
            if pins in seen:
                dup.append(f"{tag} {pins}")
            seen.add(pins)
        for com, pairs in commons.items():
            uses = [(s, ins) for pins, _, s, ins in lst if pins in pairs]
            if len(uses) > 1:
                nets = set()
                for s, ins in uses:
                    uf = s._uf
                    pin_name = "1" if ins.attrs.get("TERM01") == com else "2"
                    nets.add((s.no, uf.find(s.pin_key(ins, pin_name))))
                cocheck.append((tag, com, len(nets) == 1))
    rep.check("contacts", "terminal numbers exist on the device (catalogue)", not bad, "; ".join(bad[:4]) or
              f"{sum(len(v) for v in used.values())} contacts")
    rep.check("contacts", "no contact used twice", not dup, ", ".join(dup) or "ok")
    for tag, com, ok in cocheck:
        rep.check("contacts", f"{tag}: change-over common {com} on one net", ok)

    # ------------------------------------------------------------- netlists, wire numbers, rails
    for s in sheets:
        if s.kind != "ladder":
            continue
        uf = s._uf
        labels = s.wire_labels(uf)
        unplaced = [t for t, net in labels if net is None]
        rep.check("netlist", f"{s.no:02d} every wire number sits on a wire", not unplaced, ", ".join(unplaced))
        per_net, per_label = {}, {}
        for t, net in labels:
            if net is not None:
                per_net.setdefault(net, set()).add(t)
                per_label.setdefault(t, set()).add(net)
        multi = [sorted(v) for v in per_net.values() if len(v) > 1]
        rep.check("netlist", f"{s.no:02d} one wire number per net", not multi, str(multi[:3]))
        split = [t for t, v in per_label.items() if len(v) > 1]
        rep.check("netlist", f"{s.no:02d} each wire number on one net only", not split, ", ".join(split))
        # every net joining two or more pins carries a number
        pin_nets = {}
        for k, ins in enumerate(s.inserts):
            for pn in ins.pins():
                pin_nets.setdefault(uf.find(("p", k, pn)), []).append(ins.tag)
        unnumbered = [v for net, v in pin_nets.items() if len(v) >= 2 and net not in per_net]
        rep.check("netlist", f"{s.no:02d} every connection numbered", not unnumbered, str(unnumbered[:3]))
        rails = {t: net for t, net in labels if t in ("L", "N", "L+", "M")}
        left, right = (("L+", "M") if "L+" in rails else ("L", "N"))
        rep.check("netlist", f"{s.no:02d} no short between {left} and {right}", rails.get(left) != rails.get(right))
        loads = [ins for ins in s.inserts if ins.name in D.LOAD_BLOCKS]
        off = [f"{i.tag}@{i.loc}" for i in loads if uf.find(s.pin_key(i, "2")) != rails.get(right)]
        rep.check("netlist", f"{s.no:02d} every load ends on {right}", not off, ", ".join(off))
        # a load must never sit across the rails with nothing in series that can open... is fine (lamps);
        # but an inline contact must not touch both rails
        across = [f"{i.tag}@{i.loc}" for i in s.inserts if i.name in D.NC_BLOCKS | D.NO_BLOCKS and
                  uf.find(s.pin_key(i, "1")) == rails.get(left) and uf.find(s.pin_key(i, "2")) == rails.get(right)]
        rep.check("netlist", f"{s.no:02d} no contact directly across the rails", not across, ", ".join(across))

    # ------------------------------------------------------------- interlocks (star / delta)
    for n_ in (1, 2):
        ok_all = True
        details = []
        for coil_tag, nc_tag in ((f"KM{n_}3", f"KM{n_}2"), (f"KM{n_}2", f"KM{n_}3")):
            s, coil = parents[coil_tag]
            uf = s._uf
            a1 = uf.find(s.pin_key(coil, "1"))
            ncs = [i for i in s.inserts if i.name == "HNC" and i.tag == nc_tag]
            ok = any(uf.find(s.pin_key(i, "2")) == a1 for i in ncs)
            ok_all &= ok
            details.append(f"{coil_tag} via NC {nc_tag}: {'yes' if ok else 'NO'}")
        rep.check("interlock", f"P{n_}: star and delta contactors interlocked", ok_all, "; ".join(details))

    # ------------------------------------------------------------- power: phase sequence
    def bus_nets(s, uf):
        out = {}
        for t, net in s.wire_labels(uf):
            if t in ("L1", "L2", "L3"):
                out[t] = net
        return out

    def phase_of(s, uf, ins, pin, bus):
        k = uf.find(s.pin_key(ins, pin))
        return [ph for ph, net in bus.items() if net == k]

    pw = [s for s in sheets if s.kind == "power"]
    sd_sheet = pw[0]
    for n_ in (1, 2):
        def ins_of(tag):
            return next(i for i in sd_sheet.inserts if i.tag == tag and i.name.startswith("V"))
        q, k1, k2, k3, f, m = (ins_of(t) for t in (f"Q{n_}1", f"KM{n_}1", f"KM{n_}2", f"KM{n_}3", f"F{n_}1", f"M{n_}1"))
        through = lambda i: [(i, a, b) for a, b in D.THROUGH[i.name]]
        uf = sd_sheet.netlist(closed=through(q) + through(f) + through(k1) + through(k2))
        bus = bus_nets(sd_sheet, uf)
        want = {"U1": "L1", "V1": "L2", "W1": "L3", "W2": "L1", "U2": "L2", "V2": "L3"}
        got = {p: phase_of(sd_sheet, uf, m, p, bus) for p in want}
        ok = all(got[p] == [want[p]] for p in want)
        rep.check("power", f"P{n_} delta: L1-U1/W2, L2-V1/U2, L3-W1/V2", ok,
                  ", ".join(f"{p}={'/'.join(v) or '-'}" for p, v in got.items()))
        uf = sd_sheet.netlist(closed=through(q) + through(f) + through(k1) + through(k3))
        bus = bus_nets(sd_sheet, uf)
        star = {uf.find(sd_sheet.pin_key(m, p)) for p in ("W2", "U2", "V2")}
        floating = all(not phase_of(sd_sheet, uf, m, p, bus) for p in ("W2", "U2", "V2"))
        okp = all(phase_of(sd_sheet, uf, m, p, bus) == [want[p]] for p in ("U1", "V1", "W1"))
        rep.check("power", f"P{n_} star: W2 U2 V2 joined and floating, U1 V1 W1 on L1 L2 L3",
                  len(star) == 1 and floating and okp)
        uf = sd_sheet.netlist(closed=through(q) + through(k2) + through(k3))
        bus = bus_nets(sd_sheet, uf)
        rep.check("power", f"P{n_}: delta + star closed together would short the supply (interlock needed)",
                  bus["L1"] == bus["L2"] == bus["L3"])
    s4 = pw[1]
    for n_ in (4, 5):
        get = lambda t: next(i for i in s4.inserts if i.tag == t and i.name.startswith("V"))
        q, km, m = get(f"Q{n_}1"), get(f"KM{n_}1"), get(f"M{n_}1")
        uf = s4.netlist(closed=[(q, a, b) for a, b in D.THROUGH[q.name]] + [(km, a, b) for a, b in D.THROUGH[km.name]])
        bus = bus_nets(s4, uf)
        got = {p: phase_of(s4, uf, m, p, bus) for p in ("U1", "V1", "W1")}
        rep.check("power", f"P{n_} DOL: U1 V1 W1 on L1 L2 L3", got == {"U1": ["L1"], "V1": ["L2"], "W1": ["L3"]}, str(got))
    q, u = next(i for i in s4.inserts if i.tag == "Q31"), next(i for i in s4.inserts if i.tag == "U31")
    m = next(i for i in s4.inserts if i.tag == "M31")
    uf = s4.netlist(closed=[(q, a, b) for a, b in D.THROUGH[q.name]])
    bus = bus_nets(s4, uf)
    ok = all(phase_of(s4, uf, u, p, bus) == [ph] for p, ph in (("L1", "L1"), ("L2", "L2"), ("L3", "L3"))) and \
        all(uf.find(s4.pin_key(u, a)) == uf.find(s4.pin_key(m, b)) for a, b in (("U", "U1"), ("V", "V1"), ("W", "W1")))
    rep.check("power", "P3: Q31 -> U31 L1 L2 L3, U31 U V W -> M31", ok)

    # ------------------------------------------------------------- PLC
    io = [(s, i) for s in sheets for i in s.inserts if i.name in ("HDI", "HDO")]
    addrs = [i.attrs.get("TERM01") for _, i in io]
    rep.check("plc", "I/O addresses unique", len(addrs) == len(set(addrs)), f"{len(addrs)} points")
    rep.check("plc", "inputs are I-addresses, outputs Q-addresses",
              all((i.name == "HDI") == a.startswith("I") for (_, i), a in zip(io, addrs)))

    # ------------------------------------------------------------- terminals
    trm = [(s, i) for s in sheets for i in s.inserts if i.name == "HTRM"]
    nums = [i.attrs.get("TERM01") for _, i in trm]
    rep.check("terminals", "X1 terminal numbers unique", len(nums) == len(set(nums)), ", ".join(sorted(nums, key=int)))
    with open(HERE / "data" / "terminal_plan.csv") as fh:
        plan = {r["terminal"]: r for r in csv.DictReader(fh)}
    tp_sheet = next(s for s in sheets if s.title.startswith("TERMINAL PLAN"))
    tp_text = [t for _, t, *_ in tp_sheet.texts]
    bad = []
    for s, i in trm:
        t = f"X1:{i.attrs['TERM01']}"
        if t not in plan:
            bad.append(f"{t} missing from terminal_plan.csv")
            continue
        if t not in tp_text:
            bad.append(f"{t} missing from sheet {tp_sheet.no}")
        if s.kind == "ladder":
            uf = s._uf
            labels = {net: lab for lab, net in s.wire_labels(uf) if net is not None}
            field_tags = {"LS1", "LS2", "LS3", "PT1"}
            sides = []
            for pn in ("1", "2"):
                net = uf.find(s.pin_key(i, pn))
                tags = {s.inserts[key[1]].tag for key in list(uf.p) if key[0] == "p" and uf.find(key) == net}
                sides.append((net, bool(tags & field_tags), labels.get(net)))
            panel = [lab_ for net, fld, lab_ in sides if not fld and lab_]
            lab = panel[0] if len(panel) == 1 else ("?" if panel else "-")
            if plan[t]["panel_wire"] != lab:
                bad.append(f"{t}: plan says wire {plan[t]['panel_wire']}, schematic {lab}")
    rep.check("terminals", "terminal plan (sheet + CSV) matches the schematics", not bad, "; ".join(bad[:4]) or
              f"{len(trm)} terminals")

    # ------------------------------------------------------------- BOM
    with open(HERE / "data" / "bom.csv") as fh:
        bom = {r["tag"]: r for r in csv.DictReader(fh)}
    drawn = {t for t in parents} | {i.tag for s in sheets if s.kind == "sld" for i in s.inserts if i.tag}
    drawn |= {"A1"} if any(i.name in ("HDI", "HDO") for s in sheets for i in s.inserts) else set()
    drawn |= {"X1"} if trm else set()
    not_in_bom = sorted(t for t in drawn if t not in bom and not t.startswith("M") and t not in ("TX1", "DB1", "SPARE", "X1"))
    rep.check("bom", "every device drawn is on the BOM", not not_in_bom, ", ".join(not_in_bom))
    all_text = {t for s in sheets for _, t, *_ in s.texts} | {i.tag for s in sheets for i in s.inserts}
    never = sorted(t for t in bom if t not in all_text and t not in ("ENC", "FAN1", "BB1"))
    rep.check("bom", "every BOM item appears on a drawing", not never, ", ".join(never))

    # ------------------------------------------------------------- ratings
    sld = next(s for s in sheets if s.kind == "sld")
    bad = []
    for i in sld.inserts:
        if i.name in SLD_SKIP or not i.tag or i.tag not in parents:
            continue
        r_sch = parents[i.tag][1].attrs.get("RATING", "")
        if r_sch and i.attrs.get("RATING") != r_sch:
            bad.append(f"{i.tag}: SLD '{i.attrs.get('RATING')}' vs '{r_sch}'")
    rep.check("ratings", "single-line ratings equal the schematic ratings", not bad, "; ".join(bad) or "ok")

    import calc
    res = calc.run()
    fails = [c for c in res["checks"] if not c[2]]
    rep.check("ratings", "design calculation checks (calc.py)", not fails, f"{len(res['checks']) - len(fails)} of "
              f"{len(res['checks'])} pass" + ("; " + "; ".join(c[0] for c in fails) if fails else ""))
    fd = {f["tag"]: f for f in res["feeders"]}
    bad = []
    for n_ in (1, 2):
        f = fd[f"P{n_}"]
        if parents[f"Q{n_}1"][1].attrs["RATING"] != f"{f['breaker']['In']} A, Im {f['breaker']['Im']} A":
            bad.append(f"Q{n_}1")
        if f"set {f['OL_setting']} A" not in parents[f"F{n_}1"][1].attrs["RATING"]:
            bad.append(f"F{n_}1")
    for n_ in (4, 5):
        f = fd[f"P{n_}"]
        if f"set {f['breaker']['Ir']} A" not in parents[f"Q{n_}1"][1].attrs["RATING"]:
            bad.append(f"Q{n_}1")
    with open(HERE / "data" / "cable_schedule.csv") as fh:
        cs = {r["cable"]: r for r in csv.DictReader(fh)}
    for f in res["feeders"]:
        for c in f["cables"]:
            if f"x {f['size']}" not in cs[c]["type"]:
                bad.append(f"{c} size")
    rep.check("ratings", "drawing ratings and cable sizes equal calc.py", not bad, ", ".join(bad) or "ok")

    # ------------------------------------------------------------- layout
    with open(HERE / "data" / "panel_footprints.csv") as fh:
        fp = [dict(r, x=float(r["x_mm"]), y=float(r["y_mm"]), w=float(r["w_mm"]), h=float(r["h_mm"]))
              for r in csv.DictReader(fh)]
    inside = all(0 <= r["x"] and r["x"] + r["w"] <= 700 and 0 <= r["y"] and r["y"] + r["h"] <= 1800 for r in fp)
    rep.check("layout", "all footprints inside their 700 x 1800 plate", inside)
    clash = []
    for a in range(len(fp)):
        for b in range(a + 1, len(fp)):
            p, q = fp[a], fp[b]
            if p["plate"] != q["plate"]:
                continue
            gap_x = max(q["x"] - (p["x"] + p["w"]), p["x"] - (q["x"] + q["w"]))
            gap_y = max(q["y"] - (p["y"] + p["h"]), p["y"] - (q["y"] + q["h"]))
            if max(gap_x, gap_y) < 10:
                clash.append(f"{p['tag']}/{q['tag']}")
    rep.check("layout", "no overlaps, >= 10 mm between devices", not clash, ", ".join(clash[:5]))
    mounted = {t for t in parents if not t.startswith(("M", "S", "H", "PM", "LS", "PT"))}
    missing = sorted(t for t in mounted if t not in {r["tag"] for r in fp})
    rep.check("layout", "every panel-mounted device has a footprint", not missing, ", ".join(missing))


def prepare(sheets):
    for s in sheets:
        if s.kind in ("ladder", "power"):
            s._uf = s.netlist()


def selftest():
    """Injects known errors into a copy of the set and expects each to be caught."""
    cases = []

    def mutate(desc, fn, expect_group):
        sheets = D.load_set(HERE / "drawings")
        fn(sheets)
        prepare(sheets)
        r = D.Report("selftest")
        try:
            run(sheets, r)
        except Exception as e:           # a crash is not a pass
            cases.append((desc, False, f"checker crashed: {e}"))
            return
        caught = any(g == expect_group for g, *_ in r.failed)
        cases.append((desc, caught, "; ".join(f"{g}: {n}" for g, n, *_ in r.failed[:3])))

    def bad_xref(sheets):
        s = next(s for s in sheets if s.no == 6)
        i = next(i for i in s.inserts if i.name == "HNO" and i.tag == "KM21")
        i.attrs["XREF"] = "06.09"

    def bad_pins(sheets):
        s = next(s for s in sheets if s.no == 5)
        i = next(i for i in s.inserts if i.name == "HNC" and i.tag == "KM12")
        i.attrs["TERM01"], i.attrs["TERM02"] = "31", "32"

    def dup_wireno(sheets):
        s = next(s for s in sheets if s.no == 5)
        k = next(k for k, t in enumerate(s.texts) if t[0] == "WIRENO" and t[1] == "513")
        s.texts[k] = (s.texts[k][0], "515") + s.texts[k][2:]

    def no_star_point(sheets):
        s = next(s for s in sheets if s.no == 3)
        star = [w for w in s.wires if abs(w[0][1] - 154) < 0.01 and abs(w[1][1] - 154) < 0.01 and
                abs(abs(w[1][0] - w[0][0]) - 16) < 0.01]
        s.wires.remove(star[0])

    def swap_delta(sheets):            # delta contactor wired to U2 V2 W2 instead of W2 U2 V2
        s = next(s for s in sheets if s.no == 3)
        m = next(i for i in s.inserts if i.tag == "M11")
        m.name = "VMOT6X"
        D.PINS["VMOT6X"] = D.PINS["VMOT3"] + [("U2", 28, 0), ("V2", 36, 0), ("W2", 44, 0)]

    def common_split(sheets):          # cut the wire that feeds the delta timer contact (17-28)
        s = next(s for s in sheets if s.no == 5)
        t = next(i for i in s.inserts if i.name == "HTNO" and i.attrs.get("TERM02") == "28")
        feed = [w for w in s.wires if abs(w[0][0] - w[1][0]) < 0.01 and abs(w[0][0] - t.x) < 0.01
                and abs(min(w[0][1], w[1][1]) - t.y) < 0.01]
        s.wires.remove(feed[0])

    for desc, fn, grp in (("wrong contact XREF", bad_xref, "xref"),
                          ("contact pins not on the device", bad_pins, "contacts"),
                          ("same wire number on two nets", dup_wireno, "netlist"),
                          ("star point wire missing", no_star_point, "power"),
                          ("delta phase sequence wrong", swap_delta, "power"),
                          ("timer common 17 split across nets", common_split, "contacts")):
        mutate(desc, fn, grp)
    print("selftest: errors injected into the DXF data must be caught")
    for desc, ok, det in cases:
        print(f"  {'caught' if ok else 'MISSED'}  {desc}   [{det}]")
    return all(ok for _, ok, _ in cases)


if __name__ == "__main__":
    if "--selftest" in sys.argv:
        raise SystemExit(0 if selftest() else 1)
    sheets = D.load_set(HERE / "drawings")
    prepare(sheets)
    rep = D.Report("Pumping station MCC: drawing check report")
    run(sheets, rep)
    (HERE / "docs").mkdir(exist_ok=True)
    (HERE / "docs" / "check_report.md").write_text(rep.markdown())
    for g, name, ok, det in rep.rows:
        if not ok:
            print(f"FAIL [{g}] {name}: {det}")
    print(f"{len(rep.rows) - len(rep.failed)} of {len(rep.rows)} checks pass")
    raise SystemExit(1 if rep.failed else 0)
