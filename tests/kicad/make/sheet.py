# A KiCad 9 schematic's sheets written from parts, wires and labels, with
# symbols copied from KiCad's own libraries (where KiCad 9 is installed).
# What gen.py and led.py make tests/kicad's projects with.
import uuid, math, itertools
from sx import *
LIB = '/usr/share/kicad/symbols/'
_n = itertools.count()
U = lambda: Q(str(uuid.uuid5(uuid.NAMESPACE_URL, 'blit-kicad-%d' % next(_n))))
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
def pins_of(lib_id, unit=1):
    s = libsym(lib_id); r = {}
    for u in find(s, 'symbol'):
        if int(u[1].rsplit('_', 2)[1]) not in (0, unit): continue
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
    def __init__(s, uid, path, project='board'):
        s.uid, s.path, s.project, s.items, s.used = uid, path, project, [], []
    def sym(s, lib_id, ref, value, X, Y, rot=0, mirror=None, unit=1, footprint='', away=5):
        if lib_id not in s.used: s.used.append(lib_id)
        e = ['symbol', ['lib_id', Q(lib_id)], ['at', num(X), num(Y), str(rot)]]
        if mirror: e.append(['mirror', mirror])
        e += [['unit', str(unit)], ['exclude_from_sim', 'no'], ['in_bom', 'yes'], ['on_board', 'yes'], ['dnp', 'no'], ['uuid', U()],
              ['property', Q('Reference'), Q(ref), ['at', num(X), num(Y - away), '0'], heff() if ref.startswith('#') else eff()],
              ['property', Q('Value'), Q(value), ['at', num(X), num(Y + away), '0'], eff()],
              ['property', Q('Footprint'), Q(footprint), ['at', num(X), num(Y), '0'], heff()],
              ['property', Q('Datasheet'), Q('~'), ['at', num(X), num(Y), '0'], heff()]]
        pins = pins_of(lib_id, unit)
        for n in pins: e.append(['pin', Q(n), ['uuid', U()]])
        e.append(['instances', ['project', Q(s.project), ['path', Q(s.path), ['reference', Q(ref)], ['unit', str(unit)]]]])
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

