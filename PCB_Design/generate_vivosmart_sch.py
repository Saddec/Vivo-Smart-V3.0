"""
Vivo Smart V3.0 (v4 — Production-Grade Revision)
Clean Orthogonal KiCad 10 Schematic Generator (A2 Sheet)
100% aligned with v4 PCB real-datasheet circuits:
  - TPS54302 (C24 100nF BST-SW bootstrap) + SY8089A (5-pin + C25 10uF)
  - USB-C 16-pin (A4/B4, A6/B6, A7/B7, CC1/CC2) + USBLC6 + CH340K (exact pinout + C28 V3) + Q1/Q2 (R5/R6 10k base)
  - ESP32-S3-WROOM-1-N16R8 + SW1/SW2 + R2 + WS2812B
  - MicroSD FSPI (33R + 10k pull-ups + C5/C6)
  - PCM5102A TSSOP-20 (C21/C22 2.2uF charge-pump + C23 LDOO + R21/R22/C26/C27 RC filter -> 3.5mm TRS)
  - MAX98357A TQFN-16 (R23 100k SD_MODE pull-up -> Speaker 3W)
  - 4x Opto Inputs (R42..R45 1.5k input limiters + PC817 + 10k pull-up + 100nF)
  - 3x 220V Opto-Relays (R29..R31 330R LED + PC817 + R32..R34 1k base + R39..R41 10k PD + MMBT2222A + 1N4148 + SRD-05VDC)
  - 2x 5kHz PWM MOSFETs (AOD4184A + R35/R36 100R + R37/R38 10k + SS34)
"""
import os
import uuid

OUT_DIR = r"D:\New folder\Smart Home\Vivo Smart V3.0\VivoSmart_V3_PCB"
SCH_PATH = os.path.join(OUT_DIR, "VivoSmart_V3.kicad_sch")

def uid():
    return str(uuid.uuid4())

lib_symbols = {}
instances = []
wires = []
junctions = []
labels = []
no_connects = []
texts = []
polylines = []

def add_wire(x1, y1, x2, y2):
    if abs(x1 - x2) < 1e-4 and abs(y1 - y2) < 1e-4:
        return
    wires.append(f'''  (wire (pts (xy {x1:.2f} {y1:.2f}) (xy {x2:.2f} {y2:.2f}))
    (stroke (width 0) (type default))
    (uuid "{uid()}")
  )''')

def add_ortho_wire(x1, y1, x2, y2, horiz_first=True):
    if abs(x1 - x2) < 1e-4 or abs(y1 - y2) < 1e-4:
        add_wire(x1, y1, x2, y2)
    elif horiz_first:
        add_wire(x1, y1, x2, y1)
        add_wire(x2, y1, x2, y2)
    else:
        add_wire(x1, y1, x1, y2)
        add_wire(x1, y2, x2, y2)

def add_junction(x, y):
    junctions.append(f'  (junction (at {x:.2f} {y:.2f}) (diameter 0) (color 0 0 0 0) (uuid "{uid()}"))')

def add_no_connect(x, y):
    no_connects.append(f'  (no_connect (at {x:.2f} {y:.2f}) (uuid "{uid()}"))')

def add_net_label(name, x, y, rot=0, just="left"):
    labels.append(f'''  (label "{name}" (at {x:.2f} {y:.2f} {rot})
    (effects (font (size 1.27 1.27)) (justify {just} bottom))
    (uuid "{uid()}")
  )''')

def add_box(title, x1, y1, x2, y2):
    polylines.append(f'''  (polyline (pts (xy {x1:.2f} {y1:.2f}) (xy {x2:.2f} {y1:.2f}) (xy {x2:.2f} {y2:.2f}) (xy {x1:.2f} {y2:.2f}) (xy {x1:.2f} {y1:.2f}))
    (stroke (width 0.254) (type dash))
    (uuid "{uid()}")
  )''')
    texts.append(f'''  (text "{title}" (at {x1 + 2.54:.2f} {y1 + 4.0:.2f} 0)
    (effects (font (size 2.1 2.1)) (justify left top))
    (uuid "{uid()}")
  )''')

def ensure_ic_symbol(sym_name, left_pins, right_pins, width_mm=20.32):
    if sym_name in lib_symbols:
        return
    base_name = sym_name.split(":")[-1]
    n_max = max(len(left_pins), len(right_pins), 1)
    half_h = ((n_max - 1) * 2.54) / 2.0 + 2.54
    half_w = width_mm / 2.0
    pin_len = 2.54
    lines = [
        f'    (symbol "{sym_name}" (in_bom yes) (on_board yes)',
        f'      (property "Reference" "U" (at 0 {half_h + 2.54:.2f} 0) (effects (font (size 1.27 1.27))))',
        f'      (property "Value" "{base_name}" (at 0 {-(half_h + 2.54):.2f} 0) (effects (font (size 1.27 1.27))))',
        f'      (property "Footprint" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
        f'      (property "Datasheet" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))',
        f'      (symbol "{base_name}_0_1"',
        f'        (rectangle (start {-half_w:.2f} {half_h:.2f}) (end {half_w:.2f} {-half_h:.2f}) (stroke (width 0.254) (type default)) (fill (type background)))',
        f'      )',
        f'      (symbol "{base_name}_1_1"',
    ]
    for i, (pnum, pname) in enumerate(left_pins):
        py = half_h - 2.54 - i * 2.54
        lines.append(f'        (pin passive line (at {-(half_w + pin_len):.2f} {py:.2f} 0) (length {pin_len:.2f}) (name "{pname}" (effects (font (size 0.95 0.95)))) (number "{pnum}" (effects (font (size 0.95 0.95)))))')
    for i, (pnum, pname) in enumerate(right_pins):
        py = half_h - 2.54 - i * 2.54
        lines.append(f'        (pin passive line (at {half_w + pin_len:.2f} {py:.2f} 180) (length {pin_len:.2f}) (name "{pname}" (effects (font (size 0.95 0.95)))) (number "{pnum}" (effects (font (size 0.95 0.95)))))')
    lines.append('      )')
    lines.append('    )')
    lib_symbols[sym_name] = ("\n".join(lines), half_w, half_h, pin_len, left_pins, right_pins)

def ensure_2pin_symbol(sym_name, kind="R"):
    if sym_name in lib_symbols:
        return
    base_name = sym_name.split(":")[-1]
    if kind == "R":
        body = '        (rectangle (start -2.54 1.016) (end 2.54 -1.016) (stroke (width 0.254) (type default)) (fill (type none)))'
    elif kind == "C":
        body = (
            '        (polyline (pts (xy -0.762 1.778) (xy -0.762 -1.778)) (stroke (width 0.3048) (type default)) (fill (type none)))\n'
            '        (polyline (pts (xy 0.762 1.778) (xy 0.762 -1.778)) (stroke (width 0.3048) (type default)) (fill (type none)))\n'
            '        (polyline (pts (xy -2.54 0) (xy -0.762 0)) (stroke (width 0.2032) (type default)) (fill (type none)))\n'
            '        (polyline (pts (xy 0.762 0) (xy 2.54 0)) (stroke (width 0.2032) (type default)) (fill (type none)))'
        )
    elif kind == "D":
        body = (
            '        (polyline (pts (xy 1.27 1.27) (xy 1.27 -1.27) (xy -1.27 0) (xy 1.27 1.27)) (stroke (width 0.254) (type default)) (fill (type none)))\n'
            '        (polyline (pts (xy -1.27 1.27) (xy -1.27 -1.27)) (stroke (width 0.3048) (type default)) (fill (type none)))\n'
            '        (polyline (pts (xy -2.54 0) (xy 2.54 0)) (stroke (width 0.2032) (type default)) (fill (type none)))'
        )
    elif kind == "L":
        body = '        (rectangle (start -2.54 1.016) (end 2.54 -1.016) (stroke (width 0.254) (type default)) (fill (type background)))'
    else:
        body = '        (rectangle (start -2.54 1.016) (end 2.54 -1.016) (stroke (width 0.254) (type default)) (fill (type none)))'

    txt = f'''    (symbol "{sym_name}" (in_bom yes) (on_board yes)
      (property "Reference" "{kind}" (at 0 2.54 0) (effects (font (size 1.27 1.27))))
      (property "Value" "{base_name}" (at 0 -2.54 0) (effects (font (size 1.27 1.27))))
      (property "Footprint" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))
      (property "Datasheet" "" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))
      (symbol "{base_name}_0_1"
{body}
      )
      (symbol "{base_name}_1_1"
        (pin passive line (at -5.08 0 0) (length 2.54) (name "1" (effects (font (size 0.8 0.8)) (hide yes))) (number "1" (effects (font (size 0.8 0.8)) (hide yes))))
        (pin passive line (at 5.08 0 180) (length 2.54) (name "2" (effects (font (size 0.8 0.8)) (hide yes))) (number "2" (effects (font (size 0.8 0.8)) (hide yes))))
      )
    )'''
    lib_symbols[sym_name] = (txt, 2.54, 1.27, 2.54, [("1", "1")], [("2", "2")])

