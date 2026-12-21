"""Theme and font profiles: declared with blit.profile in init.lua and as
[profile NAME] in overrides.conf, made while their conditions hold (the
display the focused window is on, the time of day, the days), in the order
declared, over overrides.conf's settings and under the project's.

`profiledisplay:NAME` stands in for the display's name and
`profileclock:D HH:MM` for the local time (D 0 Sunday .. 6 Saturday): no
real display and no real clock.
"""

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
