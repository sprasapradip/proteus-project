"""Reads a DXF drawing set back and rebuilds what a checker needs.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

Independent of the generators on purpose: it knows symbol pin positions and
reads only what is in the DXF files (blocks, attributes, lines, texts, header
custom properties), so a drawing error is found even if the generator's own
data was right.

  * Sheet: inserts with attributes, wire numbers, location of every symbol
    (ladder line or zone column), and a geometric netlist:
      - wires = LINE entities on layer WIRES
      - two wires are joined if they share an end point, or if an end point
        of one lies on the other (a T-junction); a plain crossing is NOT a
        connection, exactly as in AutoCAD Electrical
      - a symbol pin is joined to every wire that touches it
  * Union-find with optional "closed switches" (pin pairs bridged through a
    symbol), used for checks such as motor phase sequence.
"""
from __future__ import annotations

import math
import re
from dataclasses import dataclass, field
from pathlib import Path

import ezdxf

TOL = 0.05

# pin offsets per block, in block coordinates, as (name, x, y)
TWO_PIN = ["HNO", "HNC", "HPB11", "HPB12", "HES12", "HSS2", "HTNO", "HTNC", "HOL95", "HOL97", "HLS", "HDO",
           "HCOIL", "HTCOIL", "HRCOIL", "HLAMP", "HDI", "HTRM", "HFUSE"]
PINS = {b: [("1", 0.0, 0.0), ("2", 10.0, 0.0)] for b in TWO_PIN}
for b in ("V3CB", "V3MPCB", "V3KM", "V3OL", "V3FUSE", "V3CT"):
    PINS[b] = [("T1", 0, 0), ("T2", 8, 0), ("T3", 16, 0), ("B1", 0, -16), ("B2", 8, -16), ("B3", 16, -16)]
PINS["V2CB"] = [("T1", 0, 0), ("T2", 8, 0), ("B1", 0, -16), ("B2", 8, -16)]
PINS["VVFD"] = [("L1", 0, 0), ("L2", 8, 0), ("L3", 16, 0), ("U", 0, -30), ("V", 8, -30), ("W", 16, -30)]
PINS["VMOT3"] = [("U1", 0, 0), ("V1", 8, 0), ("W1", 16, 0)]
PINS["VMOT6"] = PINS["VMOT3"] + [("W2", 28, 0), ("U2", 36, 0), ("V2", 44, 0)]
PINS["VTX1"] = [("P1", 0, 0), ("P2", 8, 0), ("S1", 0, -22), ("S2", 8, -22)]
THROUGH = {"V3CB": [("T1", "B1"), ("T2", "B2"), ("T3", "B3")]}
for b in ("V3MPCB", "V3KM", "V3OL", "V3FUSE", "V3CT"):
    THROUGH[b] = THROUGH["V3CB"]
THROUGH["V2CB"] = [("T1", "B1"), ("T2", "B2")]
NC_BLOCKS = {"HNC", "HPB12", "HES12", "HTNC", "HOL95"}
NO_BLOCKS = {"HNO", "HPB11", "HSS2", "HTNO", "HOL97", "HLS"}
LOAD_BLOCKS = {"HCOIL", "HTCOIL", "HRCOIL", "HLAMP", "HDI"}


class UF:
    def __init__(self):
        self.p = {}

    def find(self, a):
        self.p.setdefault(a, a)
        while self.p[a] != a:
            self.p[a] = self.p[self.p[a]]
            a = self.p[a]
        return a

    def union(self, a, b):
        ra, rb = self.find(a), self.find(b)
        if ra != rb:
            self.p[ra] = rb


def _on_segment(p, a, b, tol=TOL):
    (px, py), (ax, ay), (bx, by) = p, a, b
    if min(ax, bx) - tol <= px <= max(ax, bx) + tol and min(ay, by) - tol <= py <= max(ay, by) + tol:
        cross = (bx - ax) * (py - ay) - (by - ay) * (px - ax)
        length = math.hypot(bx - ax, by - ay) or 1.0
        return abs(cross) / length <= tol
    return False


def _same(p, q, tol=TOL):
    return abs(p[0] - q[0]) <= tol and abs(p[1] - q[1]) <= tol


@dataclass
class Ins:
    name: str
    x: float
    y: float
    rot: float
    attrs: dict
    entity: object = None
    loc: str = ""

    @property
    def tag(self):
        return self.attrs.get("TAG1", "")

    def pin(self, pname):
        for n, px, py in PINS.get(self.name, []):
            if n == pname:
                a = math.radians(self.rot)
                return (self.x + px * math.cos(a) - py * math.sin(a), self.y + px * math.sin(a) + py * math.cos(a))
        raise KeyError((self.name, pname))

    def pins(self):
        return [n for n, _, _ in PINS.get(self.name, [])]