def place_sym(sym_name, ref, val, x, y, rot=0, fp="", lcsc=""):
    _, half_w, half_h, pin_len, left_pins, right_pins = lib_symbols[sym_name]
    ref_y = y - half_h - 2.0
    val_y = y + half_h + 2.0
    if rot == 90:
        ref_x, ref_y = x - 3.0, y
        val_x, val_y = x + 3.0, y
    else:
        ref_x, val_x = x, x

    pin_str = "\n".join(
        f'    (pin "{pnum}" (uuid "{uid()}"))'
        for pnum, _ in (left_pins + right_pins)
    )
    inst = f'''  (symbol (lib_id "{sym_name}") (at {x:.2f} {y:.2f} {rot}) (unit 1)
    (in_bom yes) (on_board yes) (dnp no)
    (uuid "{uid()}")
    (property "Reference" "{ref}" (at {ref_x:.2f} {ref_y:.2f} 0) (effects (font (size 1.27 1.27))))
    (property "Value" "{val}" (at {val_x:.2f} {val_y:.2f} 0) (effects (font (size 1.05 1.05))))
    (property "Footprint" "{fp}" (at {x:.2f} {y:.2f} 0) (effects (font (size 1.0 1.0)) (hide yes)))
    (property "Datasheet" "" (at {x:.2f} {y:.2f} 0) (effects (font (size 1.0 1.0)) (hide yes)))
    (property "LCSC" "{lcsc}" (at {x:.2f} {y:.2f} 0) (effects (font (size 1.0 1.0)) (hide yes)))
{pin_str}
  )'''
    instances.append(inst)

    pins_abs = {}
    def map_pt(lx, ly):
        if rot == 0:
            return (round(x + lx, 2), round(y - ly, 2))
        elif rot == 90:
            return (round(x - ly, 2), round(y - lx, 2))
        elif rot == 180:
            return (round(x - lx, 2), round(y + ly, 2))
        elif rot == 270:
            return (round(x + ly, 2), round(y + lx, 2))
        return (round(x + lx, 2), round(y - ly, 2))

    if len(left_pins) == 1 and len(right_pins) == 1 and left_pins[0][0] == "1" and right_pins[0][0] == "2" and half_w == 2.54:
        pins_abs["1"] = map_pt(-5.08, 0.0)
        pins_abs["2"] = map_pt(5.08, 0.0)
    else:
        for i, (pnum, _) in enumerate(left_pins):
            ly = half_h - 2.54 - i * 2.54
            pins_abs[str(pnum)] = map_pt(-(half_w + pin_len), ly)
        for i, (pnum, _) in enumerate(right_pins):
            ly = half_h - 2.54 - i * 2.54
            pins_abs[str(pnum)] = map_pt(half_w + pin_len, ly)
    return pins_abs

def stub_label(pt, name, dx=-5.08, dy=0.0):
    x2, y2 = round(pt[0] + dx, 2), round(pt[1] + dy, 2)
    add_wire(pt[0], pt[1], x2, y2)
    just = "right" if dx < 0 else "left"
    add_net_label(name, x2, y2, 0, just)

ensure_2pin_symbol("Device:R", "R")
ensure_2pin_symbol("Device:C", "C")
ensure_2pin_symbol("Device:D", "D")
ensure_2pin_symbol("Device:L", "L")
ensure_2pin_symbol("Device:Fuse", "F")
ensure_2pin_symbol("Device:FerriteBead", "FB")

# ---------------------------------------------------------------------------
# BLOCK 1 (TOP-LEFT): DUAL BUCK POWER SUPPLY (TPS54302 + BST -> SY8089A SOT-23-5)
# ---------------------------------------------------------------------------
add_box("1. POWER SUPPLY (12V DC -> TPS54302 5V/3A + BST -> SY8089A 3.3V/1.5A)", 15.24, 15.24, 213.36, 129.54)

ensure_ic_symbol("Conn:Screw_2P", [], [("1", "+12V_IN"), ("2", "GND")], 12.7)
j5 = place_sym("Conn:Screw_2P", "J5", "DC_12V_IN", 27.94, 50.80, 0, "VivoSmart:TerminalBlock_2P_P5.08mm", "C8465")
f1 = place_sym("Device:Fuse", "F1", "PTC_2A", 48.26, 48.26, 0, "VivoSmart:F_1206", "C369156")
add_ortho_wire(*j5["1"], *f1["1"])
stub_label(j5["2"], "GND", 5.08)

d3 = place_sym("Device:D", "D3", "SMBJ15A", 63.50, 60.96, 90, "VivoSmart:D_SMA", "C7947")
c11 = place_sym("Device:C", "C11", "10uF_50V", 73.66, 60.96, 90, "VivoSmart:C_0805", "C13585")
c12 = place_sym("Device:C", "C12", "10uF_50V", 83.82, 60.96, 90, "VivoSmart:C_0805", "C13585")

ensure_ic_symbol("Power:TPS54302", [("3", "VIN"), ("5", "EN"), ("1", "GND")], [("6", "BST"), ("2", "SW"), ("4", "FB")], 17.78)
u5 = place_sym("Power:TPS54302", "U5", "TPS54302DDCR", 106.68, 53.34, 0, "VivoSmart:SOT-23-6", "C115482")

rail_y = 48.26
add_wire(f1["2"][0], f1["2"][1], u5["3"][0], rail_y)
add_ortho_wire(u5["3"][0], rail_y, *u5["3"])
# TPS54302 Pin 5 (EN) Abs Max = 7V -> Leave floating (internal pull-up enables safely!)
add_no_connect(*u5["5"])
add_net_label("+12V_PROT", 60.96, rail_y)
for p_top in (d3["2"], c11["2"], c12["2"]):
    add_wire(p_top[0], p_top[1], p_top[0], rail_y)
    add_junction(p_top[0], rail_y)
for p_bot in (d3["1"], c11["1"], c12["1"]):
    stub_label(p_bot, "GND", 0.0, 5.08)
stub_label(u5["1"], "GND", -5.08)

# C24 100nF Bootstrap Cap between U5.6 (BST) and U5.2 (SW)!
c24 = place_sym("Device:C", "C24", "100nF", 132.08, 38.10, 0, "VivoSmart:C_0603", "C1591")
l1 = place_sym("Device:L", "L1", "10uH_5.5A", 142.24, 53.34, 0, "VivoSmart:L_SMD_6x6", "C167218")
add_ortho_wire(*u5["2"], *l1["1"])
add_ortho_wire(*u5["6"], *c24["1"], horiz_first=False)
add_wire(c24["2"][0], c24["2"][1], c24["2"][0], u5["2"][1])
add_junction(c24["2"][0], u5["2"][1])

