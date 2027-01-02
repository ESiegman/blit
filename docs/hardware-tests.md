# Hardware from Lua, and hardware tests

A script that flashes a board, talks to it, measures it and checks what came, run in the Tests tab on every board you have.

**Out of the box**: name a file `something.hw.lua`, write a test in it, and
the [Tests tab](build-and-test.md#tests) lists it once for each run
configuration with a board. Arm hardware for scripts (`\ h h a`), press
Enter on the test, and it runs. The same functions work in `init.lua` and
plugins.

```lua
local hw = blit.hardware

hw.test("sleeps under 5 mA", function(t)
  t:flash()                               -- built and flashed, if it is not on it already
  local port = t:serial()
  t:reset()
  port:expect("ready")                    -- fails if it does not say so in 5 s
  port:write("sleep\n")
  local current = t:power():measure(1000) -- a second of the power meter
  t:limit("asleep", current.mean, { max = t.values.asleep, unit = "uA" })
end)
```

On this page: [Boards and their benches](#boards-and-their-benches) · [Writing a test](#writing-a-test) · [Running them](#running-them) · [Serial ports](#serial-ports) · [Instruments](#instruments) · [Power](#power) · [CAN](#can) · [USB power](#usb-power) · [In init.lua](#in-initlua) · [Only while armed](#only-while-armed)

## Boards and their benches

A test says nothing about which board it is on. That is in
`.blit/run.json`, where each run configuration's `board` has its probe,
chip and port (see [The board](embedded.md#the-board-probe-and-port)), and
`bench` what is connected to it:

```json
{ "configurations": [
  { "name": "nucleo", "program": "build/nucleo.elf", "board": {
      "chip": "STM32F411CEUx", "flash": "probe-rs", "serial": { "port": "/dev/ttyACM0" },
      "bench": { "power": "ppk2", "can": "can0", "usb_power": "uhubctl:1-1.4:2",
                 "instruments": { "supply": "192.168.1.50" }, "values": { "asleep": 5000 } } } },
  { "name": "feather", "program": "build/feather.elf", "board": {
      "chip": "nRF52840_xxAA", "flash": "jlink", "serial": { "port": "/dev/ttyACM1" },
      "bench": { "power": { "meter": "scpi", "address": "192.168.1.51", "query": "MEAS:CURR?" },
                 "values": { "asleep": 900 } } } }
] }
```

| On the bench | What it is |
| --- | --- |
| `power` | the meter on its supply: `"ppk2"`, or an object (see [Power](#power)) |
| `can` | its CAN bus: `"can0"`, `"slcan:/dev/ttyACM2"`, or `{"bus": "can0", "dbc": "car.dbc"}` (a DBC or KCD file; `"network"`: which bus of a KCD file with several) |
| `usb_power` | the switched USB port it is plugged into: `"uhubctl:1-1.4:2"`, or two commands (see [USB power](#usb-power)) |
| `instruments` | SCPI instruments by a name of yours, each with its address as [the instrument tabs](embedded.md#bench-instruments-scpi) take it |
| `values` | what differs from board to board: limits, pins, names. The test reads them as `t.values` |

A test that asks for something its board's bench does not have is skipped
on that board, and passes or fails on the others.

## Writing a test

`blit.hardware.test(name, options, function(t) ... end)`; the options may be
left out. `timeout` is how long it may take (300000 ms), and `boards` the
run configurations it is for (`{ "nucleo" }`; on the others it is skipped).

`t` is the board, and has these:

| | |
| --- | --- |
| `t:flash({force =, timeout =})` | builds the run configuration's program if it is not current, and flashes it as "Flash the board" does; nothing is written when the board has it already, unless `force` |
| `t:reset()`, `t:halt()`, `t:resume()` | through the tool the board is flashed with (OpenOCD, pyOCD and J-Link can halt a core and let it go on, probe-rs cannot). What the serial port had said before a reset is forgotten |
| `t:serial({baud =})` | its serial port, open (see [Serial ports](#serial-ports)); the same one each time |
| `t:read(at, count, {bits =})` | its memory while it runs, at an address or a variable's name: a number, or with a count a list. `bits` is 8, 16 or 32 |
| `t:write(at, values, {bits =})` | a number, or a list of up to 256, written there |
| `t:power()`, `t:can()`, `t:instrument(name)`, `t:supply(name)` | what is on its bench |
| `t:usb_power(on)`, `t:power_cycle(ms)` | its USB port switched; off for `ms` (500), then on |
| `t.name`, `t.chip`, `t.port`, `t.baud`, `t.elf`, `t.tool`, `t.values` | what `.blit/run.json` says of it |

and to check what came:

| | |
| --- | --- |
| `t:check(ok, why)` | fails the test unless `ok` |
| `t:equal(got, want, what)` | fails it unless they are equal; the failure shows both |
| `t:limit(name, value, {min =, max =, unit =})` | keeps the figure with the test and fails it if it is out of its limits; the test goes on to its end. Without limits it only keeps the figure |
| `t:skip(why)` | leaves the rest out: the test is skipped |
| `t:log(...)` | a line kept with the test |

Anything that goes wrong (a flash that fails, a port that is not there, a
line that does not come) is an error, which fails the test at its line. What a test
opened is closed when it ends, however it ends: a meter that powered
the board stops. Memory is read and written through probe-rs, OpenOCD, pyOCD, STM32CubeProgrammer or
J-Link Commander, whichever the board is flashed with; a board whose own
tool cannot (esptool) uses OpenOCD if it names a probe.

A file runs from its top each time, so tests can be made in a loop
(`for _, pin in ipairs(pins) do hw.test("pin " .. pin, ...) end`); those
are listed once the file has run.

## Running them

The tests are in the [Tests tab](build-and-test.md#tests) under
`tests/boot.hw.lua (nucleo)`, `tests/boot.hw.lua (feather)`, and have a mark
in the file beside each, for all the boards. Enter runs one or a heading's, `f` the failed ones
again, `u` one many times until it fails, `s` stops the run, and `v` shows a failure. They run one after another. A failure is
also a problem at its line, under "Hardware tests".

Because they write to a board, "Run the tests" leaves them out where the
project has other tests too, and a save never runs them. They need
the folder [trusted](plugins.md#trusting-a-folder).

`m`, or **Show what the hardware tests measured** (`\ h h m`), opens a page with a
column for each board: how each test went, each figure with its limits
(one that is out of them in red), and under that what each test logged.

## Serial ports

`t:serial()`, or `blit.hardware.serial("/dev/ttyACM0", { baud = 115200 })`:

| | |
| --- | --- |
| `port:expect(pattern, {timeout =, plain =})` | reads on until the Lua pattern comes, and gives what it captured, or matched. An error after 5000 ms, with what came instead |
| `port:line({timeout =})` | the next line; `nil, "timed out"` if none comes |
| `port:read(n, {timeout =})` | `n` bytes, or whatever has come |
| `port:write(bytes)` | sends them; the task goes on once they have gone |
| `port:lines({dtr =, rts =})`, `port:send_break()` | its control lines, a break |
| `port:clear()`, `port:close()` | what came and was not read forgotten; the port let go of |

A flash that needs the port gets it, and the script's port is open again
after. One that goes away because the board's USB resets is opened again
where it comes back. A serial monitor's tab on it is paused meanwhile.

## Instruments

`t:instrument("supply")`, or `blit.hardware.instrument("192.168.1.50")`, a
socket, a `/dev/usbtmc0`, a serial port or a VISA resource, as
[the instrument tabs](embedded.md#bench-instruments-scpi) take them.
`instrument:write("OUTP ON")` sends a command, `instrument:query("*IDN?")` gives its
answer, and `instrument:number("MEAS:VOLT?")` the first number in it.

### Supplies and rails

`t:supply("supply")`, or `blit.hardware.supply("192.168.1.50")`, is an
instrument as a power supply, whatever its make: blit sends the commands of
[its description](embedded.md#describing-an-instrument). An error the supply
reports fails the call.

| | |
| --- | --- |
| `supply:set(ch, 3.3)`, `supply:set(ch, {volts =, amps =})` | a channel's volts, and the most amps |
| `supply:on(ch)`, `supply:off(ch)`, `supply:is_on(ch)` | its output |
| `supply:measure(ch)` | `{ volts =, amps =, watts = }` as it measures them |
| `supply:close()` | let go of |

`blit.hardware.rails()` is the project's [supply rails](embedded.md#supply-rails),
each by its name in `.blit/rails.csv`:

```lua
local hw = blit.hardware

hw.test("boots at the lowest supply", function(t)
  local rails = hw.rails()
  rails["3V3"]:on({ volts = 2.7, amps = 0.5 })
  t:serial():expect("ready", { timeout = 2000 })
  local log = rails:log(5000, { every = 50, wave = true })
  t:limit("3V3 current", log["3V3"].amps:stats().max, { max = 0.2, unit = "A" })
  rails:off()
end)
```

| | |
| --- | --- |
| `rail:on()`, `rail:on({volts =, amps =})` | set to the table's first volts and amps, or to these, and turned on |
| `rail:set(volts)`, `rail:off()`, `rail:measure()` | as a supply's |
| `rails:log(ms, {every =, wave =})` | every rail measured for `ms`, every 100 ms unless told: each rail's `time` (seconds), `volts` and `amps` as [buffers](plugins.md#buffers-of-numbers-and-plots), by its name. `wave = true` opens them in a wave tab too |
| `rails:off()` | every one turned off, the last of the table first |
| `rails:close()` | the supplies let go of |

## Power

`t:power()`, or `blit.hardware.meter(...)`:

- `"ppk2"`: a Nordic PPK2 that measures a board powered on its own.
  `{"meter": "ppk2", "mode": "source", "mv": 3300}` has it power the board
  while the meter is open. `port` picks one of two.
- `{"meter": "scpi", "address": ..., "query": "MEAS:CURR?"}`: any instrument
  that answers with a current, asked again and again (`every` 20 ms).
  `scale` turns its answer into microamps (1000000, for one that answers in
  amps). `mv` is the board's voltage, for the energy.

`meter:measure(ms)` measures for that long; `meter:start()` and
`meter:stop()` measure while the script does something else. Both give a
table:

| | |
| --- | --- |
| `mean`, `min`, `max` | microamps |
| `charge`, `energy` | microcoulombs, microjoules |
| `seconds`, `samples`, `volts` | how long, how many, at what voltage |
| `time`, `current` | [buffers](plugins.md#buffers-of-numbers-and-plots) of every sample, for `blit.plot` |

## CAN

`t:can()`, or `blit.hardware.can("can0", { dbc = "car.dbc" })`, a SocketCAN
bus through can-utils, or an adapter python-can knows
(`"slcan:/dev/ttyACM0"`). `bus:send(0x123, { 1, 2 })` or
`bus:send("123#0102")` sends a frame. `bus:expect(want, {timeout =})` waits
for one: an id, a message's name from the DBC, a table (`{ name = "Engine",
values = { rpm = 1500 } }`) or a function given each frame. `bus:read()` is
the next frame, and `bus:clear()` forgets those that came. A frame is `{ id =, data =, time =, extended =,
name =, values = }`, the last two with a DBC that has its message.

`dbc` can be a KCD file too; `network = "Motor"` says which of its buses,
where it has several. On a J1939 bus (as the DBC says it is) a message is
found by its parameter group, one of several frames comes once more as a
whole after its last, and a value that is "not available" is not in `values`.

## USB power

`t:usb_power(false)`, or `blit.hardware.usb_power("uhubctl:1-1.4:2", false)`,
switches a port of a hub that can:

- `uhubctl:LOCATION:PORT`, any hub uhubctl lists;
- `ykush:SERIAL:PORT`, `ykush3:SERIAL:PORT`, `ykushxs:SERIAL:1`, Yepkit's
  boards through ykushcmd (without a serial number, the only one there is);
- `{"on": ["relay", "1"], "off": ["relay", "0"]}`, any other by its two
  commands. In `.blit/run.json` these run only in a trusted folder.

## In init.lua

Everything here works in any [task](plugins.md#waiting-without-callbacks):

```lua
blit.map("<leader>zb", function()
  blit.async(function()
    local board = blit.hardware.board("nucleo") -- without a name: the Run button's
    board:reset()
    blit.notify(board:serial():expect("version (%S+)"))
  end)
end)
```

What a task opens is closed when the task ends, or when the script says
(`port:close()`, or `local port <close> = ...`).

`blit.hardware.boards()` lists the run configurations with a board, and
`blit.hardware.devices()` what is plugged in, as
[the Devices tab](embedded.md#devices) does: `{ kind =, name =, serial =,
ports =, boards =, there =, used = }`.

## Only while armed

Nothing here opens, reads or writes any hardware unless you have armed
hardware for scripts (see [Limits and hardware](plugins.md#limits-and-hardware)).
Running a hardware test while it is not armed asks, with a button that arms
it and runs the test. It is checked again right before each write: if you
disarm it, or its minutes run out, in the middle of a test, what was still to be sent is not, and the
test fails and says so. Arm it for longer with
`blit.opt.script.hardware_arm_minutes`.

A program that is not installed (candump, uhubctl, a flash tool) is named
in the failure, and the other tests run.
