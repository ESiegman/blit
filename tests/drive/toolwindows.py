"""The right strip's tool windows (appright.cpp), docked beside the text as
the Inspector is: the Outline (the file's symbols, the cursor's marked and
followed), History and Messages; each shown and hidden by its button.
"""

MD = "# Intro\n\ntext\n\n## Setup\n\nmore\n\n## Use\n\nend\n"


def run(t, script):
    t.write("notes.md", MD)
    out = t.once("frame;%s" % script, t.path("notes.md"), size="1400x900")
    return [l for l in out if not l.startswith("[") and not l.startswith("blit:")]


def test_outline(t):
    out = run(t, "right:outline;wait:600;frame;right:?")
    t.check("a Markdown file's headings, nested", out[-4:], ["right: outline (the file)", "> Intro", "    Setup", "    Use"])
    out = run(t, "right:outline;wait:600;frame;key:shift+g;text:G;wait:100;frame;right:?")
    t.check("the cursor's section marked as it moves", out[-1], ">   Use")
    out = run(t, "right:outline;wait:600;frame;right:outline;right:?")
    t.check("its button again: hidden", out[-1], "right: none")


def test_messages(t):
    out = run(t, 'lua:blit.notify("one thing", "warn");lua:blit.notify("another");right:messages;frame;right:?')
    t.check("the messages kept, live", out[-1], "right: messages 2")
