# Writes led/, a KiCad 9 board for blit's tests: an iCE40 HX8K in a BGA and an
# STM32G030, an LED on each, a signal between them, a UART to a header
# through a resistor. The schematic is written here (sheet.py); the board is
# laid out by KiCad's own Python (pcbnew), with KiCad's footprints.
# (python3 led.py OUT, where KiCad 9 and its libraries are)
import sys, json, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from sheet import *
OUT = sys.argv[1]; NAME = OUT + '/led'
os.makedirs(OUT, exist_ok=True)
ROOT = U()
R0603, LED0603 = 'Resistor_SMD:R_0603_1608Metric', 'LED_SMD:LED_0603_1608Metric'
BGA = 'Package_BGA:BGA-121_9.0x9.0mm_Layout11x11_P0.8mm_Ball0.4mm_Pad0.35mm_NSMD'
s = Sheet(ROOT, '/' + ROOT, 'led')
pw = [0]
def power(name, p, rot=0):
    pw[0] += 1
    return s.sym('power:' + name, '#PWR%02d' % pw[0], name, p[0], p[1], rot)

fpga = 'FPGA_Lattice:ICE40HX8K-BG121'
u1 = s.sym(fpga, 'U1', 'ICE40HX8K-BG121', 149.86, 81.28, unit=1, footprint=BGA, away=43.18)
u5 = s.sym(fpga, 'U1', 'ICE40HX8K-BG121', 215.9, 81.28, unit=5, footprint=BGA, away=27.94)
u2 = s.sym('MCU_ST_STM32G0:STM32G030F6Px', 'U2', 'STM32G030F6Px', 91.44, 127, footprint='Package_SO:TSSOP-20_4.4x6.5mm_P0.65mm', away=30.48)
# The FPGA's LED: ball A11, a resistor, the LED to ground.
r1 = s.sym('Device:R', 'R1', '330', 111.76, u1['A11'][1], 90, footprint=R0603)
d1 = s.sym('Device:LED', 'D1', 'green', 96.52, u1['A11'][1], footprint=LED0603)
s.wire(u1['A11'], max(r1.values())); s.label('label', 'LED_FPGA', (121.92, u1['A11'][1]))
s.wire(min(r1.values()), d1['2']); power('GND', d1['1'], 270)
# Its UART: ball B9, a resistor, the header.
r3 = s.sym('Device:R', 'R3', '100', 111.76, u1['B9'][1], 90, footprint=R0603)
j1 = s.sym('Connector_Generic:Conn_01x03', 'J1', 'HOST', 66.04, u1['B9'][1] + 2.54, 0, 'y', footprint='Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical')
s.wire(u1['B9'], max(r3.values())); s.label('label', 'UART_TX', (121.92, u1['B9'][1]))
s.wire(min(r3.values()), j1['1']); s.label('label', 'HOST_RX', (81.28, u1['B9'][1]))
s.wire(j1['2'], (78.74, j1['2'][1])); power('+3V3', (78.74, j1['2'][1]), 270)
s.wire(j1['3'], (76.2, j1['3'][1])); power('GND', (76.2, j1['3'][1]), 0)
# The MCU's LED (PA4), and the signal between the two chips (ball C9, PA5).
r2 = s.sym('Device:R', 'R2', '330', 129.54, u2['11'][1], 90, footprint=R0603)
d2 = s.sym('Device:LED', 'D2', 'red', 144.78, u2['11'][1], 180, footprint=LED0603)
s.wire(u2['11'], min(r2.values())); s.label('label', 'LED_MCU', (118.11, u2['11'][1]))
s.wire(max(r2.values()), d2['2']); power('GND', d2['1'], 90)
s.wire(u2['12'], (127, u2['12'][1])); s.label('label', 'IRQ', (121.92, u2['12'][1]))
s.wire(u1['C9'], (121.92, u1['C9'][1])); s.label('label', 'IRQ', (124.46, u1['C9'][1]))
# Power.
power('+3V3', u1['D6']); power('+3V3', u2['4']); power('GND', u2['5']); power('GND', u5['E5'])
for n in ('L11', 'B10', 'D4'): power('+3V3', u5[n])
open(NAME + '.kicad_sch', 'w').write(s.text([['sheet_instances', ['path', Q('/'), ['page', Q('1')]]], ['embedded_fonts', 'no']]))
subprocess.run(['kicad-cli', 'sch', 'export', 'netlist', '-o', NAME + '.net', NAME + '.kicad_sch'], check=True)

import pcbnew  # noqa: E402
mm = pcbnew.FromMM
at = lambda x, y: pcbnew.VECTOR2I(mm(x), mm(y))
net = parse(open(NAME + '.net').read())[0]
b = pcbnew.NewBoard(NAME + '.kicad_pcb')
nets = {}
for n in find(first(net, 'nets'), 'net'):
    name = first(n, 'name')[1]
    b.Add(pcbnew.NETINFO_ITEM(b, name))
    for k in find(n, 'node'): nets[first(k, 'ref')[1], first(k, 'pin')[1]] = name
