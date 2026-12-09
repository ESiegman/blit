# Writes a KiCad 9 project (board.kicad_pro, board.kicad_sch, sensor.kicad_sch)
# with symbols copied from KiCad's own libraries, for blit's tests.
import sys, uuid, json, math, os  # (python3 gen.py OUT, where KiCad 9's symbol libraries are; board.net: kicad-cli sch export netlist)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from sx import *
LIB = '/usr/share/kicad/symbols/'
OUT = sys.argv[1]
U = lambda: Q(str(uuid.uuid5(uuid.NAMESPACE_URL, 'blit-kicad-%d' % next(_n))))
import itertools; _n = itertools.count()
ROOT = U(); SHEET = U()
_libs = {}
def libsym(lib_id):
    lib, name = lib_id.split(':')
    if lib not in _libs: _libs[lib] = {s[1]: s for s in find(parse(open(LIB + lib + '.kicad_sym').read())[0], 'symbol')}
    syms = _libs[lib]; s = syms[name]
    ext = first(s, 'extends')
    if ext:  # flattened: the parent's units, the child's properties
        p = syms[ext[1]]
        out = ['symbol', Q(lib_id)]
        for e in p[2:]:
            if isinstance(e, list) and e[0] == 'property': continue
            if isinstance(e, list) and e[0] == 'symbol': out.append(['symbol', Q(e[1].replace(ext[1], name, 1))] + e[2:]); continue
            out.append(e)
        props = [e for e in s if isinstance(e, list) and e[0] == 'property']
        i = next(k for k, e in enumerate(out) if isinstance(e, list) and e[0] == 'symbol')
        return out[:i] + props + out[i:]
    return ['symbol', Q(lib_id)] + s[2:]
def pins_of(lib_id):
    s = libsym(lib_id); r = {}
    for u in find(s, 'symbol'):
        for p in find(u, 'pin'):
            at = first(p, 'at'); r.setdefault(first(p, 'number')[1], (float(at[1]), float(at[2])))
    return r
def place(px, py, X, Y, rot, mirror):
    a = math.radians(rot)  # (turned, then mirrored, as kicad-cli's netlist shows)
    rx, ry = px * math.cos(a) - py * math.sin(a), px * math.sin(a) + py * math.cos(a)
    if mirror == 'x': ry = -ry
    if mirror == 'y': rx = -rx
    return (round(X + rx, 2), round(Y - ry, 2))