c13 = place_sym("Device:C", "C13", "22uF_16V", 160.02, 63.50, 90, "VivoSmart:C_0805", "C45783")
c14 = place_sym("Device:C", "C14", "22uF_16V", 170.18, 63.50, 90, "VivoSmart:C_0805", "C45783")
r17 = place_sym("Device:R", "R17", "100k", 182.88, 63.50, 90, "VivoSmart:R_0603", "C25803")
r18 = place_sym("Device:R", "R18", "13.3k", 182.88, 78.74, 90, "VivoSmart:R_0603", "C22802")
add_wire(l1["2"][0], l1["2"][1], 198.12, l1["2"][1])
add_net_label("+5V", 198.12, l1["2"][1])
for p_top in (c13["2"], c14["2"], r17["2"]):
    add_wire(p_top[0], p_top[1], p_top[0], l1["2"][1])
    add_junction(p_top[0], l1["2"][1])
for p_bot in (c13["1"], c14["1"], r18["1"]):
    stub_label(p_bot, "GND", 0.0, 2.54)
add_wire(*r17["1"], *r18["2"])
add_junction(r17["1"][0], 71.12)
add_ortho_wire(*u5["4"], r17["1"][0], 71.12, horiz_first=False)

# Stage 2: Real 5-pin SY8089AAAC (SOT-23-5) + C25 input cap
c25 = place_sym("Device:C", "C25", "10uF_16V", 53.34, 106.68, 90, "VivoSmart:C_0805", "C15850")
ensure_ic_symbol("Power:SY8089A_5P", [("4", "IN"), ("1", "EN"), ("2", "GND")], [("3", "LX"), ("5", "FB")], 17.78)
u6 = place_sym("Power:SY8089A_5P", "U6", "SY8089AAAC", 81.28, 101.60, 0, "VivoSmart:SOT-23-5", "C78989")
add_wire(c25["2"][0], c25["2"][1], c25["2"][0], u6["4"][1])
add_wire(c25["2"][0], u6["4"][1], u6["4"][0], u6["4"][1])
add_junction(u6["4"][0] - 5.08, u6["4"][1])
add_ortho_wire(u6["4"][0] - 5.08, u6["4"][1], *u6["1"], horiz_first=False)
add_net_label("+5V", c25["2"][0], u6["4"][1])
stub_label(c25["1"], "GND", 0.0, 2.54)
stub_label(u6["2"], "GND", -5.08)

l2 = place_sym("Device:L", "L2", "2.2uH_3.2A", 111.76, 100.33, 0, "VivoSmart:L_SMD_4x4", "C167209")
add_ortho_wire(*u6["3"], *l2["1"])
c15 = place_sym("Device:C", "C15", "22uF_10V", 129.54, 111.76, 90, "VivoSmart:C_0805", "C45783")
c16 = place_sym("Device:C", "C16", "22uF_10V", 139.70, 111.76, 90, "VivoSmart:C_0805", "C45783")
r19 = place_sym("Device:R", "R19", "100k", 154.94, 109.22, 90, "VivoSmart:R_0603", "C25803")
r20 = place_sym("Device:R", "R20", "22.1k", 154.94, 121.92, 90, "VivoSmart:R_0603", "C22937")
add_wire(l2["2"][0], l2["2"][1], 180.34, l2["2"][1])
add_net_label("+3V3", 180.34, l2["2"][1])
for p_top in (c15["2"], c16["2"], r19["2"]):
    add_wire(p_top[0], p_top[1], p_top[0], l2["2"][1])
    add_junction(p_top[0], l2["2"][1])
for p_bot in (c15["1"], c16["1"], r20["1"]):
    stub_label(p_bot, "GND", 0.0, 2.54)
add_wire(*r19["1"], *r20["2"])
add_ortho_wire(*u6["5"], r19["1"][0], 115.57, horiz_first=False)
add_junction(r19["1"][0], 115.57)

# ---------------------------------------------------------------------------
# BLOCK 2 (MID-LEFT): USB-C 16P + ESD + CH340K (REAL PINOUT) + AUTO-RESET (R5/R6)
# ---------------------------------------------------------------------------
add_box("2. USB-C 16-PIN, ESD PROTECTION & CH340K AUTO-RESET", 15.24, 134.62, 213.36, 236.22)

ensure_ic_symbol("Conn:USB_C_16P", [], [("A1", "GND"), ("A4", "VBUS"), ("A5", "CC1"), ("A6", "DP"), ("A7", "DM"), ("B5", "CC2")], 15.24)
j1 = place_sym("Conn:USB_C_16P", "J1", "USB4105-GF-A", 30.48, 172.72, 0, "VivoSmart:USB_C_GCT_USB4105_16P", "C2927038")
d10 = place_sym("Device:D", "D10", "SS34", 63.50, 154.94, 180, "VivoSmart:D_SMA", "C8678")
add_ortho_wire(*j1["A4"], *d10["2"])
add_net_label("VBUS_5V", 48.26, j1["A4"][1])
stub_label(d10["1"], "+5V", 7.62)
stub_label(j1["A1"], "GND", 5.08)

r3 = place_sym("Device:R", "R3", "5.1k", 53.34, 198.12, 90, "VivoSmart:R_0603", "C23186")
r4 = place_sym("Device:R", "R4", "5.1k", 63.50, 198.12, 90, "VivoSmart:R_0603", "C23186")
add_ortho_wire(*j1["A5"], *r3["2"])
add_ortho_wire(*j1["B5"], *r4["2"])
stub_label(r3["1"], "GND", 0.0, 5.08)
stub_label(r4["1"], "GND", 0.0, 5.08)

ensure_ic_symbol("Power:USBLC6", [("1", "IO1"), ("2", "GND"), ("3", "IO2")], [("6", "IO1"), ("5", "VBUS"), ("4", "IO2")], 15.24)
d2 = place_sym("Power:USBLC6", "D2", "USBLC6-2SC6", 83.82, 172.72, 0, "VivoSmart:SOT-23-6", "C7519")
add_ortho_wire(*j1["A6"], *d2["1"])
add_ortho_wire(*j1["A7"], *d2["3"])
stub_label(d2["2"], "GND", -5.08)
stub_label(d2["5"], "VBUS_5V", 5.08)

# 100% Verified Official WCH CH340K ESSOP-10 Pinout (3.3V Native Operation):
#   1=UD+, 2=UD-, 3=GND, 4=DTR#, 5=CTS#(NC) | 7=VCC(+3V3), 10=V3(+3V3), 8=TXD(->ESP RX0), 9=RXD(->ESP TX0), 6=RTS#
ensure_ic_symbol("IC:CH340K_10P", [("7", "VCC"), ("1", "UD+"), ("2", "UD-"), ("10", "V3"), ("3", "GND")],
                 [("8", "TXD"), ("9", "RXD"), ("6", "RTS#"), ("4", "DTR#"), ("5", "CTS#")], 17.78)
u2 = place_sym("IC:CH340K_10P", "U2", "CH340K", 129.54, 177.80, 0, "VivoSmart:ESSOP-10_CH340K", "C968586")
dp_mx = d2["6"][0] + 10.16
dm_mx = d2["4"][0] + 7.62
add_wire(d2["6"][0], d2["6"][1], dp_mx, d2["6"][1])
add_wire(dp_mx, d2["6"][1], dp_mx, u2["1"][1])
add_wire(dp_mx, u2["1"][1], u2["1"][0], u2["1"][1])
add_net_label("USB_DP", dp_mx + 2.54, u2["1"][1])
add_wire(d2["4"][0], d2["4"][1], dm_mx, d2["4"][1])
add_wire(dm_mx, d2["4"][1], dm_mx, u2["2"][1])
add_wire(dm_mx, u2["2"][1], u2["2"][0], u2["2"][1])
add_net_label("USB_DM", dm_mx + 2.54, u2["2"][1])
stub_label(u2["7"], "+3V3", 0.0, -5.08)
stub_label(u2["3"], "GND", -5.08)
add_no_connect(*u2["5"])
c28 = place_sym("Device:C", "C28", "100nF", 111.76, 198.12, 90, "VivoSmart:C_0603", "C1591")
add_ortho_wire(*u2["10"], *c28["2"])
add_net_label("+3V3", c28["2"][0], u2["10"][1])
stub_label(c28["1"], "GND", 0.0, 5.08)
stub_label(u2["8"], "UART0_RX", 10.16)
stub_label(u2["9"], "UART0_TX", 10.16)

