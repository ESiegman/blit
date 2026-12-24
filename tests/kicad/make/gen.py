# Writes a KiCad 9 project (board.kicad_pro, board.kicad_sch, sensor.kicad_sch)
# with symbols copied from KiCad's own libraries, for blit's tests.
import sys, json, os  # (python3 gen.py OUT, where KiCad 9's symbol libraries are; board.net: kicad-cli sch export netlist)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from sheet import *
OUT = sys.argv[1]
ROOT = U(); SHEET = U()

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