def eff(): return ['effects', ['font', ['size', '1.27', '1.27']]]
def heff(): return ['effects', ['font', ['size', '1.27', '1.27']], ['hide', 'yes']]
def num(v): return ('%.2f' % v).rstrip('0').rstrip('.')
class Sheet:
    def __init__(s, uid, path):
        s.uid, s.path, s.items, s.used = uid, path, [], []
    def sym(s, lib_id, ref, value, X, Y, rot=0, mirror=None):
        if lib_id not in s.used: s.used.append(lib_id)
        e = ['symbol', ['lib_id', Q(lib_id)], ['at', num(X), num(Y), str(rot)]]
        if mirror: e.append(['mirror', mirror])
        e += [['unit', '1'], ['exclude_from_sim', 'no'], ['in_bom', 'yes'], ['on_board', 'yes'], ['dnp', 'no'], ['uuid', U()],
              ['property', Q('Reference'), Q(ref), ['at', num(X), num(Y - 5), '0'], heff() if ref.startswith('#') else eff()],
              ['property', Q('Value'), Q(value), ['at', num(X), num(Y + 5), '0'], eff()],
              ['property', Q('Footprint'), Q(''), ['at', num(X), num(Y), '0'], heff()],
              ['property', Q('Datasheet'), Q('~'), ['at', num(X), num(Y), '0'], heff()]]
        pins = pins_of(lib_id)
        for n in pins: e.append(['pin', Q(n), ['uuid', U()]])
        e.append(['instances', ['project', Q('board'), ['path', Q(s.path), ['reference', Q(ref)], ['unit', '1']]]])
        s.items.append(e)
        return {n: place(px, py, X, Y, rot, mirror) for n, (px, py) in pins.items()}
    def wire(s, *pts):
        for a, b in zip(pts, pts[1:]):
            s.items.append(['wire', ['pts', ['xy', num(a[0]), num(a[1])], ['xy', num(b[0]), num(b[1])]], ['stroke', ['width', '0'], ['type', 'default']], ['uuid', U()]])
    def label(s, kind, name, p, rot=0):
        e = [kind, Q(name)]
        if kind != 'label': e.append(['shape', 'bidirectional' if kind == 'hierarchical_label' else 'input'])
        e += [['at', num(p[0]), num(p[1]), str(rot)], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'left', 'bottom'] if kind == 'label' else ['justify', 'right']], ['uuid', U()]]
        s.items.append(e)
    def junction(s, p): s.items.append(['junction', ['at', num(p[0]), num(p[1])], ['diameter', '0'], ['color', '0', '0', '0', '0'], ['uuid', U()]])
    def nc(s, p): s.items.append(['no_connect', ['at', num(p[0]), num(p[1])], ['uuid', U()]])
    def text(s, extra):
        # Wires split where a junction is on their middle, as KiCad saves them.
        js = [(float(first(j, 'at')[1]), float(first(j, 'at')[2])) for j in s.items if j[0] == 'junction']
        out = []
        for e in s.items:
            if e[0] != 'wire': out.append(e); continue
            pts = first(e, 'pts'); a = (float(pts[1][1]), float(pts[1][2])); b = (float(pts[2][1]), float(pts[2][2]))
            cuts = [a] + sorted([j for j in js if j != a and j != b and min(a[0], b[0]) <= j[0] <= max(a[0], b[0]) and min(a[1], b[1]) <= j[1] <= max(a[1], b[1])
                                 and abs((b[0] - a[0]) * (j[1] - a[1]) - (b[1] - a[1]) * (j[0] - a[0])) < 1e-6], key=lambda j: abs(j[0] - a[0]) + abs(j[1] - a[1])) + [b]
            for p, q in zip(cuts, cuts[1:]):
                out.append(['wire', ['pts', ['xy', num(p[0]), num(p[1])], ['xy', num(q[0]), num(q[1])]], ['stroke', ['width', '0'], ['type', 'default']], ['uuid', U()]])
        s.items = out
        doc = ['kicad_sch', ['version', '20250114'], ['generator', Q('eeschema')], ['generator_version', Q('9.0')], ['uuid', s.uid], ['paper', Q('A4')],
               ['lib_symbols'] + [libsym(l) for l in s.used]] + s.items + extra
        return dump(doc) + '\n'
pw = [0]
def power(sh, name, p, rot=0):
    pw[0] += 1
    return sh.sym('power:' + name, '#PWR%02d' % pw[0], name, p[0], p[1], rot)