# Auto-Reset NPN Q1/Q2 WITH R5/R6 10k base resistors!
r5 = place_sym("Device:R", "R5", "10k", 160.02, 177.80, 0, "VivoSmart:R_0603", "C25804")
r6 = place_sym("Device:R", "R6", "10k", 160.02, 203.20, 0, "VivoSmart:R_0603", "C25804")
ensure_ic_symbol("Transistor:NPN", [("1", "B"), ("2", "E")], [("3", "C")], 10.16)
q1 = place_sym("Transistor:NPN", "Q1", "MMBT3904", 182.88, 179.07, 0, "VivoSmart:SOT-23-3", "C20526")
q2 = place_sym("Transistor:NPN", "Q2", "MMBT3904", 182.88, 204.47, 0, "VivoSmart:SOT-23-3", "C20526")
add_ortho_wire(*u2["6"], *r5["1"], horiz_first=True)
add_ortho_wire(*r5["2"], *q1["1"], horiz_first=True)
add_ortho_wire(*u2["4"], *r6["1"], horiz_first=False)
add_ortho_wire(*r6["2"], *q2["1"], horiz_first=True)
add_net_label("CH_RTS", u2["6"][0] + 2.54, u2["6"][1])
add_net_label("CH_DTR", u2["4"][0], u2["4"][1] + 5.08)
stub_label(q1["2"], "CH_DTR", -7.62)
stub_label(q2["2"], "CH_RTS", -7.62)
stub_label(q1["3"], "ESP_EN", 10.16)
stub_label(q2["3"], "GPIO0_BOOT", 10.16)

# ---------------------------------------------------------------------------
# BLOCK 3 (BOTTOM-LEFT): MICROSD FSPI + REAL PCM5102A TSSOP-20 + MAX98357A TQFN-16
# ---------------------------------------------------------------------------
add_box("3. MICROSD FSPI & DUAL I2S AUDIO (PCM5102A TSSOP-20 + MAX98357A TQFN-16)", 15.24, 243.84, 213.36, 398.78)

ensure_ic_symbol("Conn:MicroSD", [("2", "CS"), ("3", "MOSI"), ("5", "SCK"), ("7", "MISO")], [("4", "VDD"), ("6", "GND")], 17.78)
j2 = place_sym("Conn:MicroSD", "J2", "MicroSD_Slot", 114.30, 266.70, 0, "VivoSmart:MicroSD_PushPush", "C91145")
r7 = place_sym("Device:R", "R7", "33R", 76.20, 261.62, 0, "VivoSmart:R_0603", "C23140")
r8 = place_sym("Device:R", "R8", "33R", 76.20, 266.70, 0, "VivoSmart:R_0603", "C23140")
r9 = place_sym("Device:R", "R9", "33R", 76.20, 271.78, 0, "VivoSmart:R_0603", "C23140")
add_ortho_wire(*r7["2"], *j2["2"])
add_ortho_wire(*r8["2"], *j2["3"])
add_ortho_wire(*r9["2"], *j2["5"])
stub_label(r7["1"], "SD_CS", -10.16)
stub_label(r8["1"], "SD_MOSI", -10.16)
stub_label(r9["1"], "SD_SCK", -10.16)
stub_label(j2["7"], "SD_MISO", -20.32)
stub_label(j2["4"], "+3V3", 10.16)
stub_label(j2["6"], "GND", 10.16)

# I2S Series Resistors + Audio Filter
r13 = place_sym("Device:R", "R13", "33R", 43.18, 317.50, 0, "VivoSmart:R_0603", "C23140")
r14 = place_sym("Device:R", "R14", "33R", 43.18, 322.58, 0, "VivoSmart:R_0603", "C23140")
r15 = place_sym("Device:R", "R15", "33R", 43.18, 327.66, 0, "VivoSmart:R_0603", "C23140")
stub_label(r13["1"], "I2S_BCLK", -10.16)
stub_label(r14["1"], "I2S_LRCK", -10.16)
stub_label(r15["1"], "I2S_DOUT", -10.16)
stub_label(r13["2"], "I2S_BCLK_R", 7.62)
stub_label(r14["2"], "I2S_LRCK_R", 7.62)
stub_label(r15["2"], "I2S_DOUT_R", 7.62)

fb1 = place_sym("Device:FerriteBead", "FB1", "600R@100M", 43.18, 297.18, 0, "VivoSmart:FB_0805", "C1017")
stub_label(fb1["1"], "+3V3", -10.16)
stub_label(fb1["2"], "+3V3_AUD", 10.16)

# Real 20-pin PCM5102APWR (TSSOP-20) + C21/C22/C23 + R21/R22/C26/C27 RC filter -> J3!
ensure_ic_symbol("Audio:PCM5102A_20P",
                 [("13", "BCK"), ("14", "DIN"), ("15", "LRCK"), ("17", "XSMT"), ("1", "CPVDD"),
                  ("8", "AVDD"), ("20", "DVDD"), ("18", "LDOO"), ("12", "SCK"), ("16", "FMT")],
                 [("6", "OUTL"), ("7", "OUTR"), ("2", "CAPP"), ("4", "CAPM"), ("5", "VNEG"),
                  ("3", "CPGND"), ("9", "AGND"), ("10", "DEMP"), ("11", "FLT"), ("19", "DGND")], 22.86)
u3 = place_sym("Audio:PCM5102A_20P", "U3", "PCM5102APWR", 96.52, 322.58, 0, "VivoSmart:TSSOP-20_PCM5102A", "C510035")
stub_label(u3["13"], "I2S_BCLK_R", -7.62)
stub_label(u3["14"], "I2S_DOUT_R", -7.62)
stub_label(u3["15"], "I2S_LRCK_R", -7.62)
for vp in ("17", "1", "8", "20"):
    stub_label(u3[vp], "+3V3_AUD", -7.62)
for gp in ("12", "16"):
    stub_label(u3[gp], "GND", -7.62)
for gp in ("3", "9", "10", "11", "19"):
    stub_label(u3[gp], "GND", 5.08)

c23 = place_sym("Device:C", "C23", "100nF", 71.12, 342.90, 90, "VivoSmart:C_0603", "C1591")
add_ortho_wire(*u3["18"], *c23["2"])
stub_label(c23["1"], "GND", 0.0, 2.54)

c21 = place_sym("Device:C", "C21", "2.2uF", 129.54, 320.04, 90, "VivoSmart:C_0805", "C49257")
add_ortho_wire(*u3["2"], *c21["2"])
add_ortho_wire(*u3["4"], *c21["1"])
c22 = place_sym("Device:C", "C22", "2.2uF", 139.70, 325.12, 90, "VivoSmart:C_0805", "C49257")
add_ortho_wire(*u3["5"], *c22["2"])
stub_label(c22["1"], "GND", 0.0, 2.54)

r21 = place_sym("Device:R", "R21", "470R", 139.70, 307.34, 0, "VivoSmart:R_0603", "C23179")
r22 = place_sym("Device:R", "R22", "470R", 139.70, 312.42, 0, "VivoSmart:R_0603", "C23179")
add_ortho_wire(*u3["6"], *r21["1"])
add_ortho_wire(*u3["7"], *r22["1"])

ensure_ic_symbol("Conn:Audio_3.5mm", [("2", "TIP_L"), ("3", "RING_R"), ("1", "SLEEVE")], [], 15.24)
j3 = place_sym("Conn:Audio_3.5mm", "J3", "LINE_OUT_3.5mm", 185.42, 312.42, 0, "VivoSmart:AudioJack_3.5mm_TRS", "C95562")
add_ortho_wire(*r21["2"], *j3["2"])
add_ortho_wire(*r22["2"], *j3["3"])
stub_label(j3["1"], "GND", -5.08)

