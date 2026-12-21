"""Characters made of more than one code point, and characters of other
widths: a letter with combining marks, emoji joined by zero width joiners,
flags, skin tones, variation selectors, a spacing mark, Indic conjuncts,
Hangul syllables written in jamo, a prepended sign. Each is one
character to the cursor (the arrows, Backspace and Delete, words, the
lines above and below) and takes the cells it should: none for a mark,
which is drawn over its letter, or for what joins an emoji.
"""

import filecmp
import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

E = "é"  # e, and a combining acute over it
MARK = "́"  # the acute alone
FAMILY = "\U0001F468‍\U0001F469‍\U0001F467"  # man, ZWJ, woman, ZWJ, girl
MAN = "\U0001F468"
FLAG = "\U0001F1EF\U0001F1F5"  # J and P: Japan's flag
J = "\U0001F1EF"
FR = "\U0001F1EB\U0001F1F7"
THUMB = "\U0001F44D\U0001F3FD"  # thumbs up, a skin tone
THUMB1 = "\U0001F44D"
CHECK = "✅"  # U+2705, an emoji two cells wide
VS16 = "️"
KA = "का"  # Devanagari ka, and the vowel sign aa (a spacing mark)
ZWSP = "​"
WIDE = "✅⭐⌚"  # U+2705 U+2B50 U+231A, two cells each
KSSA = "क्ष"  # Devanagari ka, virama, ssa: a conjunct
KSSMA = "क्ष्म"  # ka, virama, ssa, virama, ma: one conjunct
KASSA = "कष"  # ka and ssa with no virama: two characters
GAK = "각"  # Hangul's G, A, K jamo: one syllable written in its parts
GAPLUSK = "각"  # the syllable GA, and a trailing K jamo
NUMSIGN = "؀١٢"  # the Arabic number sign (prepended), and two Arabic-Indic digits

# $AT in a script prints where the cursor is (line and column, the column
# in bytes from 1); $LINE prints line 1.
AT = "lua:print(blit.cursor())"
LINE = "lua:print(blit.lines(0, 1, 1)[1])"


def setup(t):
    t.init(INIT)


def run(t, text, script):
    """What the script prints, on one line ("blit: " and tabs taken out)."""
    t.write("u.txt", text + "\n")
    # (Only what the script printed: not what was said as the file opened,
    # such as its invisible characters counted.)
    b = t.blit(t.path("u.txt"), size="1200x700")
    try:
        out = b._send({"script": "frame;" + script})
    finally:
        b.close()
    if "error" in out:
        t.check("the script ran", out["error"], "")
    out = out.get("log", []) + out.get("out", [])
    return " ".join(l[len("blit: ") :].replace("\t", ":") for l in out if l.startswith("blit: "))


def col(t, text, script):
    """The status bar's "Ln N, Col M" (M is the display column, from 1)."""
    t.write("u.txt", text + "\n")
    out = t.once("frame;%s;frame;statusdump" % script, t.path("u.txt"), size="1200x700")
    return "\n".join(m for l in out for m in re.findall(r"Ln [0-9]*, Col [0-9]*", l))


def test_the_arrows(t):
    # The arrows step over a letter and its mark, an emoji sequence, a flag, a
    # skin tone, a spacing mark; not over a zero width space, which is a
    # character of its own (a place on either side of it).
    setup(t)
    t.check("Right and Left over e and a combining acute", run(t, "caf%s x" % E, "key:Right;key:Right;key:Right;{0};key:Right;{0};key:Right;{0};key:Left;{0};key:Left;{0}".format(AT)), "1:4 1:7 1:8 1:7 1:4")
    t.check("an emoji family (joined by ZWJ) is one character", run(t, FAMILY + "!", "key:Right;{0};key:Right;{0};key:Left;{0};key:Left;{0}".format(AT)), "1:19 1:20 1:19 1:1")
    t.check("two flags, a pair of regional indicators each", run(t, FLAG + FR + ".", "key:Right;{0};key:Right;{0};key:Right;{0};key:Left;{0};key:Left;{0}".format(AT)), "1:9 1:17 1:18 1:17 1:9")
    t.check("a skin tone goes with its emoji", run(t, THUMB + ".", "key:Right;{0};key:Left;{0}".format(AT)), "1:9 1:1")
    t.check("a variation selector goes with its character", run(t, CHECK + VS16 + ".", "key:Right;" + AT), "1:7")
    t.check("a spacing mark goes with its letter", run(t, KA + ".", "key:Right;" + AT), "1:7")
    t.check("a zero width space is a character of its own", run(t, "a%sb" % ZWSP, "key:Right;{0};key:Right;{0};key:Right;{0}".format(AT)), "1:2 1:5 1:6")
    t.check("a consonant, a virama and a consonant are one character (a conjunct)", run(t, KSSA + ".", "key:Right;{0};key:Left;{0}".format(AT)), "1:10 1:1")
    t.check("so are three consonants joined by viramas", run(t, KSSMA + ".", "key:Right;{0};key:Right;{0};key:Left;{0}".format(AT)), "1:16 1:17 1:16")
    t.check("two consonants with no virama are two characters", run(t, KASSA + ".", "key:Right;{0};key:Right;{0}".format(AT)), "1:4 1:7")
    t.check("a Hangul syllable written in its jamo is one character", run(t, GAK + ".", "key:Right;{0};key:Left;{0}".format(AT)), "1:10 1:1")
    t.check("a syllable and a trailing jamo are one character", run(t, GAPLUSK + ".", "key:Right;" + AT), "1:7")
    t.check("a prepended sign goes with the character after it", run(t, NUMSIGN + ".", "key:Right;{0};key:Right;{0};key:Left;{0}".format(AT)), "1:5 1:7 1:5")
    t.check("Backspace takes a conjunct whole", run(t, "a" + KSSA, "key:End;key:Backspace;" + LINE), "a")


