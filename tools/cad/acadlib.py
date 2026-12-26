"""Small library for AutoCAD / AutoCAD Electrical style drawing sets in DXF.

Author: Pradip Subedi (github.com/sprasapradip). All rights reserved.

What it gives the project generators:
  * A3 sheets (420 x 297 mm, model space in mm) with border, zone columns,
    title block, and the sheet's number/kind stored in the DXF header as
    custom properties, so the checker can read them back.
  * Symbols (IEC 60617 shapes) as blocks with AutoCAD Electrical style
    attributes: TAG1, DESC1, DESC2, MFG, CAT, RATING, XREF, TERM01, TERM02.
  * A ladder builder for control circuits: rungs with series contacts,
    parallel branches and loads at the right rail; it numbers every wire
    node, draws the wire numbers on layer WIRENO, assigns contact terminal
    numbers from each device's catalogue pool, and records everything for
    cross-referencing.
  * Cross-references filled in a second pass (coil <-> contacts across
    sheets), simple tables, and PNG previews.

Layers follow AutoCAD Electrical's defaults where it has one (WIRES, WIRENO,
LADDER, SYMS, TAGS, DESC, XREF, TERMS, LOC).
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field
from pathlib import Path

import ezdxf
from ezdxf.enums import TextEntityAlignment

W, H = 420.0, 297.0
U = 22.0          # ladder slot width (component 10 mm + wire)
CW = 10.0         # 2-pin component width

LAYERS = {
    "BORDER": 7, "TITLE": 7, "LADDER": 8, "SYMS": 7, "WIRES": 5, "WIRENO": 6,
    "TAGS": 1, "DESC": 250, "XREF": 30, "TERMS": 8, "LOC": 8, "MISC": 7,
    "POWER": 7, "BUS": 1, "PANEL": 7, "DIM": 3, "EARTH": 94, "HATCH": 9,
    "TABLE": 7, "NOTES": 250,
}

MID = TextEntityAlignment.MIDDLE_CENTER
ML = TextEntityAlignment.MIDDLE_LEFT
MR = TextEntityAlignment.MIDDLE_RIGHT
BL = TextEntityAlignment.BOTTOM_LEFT
BC = TextEntityAlignment.BOTTOM_CENTER
TC = TextEntityAlignment.TOP_CENTER
TL = TextEntityAlignment.TOP_LEFT


# ---------------------------------------------------------------------------
#  Symbols. Two-pin horizontal symbols: pin 1 at (0, 0), pin 2 at (10, 0).
# ---------------------------------------------------------------------------
def _attdefs(b, tag_xy=(5, 4.2), desc_xy=(5, -4.6), xref_xy=(5, -7.4), terms=True, xref_right=False):
    a = b.add_attdef("TAG1", tag_xy, dxfattribs={"height": 2.5, "layer": "TAGS"})
    a.set_placement(tag_xy, align=BC)
    a = b.add_attdef("DESC1", desc_xy, dxfattribs={"height": 1.8, "layer": "DESC"})
    a.set_placement(desc_xy, align=TC)
    a = b.add_attdef("XREF", xref_xy, dxfattribs={"height": 1.7, "layer": "XREF"})
    if xref_right:      # coil / lamp: list of contacts, right-aligned just left of the N rail
        a.set_placement((22.0, xref_xy[1]), align=TextEntityAlignment.TOP_RIGHT)
    else:
        a.set_placement(xref_xy, align=TC)
    for t, xy in (("MFG", (5, -14)), ("CAT", (5, -16)), ("RATING", (5, -18)), ("DESC2", (5, -12))):
        b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})  # invisible
    if terms:
        a = b.add_attdef("TERM01", (1.0, 0.8), dxfattribs={"height": 1.6, "layer": "TERMS"})
        a.set_placement((1.0, 0.8), align=BL)
        a = b.add_attdef("TERM02", (9.0, 0.8), dxfattribs={"height": 1.6, "layer": "TERMS"})
        a.set_placement((9.0, 0.8), align=TextEntityAlignment.BOTTOM_RIGHT)


def _contact_no(b):
    b.add_line((0, 0), (3.5, 0)); b.add_line((6.5, 0), (10, 0))
    b.add_line((6.5, 0), (6.5, 2.2)); b.add_line((3.5, 0), (7.2, 2.6))


def _contact_nc(b):
    b.add_line((0, 0), (3.5, 0)); b.add_line((6.5, 0), (10, 0))
    b.add_line((6.5, 0), (6.5, -2.4)); b.add_line((3.5, 0), (7.4, -2.4))


def define_symbols(doc):
    """Defines every symbol block in `doc` (each sheet is its own DXF)."""
    s = {}

    def blk(name):
        b = doc.blocks.new(name=name)
        s[name] = b
        return b

    b = blk("HNO"); _contact_no(b); _attdefs(b)                          # aux NO contact
    b = blk("HNC"); _contact_nc(b); _attdefs(b)                          # aux NC contact
    b = blk("HPB11"); _contact_no(b)                                     # push button NO
    b.add_line((5.3, 1.3), (5.3, 4.0), dxfattribs={"linetype": "DASHED"})
    b.add_line((4.0, 4.0), (6.6, 4.0)); b.add_line((4.0, 4.0), (4.0, 3.3)); b.add_line((6.6, 4.0), (6.6, 3.3))
    _attdefs(b, tag_xy=(5, 5.2))
    b = blk("HPB12"); _contact_nc(b)                                     # push button NC
    b.add_line((5.4, -1.2), (5.4, 3.0), dxfattribs={"linetype": "DASHED"})
    b.add_line((4.1, 3.0), (6.7, 3.0)); b.add_line((4.1, 3.0), (4.1, 2.3)); b.add_line((6.7, 3.0), (6.7, 2.3))
    _attdefs(b)
    b = blk("HES12"); _contact_nc(b)                                     # emergency stop (mushroom)
    b.add_line((5.4, -1.2), (5.4, 2.6), dxfattribs={"linetype": "DASHED"})
    b.add_arc((5.4, 2.6), 1.8, 0, 180)
    _attdefs(b, tag_xy=(5, 5.2))
    b = blk("HSS2"); _contact_no(b)                                      # selector switch contact
    b.add_line((5.3, 1.3), (5.3, 3.6), dxfattribs={"linetype": "DASHED"})
    b.add_lwpolyline([(4.0, 3.0), (4.6, 3.6), (6.0, 3.6), (6.6, 4.2)])
    _attdefs(b, tag_xy=(5, 5.2))
    b = blk("HTNO"); _contact_no(b)                                      # on-delay timed NO
    b.add_arc((5.6, 3.6), 1.4, 180, 360); b.add_line((5.6, 1.4), (5.6, 2.2))
    _attdefs(b, tag_xy=(5, 5.4))
    b = blk("HTNC"); _contact_nc(b)                                      # on-delay timed NC
    b.add_arc((5.6, 2.2), 1.4, 180, 360); b.add_line((5.6, -1.1), (5.6, 0.8))
    _attdefs(b, tag_xy=(5, 4.6))
    b = blk("HOL95"); _contact_nc(b)                                     # overload aux NC 95-96
    b.add_lwpolyline([(4.6, 1.2), (4.6, 2.4), (5.6, 2.4), (5.6, 3.4), (6.6, 3.4)])
    _attdefs(b, tag_xy=(5, 4.6))
    b = blk("HOL97"); _contact_no(b)                                     # overload aux NO 97-98
    b.add_lwpolyline([(4.6, 1.8), (4.6, 3.0), (5.6, 3.0), (5.6, 4.0), (6.6, 4.0)])
    _attdefs(b, tag_xy=(5, 5.0))
    b = blk("HLS"); _contact_no(b)                                       # float / level switch
    b.add_line((5.3, 1.3), (5.3, 3.4), dxfattribs={"linetype": "DASHED"})
    b.add_circle((5.3, 4.3), 0.9)
    _attdefs(b, tag_xy=(5, 5.6))
    b = blk("HDO"); _contact_no(b)                                       # PLC relay output contact
    b.add_lwpolyline([(2.2, -1.6), (7.8, -1.6), (7.8, 3.8), (2.2, 3.8), (2.2, -1.6)],
                     dxfattribs={"linetype": "DASHED"})
    _attdefs(b, tag_xy=(5, 4.6))
    for name, mark in (("HCOIL", ""), ("HTCOIL", "T"), ("HRCOIL", "")):  # coils
        b = blk(name)
        b.add_line((0, 0), (2, 0)); b.add_line((8, 0), (10, 0))
        b.add_lwpolyline([(2, -2.2), (8, -2.2), (8, 2.2), (2, 2.2), (2, -2.2)])
        if mark:
            b.add_lwpolyline([(2, -2.2), (0.6, -2.2), (0.6, 2.2), (2, 2.2)])
            b.add_line((0.6, -2.2), (2, 2.2)); b.add_line((0.6, 2.2), (2, -2.2))
        _attdefs(b, tag_xy=(5, 3.2), desc_xy=(5, -3.4), xref_xy=(5, -6.6), xref_right=True)
    b = blk("HLAMP")                                                     # pilot lamp
    b.add_line((0, 0), (2.5, 0)); b.add_line((7.5, 0), (10, 0)); b.add_circle((5, 0), 2.5)
    k = 2.5 / math.sqrt(2)
    b.add_line((5 - k, -k), (5 + k, k)); b.add_line((5 - k, k), (5 + k, -k))
    _attdefs(b, tag_xy=(5, 3.4), desc_xy=(5, -3.6), xref_xy=(5, -6.8), xref_right=True)
    b = blk("HDI")                                                       # PLC digital input point
    b.add_line((0, 0), (2, 0)); b.add_line((8, 0), (10, 0))
    b.add_lwpolyline([(2, -2.6), (8, -2.6), (8, 2.6), (2, 2.6), (2, -2.6)])
    b.add_line((3.2, -1.4), (6.8, -1.4)); b.add_line((5, -1.4), (5, 1.6)); b.add_line((3.8, 1.6), (6.2, 1.6))
    _attdefs(b, tag_xy=(5, 3.6), desc_xy=(5, -3.8), xref_xy=(5, -7.0))
    b = blk("HTRM")                                                      # terminal (circle) in a rung
    b.add_line((0, 0), (3.6, 0)); b.add_line((6.4, 0), (10, 0)); b.add_circle((5, 0), 1.4)
    _attdefs(b, tag_xy=(5, 2.4), desc_xy=(5, -2.8), xref_xy=(5, -5.6))
    b = blk("HFUSE")                                                     # MCB / fuse in a rung
    b.add_line((0, 0), (2.5, 0)); b.add_line((7.5, 0), (10, 0))
    b.add_lwpolyline([(2.5, -1.2), (7.5, -1.2), (7.5, 1.2), (2.5, 1.2), (2.5, -1.2)]); b.add_line((2.5, 0), (7.5, 0))
    _attdefs(b, tag_xy=(5, 2.6))

    # ---- vertical 3-phase power symbols: pins at x = 0, 8, 16 (L1 L2 L3) ----
    def p3(name, draw, height, extra_pins=()):
        b = blk(name)
        for x in (0, 8, 16):
            draw(b, x)
        a = b.add_attdef("TAG1", (20, -height / 2 + 2.5), dxfattribs={"height": 2.5, "layer": "TAGS"})
        a.set_placement((20, -height / 2 + 2.5), align=ML)
        a = b.add_attdef("DESC1", (20, -height / 2 - 0.6), dxfattribs={"height": 1.8, "layer": "DESC"})
        a.set_placement((20, -height / 2 - 0.6), align=ML)
        a = b.add_attdef("RATING", (20, -height / 2 - 3.4), dxfattribs={"height": 1.8, "layer": "DESC"})
        a.set_placement((20, -height / 2 - 3.4), align=ML)
        a = b.add_attdef("XREF", (20, -height / 2 - 6.2), dxfattribs={"height": 1.8, "layer": "XREF"})
        a.set_placement((20, -height / 2 - 6.2), align=ML)
        for t, xy in (("MFG", (20, -height - 6)), ("CAT", (20, -height - 8)), ("DESC2", (20, -height - 10))):
            b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})
        for i, (x, lab) in enumerate(((0, "1"), (8, "3"), (16, "5"))):
            a = b.add_attdef(f"TERM0{i + 1}", (x - 1.0, -1.0), dxfattribs={"height": 1.5, "layer": "TERMS"})
            a.set_placement((x - 0.8, -1.2), align=MR)
        for i, x in enumerate((0, 8, 16)):
            a = b.add_attdef(f"TERM0{i + 4}", (x - 1.0, -height + 1.0), dxfattribs={"height": 1.5, "layer": "TERMS"})
            a.set_placement((x - 0.8, -height + 1.2), align=MR)
        return b

    def cb_pole(b, x):            # circuit breaker pole, 16 mm tall
        b.add_line((x, 0), (x, -5)); b.add_line((x, -11), (x, -16))
        b.add_line((x, -11), (x - 3.2, -5.6))
        b.add_line((x - 1, -4), (x + 1, -6)); b.add_line((x - 1, -6), (x + 1, -4))
    b = p3("V3CB", cb_pole, 16)
    b.add_line((-2.2, -8.3), (17, -8.3), dxfattribs={"linetype": "DASHED"})
    b.add_lwpolyline([(-3.6, -7.3), (-3.6, -9.3), (-2.2, -9.3)])

    def mpcb_pole(b, x):          # motor protective CB: magnetic + thermal marks
        cb_pole(b, x)
        b.add_lwpolyline([(x + 1.6, -12.0), (x + 3.0, -12.0), (x + 3.0, -13.2), (x + 4.4, -13.2)])
    b = p3("V3MPCB", mpcb_pole, 16)
    b.add_line((-2.2, -8.3), (17, -8.3), dxfattribs={"linetype": "DASHED"})

    def km_pole(b, x):            # contactor main contact, 16 mm
        b.add_line((x, 0), (x, -5)); b.add_line((x, -11), (x, -16))
        b.add_line((x, -11), (x - 3.2, -5.6)); b.add_arc((x, -5.0), 0.9, 90, 270)
    b = p3("V3KM", km_pole, 16)
    b.add_line((-1.6, -8.3), (17, -8.3), dxfattribs={"linetype": "DASHED"})

    def ol_pole(b, x):            # thermal overload element, 16 mm
        b.add_line((x, 0), (x, -4)); b.add_line((x, -12), (x, -16))
        b.add_lwpolyline([(x, -4), (x + 2, -4), (x + 2, -8), (x - 2, -8), (x - 2, -12), (x, -12)])
    b = p3("V3OL", ol_pole, 16)
    b.add_lwpolyline([(-3.8, -5.0), (19.0, -5.0), (19.0, -11.0), (-3.8, -11.0), (-3.8, -5.0)],
                     dxfattribs={"linetype": "DASHED"})

    def fuse_pole(b, x):          # fuse / fuse-switch
        b.add_line((x, 0), (x, -3)); b.add_line((x, -13), (x, -16))
        b.add_lwpolyline([(x - 1.3, -3), (x + 1.3, -3), (x + 1.3, -13), (x - 1.3, -13), (x - 1.3, -3)])
        b.add_line((x, -3), (x, -13))
    p3("V3FUSE", fuse_pole, 16)

    def ct_pole(b, x):            # current transformer ring on the conductor
        b.add_line((x, 0), (x, -16)); b.add_circle((x, -8), 2.2)
    p3("V3CT", ct_pole, 16)

    # motor: three pins on top (U1 V1 W1) or six (U1 V1 W1 / W2 U2 V2)
    for name, six in (("VMOT3", False), ("VMOT6", True)):
        b = blk(name)
        for x in (0, 8, 16):
            b.add_line((x, 0), (x, -6))
        b.add_line((0, -6), (16, -6))
        b.add_line((8, -6), (8, -9))
        b.add_circle((8, -18), 9)
        b.add_text("M", dxfattribs={"height": 5.0, "layer": "SYMS"}).set_placement((8, -16.2), align=MID)
        b.add_text("3~", dxfattribs={"height": 3.0, "layer": "SYMS"}).set_placement((8, -21.4), align=MID)
        if six:
            for x in (28, 36, 44):
                b.add_line((x, 0), (x, -10))
            b.add_lwpolyline([(28, -10), (28, -14), (16.4, -15.0)])
            b.add_lwpolyline([(36, -10), (36, -18), (17.0, -18.0)])
            b.add_lwpolyline([(44, -10), (44, -22), (16.4, -21.0)])
        a = b.add_attdef("TAG1", (-11, -14), dxfattribs={"height": 2.5, "layer": "TAGS"})
        a.set_placement((-2.0, -13.5), align=MR)
        a = b.add_attdef("DESC1", (-11, -17), dxfattribs={"height": 1.8, "layer": "DESC"})
        a.set_placement((-2.0, -17.0), align=MR)
        a = b.add_attdef("RATING", (-11, -20), dxfattribs={"height": 1.8, "layer": "DESC"})
        a.set_placement((-2.0, -20.0), align=MR)
        for t, xy in (("MFG", (0, -32)), ("CAT", (0, -34)), ("XREF", (0, -36)), ("DESC2", (0, -38))):
            b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})

    # VFD box: pins L1 L2 L3 on top (0, 8, 16) and U V W at the bottom (0, 8, 16)
    b = blk("VVFD")
    for x in (0, 8, 16):
        b.add_line((x, 0), (x, -3)); b.add_line((x, -27), (x, -30))
    b.add_lwpolyline([(-4, -3), (20, -3), (20, -27), (-4, -27), (-4, -3)])
    b.add_line((-4, -27), (20, -3))
    b.add_text("~", dxfattribs={"height": 4}).set_placement((1, -8), align=MID)
    b.add_text("~", dxfattribs={"height": 4}).set_placement((15, -22), align=MID)
    for t, xy, al in (("TAG1", (22, -12), ML), ("DESC1", (22, -15.5), ML), ("RATING", (22, -18.5), ML),
                      ("XREF", (22, -21.5), ML)):
        a = b.add_attdef(t, xy, dxfattribs={"height": 2.5 if t == "TAG1" else 1.8,
                                             "layer": {"TAG1": "TAGS", "XREF": "XREF"}.get(t, "DESC")})
        a.set_placement(xy, align=al)
    for t, xy in (("MFG", (22, -32)), ("CAT", (22, -34)), ("DESC2", (22, -36))):
        b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})

    # single-phase transformer for control supply (vertical, pins 1/2 top at 0/8, 3/4 bottom)
    b = blk("VTX1")
    b.add_line((0, 0), (0, -4)); b.add_line((8, 0), (8, -4))
    b.add_circle((4, -8), 4.2); b.add_circle((4, -14), 4.2)
    b.add_line((0, -18), (0, -22)); b.add_line((8, -18), (8, -22))
    for t, xy, al in (("TAG1", (12, -8), ML), ("DESC1", (12, -11.5), ML), ("RATING", (12, -14.5), ML)):
        a = b.add_attdef(t, xy, dxfattribs={"height": 2.5 if t == "TAG1" else 1.8,
                                             "layer": "TAGS" if t == "TAG1" else "DESC"})
        a.set_placement(xy, align=al)
    for t, xy in (("MFG", (12, -24)), ("CAT", (12, -26)), ("XREF", (12, -28)), ("DESC2", (12, -30))):
        b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})
    # 2-pole breaker for a single-phase circuit (pins x = 0, 8)
    b = blk("V2CB")
    for x in (0, 8):
        cb_pole(b, x)
    b.add_line((-2.2, -8.3), (9, -8.3), dxfattribs={"linetype": "DASHED"})
    for t, xy, al in (("TAG1", (12, -6), ML), ("DESC1", (12, -9.5), ML), ("RATING", (12, -12.5), ML)):
        a = b.add_attdef(t, xy, dxfattribs={"height": 2.5 if t == "TAG1" else 1.8,
                                             "layer": "TAGS" if t == "TAG1" else "DESC"})
        a.set_placement(xy, align=al)
    for t, xy in (("MFG", (12, -18)), ("CAT", (12, -20)), ("XREF", (12, -22)), ("DESC2", (12, -24))):
        b.add_attdef(t, xy, dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})

    define_sld_symbols(doc, s)
    return s


def _sld_attrs(b, x=4.5, y=-6.0):
    for i, (t, h, lay) in enumerate((("TAG1", 2.5, "TAGS"), ("DESC1", 1.8, "DESC"), ("RATING", 1.8, "DESC"),
                                     ("DESC2", 1.8, "DESC"))):
        a = b.add_attdef(t, (x, y - i * 3.0), dxfattribs={"height": h, "layer": lay})
        a.set_placement((x, y - i * 3.0), align=ML)
    for t in ("MFG", "CAT", "XREF"):
        b.add_attdef(t, (x, y - 14), dxfattribs={"height": 1.5, "layer": "DESC", "flags": 1})


def define_sld_symbols(doc, s):
    """Single-line symbols, vertical: pin at (0, 0) on top and (0, -h) at the bottom."""
    def blk(name):
        b = doc.blocks.new(name=name)
        s[name] = b
        return b

    b = blk("S_CB")                                   # circuit breaker (16)
    b.add_line((0, 0), (0, -5)); b.add_line((0, -11), (0, -16)); b.add_line((0, -11), (-3.2, -5.6))
    b.add_line((-1, -4), (1, -6)); b.add_line((-1, -6), (1, -4)); _sld_attrs(b)
    b = blk("S_VCB")                                  # withdrawable HV breaker (16): square
    b.add_line((0, 0), (0, -4)); b.add_line((0, -12), (0, -16))
    b.add_lwpolyline([(-3, -4), (3, -4), (3, -12), (-3, -12)], close=True)
    b.add_line((-3, -4), (3, -12)); b.add_line((-3, -12), (3, -4)); _sld_attrs(b)
    b = blk("S_DS")                                   # disconnector (16)
    b.add_line((0, 0), (0, -5)); b.add_line((0, -11), (0, -16)); b.add_line((0, -11), (-3.2, -5.6))
    b.add_line((-1.4, -5), (1.4, -5)); _sld_attrs(b)
    b = blk("S_LBS")                                  # load-break switch (16)
    b.add_line((0, 0), (0, -5)); b.add_line((0, -11), (0, -16)); b.add_line((0, -11), (-3.2, -5.6))
    b.add_line((-1.4, -5), (1.4, -5)); b.add_circle((0, -5), 0.7); _sld_attrs(b)
    b = blk("S_FUSE")                                 # fuse (16)
    b.add_line((0, 0), (0, -3)); b.add_line((0, -13), (0, -16))
    b.add_lwpolyline([(-1.3, -3), (1.3, -3), (1.3, -13), (-1.3, -13)], close=True); b.add_line((0, -3), (0, -13))
    _sld_attrs(b)
    b = blk("S_KM")                                   # contactor (16)
    b.add_line((0, 0), (0, -5)); b.add_line((0, -11), (0, -16)); b.add_line((0, -11), (-3.2, -5.6))
    b.add_arc((0, -5), 0.9, 90, 270); _sld_attrs(b)
    b = blk("S_OL")                                   # overload relay (16)
    b.add_line((0, 0), (0, -4)); b.add_line((0, -12), (0, -16))
    b.add_lwpolyline([(0, -4), (2, -4), (2, -8), (-2, -8), (-2, -12), (0, -12)]); _sld_attrs(b)
    b = blk("S_CT")                                   # current transformer (16)
    b.add_line((0, 0), (0, -16)); b.add_circle((0, -8), 2.4); _sld_attrs(b, x=5.0)
    b = blk("S_TX")                                   # two-winding transformer (26)
    b.add_line((0, 0), (0, -3)); b.add_circle((0, -9.5), 6.5); b.add_circle((0, -16.5), 6.5)
    b.add_line((0, -23), (0, -26)); _sld_attrs(b, x=8.5, y=-9)
    b = blk("S_MOT")                                  # motor (pin on top, 16)
    b.add_line((0, 0), (0, -4)); b.add_circle((0, -10), 6)
    b.add_text("M", dxfattribs={"height": 4}).set_placement((0, -9.2), align=MID)
    b.add_text("3~", dxfattribs={"height": 2.2}).set_placement((0, -13), align=MID)
    _sld_attrs(b, x=7.5, y=-6)
    b = blk("S_VFD")                                  # variable frequency drive (20)
    b.add_line((0, 0), (0, -3)); b.add_line((0, -17), (0, -20))
    b.add_lwpolyline([(-5, -3), (5, -3), (5, -17), (-5, -17)], close=True); b.add_line((-5, -17), (5, -3))
    _sld_attrs(b, x=7, y=-7)
    b = blk("S_SD")                                   # star-delta starter box (20)
    b.add_line((0, 0), (0, -3)); b.add_line((0, -17), (0, -20))
    b.add_lwpolyline([(-5, -3), (5, -3), (5, -17), (-5, -17)], close=True)
    b.add_text("Y/D", dxfattribs={"height": 3}).set_placement((0, -10), align=MID)
    _sld_attrs(b, x=7, y=-7)
    b = blk("S_CAP")                                  # capacitor bank (12)
    b.add_line((0, 0), (0, -5)); b.add_line((-4, -5), (4, -5)); b.add_line((-4, -7), (4, -7))
    b.add_line((0, -7), (0, -12)); _sld_attrs(b, x=6)
    b = blk("S_LOAD")                                 # outgoing feeder arrow (10)
    b.add_line((0, 0), (0, -10)); b.add_lwpolyline([(-2, -7), (0, -10), (2, -7)]); _sld_attrs(b, x=4, y=-4)
    b = blk("S_METER")                                # meter / relay circle, side device (pin at left)
    b.add_circle((5, 0), 4); _sld_attrs(b, x=10.5, y=1.5)
    b = blk("S_RELAY")                                # protection relay box, side device
    b.add_lwpolyline([(0, -4), (12, -4), (12, 4), (0, 4)], close=True); _sld_attrs(b, x=14, y=1.5)
    b = blk("S_EARTH")                                # earth
    b.add_line((0, 0), (0, -3)); b.add_line((-3, -3), (3, -3)); b.add_line((-2, -4.2), (2, -4.2))
    b.add_line((-1, -5.4), (1, -5.4))
    b = blk("S_SA")                                   # surge arrester (side), pin at top
    b.add_line((0, 0), (0, -3)); b.add_lwpolyline([(-1.6, -3), (1.6, -3), (1.6, -10), (-1.6, -10)], close=True)
    b.add_lwpolyline([(0, -4), (0, -8.5), (-0.8, -7.3)]); b.add_line((0, -10), (0, -13))
    _sld_attrs(b, x=4)


# ---------------------------------------------------------------------------
#  Sheets
# ---------------------------------------------------------------------------
@dataclass
class Sheet:
    project: "Project"
    no: int
    title: str
    kind: str                   # ladder | power | sld | layout | table | cover
    doc: object = None
    msp: object = None
    ladder: "Ladder" = None

    def __post_init__(self):
        doc = ezdxf.new("R2018", setup=True)
        doc.units = ezdxf.units.MM
        doc.header["$INSUNITS"] = 4
        for name, col in LAYERS.items():
            if name not in doc.layers:
                doc.layers.add(name, color=col)
        define_symbols(doc)
        self.doc, self.msp = doc, doc.modelspace()
        cv = doc.header.custom_vars
        cv.append("SHEET_NO", str(self.no))
        cv.append("SHEET_KIND", self.kind)
        cv.append("SHEET_TITLE", self.title)
        cv.append("PROJECT", self.project.code)

    # ---- primitives ----
    def line(self, a, b, layer="SYMS", **kw):
        return self.msp.add_line(a, b, dxfattribs={"layer": layer, **kw})

    def poly(self, pts, layer="SYMS", close=False, **kw):
        return self.msp.add_lwpolyline(pts, close=close, dxfattribs={"layer": layer, **kw})

    def rect(self, x, y, w, h, layer="SYMS", **kw):
        return self.poly([(x, y), (x + w, y), (x + w, y + h), (x, y + h)], layer, close=True, **kw)

    def circle(self, c, r, layer="SYMS", **kw):
        return self.msp.add_circle(c, r, dxfattribs={"layer": layer, **kw})

    def text(self, s, xy, h=2.5, layer="MISC", align=BL, rot=0):
        t = self.msp.add_text(str(s), dxfattribs={"height": h, "layer": layer, "rotation": rot})
        t.set_placement(xy, align=align)
        return t

    def wire(self, a, b):
        return self.line(a, b, layer="WIRES")

    def insert(self, block, xy, attrs, rot=0, layer="SYMS"):
        ref = self.msp.add_blockref(block, xy, dxfattribs={"layer": layer, "rotation": rot})
        ref.add_auto_attribs({k: str(v) for k, v in attrs.items() if v is not None})
        return ref

    def wireno(self, s, xy, align=BC):
        return self.text(s, xy, 1.9, "WIRENO", align)

    # ---- frame ----
    def frame(self, nsheets):
        p = self.project
        self.rect(10, 10, W - 20, H - 20, "BORDER", lineweight=50)
        self.rect(5, 5, W - 10, H - 10, "BORDER")
        for i in range(8):                                      # zone columns 1..8
            x0 = 10 + i * (W - 20) / 8
            self.line((x0, H - 10), (x0, H - 5), "BORDER")
            self.text(str(i + 1), (x0 + (W - 20) / 16, H - 7.5), 2.5, "BORDER", MID)
        for i, r in enumerate("ABCDEF"):
            y0 = H - 10 - i * (H - 20) / 6
            self.line((5, y0), (10, y0), "BORDER")
            self.text(r, (7.5, y0 - (H - 20) / 12), 2.5, "BORDER", MID)
        # title block 190 x 36 at bottom right
        x, y = W - 10 - 190, 10
        self.rect(x, y, 190, 36, "TITLE")
        for yy in (y + 12, y + 24):
            self.line((x, yy), (x + 190, yy), "TITLE")
        for xx in (x + 48, x + 140):
            self.line((xx, y), (xx, y + 36), "TITLE")
        self.text("PROJECT", (x + 2, y + 33), 1.6, "TITLE", TL)
        fit = lambda txt, hmax: min(hmax, 86.0 / (0.88 * max(len(txt), 1)))   # keep inside the 92 mm field
        self.text(p.name, (x + 50, y + 30), fit(p.name, 3.2), "TITLE", ML)
        self.text("SHEET TITLE", (x + 2, y + 21), 1.6, "TITLE", TL)
        self.text(self.title, (x + 50, y + 18), fit(self.title, 3.0), "TITLE", ML)
        self.text("DESIGNED", (x + 2, y + 9), 1.6, "TITLE", TL)
        self.text(p.author, (x + 2, y + 4), 2.2, "TITLE", ML)
        self.text(p.rev_text, (x + 50, y + 6), 2.2, "TITLE", ML)
        self.text("DWG / SHEET", (x + 142, y + 33), 1.6, "TITLE", TL)
        self.text(f"{p.code}-{self.no:02d}", (x + 165, y + 28), 3.4, "TITLE", MID)
        self.text(f"SHEET {self.no} OF {nsheets}", (x + 165, y + 18), 2.6, "TITLE", MID)
        self.text(p.standard_text, (x + 165, y + 6), 1.8, "TITLE", MID)
        self.text("A3", (x + 142, y + 21), 1.6, "TITLE", TL)

    # ---- tables ----
    def table(self, x, y, cols, rows, row_h=5.2, h=2.0, header=True):
        """cols: list of (title, width). Draws from top-left (x, y). Returns bottom y."""
        tw = sum(w for _, w in cols)
        allrows = ([[c for c, _ in cols]] if header else []) + rows
        for i, r in enumerate(allrows):
            yy = y - i * row_h
            self.line((x, yy), (x + tw, yy), "TABLE")
            xx = x
            for (c, wdt), val in zip(cols, r):
                self.text(val, (xx + 1.2, yy - row_h / 2), h * (1.05 if header and i == 0 else 1), "TABLE", ML)
                xx += wdt
        yb = y - len(allrows) * row_h
        self.line((x, yb), (x + tw, yb), "TABLE")
        xx = x
        for _, wdt in cols:
            self.line((xx, y), (xx, yb), "TABLE")
            xx += wdt
        self.line((x + tw, y), (x + tw, yb), "TABLE")
        if header:
            self.line((x, y - row_h), (x + tw, y - row_h), "TABLE", lineweight=35)
        return yb


# ---------------------------------------------------------------------------
#  Devices and the project registry
# ---------------------------------------------------------------------------
@dataclass
class Device:
    tag: str
    desc: str
    mfg: str = ""
    cat: str = ""
    rating: str = ""
    no_pool: list = field(default_factory=list)      # ["13-14", "43-44", ...]
    nc_pool: list = field(default_factory=list)
    qty: int = 1
    bom: bool = True
    used: list = field(default_factory=list)


@dataclass
class Placement:
    sheet: "Sheet"
    ref: object
    tag: str
    role: str        # parent | child
    loc: str         # "05.07" or "03/4"
    pins: str = ""
    wires: tuple = None   # (ladder, node_in, node_out) for ladder elements


class Project:
    def __init__(self, code, name, author, rev_text, standard_text):
        self.code, self.name, self.author = code, name, author
        self.rev_text, self.standard_text = rev_text, standard_text
        self.sheets: list[Sheet] = []
        self.devices: dict[str, Device] = {}
        self.placements: list[Placement] = []

    def sheet(self, title, kind):
        s = Sheet(self, len(self.sheets) + 1, title, kind)
        self.sheets.append(s)
        return s

    def device(self, tag, desc, **kw):
        d = Device(tag, desc, **kw)
        self.devices[tag] = d
        return d

    def take_pins(self, tag, kind, pins=None):
        d = self.devices[tag]
        if pins:
            d.used.append(pins)
            return pins
        pool = d.no_pool if kind == "NO" else d.nc_pool
        for p in pool:
            if p not in d.used:
                d.used.append(p)
                return p
        raise ValueError(f"{tag}: no free {kind} contact left in {pool} (used {d.used})")

    def place(self, sheet, ref, tag, role, loc, pins="", wires=None):
        pl = Placement(sheet, ref, tag, role, loc, pins, wires)
        self.placements.append(pl)
        return pl

    def wire_names(self, pl):
        lad, a, b = pl.wires
        return lad.name(a), lad.name(b)

    def fill_xrefs(self):
        """Second pass: coils list their contacts, contacts point to their coil."""
        parents = {}
        for p in self.placements:
            if p.role == "parent":
                if p.tag in parents:
                    raise ValueError(f"{p.tag}: two parent symbols ({parents[p.tag].loc}, {p.loc})")
                parents[p.tag] = p
        for p in self.placements:
            if p.role == "child":
                par = parents.get(p.tag)
                txt = par.loc if par else "?"
                a = p.ref.get_attrib("XREF")
                if a is not None:
                    a.dxf.text = txt
        nc_blocks = {"HNC", "HTNC", "HOL95", "HPB12", "HES12"}
        for tag, par in parents.items():
            kids = [c for c in self.placements if c.role == "child" and c.tag == tag]
            if not kids:
                continue
            main = [c.loc for c in kids if c.ref.dxf.name.startswith("V")]
            nc = [c.loc for c in kids if c.ref.dxf.name in nc_blocks]
            no = [c.loc for c in kids if c not in nc and c.loc not in main and c.ref.dxf.name not in nc_blocks
                  and not c.ref.dxf.name.startswith("V")]
            parts = []
            if main:
                parts.append("MAIN " + ",".join(main))
            if no:
                parts.append("NO " + ",".join(no))
            if nc:
                parts.append("NC " + ",".join(nc))
            a = par.ref.get_attrib("XREF")
            if a is not None:
                a.dxf.text = "  ".join(parts)

    def save(self, outdir, png_dir=None, png_dpi=110):
        outdir = Path(outdir)
        outdir.mkdir(parents=True, exist_ok=True)
        n = len(self.sheets)
        files = []
        for s in self.sheets:
            s.frame(n)
            f = outdir / f"{self.code}-{s.no:02d}.dxf"
            s.doc.saveas(f)
            files.append(f)
            if png_dir:
                from ezdxf.addons.drawing import matplotlib as mpl
                Path(png_dir).mkdir(parents=True, exist_ok=True)
                mpl.qsave(s.msp, str(Path(png_dir) / f"{self.code}-{s.no:02d}.png"),
                          bg="#FFFFFF", dpi=png_dpi, size_inches=(16.5, 11.7))
        return files


# ---------------------------------------------------------------------------
#  Ladder builder
# ---------------------------------------------------------------------------
@dataclass
class E:
    """A ladder element. kind: NO NC PB_NO PB_NC ESTOP SEL TNO TNC OL_NC OL_NO
    LS DO FUSE TRM (in-line) or COIL TCOIL LAMP DI (loads at the right rail)."""
    kind: str
    tag: str
    desc: str = ""
    pins: str | None = None


@dataclass
class Par:
    branches: list


LOADS = {"COIL": "HCOIL", "TCOIL": "HTCOIL", "LAMP": "HLAMP", "DI": "HDI"}
INLINE = {"NO": "HNO", "NC": "HNC", "PB_NO": "HPB11", "PB_NC": "HPB12", "ESTOP": "HES12",
          "SEL": "HSS2", "TNO": "HTNO", "TNC": "HTNC", "OL_NC": "HOL95", "OL_NO": "HOL97",
          "LS": "HLS", "DO": "HDO", "FUSE": "HFUSE", "TRM": "HTRM"}
CHILD_KINDS = {"NO", "NC", "TNO", "TNC", "OL_NC", "OL_NO"}     # contacts of a device drawn elsewhere
NC_KINDS = {"NC", "PB_NC", "ESTOP", "TNC", "OL_NC"}


class Ladder:
    def __init__(self, sheet, rail_l="L", rail_r="N", x_l=40.0, x_r=356.0, y_top=262.0, sp=15.0,
                 nlines=14, wire_base=None):
        self.s, self.p = sheet, sheet.project
        self.x_l, self.x_r, self.y_top, self.sp, self.n = x_l, x_r, y_top, sp, nlines
        self.rail_l, self.rail_r = rail_l, rail_r
        self.next_line = 1
        self.wire_base = wire_base if wire_base is not None else sheet.no * 100
        self.node_segs = {"L": [], "N": []}
        self.nid = 0
        self.alias = {}
        self.names = {"L": rail_l, "N": rail_r}
        sheet.ladder = self
        cv = sheet.doc.header.custom_vars
        for k, v in (("LADDER_YTOP", y_top), ("LADDER_SP", sp), ("LADDER_XL", x_l), ("LADDER_XR", x_r),
                     ("LADDER_N", nlines)):
            cv.append(k, f"{v}")
        yb = self.y(nlines) - 4
        sheet.line((x_l, y_top + 6), (x_l, yb), "WIRES", lineweight=35)
        sheet.line((x_r, y_top + 6), (x_r, yb), "WIRES", lineweight=35)
        sheet.wireno(rail_l, (x_l, y_top + 7.5))
        sheet.wireno(rail_r, (x_r, y_top + 7.5))
        for i in range(1, nlines + 1):
            sheet.text(f"{i:02d}", (x_l - 12, self.y(i)), 2.2, "LADDER", ML)
        self.load_x = x_r - 24

    def y(self, line):
        return self.y_top - (line - 1) * self.sp

    def loc(self, line):
        return f"{self.s.no:02d}.{line:02d}"

    def _node(self):
        self.nid += 1
        self.node_segs[self.nid] = []
        return self.nid

    def _seg(self, node, a, b):
        self.s.wire(a, b)
        self.node_segs[node].append((a, b))

    def _merge(self, a, b):
        if a is None or b is None or a == b:
            return
        self.node_segs[b].extend(self.node_segs.pop(a))
        self.alias[a] = b

    def resolve(self, n):
        while n in self.alias:
            n = self.alias[n]
        return n

    def name(self, n):
        return self.names.get(self.resolve(n), "?")

    @staticmethod
    def _is_load(it):
        return isinstance(it, E) and it.kind in LOADS

    def _w(self, it):
        if isinstance(it, Par):
            return max(sum(self._w(x) for x in br) for br in it.branches)
        return 0 if self._is_load(it) else 1

    def _h(self, it):
        if isinstance(it, Par):
            return sum(self._hb(br) for br in it.branches)
        return 1

    def _hb(self, br):
        return max([self._h(x) for x in br] or [1])

    def _ends_in_loads(self, it):
        return isinstance(it, Par) and all(br and self._is_load(br[-1]) for br in it.branches)

    def _elem(self, it, x, line, n_in=None, n_out=None):
        y = self.y(line)
        block = LOADS.get(it.kind) or INLINE[it.kind]
        d = self.p.devices.get(it.tag)
        # contacts of a device drawn elsewhere carry only an explicit description;
        # the device description lives on the parent (coil, breaker, overload)
        default_desc = "" if it.kind in CHILD_KINDS else (d.desc if d else "")
        attrs = {"TAG1": it.tag, "DESC1": it.desc or default_desc}
        pins = it.pins
        if it.kind in ("DI", "DO", "TRM"):
            role = {"TRM": "term"}.get(it.kind, "io")
            attrs["TERM01"], attrs["TERM02"] = pins, ""
        else:
            if it.kind in CHILD_KINDS:
                role = "child"
                pins = self.p.take_pins(it.tag, "NC" if it.kind in NC_KINDS else "NO", it.pins)
            elif it.kind in ("PB_NO", "PB_NC", "ESTOP", "SEL", "LS"):
                pins = self.p.take_pins(it.tag, "NC" if it.kind in NC_KINDS else "NO", it.pins)
                first = not any(pl.tag == it.tag and pl.role == "parent" for pl in self.p.placements)
                role = "parent" if first else "child"
            else:
                role = "parent"
                pins = pins or {"COIL": "A1-A2", "TCOIL": "A1-A2", "LAMP": "X1-X2"}.get(it.kind, pins)
            if pins and "-" in pins:
                attrs["TERM01"], attrs["TERM02"] = pins.split("-")
        if d is not None and role == "parent":
            attrs.update({"MFG": d.mfg, "CAT": d.cat, "RATING": d.rating})
        ref = self.s.insert(block, (x, y), attrs)
        self.p.place(self.s, ref, it.tag, role, self.loc(line), pins or "", (self, n_in, n_out))

    def _series(self, items, x, line, n_in):
        """Draws items from x on `line` starting at node n_in. Returns (x_end, node_out);
        node_out is None when the series ended in a load at the right rail."""
        y = self.y(line)
        for it in items:
            if isinstance(it, Par):
                if self._ends_in_loads(it):
                    self._par(it, x, line, n_in, loads=True)
                    return self.x_r, None
                x, n_in = self._par(it, x, line, n_in, loads=False)
            elif self._is_load(it):
                self._seg(n_in, (x, y), (self.load_x, y))
                self._elem(it, self.load_x, line, n_in, "N")
                self._seg("N", (self.load_x + CW, y), (self.x_r, y))
                return self.x_r, None
            else:
                n_out = self._node()
                self._elem(it, x, line, n_in, n_out)
                self._seg(n_out, (x + CW, y), (x + U, y))
                x += U
                n_in = n_out
        return x, n_in

    def _par(self, it, x, line, n_in, loads):
        x_end = x + self._w(it) * U
        n_out = None if loads else self._node()
        l, prev = line, line
        for k, br in enumerate(it.branches):
            yb = self.y(l)
            if k:
                self._seg(n_in, (x, self.y(prev)), (x, yb))
            xe, nb = self._series(br, x, l, n_in)
            if not loads:
                if xe < x_end:
                    self._seg(nb, (xe, yb), (x_end, yb))
                if k:
                    self._seg(n_out, (x_end, yb), (x_end, self.y(prev)))
                if nb != n_in:
                    self._merge(nb, n_out)
            prev = l
            l += self._hb(br)
        return x_end, n_out

    def rung(self, items, comment=None, line=None, gap=0):
        line = line or self.next_line
        y = self.y(line)
        x0 = self.x_l + 6
        self._seg("L", (self.x_l, y), (x0, y))
        self._series(items, x0, line, "L")
        if comment:
            self.s.text(comment, (self.x_r + 3, y), 1.8, "NOTES", ML)
        self.next_line = line + max(self._h(it) for it in items) + gap
        if self.next_line - 1 > self.n:
            raise ValueError(f"sheet {self.s.no}: ladder overflow at line {self.next_line - 1}")
        return line

    def number_wires(self):
        """Gives every internal node a wire number, written above its longest horizontal segment."""
        k = 1
        for nid, segs in self.node_segs.items():
            if nid in ("L", "N") or not segs:
                continue
            horiz = [g for g in segs if abs(g[0][1] - g[1][1]) < 1e-6] or segs
            best = max(horiz, key=lambda g: abs(g[1][0] - g[0][0]))
            self.s.wireno(f"{self.wire_base + k}", ((best[0][0] + best[1][0]) / 2, best[0][1] + 0.6))
            self.names[nid] = f"{self.wire_base + k}"
            k += 1