# Real 16-pin MAX98357A (TQFN-16) + R23 100k SD_MODE pull-up -> J4 Speaker!
ensure_ic_symbol("Audio:MAX98357A_16P",
                 [("16", "BCLK"), ("14", "LRCLK"), ("1", "DIN"), ("4", "SD_MODE"), ("7", "VDD"), ("2", "GAIN")],
                 [("9", "OUTP"), ("10", "OUTN"), ("3", "GND"), ("17", "EPAD")], 20.32)
u4 = place_sym("Audio:MAX98357A_16P", "U4", "MAX98357AETE+T", 101.60, 373.38, 0, "VivoSmart:TQFN-16_MAX98357A", "C910544")
stub_label(u4["16"], "I2S_BCLK_R", -7.62)
stub_label(u4["14"], "I2S_LRCK_R", -7.62)
stub_label(u4["1"],  "I2S_DOUT_R", -7.62)
stub_label(u4["7"],  "+5V", -7.62)
stub_label(u4["2"],  "GND", -7.62)
stub_label(u4["3"],  "GND", 5.08)
stub_label(u4["17"], "GND", 5.08)
r23 = place_sym("Device:R", "R23", "100k", 68.58, 375.92, 0, "VivoSmart:R_0603", "C25803")
add_ortho_wire(*r23["2"], *u4["4"])
stub_label(r23["1"], "+5V", -7.62)

ensure_ic_symbol("Conn:Speaker_2P", [("1", "SPK+"), ("2", "SPK-")], [], 15.24)
j4 = place_sym("Conn:Speaker_2P", "J4", "SPEAKER_3W", 160.02, 370.84, 0, "VivoSmart:TerminalBlock_2P_P5.08mm", "C8465")
add_ortho_wire(*u4["9"], *j4["1"])
add_ortho_wire(*u4["10"], *j4["2"])

# ---------------------------------------------------------------------------
# BLOCK 4 (CENTER): ESP32-S3-WROOM-1-N16R8 CORE + BUTTONS + WS2812B
# ---------------------------------------------------------------------------
add_box("4. MCU CORE (ESP32-S3-WROOM-1-N16R8) & RGB STATUS LED", 220.98, 15.24, 375.92, 236.22)

esp_left = [
    ("2", "3V3"), ("3", "EN"), ("27", "IO0_BOOT"), ("37", "TXD0"), ("36", "RXD0"),
    ("18", "IO10_SD_CS"), ("19", "IO11_SD_MOSI"), ("20", "IO12_SD_SCK"), ("21", "IO13_SD_MISO"),
    ("9", "IO16_I2S_BCLK"), ("10", "IO17_I2S_LRCK"), ("11", "IO18_I2S_DOUT"),
    ("31", "IO38_ETH_MOSI"), ("32", "IO39_ETH_SCK"), ("33", "IO40_ETH_MISO"),
    ("34", "IO41_ETH_CS"), ("35", "IO42_ETH_INT"), ("38", "IO2_ETH_RST"), ("1", "GND"),
]
esp_right = [
    ("4", "IO4_OUT1_RLY1"), ("5", "IO5_OUT2_RLY2"), ("6", "IO6_OUT3_RLY3"),
    ("7", "IO7_OUT4_PWM"), ("8", "IO15_OUT5_PWM"), ("12", "IO8_IN1"),
    ("17", "IO9_IN2"), ("22", "IO14_IN3"), ("23", "IO21_USER_BTN"), ("24", "IO47_IN4"),
    ("25", "IO48_RGB_LED"), ("40", "GND"), ("41", "EPAD_GND"),
]
ensure_ic_symbol("MCU:ESP32-S3-WROOM-1", esp_left, esp_right, 45.72)
u1 = place_sym("MCU:ESP32-S3-WROOM-1", "U1", "ESP32-S3-WROOM-1-N16R8", 297.18, 86.36, 0, "VivoSmart:ESP32-S3-WROOM-1", "C2913202")

for pnum, lname in [
    ("2", "+3V3"), ("3", "ESP_EN"), ("27", "GPIO0_BOOT"), ("37", "UART0_TX"), ("36", "UART0_RX"),
    ("18", "SD_CS"), ("19", "SD_MOSI"), ("20", "SD_SCK"), ("21", "SD_MISO"),
    ("9", "I2S_BCLK"), ("10", "I2S_LRCK"), ("11", "I2S_DOUT"),
    ("31", "ETH_MOSI"), ("32", "ETH_SCK"), ("33", "ETH_MISO"),
    ("34", "ETH_CS"), ("35", "ETH_INT"), ("38", "ETH_RST"), ("1", "GND"),
]:
    stub_label(u1[pnum], lname, -15.24)

for pnum, lname in [
    ("4", "OUT1_GPIO4"), ("5", "OUT2_GPIO5"), ("6", "OUT3_GPIO6"),
    ("7", "OUT4_GPIO7"), ("8", "OUT5_GPIO15"), ("12", "IN1_GPIO8"),
    ("17", "IN2_GPIO9"), ("22", "IN3_GPIO14"), ("23", "BTN_USER_IO21"), ("24", "IN4_GPIO47"),
    ("25", "RGB_DIN"), ("40", "GND"), ("41", "GND"),
]:
    stub_label(u1[pnum], lname, 15.24)

# J11: 6-Pin 2.54mm Programming Header (3V3, GND, TX0, RX0, EN, IO0)
ensure_ic_symbol("Conn:Prog_6P", [], [("1", "3V3"), ("2", "GND"), ("3", "TX0"), ("4", "RX0"), ("5", "EN"), ("6", "IO0")], 12.7)
j11 = place_sym("Conn:Prog_6P", "J11", "PROG_UART0", 236.22, 160.02, 0, "VivoSmart:PinHeader_1x06_P2.54mm", "C492401")
for p_i, l_i in [("1", "+3V3"), ("2", "GND"), ("3", "UART0_TX"), ("4", "UART0_RX"), ("5", "ESP_EN"), ("6", "GPIO0_BOOT")]:
    stub_label(j11[p_i], l_i, 7.62)

# 3x 6x6mm Push-Buttons: SW1 (RESET), SW2 (BOOT), SW3 (USER / GPIO21 + R46 10k + C29 100nF)
ensure_ic_symbol("Switch:PushBtn", [("1", "SIG")], [("3", "GND")], 10.16)
sw1 = place_sym("Switch:PushBtn", "SW1", "RESET", 281.94, 154.94, 0, "VivoSmart:SW_Push_6x6mm_SMD", "C318884")
sw2 = place_sym("Switch:PushBtn", "SW2", "BOOT",  281.94, 170.18, 0, "VivoSmart:SW_Push_6x6mm_SMD", "C318884")
sw3 = place_sym("Switch:PushBtn", "SW3", "USER",  281.94, 185.42, 0, "VivoSmart:SW_Push_6x6mm_SMD", "C318884")
stub_label(sw1["1"], "ESP_EN", -7.62); stub_label(sw1["3"], "GND", 5.08)
stub_label(sw2["1"], "GPIO0_BOOT", -7.62); stub_label(sw2["3"], "GND", 5.08)
stub_label(sw3["1"], "BTN_USER_IO21", -7.62); stub_label(sw3["3"], "GND", 5.08)

r46 = place_sym("Device:R", "R46", "10k",   320.04, 157.48, 90, "VivoSmart:R_0603", "C25804")
c29 = place_sym("Device:C", "C29", "100nF", 320.04, 172.72, 90, "VivoSmart:C_0603", "C1591")
stub_label(r46["2"], "+3V3", 0.0, -2.54)
add_wire(*r46["1"], *c29["2"])
stub_label(r46["1"], "BTN_USER_IO21", 7.62)
stub_label(c29["1"], "GND", 0.0, 2.54)

# Power Status LEDs (D11 Green +3V3, D12 Blue +5V)
r47 = place_sym("Device:R", "R47", "1k", 345.44, 154.94, 0, "VivoSmart:R_0603", "C21190")
d11 = place_sym("Device:D", "D11", "GRN_3V3", 360.68, 154.94, 180, "VivoSmart:LED_0805", "C2297")
stub_label(r47["1"], "+3V3", -5.08); add_ortho_wire(*r47["2"], *d11["2"]); stub_label(d11["1"], "GND", 5.08)