def test_backspace_and_delete(t):
    # Backspace and Delete take the whole character.
    setup(t)
    t.check("Backspace takes the letter and its mark", run(t, "caf%s x" % E, "key:End;key:Left;key:Left;key:Backspace;%s;%s" % (LINE, AT)), "caf x 1:4")
    t.check("Delete takes the letter and its mark", run(t, "caf%s x" % E, "key:Right;key:Right;key:Right;key:Delete;" + LINE), "caf x")
    t.check("Backspace takes an emoji family whole", run(t, "a" + FAMILY, "key:End;key:Backspace;" + LINE), "a")


def test_words(t):
    # Words: a mark on a space belongs with the space, not with the word after it.
    setup(t)
    t.check("Option+Left (Ctrl+Left elsewhere) stops at the word, not inside the space and its mark", run(t, "x %sabc" % MARK, "key:End;key:word+Left;{0};key:word+Left;{0}".format(AT)), "1:5 1:1")
    t.check("Option+Backspace (Ctrl+Backspace elsewhere) takes the word and leaves the space with its mark", run(t, "x %sabc" % MARK, "key:End;key:word+Backspace;" + LINE), "x " + MARK)


def test_up_and_down(t):
    # Up and Down land on a character's edge, never inside it.
    setup(t)
    t.check("Down from over the middle of an emoji family", run(t, "abcdef\n%s!" % FAMILY, "key:Right;key:Down;{0};key:Up;key:Right;key:Down;{0}".format(AT)), "2:1 2:19")


def test_widths(t):
    # Widths: a mark and a joined emoji take no cells, an emoji two.
    setup(t)
    t.check("a combining mark takes no cell", col(t, "caf%s|" % E, "key:End"), "Ln 1, Col 6")
    t.check("an emoji family takes two cells", col(t, FAMILY + "!", "key:End"), "Ln 1, Col 4")
    t.check("a flag takes two cells", col(t, FLAG + FR + ".", "key:End"), "Ln 1, Col 6")
    t.check("emoji shown as emoji (U+2705, U+2B50, U+231A) take two cells each", col(t, WIDE + ".", "key:End"), "Ln 1, Col 8")
    t.check("a skin tone, a variation selector and a zero width space take none", col(t, THUMB + CHECK + VS16 + ZWSP + "x", "key:End"), "Ln 1, Col 6")
    t.check("jamo keep their cells (a syllable in its parts is drawn part by part)", col(t, GAK + "|", "key:End"), "Ln 1, Col 6")
    t.check("a conjunct's consonants keep their cells, the virama takes none", col(t, KSSA + "|", "key:End"), "Ln 1, Col 4")


def shot(t, name, text, script="frame"):
    """A frame of the text, drawn once all of it is in, as a .bmp."""
    t.write("u.txt", text + "\n")
    p = t.path(name + ".bmp")
    t.once("frame;%s;frame;settle;frame;shotnow:%s" % (script, p), t.path("u.txt"), size="1200x500")
    if not (os.path.exists(p) and os.path.getsize(p) > 0):
        t.check("no frame for " + name, False, True)
    return p


def same(t, a, b, what):
    t.check(what, filecmp.cmp(t.path(a + ".bmp"), t.path(b + ".bmp"), shallow=False), True)


def differ(t, a, b, what):
    t.check(what, filecmp.cmp(t.path(a + ".bmp"), t.path(b + ".bmp"), shallow=False), False)