@dataclass
class Sheet:
    path: Path
    doc: object
    no: int
    kind: str
    title: str
    inserts: list = field(default_factory=list)
    wires: list = field(default_factory=list)          # ((x1,y1),(x2,y2))
    texts: list = field(default_factory=list)          # (layer, text, x, y, halign)
    ladder: dict = None

    def loc_of(self, x, y):
        if self.ladder:
            line = round((self.ladder["ytop"] - y) / self.ladder["sp"]) + 1
            if 1 <= line <= self.ladder["n"] and self.ladder["xl"] - 1 <= x <= self.ladder["xr"] + 1:
                return f"{self.no:02d}.{line:02d}"
        col = min(8, max(1, int((x - 10) / (400 / 8)) + 1))
        return f"{self.no:02d}/{col}"

    # ---- netlist ----
    def netlist(self, closed=None):
        """Returns (uf, wire_key) where wire_key(i) is the union-find key of wire i.
        closed: list of (Ins, pinA, pinB) to bridge (closed switches, through elements)."""
        uf = UF()
        n = len(self.wires)
        for i, (a, b) in enumerate(self.wires):
            uf.find(("w", i))
        for i in range(n):
            ai, bi = self.wires[i]
            for j in range(i + 1, n):
                aj, bj = self.wires[j]
                if (_same(ai, aj) or _same(ai, bj) or _same(bi, aj) or _same(bi, bj)
                        or _on_segment(ai, aj, bj) or _on_segment(bi, aj, bj)
                        or _on_segment(aj, ai, bi) or _on_segment(bj, ai, bi)):
                    uf.union(("w", i), ("w", j))
        for k, ins in enumerate(self.inserts):
            for pn in ins.pins():
                pt = ins.pin(pn)
                uf.find(("p", k, pn))
                for i, (a, b) in enumerate(self.wires):
                    if _on_segment(pt, a, b):
                        uf.union(("p", k, pn), ("w", i))
        for ins, pa, pb in (closed or []):
            k = self.inserts.index(ins)
            uf.union(("p", k, pa), ("p", k, pb))
        return uf

    def pin_key(self, ins, pname):
        return ("p", self.inserts.index(ins), pname)

    def wire_labels(self, uf):
        """Maps wire-number texts (layer WIRENO) to nets. Returns list of (text, net or None)."""
        out = []
        for layer, t, x, y, h in self.texts:
            if layer != "WIRENO":
                continue
            net = None
            for i, (a, b) in enumerate(self.wires):
                if h == "center":
                    # label sits 0.6 mm above a horizontal wire, or above the top of a vertical rail
                    if abs(a[1] - b[1]) < TOL and min(a[0], b[0]) - TOL <= x <= max(a[0], b[0]) + TOL \
                            and 0 <= y - a[1] <= 2.0:
                        net = uf.find(("w", i)); break
                    if abs(a[0] - b[0]) < TOL and abs(x - a[0]) < 0.6 and 0 <= y - max(a[1], b[1]) <= 2.5:
                        net = uf.find(("w", i)); break
                elif h == "right":            # label left of a wire: phase names
                    if abs(a[1] - b[1]) < TOL and abs(min(a[0], b[0]) - x) <= 2.0 and abs(y - a[1]) < 0.6:
                        net = uf.find(("w", i)); break
                    if abs(a[0] - b[0]) < TOL and 0 < a[0] - x <= 2.0 and min(a[1], b[1]) - TOL <= y <= max(a[1], b[1]) + TOL:
                        net = uf.find(("w", i)); break
                elif h == "left":
                    if abs(a[0] - b[0]) < TOL and 0 < x - a[0] <= 2.0 and min(a[1], b[1]) - TOL <= y <= max(a[1], b[1]) + TOL:
                        net = uf.find(("w", i)); break
            out.append((t, net))
        return out


def load_sheet(path):
    doc = ezdxf.readfile(path)
    cv = {k: v for k, v in doc.header.custom_vars}
    sh = Sheet(Path(path), doc, int(cv["SHEET_NO"]), cv["SHEET_KIND"], cv["SHEET_TITLE"])
    if "LADDER_YTOP" in cv:
        sh.ladder = {"ytop": float(cv["LADDER_YTOP"]), "sp": float(cv["LADDER_SP"]),
                     "xl": float(cv["LADDER_XL"]), "xr": float(cv["LADDER_XR"]), "n": int(float(cv.get("LADDER_N", 40)))}
    msp = doc.modelspace()
    for e in msp.query("INSERT"):
        attrs = {a.dxf.tag: a.dxf.text for a in e.attribs}
        ins = Ins(e.dxf.name, e.dxf.insert.x, e.dxf.insert.y, e.dxf.get("rotation", 0.0), attrs, e)
        ins.loc = sh.loc_of(ins.x, ins.y)
        sh.inserts.append(ins)
    for e in msp.query("LINE[layer=='WIRES']"):
        sh.wires.append(((round(e.dxf.start.x, 3), round(e.dxf.start.y, 3)), (round(e.dxf.end.x, 3), round(e.dxf.end.y, 3))))
    hmap = {0: "left", 1: "center", 2: "right", 4: "center"}
    for e in msp.query("TEXT"):
        h = hmap.get(e.dxf.get("halign", 0), "left")
        p = e.dxf.align_point if (e.dxf.get("halign", 0) or e.dxf.get("valign", 0)) else e.dxf.insert
        sh.texts.append((e.dxf.layer, e.dxf.text, p.x, p.y, h))
    return sh


def load_set(folder):
    sheets = [load_sheet(p) for p in sorted(Path(folder).glob("*.dxf"))]
    sheets.sort(key=lambda s: s.no)
    return sheets


LOC_RE = re.compile(r"\d\d[./]\d+")


def locs(text):
    return sorted(LOC_RE.findall(text or ""))


class Report:
    def __init__(self, title):
        self.title, self.rows = title, []

    def check(self, group, name, ok, detail=""):
        self.rows.append((group, name, bool(ok), detail))
        return ok

    @property
    def failed(self):
        return [r for r in self.rows if not r[2]]

    def markdown(self):
        out = [f"# {self.title}", "", "Generated by the checker from the DXF files themselves.", "",
               "| Group | Check | Result | Detail |", "|---|---|---|---|"]
        for g, n, ok, d in self.rows:
            out.append(f"| {g} | {n} | {'PASS' if ok else '**FAIL**'} | {d} |")
        out += ["", f"**{len(self.rows) - len(self.failed)} of {len(self.rows)} checks pass.**"]
        return "\n".join(out) + "\n"