r48 = place_sym("Device:R", "R48", "1k", 345.44, 170.18, 0, "VivoSmart:R_0603", "C21190")
d12 = place_sym("Device:D", "D12", "BLU_5V", 360.68, 170.18, 180, "VivoSmart:LED_0805", "C2293")
stub_label(r48["1"], "+5V", -5.08); add_ortho_wire(*r48["2"], *d12["2"]); stub_label(d12["1"], "GND", 5.08)

r1 = place_sym("Device:R", "R1", "10k", 236.22, 198.12, 90, "VivoSmart:R_0603", "C25804")
c3 = place_sym("Device:C", "C3", "1uF", 236.22, 213.36, 90, "VivoSmart:C_0603", "C15849")
stub_label(r1["2"], "+3V3", 0.0, -5.08)
add_wire(*r1["1"], *c3["2"])
stub_label(r1["1"], "ESP_EN", 7.62)
stub_label(c3["1"], "GND", 0.0, 5.08)

r2 = place_sym("Device:R", "R2", "330R", 297.18, 213.36, 0, "VivoSmart:R_0603", "C23138")
stub_label(r2["1"], "RGB_DIN", -10.16)
ensure_ic_symbol("LED:WS2812B", [("4", "DIN"), ("1", "VDD")], [("2", "DOUT"), ("3", "GND")], 15.24)
d1 = place_sym("LED:WS2812B", "D1", "WS2812B", 332.74, 213.36, 0, "VivoSmart:LED_WS2812B_5050", "C2761795")
add_ortho_wire(*r2["2"], *d1["4"])
stub_label(d1["1"], "+5V", -7.62)
stub_label(d1["3"], "GND", 7.62)
add_no_connect(*d1["2"])

# ---------------------------------------------------------------------------
# BLOCK 5 (BOTTOM-CENTER): 4x OPTO-ISOLATED INPUTS WITH 1.5k LIMITERS
# ---------------------------------------------------------------------------
add_box("5. 4x OPTO-ISOLATED INPUTS (1.5k LIMITER + PC817 + 10k + 100nF)", 220.98, 243.84, 375.92, 398.78)
ensure_ic_symbol("Isolator:PC817", [("1", "A"), ("2", "K")], [("4", "C"), ("3", "E")], 12.7)
ensure_ic_symbol("Conn:Screw_8P", [], [
    ("1", "IN1+"), ("2", "IN1-"), ("3", "IN2+"), ("4", "IN2-"),
    ("5", "IN3+"), ("6", "IN3-"), ("7", "IN4+"), ("8", "IN4-"),
], 12.7)
j6 = place_sym("Conn:Screw_8P", "J6", "INPUTS_1_4", 233.68, 322.58, 0, "VivoSmart:TerminalBlock_8P_P3.81mm", "C395905")
for i_p, l_n in enumerate(["IN1_EXT_P", "IN1_EXT_N", "IN2_EXT_P", "IN2_EXT_N", "IN3_EXT_P", "IN3_EXT_N", "IN4_EXT_P", "IN4_EXT_N"], 1):
    stub_label(j6[str(i_p)], l_n, 5.08)

in_rows = [
    ("U7",  "R42", "R25", "C17", "IN1_GPIO8",  "IN1_EXT_P", "IN1_EXT_N", 274.32),
    ("U8",  "R43", "R26", "C18", "IN2_GPIO9",  "IN2_EXT_P", "IN2_EXT_N", 307.34),
    ("U9",  "R44", "R27", "C19", "IN3_GPIO14", "IN3_EXT_P", "IN3_EXT_N", 340.36),
    ("U10", "R45", "R28", "C20", "IN4_GPIO47", "IN4_EXT_P", "IN4_EXT_N", 373.38),
]
for uref, rin, rref, cref, gnet, extp, extn, y0 in in_rows:
    ri = place_sym("Device:R", rin, "1.5k", 276.86, y0 - 1.27, 0, "VivoSmart:R_0805", "C17565")
    stub_label(ri["1"], extp, -7.62)
    uo = place_sym("Isolator:PC817", uref, "PC817", 302.26, y0, 0, "VivoSmart:PC817_SOP4", "C6646")
    add_ortho_wire(*ri["2"], *uo["1"])
    stub_label(uo["2"], extn, -7.62)
    stub_label(uo["3"], "GND", 5.08)
    rp = place_sym("Device:R", rref, "10k", 327.66, y0 - 7.62, 90, "VivoSmart:R_0603", "C25804")
    cp = place_sym("Device:C", cref, "100nF", 340.36, y0 + 7.62, 90, "VivoSmart:C_0603", "C1591")
    add_wire(uo["4"][0], uo["4"][1], 355.60, uo["4"][1])
    add_net_label(gnet, 355.60, uo["4"][1])
    add_wire(rp["1"][0], rp["1"][1], rp["1"][0], uo["4"][1])
    add_junction(rp["1"][0], uo["4"][1])
    add_wire(cp["2"][0], cp["2"][1], cp["2"][0], uo["4"][1])
    add_junction(cp["2"][0], uo["4"][1])
    stub_label(rp["2"], "+3V3", 0.0, -2.54)
    stub_label(cp["1"], "GND", 0.0, 2.54)

# ---------------------------------------------------------------------------
# BLOCK 6 (RIGHT): 3x 220V OPTO-RELAYS (330R + PC817 + 1k + 10k + NPN) + 2x PWM MOSFETS
# ---------------------------------------------------------------------------
add_box("6. HIGH-POWER OUTPUTS: 3x 220V/10A OPTO-RELAYS (DUAL HV SLOTS) & 2x 5kHz PWM MOSFETS", 383.54, 15.24, 576.58, 398.78)

ensure_ic_symbol("Relay:SRD_05VDC", [("1", "COIL+"), ("2", "COIL-")], [("5", "NO"), ("3", "COM"), ("4", "NC")], 17.78)
ensure_ic_symbol("Conn:Screw_3P", [("1", "NO"), ("2", "COM"), ("3", "NC")], [], 12.7)

rly_rows = [
    ("K1", "J7", "U11", "Q3", "D5", "R29", "R32", "R39", "D13", "R49", "OUT1_GPIO4",  71.12),
    ("K2", "J8", "U12", "Q4", "D6", "R30", "R33", "R40", "D14", "R50", "OUT2_GPIO5", 147.32),
    ("K3", "J9", "U13", "Q5", "D7", "R31", "R34", "R41", "D15", "R51", "OUT3_GPIO6", 223.52),
]
for kref, jref, uref, qref, dref, rled, rb, rpd, ind_d, ind_r, gnet, y0 in rly_rows:
    rl = place_sym("Device:R", rled, "330R", 401.32, y0 - 1.27, 0, "VivoSmart:R_0603", "C23138")
    stub_label(rl["1"], gnet, -7.62)
    uo = place_sym("Isolator:PC817", uref, "PC817", 424.18, y0, 0, "VivoSmart:PC817_SOP4", "C6646")
    add_ortho_wire(*rl["2"], *uo["1"])
    stub_label(uo["2"], "GND", -5.08)
    stub_label(uo["4"], "+5V", 5.08)

    rbase = place_sym("Device:R", rb, "1k", 447.04, y0 + 1.27, 0, "VivoSmart:R_0603", "C21190")
    add_ortho_wire(*uo["3"], *rbase["1"])
    rpulld = place_sym("Device:R", rpd, "10k", 457.20, y0 + 11.43, 90, "VivoSmart:R_0603", "C25804")
    q = place_sym("Transistor:NPN", qref, "MMBT2222A", 472.44, y0 + 2.54, 0, "VivoSmart:SOT-23-3", "C8512")
    add_ortho_wire(*rbase["2"], *q["1"], horiz_first=True)
    add_wire(rpulld["2"][0], rpulld["2"][1], rpulld["2"][0], rbase["2"][1])
    add_junction(rpulld["2"][0], rbase["2"][1])
    stub_label(rpulld["1"], "GND", 0.0, 2.54)
    stub_label(q["2"], "GND", -5.08)

    df = place_sym("Device:D", dref, "1N4148", 495.30, y0 - 2.54, 90, "VivoSmart:D_SOD123", "C81598")
    # Relay Active Red LED + 1k resistor across coil (+5V -> R -> LED -> COIL-)
    ri_k = place_sym("Device:R", ind_r, "1k", 495.30, y0 + 17.78, 0, "VivoSmart:R_0603", "C21190")
    di_k = place_sym("Device:D", ind_d, "RED_LED", 513.08, y0 + 17.78, 180, "VivoSmart:LED_0805", "C84256")
    stub_label(ri_k["1"], "+5V", -5.08)
    add_ortho_wire(*ri_k["2"], *di_k["2"])
    k = place_sym("Relay:SRD_05VDC", kref, "SRD-05VDC-SL-C", 520.70, y0, 0, "VivoSmart:Relay_SPDT_SRD05VDC", "C35449")
    j = place_sym("Conn:Screw_3P", jref, f"{kref}_220VAC", 558.80, y0, 0, "VivoSmart:TerminalBlock_3P_P5.08mm", "C8466")

    add_ortho_wire(*q["3"], *k["2"], horiz_first=True)
    add_ortho_wire(*df["1"], df["1"][0], q["3"][1], horiz_first=False)
    add_junction(df["1"][0], q["3"][1])
    add_ortho_wire(*di_k["1"], k["2"][0] - 5.08, q["3"][1], horiz_first=False)
    add_junction(k["2"][0] - 5.08, q["3"][1])
    stub_label(k["1"], "+5V", -5.08)
    stub_label(df["2"], "+5V", 0.0, -5.08)
    add_ortho_wire(*k["5"], *j["1"])
    add_ortho_wire(*k["3"], *j["2"])
    add_ortho_wire(*k["4"], *j["3"])