def test_what_is_drawn(t):
    # What is drawn. Frames are compared pixel for pixel: the same file name,
    # the cursor where it was.
    setup(t)
    digits = "0123456789" * 10
    shot(t, "marked", E + digits)
    shot(t, "plain", "e" + digits)
    differ(t, "marked", "plain", "the combining acute is not drawn")
    shot(t, "marked_on", E + digits, "col:4")
    shot(t, "plain_on", "e" + digits, "col:4")
    same(t, "marked_on", "plain_on", "a combining mark took a cell of its own (the text after it moved)")
    # (Esc: the message that counts the zero width space shut first.)
    shot(t, "selected", CHECK + VS16 + "a" + ZWSP + "b", "frame;key:Escape")
    shot(t, "unselected", CHECK + "ab", "frame;key:Escape")
    same(t, "selected", "unselected", "a variation selector or a zero width space was drawn")


def test_lines_blit_draws(t):
    # Lines and dots blit draws itself, whatever the font has: double lines,
    # dashed ones, diagonals, braille's dots and sextants (each drawn, and
    # drawn apart from its single or empty kin).
    setup(t)
    shot(t, "double", "╔══╦══╗x")
    shot(t, "single", "┌──┬──┐x")
    differ(t, "double", "single", "double lines are drawn as single ones")
    shot(t, "dashed", "┄┄┄┆┈┈╌╎x")
    shot(t, "solid", "───│──── x")
    differ(t, "dashed", "solid", "dashed lines are drawn solid")
    shot(t, "dots", "⣿⡇⠁x")
    shot(t, "no_dots", "\u2800\u2800\u2800x")
    differ(t, "dots", "no_dots", "braille's dots are not drawn")
    shot(t, "spaces", "   x")
    shot(t, "diagonals", "╱╲╳x")
    differ(t, "diagonals", "spaces", "diagonals are not drawn")
    shot(t, "sextants", "\U0001FB00\U0001FB3B\U0001FB1Ex")
    differ(t, "sextants", "spaces", "sextants are not drawn")


def tab(t, name):
    """What the tab of an empty file of that name says."""
    t.write(name, "")
    out = [l for l in t.once("frame;tabsdump", t.path(name), size="1200x700") if not l.startswith("blit: ")]
    return out[-1] if out else ""


def test_a_long_name_on_a_tab(t):
    # A long name on a tab is cut to its last 31 columns after an ellipsis, by
    # columns and whole characters (before, by bytes: a name not in ASCII came
    # out shorter, and a decomposed one could start with a mark).
    setup(t)
    dots = "…"
    t.check("a long name of two-byte letters on its tab", tab(t, "é" * 40 + ".txt"), dots + "é" * 27 + ".txt")
    t.check("a long decomposed name: whole letters, no mark first", tab(t, E * 40 + ".txt"), dots + E * 27 + ".txt")
    t.check("a long name of wide characters: as many as fit", tab(t, "漢" * 20 + ".txt"), dots + "漢" * 13 + ".txt")
    t.check("and in ASCII, as before", tab(t, "x" * 40 + ".txt"), dots + "x" * 27 + ".txt")


def test_colour_emoji(t):
    # Colour emoji: a picture each, from the system's colour font, over its two
    # cells, in the text and in a box (the Markdown preview); a heart stays text.
    # (Skipped where there is no colour emoji font.)
    setup(t)
    t.write("seq.txt", "%s %s %s\n" % (FAMILY, FLAG, THUMB))
    t.write("e.md", "Smile \U0001F600 party \U0001F389 heart ❤ go \U0001F680\n")
    # (The preview drawn once it is made: settle.)
    out = t.once("frame;frame;emojidump;keyof:Preview beside the file;frame;settle;frame;emojidump", t.path("e.md"), size="1200x700")
    got = " ".join(l for l in out if l.startswith("emoji"))
    if got == "emoji 0: emoji 0:":
        print("colour emoji skipped: no colour emoji font here")
        return
    t.check("colour emoji are pictures over their cells, in the text and in a box", got, "emoji 3: 2t 2t 2t emoji 6: 2t 2t 2t 2b 2b 2b")
    # A sequence: one picture of all of it, in its first character's two
    # cells (what comes after is where it was: the widths' cases above).
    shot(t, "family", FAMILY + "x")
    shot(t, "man", MAN + "x")
    differ(t, "family", "man", "an emoji family is drawn as its first emoji, not as the family")
    shot(t, "flag", FLAG + "x")
    shot(t, "j", J + "x")
    differ(t, "flag", "j", "a flag is drawn as its first letter, not as the flag")
    shot(t, "thumb", THUMB + "x")
    shot(t, "thumb1", THUMB1 + "x")
    differ(t, "thumb", "thumb1", "a skin tone is not drawn on its emoji")
    out = [l for l in t.once("frame;frame;emojidump", t.path("seq.txt"), size="1200x700") if l.startswith("emoji")]
    t.check("each sequence one picture", out[-1] if out else "", "emoji 3: 2t 2t 2t")