root = Sheet(ROOT, '/' + ROOT)
u1 = root.sym('MCU_ST_STM32F1:STM32F103C8Tx', 'U1', 'STM32F103C8Tx', 127, 101.6)
# PC13: a resistor turned 90 degrees, a bent wire to an LED, its cathode to ground; a label on the wire's middle.
r1 = root.sym('Device:R', 'R1', '1k', 96.52, 86.36, 90)
root.wire(u1['2'], r1['2'])
root.label('label', 'STATUS_LED', (104.14, 86.36))
d1 = root.sym('Device:LED', 'D1', 'LED', 85.09, 93.98, 90)
root.wire(r1['1'], (d1['2'][0], r1['1'][1]), d1['2'])
power(root, 'GND', d1['1'])
# PA5: a resistor turned and mirrored.
r2 = root.sym('Device:R', 'R2', '1k', 152.4, 81.28, 90, 'x')
root.wire(u1['15'], r2['1'])
root.wire(r2['2'], (162.56, 81.28)); root.label('label', 'LED2', (162.56, 81.28))
# The UART: labels, the TX and RX names crossed on purpose (PA9 is the TX).
root.wire(u1['30'], (154.94, u1['30'][1])); root.label('label', 'UART_RX', (154.94, u1['30'][1]))
root.wire(u1['31'], (154.94, u1['31'][1])); root.label('label', 'UART_TX', (154.94, u1['31'][1]))
j1 = root.sym('Connector_Generic:Conn_01x03', 'J1', 'UART', 187.96, 91.44)
root.wire(j1['1'], (172.72, j1['1'][1])); root.label('label', 'UART_RX', (172.72, j1['1'][1]))
root.wire(j1['2'], (172.72, j1['2'][1])); root.label('label', 'UART_TX', (172.72, j1['2'][1]))
root.wire(j1['3'], (172.72, j1['3'][1])); power(root, 'GND', (172.72, j1['3'][1]))
# SWD: straight wires to a connector; its third pin to ground through a T.
j2 = root.sym('Connector_Generic:Conn_01x03', 'J2', 'SWD', 187.96, 106.68)
root.wire(u1['34'], j2['1']); root.wire(u1['37'], j2['2'])
root.wire(j2['3'], (165.1, j2['3'][1]))
root.wire((175.26, j2['3'][1] + 5.08), (175.26, j2['3'][1])); root.junction((175.26, j2['3'][1]))
power(root, 'GND', (175.26, j2['3'][1] + 5.08))
# PB0: marked not connected. PB6: a global label. PB7: to the sensor sheet's pin.
root.nc(u1['18'])
root.wire(u1['42'], (99.06, u1['42'][1])); root.label('global_label', 'SCL', (99.06, u1['42'][1]), 180)
sheet_pin = (86.36, u1['43'][1])
root.wire(sheet_pin, u1['43'])
# Power: a rail over the VDD pins (junctions where they drop to it), +3V3 at its corner;
# the VSS pins (stacked, two of them hidden) to ground, VSSA to a ground of its own.
top = 55.88
root.wire((u1['1'][0], top), (u1['9'][0], top))
for n in ('1', '24', '36', '48', '9'):
    root.wire((u1[n][0], top), u1[n])
    if n not in ('9',): root.junction((u1[n][0], top))
power(root, '+3V3', (u1['1'][0], top - 2.54)); root.wire((u1['1'][0], top - 2.54), (u1['1'][0], top))
power(root, 'GND', (127, 147.32)); root.wire((127, 147.32), u1['23'])
power(root, 'GND', (u1['8'][0], 147.32)); root.wire((u1['8'][0], 147.32), u1['8'])

sens = Sheet(SHEET, '/' + ROOT + '/' + SHEET)
j3 = sens.sym('Connector_Generic:Conn_01x03', 'J3', 'I2C sensor', 127, 76.2)
sens.wire(j3['1'], (114.3, j3['1'][1])); sens.label('global_label', 'SCL', (114.3, j3['1'][1]), 180)
sens.wire(j3['2'], (114.3, j3['2'][1])); sens.label('hierarchical_label', 'SDA', (114.3, j3['2'][1]), 180)
power(sens, '+3V3', j3['3'])

sheet = ['sheet', ['at', '60.96', '106.68'], ['size', '25.4', '12.7'], ['fields_autoplaced', 'yes'], ['stroke', ['width', '0.1524'], ['type', 'solid']], ['fill', ['color', '0', '0', '0', '0.0000']], ['uuid', SHEET],
         ['property', Q('Sheetname'), Q('sensor'), ['at', '60.96', '105.97', '0'], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'left', 'bottom']]],
         ['property', Q('Sheetfile'), Q('sensor.kicad_sch'), ['at', '60.96', '119.96', '0'], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'left', 'top']]],
         ['pin', Q('SDA'), 'bidirectional', ['at', num(sheet_pin[0]), num(sheet_pin[1]), '0'], ['uuid', U()], ['effects', ['font', ['size', '1.27', '1.27']], ['justify', 'right']]],
         ['instances', ['project', Q('board'), ['path', Q('/' + ROOT), ['page', Q('2')]]]]]
os.makedirs(OUT, exist_ok=True)
open(OUT + '/board.kicad_sch', 'w').write(root.text([sheet, ['sheet_instances', ['path', Q('/'), ['page', Q('1')]]], ['embedded_fonts', 'no']]))
open(OUT + '/sensor.kicad_sch', 'w').write(sens.text([['embedded_fonts', 'no']]))
open(OUT + '/board.kicad_pro', 'w').write(json.dumps({"meta": {"filename": "board.kicad_pro", "version": 3}, "sheets": [[ROOT, "Root"], [SHEET, "sensor"]]}, indent=2) + '\n')