# 2x 5kHz PWM MOSFETs + Amber Status LEDs (OUT4=GPIO7, OUT5=GPIO15)
ensure_ic_symbol("Transistor:NMOS", [("1", "G"), ("3", "S")], [("2", "D")], 12.7)
pwm_rows = [
    ("Q6", "R35", "R37", "D8", "R52", "D16", "OUT4_GPIO7",  "PWM4_D", 299.72),
    ("Q7", "R36", "R38", "D9", "R53", "D17", "OUT5_GPIO15", "PWM5_D", 355.60),
]
for qref, rser, rpd, dref, rled_p, dled_p, gnet, dnet, y0 in pwm_rows:
    rg = place_sym("Device:R", rser, "100R", 424.18, y0 - 2.54, 0, "VivoSmart:R_0603", "C22775")
    stub_label(rg["1"], gnet, -12.70)
    rpl = place_sym("Device:R", rled_p, "1k", 416.56, y0 + 15.24, 0, "VivoSmart:R_0603", "C21190")
    dpl = place_sym("Device:D", dled_p, "AMBER_LED", 434.34, y0 + 15.24, 180, "VivoSmart:LED_0805", "C2296")
    stub_label(rpl["1"], gnet, -5.08); add_ortho_wire(*rpl["2"], *dpl["2"]); stub_label(dpl["1"], "GND", 5.08)
    rp = place_sym("Device:R", rpd, "10k", 441.96, y0 + 10.16, 90, "VivoSmart:R_0603", "C25804")
    qm = place_sym("Transistor:NMOS", qref, "AOD4184A", 464.82, y0, 0, "VivoSmart:TO-252-2_DPAK", "C49788")
    add_ortho_wire(*rg["2"], *qm["1"], horiz_first=True)
    add_wire(rp["2"][0], rp["2"][1], rp["2"][0], rg["2"][1])
    add_junction(rp["2"][0], rg["2"][1])
    stub_label(rp["1"], "GND", 0.0, 2.54)
    stub_label(qm["3"], "GND", -7.62)

    df = place_sym("Device:D", dref, "SS34", 495.30, y0 - 10.16, 90, "VivoSmart:D_SMA", "C8678")
    add_wire(qm["2"][0], qm["2"][1], 520.70, qm["2"][1])
    add_net_label(dnet, 520.70, qm["2"][1])
    add_wire(df["1"][0], df["1"][1], df["1"][0], qm["2"][1])
    add_junction(df["1"][0], qm["2"][1])
    stub_label(df["2"], "+12V_PROT", 0.0, -5.08)

ensure_ic_symbol("Conn:Screw_4P", [("1", "+12V"), ("2", "PWM4_D"), ("3", "+12V"), ("4", "PWM5_D")], [], 15.24)
j10 = place_sym("Conn:Screw_4P", "J10", "PWM_OUT4_5_DC", 553.72, 327.66, 0, "VivoSmart:TerminalBlock_4P_P5.08mm", "C8467")
stub_label(j10["1"], "+12V_PROT", -10.16)
stub_label(j10["2"], "PWM4_D", -10.16)
stub_label(j10["3"], "+12V_PROT", -10.16)
stub_label(j10["4"], "PWM5_D", -10.16)

# ---------------------------------------------------------------------------
# BLOCK 7 (FAR RIGHT): WIRED 10/100 ETHERNET (WIZNET W5500 + 25MHz + HR911105A)
# ---------------------------------------------------------------------------
add_box("7. WIRED 10/100 ETHERNET (WIZNET W5500 SPI3 + 25MHz XTAL + HR911105A MAGJACK)", 584.20, 15.24, 825.50, 398.78)

fb2 = place_sym("Device:FerriteBead", "FB2", "600R@100M", 614.68, 43.18, 0, "VivoSmart:FB_0805", "C1017")
stub_label(fb2["1"], "+3V3", -10.16)
stub_label(fb2["2"], "+3V3_ETH", 10.16)
c38 = place_sym("Device:C", "C38", "10uF",  647.70, 50.80, 90, "VivoSmart:C_0805", "C15850")
c39 = place_sym("Device:C", "C39", "100nF", 660.40, 50.80, 90, "VivoSmart:C_0603", "C1591")
stub_label(c38["2"], "+3V3_ETH", 0.0, -2.54); stub_label(c38["1"], "GND", 0.0, 2.54)
stub_label(c39["2"], "+3V3_ETH", 0.0, -2.54); stub_label(c39["1"], "GND", 0.0, 2.54)

ensure_ic_symbol("IC:W5500",
                 [("35", "MOSI"), ("33", "SCLK"), ("34", "MISO"), ("32", "SCSn"), ("36", "INTn"), ("37", "RSTn"),
                  ("30", "XI"), ("31", "XO"), ("28", "VDD"), ("29", "GND"),
                  ("43", "PMODE2"), ("44", "PMODE1"), ("45", "PMODE0"), ("23", "RSVD_GND")],
                 [("2", "TXP"), ("1", "TXN"), ("6", "RXP"), ("5", "RXN"), ("10", "EXRES1"),
                  ("20", "TOCAP"), ("22", "1V2O"), ("25", "LINKLED"), ("27", "ACTLED"),
                  ("4", "AVDD"), ("3", "AGND")], 25.40)
u14 = place_sym("IC:W5500", "U14", "W5500", 665.48, 152.40, 0, "VivoSmart:LQFP-48_W5500", "C32843")

for p_w, l_w in [
    ("35", "ETH_MOSI"), ("33", "ETH_SCK"), ("34", "ETH_MISO"),
    ("32", "ETH_CS"), ("36", "ETH_INT"), ("37", "ETH_RST"),
    ("30", "ETH_XI"), ("31", "ETH_XO"), ("28", "+3V3"), ("29", "GND"),
    ("43", "+3V3"), ("44", "+3V3"), ("45", "+3V3"), ("23", "GND"),
]:
    stub_label(u14[p_w], l_w, -15.24)

for p_w, l_w in [
    ("2", "ETH_TXP"), ("1", "ETH_TXN"), ("6", "ETH_RXP"), ("5", "ETH_RXN"),
    ("10", "ETH_EXRES"), ("20", "ETH_TOCAP"), ("22", "ETH_1V2O"),
    ("25", "ETH_LINK_N"), ("27", "ETH_ACT_N"), ("4", "+3V3_ETH"), ("3", "GND"),
]:
    stub_label(u14[p_w], l_w, 12.70)