where = {'U1': (120, 90, 0), 'U2': (120, 104, 90), 'R1': (111, 84, 0), 'D1': (105.5, 84, 0), 'R3': (111, 88, 0), 'J1': (101, 88, 0), 'R2': (127.5, 97.5, 0), 'D2': (132, 97.5, 180)}
parts = {}
for c in find(first(net, 'components'), 'comp'):
    ref, (lib, fp) = first(c, 'ref')[1], first(c, 'footprint')[1].split(':')
    f = pcbnew.FootprintLoad('/usr/share/kicad/footprints/' + lib + '.pretty', fp)
    f.SetFPID(pcbnew.LIB_ID(lib, fp)); f.SetReference(ref); f.SetValue(first(c, 'value')[1])
    x, y, turn = where[ref]
    f.SetPosition(at(x, y)); f.SetOrientationDegrees(turn)
    f.SetPath(pcbnew.KIID_PATH('/' + first(first(c, 'tstamps'), 'x')[1] if first(first(c, 'tstamps') or [], 'x') else '/' + first(c, 'tstamps')[1]))
    b.Add(f); parts[ref] = f
    for p in f.Pads():
        n = nets.get((ref, p.GetNumber()))
        if n: p.SetNet(b.FindNet(n))
pad = lambda ref, n: next(p for p in parts[ref].Pads() if p.GetNumber() == n)
def track(n, layer, *pts):
    for p, q in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(b); t.SetStart(p); t.SetEnd(q); t.SetWidth(mm(0.15)); t.SetLayer(layer); t.SetNet(b.FindNet(n)); b.Add(t)
def via(n, p):
    v = pcbnew.PCB_VIA(b); v.SetPosition(p); v.SetWidth(mm(0.4)); v.SetDrill(mm(0.2)); v.SetNet(b.FindNet(n)); b.Add(v)
def way(n, a, c, *mid): track(n, pcbnew.F_Cu, pad(*a).GetPosition(), *[at(*m) for m in mid], pad(*c).GetPosition())
way('/LED_FPGA', ('U1', 'A11'), ('R1', '2'), (124, 84), (111.9, 84))
way(nets['R1', '1'], ('R1', '1'), ('D1', '2'))
way('/UART_TX', ('U1', 'B9'), ('R3', '2'), (122, 86.4), (122, 85), (114, 85), (114, 88))
way('/HOST_RX', ('R3', '1'), ('J1', '1'))
way('/LED_MCU', ('U2', '11'), ('R2', '1'), (122.925, 97.5))
way(nets['R2', '2'], ('R2', '2'), ('D2', '2'))
# IRQ goes under the board: out of the BGA by a via, back up beside the MCU.
c9, pa5 = pad('U1', 'C9').GetPosition(), pad('U2', '12').GetPosition()
track('/IRQ', pcbnew.F_Cu, c9, c9 + at(0.4, 0.4)); via('/IRQ', c9 + at(0.4, 0.4))
track('/IRQ', pcbnew.B_Cu, c9 + at(0.4, 0.4), at(126, 91.2), at(126, 98), at(122.275, 99.2)); via('/IRQ', at(122.275, 99.2)); track('/IRQ', pcbnew.F_Cu, at(122.275, 99.2), pa5)
for (x0, y0), (x1, y1) in (((97, 79), (138, 79)), ((138, 79), (138, 111)), ((138, 111), (97, 111)), ((97, 111), (97, 79))):
    e = pcbnew.PCB_SHAPE(b, pcbnew.SHAPE_T_SEGMENT); e.SetStart(at(x0, y0)); e.SetEnd(at(x1, y1)); e.SetLayer(pcbnew.Edge_Cuts); e.SetWidth(mm(0.1)); b.Add(e)
z = pcbnew.ZONE(b); z.SetLayer(pcbnew.B_Cu); z.SetNet(b.FindNet('GND'))
o = z.Outline(); o.NewOutline()
for x, y in ((97.5, 79.5), (137.5, 79.5), (137.5, 110.5), (97.5, 110.5)): o.Append(mm(x), mm(y))
b.Add(z); b.BuildConnectivity(); pcbnew.ZONE_FILLER(b).Fill(b.Zones())
pcbnew.SaveBoard(NAME + '.kicad_pcb', b)
open(NAME + '.kicad_pro', 'w').write(json.dumps({"meta": {"filename": "led.kicad_pro", "version": 3}, "sheets": [[ROOT, "Root"]]}, indent=2) + '\n')
if os.path.exists(NAME + '.kicad_prl'): os.remove(NAME + '.kicad_prl')
