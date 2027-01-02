"""Theme and font profiles: declared with blit.profile in init.lua and as
[profile NAME] in overrides.conf, made while their conditions hold (the
display the focused window is on, the time of day, the days), in the order
declared, over overrides.conf's settings and under the project's.

`profiledisplay:NAME` stands in for the display's name and
`profileclock:D HH:MM` for the local time (D 0 Sunday .. 6 Saturday): no
real display and no real clock.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
NIGHT = 'blit.profile{ name = "night", from = "20:00", to = "07:00", set = { ["theme.dark"] = "graphite" } }\n'
DELL = 'blit.profile{ name = "dell", monitor = "DELL*", set = { font = { size = 18 } } }\n'
SHOW = "lua:print(blit.opt.theme.dark, blit.opt.font.size, table.concat(blit.profile.active(), ','))"


def run(t, script):
    t.write("a.txt", "hello\n")
    return [l[len("blit: "):] for l in t.once("frame;" + script, t.path("a.txt"), size="1200x800") if l.startswith("blit: ")]


def test_time_of_day(t):
    t.init(INIT + NIGHT)
    t.check(
        "the evening, after midnight, the day; when the time changes",
        run(t, "profileclock:1 21:00;%s;profileclock:2 03:00;%s;profileclock:2 12:00;%s" % (SHOW, SHOW, SHOW)),
        ["graphite\t13\tnight", "graphite\t13\tnight", "blit-dark\t13\t"],
    )


def test_monitor(t):
    t.init(INIT + DELL)
    t.check(
        "a display by a glob; another display; back",
        run(t, "profiledisplay:DELL U2720Q;%s;profiledisplay:Built-in Retina Display;%s;profiledisplay:dell p2419h;%s" % (SHOW, SHOW, SHOW)),
        ["blit-dark\t18\tdell", "blit-dark\t13\t", "blit-dark\t18\tdell"],
    )


def test_order_and_layers(t):
    # Every one that holds, in the order declared (init.lua's, then
    # overrides.conf's): a later one wins. Over overrides.conf's own setting,
    # under the project's .blit/init.lua.
    t.init(INIT + DELL + 'blit.profile{ name = "big", monitor = "DELL*", from = "18:00", to = "23:00", set = { ["font.size"] = 22 } }\n')
    t.write("overrides.conf", "font.size = 15\n\n[profile late]\nmonitor = \"DELL*\"\nfrom = \"22:00\"\nfont.size = 30\n")
    t.check(
        "in order, a later one winning; none: overrides.conf's",
        run(t, "profileclock:1 19:00;profiledisplay:DELL X;%s;profileclock:1 22:30;%s;profiledisplay:LG;%s" % (SHOW, SHOW, SHOW)),
        ["blit-dark\t22\tdell,big", "blit-dark\t30\tdell,big,late", "blit-dark\t15\t"],
    )
    t.write("proj/.blit/init.lua", "blit.opt.font.size = 11\n")
    t.check(
        "the project's over a profile",
        run(t, "profileclock:1 19:00;profiledisplay:DELL X;workdir:%s;frame;settle;lua:print(blit.opt.font.size)" % t.path("proj"))[-1:],
        ["11"],
    )


def test_where_said(t):
    t.init(INIT + DELL)
    t.write("a.txt", "hello\n")
    out = t.once("profiledisplay:DELL 1;settingsopen:font.size;frame;settingsdump", t.path("a.txt"), size="1600x800")
    line = [l for l in out if l.startswith("settings:")]
    t.check("the settings screen says the profile", "font.size 18 profile dell" in " ".join(line[-1].split()) if line else "", True)


def test_days(t):
    t.init(INIT + 'blit.profile{ name = "fri", from = "20:00", to = "07:00", days = { "fri" }, set = { ["font.size"] = 20 } }\n')
    t.check(
        "Friday night, its morning after, Thursday night",
        run(t, "profileclock:5 22:00;%s;profileclock:6 02:00;%s;profileclock:4 22:00;%s" % (SHOW, SHOW, SHOW)),
        ["blit-dark\t20\tfri", "blit-dark\t20\tfri", "blit-dark\t13\t"],
    )


def test_refused(t):
    t.init(INIT + 'blit.profile{ name = "bad", set = { ["editor.tab_width"] = 2 } }\n')
    out = run(t, "lua:print(blit.opt.editor.tab_width)")
    t.check("a setting not a theme's or a font's: refused, said", any("a profile sets only the theme" in l for l in out), True)
    t.init(INIT + 'blit.profile{ name = "bad", from = "25:00", set = { ["font.size"] = 2 } }\n')
    out = run(t, "lua:print(1)")
    t.check("a time that is not one", any("from is a time of day" in l for l in out), True)
    t.init(INIT)
    t.write("overrides.conf", "[profile x]\neditor.modal = true\n")
    out = run(t, "lua:print(1)")
    t.check("overrides.conf's: refused with its line", any(l.startswith("overrides.conf:2: editor.modal: a profile sets only") for l in out), True)


def test_show_active_profiles(t):
    t.init(INIT + NIGHT + DELL)
    t.write("a.txt", "hello\n")
    out = t.once("profileclock:3 21:15;profiledisplay:LG UltraFine;command:Show active profiles;lua:print(blit.text(blit.buf()))", t.path("a.txt"), size="1200x800")
    text = "\n".join(out)
    t.check("the display and the time", 'The focused window is on "LG UltraFine"; it is Wednesday 21:15.' in text, True)
    t.check("the one that applies", "* night  (applies now)" in text, True)
    t.check("the one that does not, and why", '  dell  init.lua:5' in text and 'on a display matching "DELL*"' in text, True)


def conf(t):
    """overrides.conf without its comments and blank lines, joined by "|"."""
    if not os.path.exists(t.path("overrides.conf")):
        return ""
    with open(t.path("overrides.conf")) as f:
        return "".join(l.rstrip("\n") + "|" for l in f if l.strip() and not l.startswith("#"))


SIZE = "settingsopen:font.size;key:Return;key:Backspace;key:Backspace;text:20;key:Return;frame"


def test_a_change_goes_into_the_profile(t):
    # A profile that applies makes the setting: a change goes into it, and
    # counts at once. The setting outside it stays as it was.
    t.init(INIT)
    t.write("overrides.conf", "font.size = 15\n\n[profile dell]\nmonitor = \"DELL*\"\nfont.size = 18  # far away\n")
    got = run(t, "profiledisplay:DELL 1;%s;%s;profiledisplay:LG;%s" % (SIZE, SHOW, SHOW))
    t.check("in effect there, and the setting's own elsewhere", [l for l in got if "\t" in l], ["blit-dark\t20\tdell", "blit-dark\t15\t"])
    t.check("said", "font.size is changed in the profile dell" in got, True)
    t.check("in its section alone", conf(t), 'font.size = 15|[profile dell]|monitor = "DELL*"|font.size = 20  # far away|')
    run(t, "profiledisplay:LG;" + SIZE.replace("text:20", "text:16"))
    t.check("one that does not apply: the setting's own", conf(t), 'font.size = 16|[profile dell]|monitor = "DELL*"|font.size = 20  # far away|')
    run(t, "profiledisplay:DELL 1;settingsopen:font.ligatures;key:Return;frame")
    t.check("a setting it does not make: outside it", conf(t), 'font.ligatures = true|font.size = 16|[profile dell]|monitor = "DELL*"|font.size = 20  # far away|')
    got = run(t, "profiledisplay:DELL 1;settingsopen:font.size;key:d;frame;%s" % SHOW)
    t.check("d: its line out of the profile", (conf(t), got[-1]), ('font.ligatures = true|font.size = 16|[profile dell]|monitor = "DELL*"|', "blit-dark\t16\tdell"))


def test_a_change_to_init_luas_profile(t):
    # init.lua is never written: its profile's change is a section of the
    # same name and conditions in overrides.conf, which is over it.
    t.init(INIT + NIGHT)
    if os.path.exists(t.path("overrides.conf")):
        os.remove(t.path("overrides.conf"))
    with open(t.path("init.lua")) as f:
        was = f.read()
    got = run(t, "profileclock:1 21:00;settingsopen:theme.dark;key:Return;key:Down;key:Return;frame;%s;profileclock:1 12:00;%s" % (SHOW, SHOW))
    t.check("in effect while it applies; one profile by name", [l for l in got if "\t" in l], ["high-contrast-dark\t13\tnight", "blit-dark\t13\t"])
    t.check("its section", conf(t), '[profile night]|from = "20:00"|to = "07:00"|theme.dark = "high-contrast-dark"|')
    with open(t.path("init.lua")) as f:
        t.check("init.lua as it was", f.read(), was)
    got = run(t, "profileclock:1 21:00;settingsopen:theme.dark;key:d;frame;%s" % SHOW)
    t.check("d: init.lua's again", (conf(t), got[-1]), ('[profile night]|from = "20:00"|to = "07:00"|', "graphite\t13\tnight"))


def test_under_a_projects(t):
    # The project's settings are over a profile's: the change is the
    # profile's all the same, and that it does not count here is said.
    t.init(INIT + DELL)
    if os.path.exists(t.path("overrides.conf")):
        os.remove(t.path("overrides.conf"))
    t.write("proj/.blit/init.lua", "blit.opt.font.size = 11\n")
    got = run(t, "profiledisplay:DELL X;workdir:%s;frame;settle;%s" % (t.path("proj"), SIZE))
    t.check("said", any("font.size is also set in .blit/init.lua:1, which wins over the profile dell" in l for l in got), True)
    t.check("the profile's", conf(t), '[profile dell]|monitor = "DELL*"|font.size = 20|')


def test_save_this_look(t):
    # The theme and font as they are now, as a profile: a name, then when it
    # applies.
    t.init(INIT + 'blit.opt.font.ligatures = true\nblit.opt.theme.dark = "graphite"\n')
    if os.path.exists(t.path("overrides.conf")):
        os.remove(t.path("overrides.conf"))
    look = 'font.family = ""|font.size = 13|font.ligatures = true|theme.dark = "graphite"|theme.light = "blit-light"|'
    got = run(t, "profiledisplay:DELL 1;command:Save this look as a profile;text:desk;key:Return;key:Return;frame;%s;profiledisplay:LG;%s" % (SHOW, SHOW))
    t.check("for this display", conf(t), '[profile desk]|monitor = "DELL 1"|' + look)
    t.check("applies there alone", [l for l in got if "\t" in l], ["graphite\t13\tdesk", "graphite\t13\t"])
    t.check("said, with its line", any(re.match(r'This look is saved as the profile desk \(overrides.conf:\d+\): it applies on a display matching "DELL 1"$', l) for l in got), True)
    got = t.once("profiledisplay:DELL 1;settingsopen;key:s;text:desk;key:Return;frame;finddump", t.path("a.txt"), size="1200x800")
    t.check("a name there is: refused, the line kept", "there is a profile desk already" in " ".join(got), True)
    os.remove(t.path("overrides.conf"))
    run(t, "profiledisplay:DELL 1;settingsopen;key:s;text:late;key:Return;key:Down;key:Return;key:cmd+a;text:22:00 to 6:00;key:Return;frame")
    t.check("from the settings screen, for a time of day", conf(t), '[profile late]|from = "22:00"|to = "06:00"|' + look)


def test_profiles_on_the_settings_screen(t):
    # Each profile a row under the theme, whether it applies and where it is
    # declared; Enter and O open that line.
    t.init(INIT + NIGHT)
    t.write("overrides.conf", "# mine\n\n[profile dell]\nmonitor = \"DELL*\"\nfont.size = 18\n")
    where = "lua:local i = blit.info(0) print(i.name, (blit.cursor()))"
    out = t.once("profileclock:1 12:00;profiledisplay:DELL 1;settingsopen:dell;frame;settingsdump;key:Return;frame;%s;settingsopen:night;frame;settingsdump;key:o;frame;%s" % (where, where), t.path("a.txt"), size="1600x800")
    rows = [re.sub(" +", " ", l).split("line: ")[1] for l in out if l.startswith("settings:")]
    t.check("one that applies", rows[0], 'dell applies now overrides.conf:3 \u00b7 on a display matching "DELL*" \u00b7 sets font.size = 18')
    t.check("one that does not", rows[1], 'night not now init.lua:4 \u00b7 from 20:00 to 07:00 \u00b7 sets theme.dark = "graphite"')
    t.check("their lines opened", [l for l in out if l.startswith("blit: ")][-2:], ["blit: overrides.conf\t3", "blit: init.lua\t4"])