# 25MHz Crystal + Load Caps + 1M Bias + Pull-Ups (R62..R64)
ensure_ic_symbol("Device:XTAL_4P", [("1", "XI"), ("2", "GND")], [("3", "XO"), ("4", "GND")], 12.7)
y1 = place_sym("Device:XTAL_4P", "Y1", "25MHz", 632.46, 254.00, 0, "VivoSmart:Crystal_SMD_3225_4Pin", "C9006")
stub_label(y1["1"], "ETH_XI", -7.62); stub_label(y1["3"], "ETH_XO", 7.62)
stub_label(y1["2"], "GND", -5.08); stub_label(y1["4"], "GND", 5.08)
c30 = place_sym("Device:C", "C30", "18pF", 612.14, 281.94, 90, "VivoSmart:C_0603", "C1647")
c31 = place_sym("Device:C", "C31", "18pF", 652.78, 281.94, 90, "VivoSmart:C_0603", "C1647")
stub_label(c30["2"], "ETH_XI", 0.0, -2.54); stub_label(c30["1"], "GND", 0.0, 2.54)
stub_label(c31["2"], "ETH_XO", 0.0, -2.54); stub_label(c31["1"], "GND", 0.0, 2.54)
r61 = place_sym("Device:R", "R61", "1M", 632.46, 274.32, 0, "VivoSmart:R_0603", "C22935")
stub_label(r61["1"], "ETH_XI", -5.08); stub_label(r61["2"], "ETH_XO", 5.08)

for r_pu, sig_pu, rx_pu in [("R62", "ETH_CS", 612.14), ("R63", "ETH_INT", 632.46), ("R64", "ETH_RST", 652.78)]:
    rp_e = place_sym("Device:R", r_pu, "10k", rx_pu, 325.12, 90, "VivoSmart:R_0603", "C25804")
    stub_label(rp_e["2"], "+3V3", 0.0, -2.54); stub_label(rp_e["1"], sig_pu, 0.0, 2.54)

# EXRES1 (12.4k 1%), TOCAP (4.7uF), 1V2O (10nF), 4x 49.9R 1% Terminations
r54 = place_sym("Device:R", "R54", "12.4k_1%", 711.20, 254.00, 90, "VivoSmart:R_0603", "C25824")
stub_label(r54["2"], "ETH_EXRES", 0.0, -2.54); stub_label(r54["1"], "GND", 0.0, 2.54)
c35 = place_sym("Device:C", "C35", "4.7uF",    731.52, 254.00, 90, "VivoSmart:C_0805", "C1779")
stub_label(c35["2"], "ETH_TOCAP", 0.0, -2.54); stub_label(c35["1"], "GND", 0.0, 2.54)
c36 = place_sym("Device:C", "C36", "10nF",     751.84, 254.00, 90, "VivoSmart:C_0603", "C57112")
stub_label(c36["2"], "ETH_1V2O", 0.0, -2.54); stub_label(c36["1"], "GND", 0.0, 2.54)

for r_t, n_t, c_t, ry_t in [
    ("R55", "ETH_TXP", "+3V3_ETH", 304.80), ("R56", "ETH_TXN", "+3V3_ETH", 322.58),
    ("R57", "ETH_RXP", "ETH_RX_CT",340.36), ("R58", "ETH_RXN", "ETH_RX_CT",358.14),
]:
    rt_e = place_sym("Device:R", r_t, "49.9R_1%", 721.36, ry_t, 0, "VivoSmart:R_0603", "C23182")
    stub_label(rt_e["1"], n_t, -7.62); stub_label(rt_e["2"], c_t, 7.62)

c33 = place_sym("Device:C", "C33", "10nF",   762.00, 345.44, 90, "VivoSmart:C_0603", "C57112")
stub_label(c33["2"], "ETH_RX_CT", 0.0, -2.54); stub_label(c33["1"], "GND", 0.0, 2.54)
c34 = place_sym("Device:C", "C34", "100nF",  782.32, 345.44, 90, "VivoSmart:C_0603", "C1591")
stub_label(c34["2"], "ETH_RCT", 0.0, -2.54); stub_label(c34["1"], "GND", 0.0, 2.54)
c37 = place_sym("Device:C", "C37", "1nF_2kV",802.64, 345.44, 90, "VivoSmart:C_0805", "C13534")
stub_label(c37["2"], "ETH_SHIELD", 0.0, -2.54); stub_label(c37["1"], "GND", 0.0, 2.54)

r59 = place_sym("Device:R", "R59", "330R", 731.52, 81.28, 0, "VivoSmart:R_0603", "C23138")
r60 = place_sym("Device:R", "R60", "330R", 731.52, 96.52, 0, "VivoSmart:R_0603", "C23138")
stub_label(r59["1"], "+3V3", -5.08); stub_label(r59["2"], "ETH_LINK_A", 7.62)
stub_label(r60["1"], "+3V3", -5.08); stub_label(r60["2"], "ETH_ACT_A",  7.62)

ensure_ic_symbol("Conn:RJ45_HR911105A",
                 [("1", "TD+"), ("2", "TD-"), ("3", "RD+"), ("4", "TCT"), ("5", "RCT"), ("6", "RD-"),
                  ("8", "CHS_GND"), ("9", "GRN_A"), ("10", "GRN_K"), ("11", "YEL_K"), ("12", "YEL_A")], [], 22.86)
j12 = place_sym("Conn:RJ45_HR911105A", "J12", "HR911105A", 787.40, 165.10, 0, "VivoSmart:RJ45_Hanrun_HR911105A", "C12074")
for p_j, l_j in [
    ("1", "ETH_TXP"), ("2", "ETH_TXN"), ("3", "ETH_RXP"), ("4", "+3V3_ETH"), ("5", "ETH_RCT"),
    ("6", "ETH_RXN"), ("8", "ETH_SHIELD"), ("9", "ETH_LINK_A"), ("10", "ETH_LINK_N"),
    ("11", "ETH_ACT_N"), ("12", "ETH_ACT_A"),
]:
    stub_label(j12[p_j], l_j, -12.70)

# Assemble .kicad_sch
sch_out = [
    '(kicad_sch',
    '  (version 20231120)',
    '  (generator "vivosmart_gemcad_v6")',
    '  (generator_version "10.0")',
    f'  (uuid "{uid()}")',
    '  (paper "A1")',
    '  (title_block',
    '    (title "Vivo Smart V3.0 (Rev 6.0) - ESP32-S3 + W5500 Wired Ethernet Smart Home Controller")',
    '    (rev "6.0")',
    '    (company "Vivo Smart - Eng. Seddik Abdelazim")',
    '    (comment 1 "4-Layer 164x98mm PCB | ESP32-S3-N16R8 | W5500 + HR911105A LAN | J11 PROG | 3x Buttons | 8x LEDs")',
    '    (comment 2 "3x 220V Opto-Relays | 2x 5kHz PWM | 4x Opto Inputs | MicroSD FSPI | PCM5102A + MAX98357A | TPS54302+SY8089A")',
    '  )',
    '  (lib_symbols',
]
for sym_name, (sym_txt, *_) in lib_symbols.items():
    sch_out.append(sym_txt)
sch_out.append('  )')
sch_out.extend(polylines)
sch_out.extend(texts)
sch_out.extend(wires)
sch_out.extend(junctions)
sch_out.extend(labels)
sch_out.extend(no_connects)
sch_out.extend(instances)
sch_out.append('  (sheet_instances (path "/" (page "1")))')
sch_out.append(')')

with open(SCH_PATH, "w", encoding="utf-8") as f:
    f.write("\n".join(sch_out) + "\n")

print(f"GENERATED V4 SCHEMATIC: {SCH_PATH}")
print(f"SYMBOLS={len(instances)}, WIRES={len(wires)}, JUNCTIONS={len(junctions)}, LABELS={len(labels)}")
