"""Tables: a CSV or TSV file in a tab of its own (tabletabs.cpp). Read:
the separator found, quoted fields with commas, quotes and line breaks in
them, each column's type guessed; moved about in with Vim's keys; sorted
(numbers as numbers, empty cells last, the cursor kept on its row),
filtered by the small language, searched, a column's figures counted;
cells, rows and blocks copied (TSV, or a Markdown table); Enter on a
path:line cell, and on a long one; columns hidden and widened; the file as
its text and back; on another machine (tests/fake-ssh.sh stands in for
ssh), as a table and as its text. A SQLite database (sql.cpp): its tables
and views listed, one opened with Enter and left with Backspace, asked in
SQL with `:`, nothing written; here and on another machine.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

PEOPLE = 'name,score,city,note\nada,3.5,"Paris, FR",first\nbob,12,Rome,"two\nlines"\ncy,,Oslo,"say ""hi"""\ndee,7,Rome,src/main.cpp:3\n'


def setup(t, text=PEOPLE, name="people.csv"):
    t.init(INIT)
    return t.write(name, text)


def run(t, script, path, size="1400x700", **kw):
    return " ;; ".join(l for l in t.once(script, path, size=size, **kw) if not l.startswith("["))


def test_reading(t):
    p = setup(t)
    t.check("read: the columns, their types, quoted fields whole", run(t, "tablewait;frame;tabledump", p),
            "people.csv 4 rows 4 cols ',' | cursor 1,1 | cols nameT score. cityT noteT | rows 1:ada,3.5,Paris, FR,first 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say \"hi\" 4:dee,7,Rome,src/main.cpp:3")
    tsv = t.write("k.tsv", "id\tms\n1\t10\n2\t20\n")
    t.check("a TSV: tab separated, whole numbers", run(t, "tablewait;frame;tabledump", tsv), "k.tsv 2 rows 2 cols tab | cursor 1,1 | cols id# ms# | rows 1:1,10 2:2,20")
    semi = t.write("s.csv", "\ufeffa;b\r\n1;x\r\n2;y\r\n")
    t.check("semicolons found, a byte order mark and CRs left out", run(t, "tablewait;frame;tabledump", semi), "s.csv 2 rows 2 cols ';' | cursor 1,1 | cols a# bT | rows 1:1,x 2:2,y")
    # (Excel's "Unicode text", and what older programs write.)
    for name, enc in (("u16.csv", "utf-16"), ("latin.csv", "latin-1")):
        with open(t.path(name), "wb") as f:
            f.write("ville,n\nOrl\u00e9ans,1\nParis,2\n".encode(enc))
        t.check(name + ": read as " + enc, run(t, "tablewait;frame;tabledump", t.path(name)), name + " 2 rows 2 cols ',' | cursor 1,1 | cols villeT n# | rows 1:Orl\u00e9ans,1 2:Paris,2")
    empty = t.write("e.csv", "only,names\n")
    t.check("a header and no rows", run(t, "tablewait;frame;tabledump", empty), "e.csv 0 rows 2 cols ',' | cursor 1,1 | cols onlyT namesT | rows")
    t.check("the tab's kind", run(t, "tablewait;tabsdump", p), "people.csv")


def test_said_and_hidden(t):
    """What a bad filter says is drawn at once; End stops at the last column on show."""
    p = setup(t)
    got = run(t, "tablewait;frame;key:l;key:f;text:>;key:Return;frame;findfoot", p)
    t.check("a bad filter: said under the line", got.split(" ;; ")[-1], "nothing to compare with")
    got = run(t, "tablewait;key:End;key:-;key:Home;key:End;frame;tabledump", p)
    t.check("End, the last column hidden: the one before it", got.split(" | ")[1], "cursor 1,3")


def test_room(t):
    """A long column has the room there is to spare; where there is none, the bottom row says the cursor's cell."""
    long = "a sentence of quite some length, " * 3 + "to its end"
    p = t.write("long.csv", "n,why\n1,\"%s\"\n2,short\n" % long)
    t.check("in a wide window, whole", run(t, "tablewait;frame;key:l;frame;tabledump:widths", p, size="2400x600"), "n 3, why %d, | " % len(long))
    got = run(t, "tablewait;frame;key:l;frame;tabledump:widths", p, size="900x600")
    t.check("in a narrow one, cut", int(re.match(r"n 3, why (\d+), ", got).group(1)) < len(long), True)
    t.check("and said at the bottom", got.split("| ")[1][:12], "a sentence o")
    got = run(t, "tablewait;frame;key:l;key:shift+,;frame;tabledump:widths", p, size="2400x600")
    t.check("made narrower by hand: as asked, though there is room", got.split(" | ")[0], "n 3, why %d," % (len(long) - 2))


def test_moving(t):
    p = setup(t)
    got = run(t, "tablewait;frame;key:j;key:l;tabledump;key:shift+G;key:shift+4;tabledump;key:g;key:g;key:0;tabledump;key:3;key:shift+G;tabledump;key:2;key:j;tabledump", p)
    t.check("hjkl, G, $, gg, 0, NG, a count", " ;; ".join(l.split(" | ")[1] for l in got.split(" ;; ")), "cursor 2,2 ;; cursor 4,4 ;; cursor 1,1 ;; cursor 3,1 ;; cursor 4,1")


def test_sorting(t):
    p = setup(t)
    got = run(t, "tablewait;key:l;key:s;tablewait;frame;tabledump;key:s;tablewait;frame;tabledump;key:s;tablewait;frame;tabledump", p)
    want = ("people.csv 4 rows 4 cols ',' | cursor 1,2 | sorted score up | cols nameT score. cityT noteT | rows 1:ada,3.5,Paris, FR,first 4:dee,7,Rome,src/main.cpp:3 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say \"hi\""
            " ;; people.csv 4 rows 4 cols ',' | cursor 3,2 | sorted score down | cols nameT score. cityT noteT | rows 2:bob,12,Rome,two\\nlines 4:dee,7,Rome,src/main.cpp:3 1:ada,3.5,Paris, FR,first 3:cy,,Oslo,say \"hi\""
            " ;; people.csv 4 rows 4 cols ',' | cursor 1,2 | cols nameT score. cityT noteT | rows 1:ada,3.5,Paris, FR,first 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say \"hi\" 4:dee,7,Rome,src/main.cpp:3")
    t.check("s: up (numbers as numbers, the empty one last), down, then the file's order; the cursor kept on its row", got, want)


def test_sorting_by_several(t):
    # S and Shift with a click on a header sort by one more column, after
    # the ones already sorted by; s goes back to one alone.
    p = setup(t, "city,n\nRome,2\nOslo,10\nRome,1\nOslo,9\n", "c.csv")
    said = lambda got: [re.search(r"\| sorted (.*?) \| cols|$", l).group(1) or "" for l in got.split(" ;; ")]
    order = lambda got: [" ".join(re.findall(r"(\d+):", l.split(" | rows ")[1])) for l in got.split(" ;; ")]
    more = "key:shift+s;tablewait;frame;tabledump;"
    got = run(t, "tablewait;key:s;tablewait;key:l;" + more * 3 + "key:shift+s;key:s;tablewait;frame;tabledump", p)
    t.check("S: up, then down, then not; s: by this one alone", (said(got), order(got)),
            (["city up, n up", "city up, n down", "city up", "n up"], ["4 2 3 1", "2 4 1 3", "2 4 1 3", "3 1 4 2"]))
    got = run(t, "tablewait;frame;click:@0,3;tablewait;frame;click:@0,12,1,shift;tablewait;frame;tabledump;tabledump:widths", setup(t, "city,number\nRome,2\nOslo,10\nRome,1\nOslo,9\n", "d.csv"))
    t.check("clicks on the names, the second with Shift; both names still whole beside an arrow and a place", (said(got.split(" ;; ")[0]), order(got.split(" ;; ")[0]), got.split(" ;; ")[-1].split(" | ")[0]), (["city up, number up"], ["4 2 3 1"], "city 7, number 9,"))


GROUPED = "city,kind,n,x\nRome,a,2,0.5\nOslo,a,10,\nRome,b,1,0.25\nBari,b,7,1\n"


def test_grouping(t):
    # gb: a table of its own of what the cursor's column holds, how many
    # rows have each, and the other columns' sums; a block's columns together;
    # the rows a filter leaves, and the columns on show.
    p = setup(t, GROUPED, "c.csv")
    got = run(t, "tablewait;key:g;key:b;tablewait;frame;tabledump;tabsdump", p)
    t.check("by a column", got.split(" ;; ")[0], "city in c.csv 3 rows 4 cols ',' | cursor 1,1 | cols cityT rows# sum of n# sum of x. | rows 1:Rome,2,3,0.75 2:Bari,1,7,1 3:Oslo,1,10,")
    got = run(t, "tablewait;key:ctrl+v;key:l;key:g;key:b;tablewait;frame;tabledump", p)
    t.check("by a block's", got.split(" | cols ")[-1], "cityT kindT rows# sum of n# sum of x. | rows 1:Bari,b,1,7,1 2:Oslo,a,1,10, 3:Rome,a,1,2,0.5 4:Rome,b,1,1,0.25")
    got = run(t, "tablewait;key:l;key:l;key:f;text:> 1;key:Return;tablewait;key:l;key:-;key:0;command:Group the table's rows by this column;tablewait;frame;tabledump", p)
    t.check("the rows shown, the columns shown", got.split(" | cols ")[-1], "cityT rows# sum of n# | rows 1:Bari,1,7 2:Oslo,1,10 3:Rome,1,2")


def test_saving_the_rows_shown(t):
    """W: the rows that pass the filters, in the order they are on show, without the columns hidden; the file itself as it was."""
    p = setup(t)
    out = t.path("out.csv")
    typed = "key:ctrl+U;text:%s;key:Return;tablewait;frame;"

    def saved(name="out.csv"):
        with open(t.path(name), newline="") as f:
            return f.read()
    got = run(t, "tablewait;key:l;key:s;tablewait;key:s;tablewait;key:l;key:f;text:!= Oslo;key:Return;tablewait;key:shift+w;frame;finddump;" + typed % out + "tabledump", p)
    t.check("asked beside the file", t.path("people-shown.csv") in got, True)
    t.check("said", got.split(" | ")[-1], "Saved out.csv: 3 of 4 rows")
    t.check("sorted down and filtered, quoted as CSV has it", saved(), 'name,score,city,note\nbob,12,Rome,"two\nlines"\ndee,7,Rome,src/main.cpp:3\nada,3.5,"Paris, FR",first\n')
    with open(p) as f:
        t.check("the file as it was", f.read(), PEOPLE)
    got = run(t, "tablewait;key:l;key:-;command:Save the rows shown as CSV\u2026;" + typed % t.path("out.tsv") + "tabledump", p)
    t.check("a .tsv: tabs; a column hidden left out", saved("out.tsv"), 'name\tcity\tnote\nada\tParis, FR\tfirst\nbob\tRome\t"two\nlines"\ncy\tOslo\t"say ""hi"""\ndee\tRome\tsrc/main.cpp:3\n')
    # (One there: asked, and kept where the answer is no. Read again, the same table.)
    run(t, "answer:no;tablewait;key:shift+w;key:ctrl+U;text:%s;key:Return;tablewait;frame" % out, p)
    t.check("no: kept", saved()[:4] + str(saved().count("\n")), "name5")
    t.check("read back as a table", run(t, "tablewait;frame;tabledump", out).split(" | rows ")[1], "1:bob,12,Rome,two\\nlines 2:dee,7,Rome,src/main.cpp:3 3:ada,3.5,Paris, FR,first")


def test_quotes_within_a_field(t):
    """A quote that does not start its field is one of its characters (an inch mark): the rows after it are their own."""
    want = "3 rows 2 cols %s | cursor 1,1 | cols size%s partT | rows 1:3.5\",disk 2:19\" rack,bolt 3:4,nut"
    for name, sep in (("inch.csv", ","), ("inch.tsv", "\t")):
        p = setup(t, "size%spart\n3.5\"%sdisk\n19\" rack%sbolt\n4%snut\n" % ((sep,) * 4), name)
        t.check(name, run(t, "tablewait;frame;tabledump", p), name + " " + want % ("','" if sep == "," else "tab", "T"))


def test_no_columns(t):
    """An empty file: every key is safe, and those that need a column say so."""
    p = setup(t, "", "none.csv")
    keys = ("h", "l", "j", "k", "Home", "End", "f", "p", "s", "i", "y", "shift+y", "shift+i", "Return", "ctrl+v", "-", "/", "Escape", "shift+g", "0", "shift+4", "n")
    got = run(t, "tablewait;frame;" + ";".join("key:%s;frame" % k for k in keys) + ";tabledump", p)
    t.check("no columns: still running", got.split(" ;; ")[-1].split(" | ")[0].startswith("none.csv 0 rows 0 cols"), True)
    got = run(t, "tablewait;frame;key:p;frame;tabledump", p)
    t.check("and said", got.split(" | ")[-1], "The table has no columns")


def test_truncated_while_open(t):
    """A file cut short by another program while its table is on show: its rows read empty, or the table is read again; blit goes on."""
    p = setup(t, "n,word\n" + "".join("%d,%s\n" % (i, "w" * 40) for i in range(60_000)), "cut.csv")
    b = t.blit(p, size="1400x700")
    try:
        b._send({"script": "tablewait;frame"})
        os.truncate(p, 0)
        a = b._send({"script": "key:shift+g;frame;key:g;key:g;frame;key:s;tablewait;frame;key:/;text:9;key:Return;tablewait;frame;tabledump"})
        t.check("still there", "error" not in a and any(l.startswith("cut.csv ") for l in a.get("log", []) + a.get("out", [])), True)
    finally:
        b.close()


def test_filtering(t):
    p = setup(t)
    rows = lambda got: " ;; ".join(l.split(" | rows ")[1] if " | rows " in l else l for l in got.split(" ;; "))
    t.check("f > 5", rows(run(t, "tablewait;key:l;key:f;text:> 5;key:Return;tablewait;frame;tabledump", p)), "2:bob,12,Rome,two\\nlines 4:dee,7,Rome,src/main.cpp:3")
    t.check("f null, and F clears", rows(run(t, "tablewait;key:l;key:f;text:null;key:Return;tablewait;frame;tabledump;key:shift+F;tablewait;frame;tabledump", p)),
            "3:cy,,Oslo,say \"hi\" ;; 1:ada,3.5,Paris, FR,first 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say \"hi\" 4:dee,7,Rome,src/main.cpp:3 | Filters cleared")
    t.check("f ~ regex, and a second filter with it", rows(run(t, "tablewait;key:l;key:l;key:f;text:~ ^R;key:Return;tablewait;key:h;key:f;text:>= 10;key:Return;tablewait;frame;tabledump", p)), "2:bob,12,Rome,two\\nlines")
    got = run(t, "tablewait;key:l;key:l;key:f;text:== Oslo;key:Return;tablewait;frame;tabledump", p)
    t.check("f == text, said on the dump", got.split(" | cols")[0], "people.csv 4 rows 4 cols (1 shown) ',' | cursor 1,3 | filter city == Oslo")
    two = "tablewait;key:l;key:f;text:> 5;key:Return;tablewait;key:l;key:f;text:== Rome;key:Return;tablewait;key:l;key:f;text:~ two;key:Return;tablewait;key:h;key:h;"
    got = run(t, two + "key:f;key:Return;tablewait;frame;tabledump;key:l;key:f;key:Return;tablewait;frame;tabledump;key:f;key:Return;tablewait;frame;tabledump", p)
    t.check("f and nothing: the column's own filter removed, the others kept; with none, said",
            [[l.split(" | cols")[0].split(" ',' | ")[1], l.split(" | ")[-1]] for l in got.split(" ;; ")],
            [["cursor 1,2 | filter city == Rome | filter note ~ two", "Filter on score removed"], ["cursor 1,3 | filter note ~ two", "Filter on city removed"],
             ["cursor 1,3 | filter note ~ two", "Filter: nothing to filter by"]])
    t.check("a filter nothing passes", run(t, "tablewait;key:l;key:f;text:> 100;key:Return;tablewait;frame;tabledump", p).split(" | ")[-1], "No row passes the filter")
    foot = lambda got: got.split(" ;; ")[-2]
    t.check("a filter that is not one: said under the line, which stays", foot(run(t, "tablewait;key:l;key:f;text:~ (;key:Return;tablewait;frame;findfoot;key:Escape;tabledump", p)), "not a regular expression: (")
    t.check("gf: the whole row, in the filter language", rows(run(t, "tablewait;key:g;key:f;text:score > 5 and not name = bob or cy;key:Return;tablewait;frame;tabledump", p)), "3:cy,,Oslo,say \"hi\" 4:dee,7,Rome,src/main.cpp:3")
    t.check("gf: a column there is not", foot(run(t, "tablewait;key:g;key:f;text:scor > 5;key:Return;tablewait;frame;findfoot;key:Escape;tabledump", p)), "No column is called scor. There are name, score, city, note")
    got = run(t, "tablewait;key:g;key:f;text:rome;key:Return;tablewait;key:l;key:f;text:> 10;key:Return;tablewait;frame;tabledump;key:g;key:f;frame;key:End;text: or paris;key:Return;tablewait;frame;tabledump;key:g;key:f;frame;key:cmd+a;key:Backspace;key:Return;tablewait;frame;tabledump", p)
    t.check("gf: beside a column's own, changed, and taken off", [l.split(" | filter ", 1)[1].split(" | cols")[0] for l in got.split(" ;; ")], ["rome | filter score > 10", "score > 10 | filter rome or paris", "score > 10"])
    t.write("src/main.cpp", "int main() {\n    return 0;\n}\n")
    got = run(t, "tablewait;key:l;key:s;tablewait;key:s;tablewait;key:g;key:f;text:rome;key:Return;tablewait;key:g;key:g;key:j;key:shift+4;key:Return;tabledump:opened", p)
    t.check("Enter after sorting and filtering: the row's own", got.split(" ;; ")[0], "opened: src/main.cpp:3")


def test_rows_come_under_a_filter(t):
    # Rows a feature adds (tablerows) while the whole row's filter and a sort
    # are on, and while a wrong one is being put right: Enter gives the ID the
    # feature gave the row, whatever its place.
    p = setup(t)
    got = run(t, "tablerows:a 5,b 9,c 1;tablewait;frame;key:g;key:f;frame;text:value > 4 and not b;key:Return;tablewait;frame;tablerows:+d 7,e 20,f 2;tablewait;frame;tabledump;key:Return;key:g;key:g;key:Return", p).split(" ;; ")
    t.check("those that pass take their places, the cursor on its row", got[1].split(" | ")[1] + " | " + got[1].split(" | rows ")[-1], "cursor 3,1 | 5:e,20 4:d,7 1:a,5")
    t.check("Enter: that row's ID, then an added one's", got[2:], ["entered: 100 a", "entered: 104 e"])
    got = run(t, "tablerows:a 5,b 9,c 1;tablewait;frame;key:g;key:f;frame;text:value > ;key:Return;frame;findfoot;tablerows:+d 7;tablewait;frame;key:End;text:6;key:Return;tablewait;frame;tabledump", p).split(" ;; ")
    t.check("rows that come while the line is open", [got[0], got[-1].split(" | rows ")[-1]], ["value: no value to compare with", "2:b,9 4:d,7"])


def test_finding(t):
    p = setup(t)
    got = run(t, "tablewait;key:/;text:rome;key:Return;tablewait;tabledump;key:n;tablewait;tabledump;key:n;tablewait;tabledump;key:shift+N;tablewait;tabledump", p)
    t.check("/ (any column, smart case), n, wrapping round, N", " ;; ".join(l.split(" | ")[1] for l in got.split(" ;; ")), "cursor 2,1 ;; cursor 4,1 ;; cursor 2,1 ;; cursor 4,1")
    got = run(t, "tablewait;key:g;key:/;text:Paris;key:Return;tablewait;tabledump;key:l;key:l;key:g;key:/;text:Paris;key:Return;tablewait;tabledump", p)
    t.check("g/ in the cursor's column only", " ;; ".join(l.split(" | ")[1] + (" | " + l.split(" | ")[-1] if "Not found" in l else "") for l in got.split(" ;; ")), "cursor 1,1 | Not found: Paris ;; cursor 1,3")


def test_figures(t):
    p = setup(t)
    t.check("i on a number column", run(t, "tablewait;key:l;key:i;tablewait;tabledump:info", p), "score: rows 4 empty 1 distinct 3 least 3.5 most 12 mean 7.5 spread 4.272 bins 1 0 0 0 0 0 1 0 0 0 0 0 0 0 0 1")
    got = run(t, "tablewait;key:l;key:i;tablewait;key:f;text:> 5;key:Return;tablewait;frame;tablewait;tabledump:info;key:s;tablewait;frame;tablewait;tabledump:info;key:shift+F;tablewait;frame;tablewait;tabledump:info", p)
    t.check("i open while the rows are filtered: counted again", [l.split(" spread")[0] for l in got.split(" ;; ")],
            ["score: rows 2 empty 0 distinct 2 least 7 most 12 mean 9.5"] * 2 + ["score: rows 4 empty 1 distinct 3 least 3.5 most 12 mean 7.5"])
    t.check("i on a text column", run(t, "tablewait;key:l;key:l;key:i;tablewait;tabledump:info", p), "city: rows 4 empty 0 distinct 3 shortest Rome longest Paris, FR")


def test_copying(t):
    p = setup(t)
    t.check("y: the cell; Y: the row as TSV (a line break quoted)", run(t, "tablewait;key:j;key:y;tabledump:clip;key:shift+Y;tabledump:clip", p), 'copied: bob ;; copied: bob\\t12\\tRome\\t"two\\nlines"')
    t.check("Ctrl+V and y: a block as TSV", run(t, "tablewait;key:ctrl+v;key:j;key:l;key:y;tabledump:clip", p), "copied: ada\\t3.5\\nbob\\t12")
    t.check("gy: the block as a Markdown table", run(t, "tablewait;key:ctrl+v;key:j;key:l;key:g;key:y;tabledump:clip", p), "copied: | name | score |\\n| --- | ---: |\\n| ada | 3.5 |\\n| bob | 12 |")


def test_enter(t):
    p = setup(t)
    t.write("src/main.cpp", "int main() {\n    return 0;\n}\n")
    got = run(t, "tablewait;key:shift+G;key:shift+4;key:Return;tabledump:opened;statusdump", p)
    t.check("Enter on a path:line cell: the file at that line", got.split(" ;; ")[0], "opened: src/main.cpp:3")
    got = run(t, "tablewait;key:j;key:shift+4;key:Return;tabledump:opened;tabsdump", p)
    t.check("Enter on a cell longer than its column: its text in a tab", got, "opened: text of note ;; people.csv | note, row 2")


def test_columns(t):
    p = setup(t)
    got = run(t, "tablewait;key:l;key:-;frame;tabledump;key:=;frame;tabledump", p)
    t.check("- hides a column, = shows them all", " ;; ".join(l.split(" | ")[2] for l in got.split(" ;; ")), "cols nameT cityT noteT ;; cols nameT score. cityT noteT")


LEFT = "tablewait;frame;key:l;key:s;tablewait;key:l;key:f;text:!= Oslo;key:Return;tablewait;key:l;key:-;tablewait;frame;tabledump;"  # (by score, without Oslo, note hidden)


def seen(line):
    """A tabledump's line without the cursor and what the tab says last."""
    return " | ".join(p for p in re.split(r" \| ", line) if not re.match(r"cursor \d+,\d+$|Hidden: |Left out of ", p))


def test_as_it_was_left(t):
    """A table's sort, filters and hidden columns are there when its file is opened again: in the same blit and in the next."""
    t.keep_views()
    p = setup(t)
    other = t.write("other.csv", PEOPLE)
    got = run(t, LEFT + "command:Close the tab;frame;open:%s;tablewait;frame;tabledump" % p, p).split(" ;; ")
    t.check("closed and opened again", [seen(l) for l in got], [seen(got[0])] * 2)
    t.check("sorted, filtered, a column hidden", ("sorted score up" in got[0], "filter city != Oslo" in got[0], "noteT" in got[0]), (True, True, False))
    again = run(t, "tablewait;frame;tabledump", p)
    t.check("and in the next blit", seen(again), seen(got[0]))
    t.check("another file's: as it is", "sorted" in run(t, "tablewait;frame;tabledump", other) or "filter" in run(t, "tablewait;frame;tabledump", other), False)
    t.check("nothing kept of one only looked at", t.kept_view("table", other), None)
    # Put back as the file is: nothing more to keep.
    run(t, "tablewait;key:shift+F;tablewait;key:=;key:0;key:l;key:s;tablewait;key:s;tablewait;frame", p)
    t.check("put back: none kept", t.kept_view("table", p), None)
    t.check("and the file as it is", "sorted" in run(t, "tablewait;frame;tabledump", p), False)


def test_as_it_was_left_other_columns(t):
    """A file whose columns are others since keeps what still fits, by their names, and says what does not."""
    t.keep_views()
    p = setup(t)
    left = run(t, LEFT, p)
    t.write("people.csv", "id,note,score,name\n1,x,12,bob\n2,y,3.5,ada\n")
    got = run(t, "tablewait;frame;tabledump", p)
    t.check("the sort and the hidden column, where they are now", ("sorted score up" in got, seen(got).split(" | cols ")[1]), (True, "id# score. nameT | rows 2:2,3.5,ada 1:1,12,bob"))
    t.check("the filter of a column that is gone: left out", "filter" in got, False)
    t.check("and said", got.split(" | ")[-1], "Left out of the view kept, no longer in the file: city")
    t.write("people.csv", PEOPLE)
    t.check("the columns back, all of it is", seen(run(t, "tablewait;frame;tabledump", p)), seen(left))


def test_as_it_was_left_a_part(t):
    """A database's tables each keep their own."""
    t.keep_views()
    setup(t)
    import sqlite3
    p = t.path("two.db")
    con = sqlite3.connect(p)
    con.executescript("CREATE TABLE a(n INTEGER, s TEXT); INSERT INTO a VALUES (1, 'x'), (3, 'y'), (2, 'z'); CREATE TABLE b(n INTEGER, s TEXT); INSERT INTO b VALUES (1, 'x'), (3, 'y'), (2, 'z');")
    con.close()
    rows = lambda script: run(t, "tablewait;" + script + "tablewait;frame;tabledump", p).split(" ;; ")[-1]
    a = rows("key:Return;tablewait;key:s;tablewait;key:s;")
    t.check("sorted", "sorted n down" in a, True)
    t.check("the same table again", "sorted n down" in rows("key:Return;"), True)
    t.check("the other: as it is", "sorted" in rows("key:j;key:Return;"), False)
    t.check("the list of them too", "sorted" in rows(""), False)
    t.check("what SQL answers is no part of the file", "sorted" in rows("key:shift+semicolon;text:SELECT n FROM a;key:Return;"), False)


def test_text_and_back(t):
    p = setup(t)
    b = t.blit(p, size="1400x700")
    kinds = lambda: " ".join(tab["kind"] + ("*" if tab["front"] else "") for pane in b.state()["panes"] for tab in pane["tabs"])
    b("tablewait")
    got = [kinds()]
    b("command:Show the CSV or TSV file as a table, or as text")
    got.append(kinds())
    b("command:Show the CSV or TSV file as a table, or as text")
    got.append(kinds())
    t.check("the table's file as its text (beside it), then the table brought back", " ;; ".join(got), "table* ;; table text* ;; table* text")


def test_on_another_machine(t):
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    with open(T + "/work/people.csv", "w") as f:
        f.write(PEOPLE)
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    there = "ssh://box" + T + "/work/"
    got = run(t, "remotewait;frame;tablewait;frame;tabledump", there + "people.csv")
    t.check("another machine's CSV, fetched and read", got.split(" | rows")[0], "people.csv 4 rows 4 cols ',' | cursor 1,1 | cols nameT score. cityT noteT")
    with open(T + "/work/big.csv", "w") as f:
        f.write("a,b\n" + ("1234567,8901234\n" * 300_000))
    got = run(t, "remotewait;frame;tablewait;frame;tabledump", there + "big.csv")
    t.check("one over 4 MB there, fetched in parts", got.split(" | rows")[0], "big.csv 300000 rows 2 cols ',' | cursor 1,1 | cols a# b#")
    got = run(t, "remotewait;frame;tablewait;command:Show the CSV or TSV file as a table, or as text;remotewait;frame;dump;lua:print(blit.lines(0, 1, 1)[1])", there + "people.csv")
    t.check("and as its text, in a tab beside it", got, ">[people.csv people.csv*] ;; blit: name,score,city,note")


def make_db(path):
    import sqlite3
    db = sqlite3.connect(path)
    for q in ("CREATE TABLE people (name TEXT, score REAL, city TEXT)",
              "INSERT INTO people VALUES ('ada', 3.5, 'Paris'), ('bob', 12, 'Rome'), ('cy', NULL, 'Oslo'), ('dee', 7, 'Rome')",
              'CREATE TABLE "odd ""name""" (id INTEGER PRIMARY KEY, blob BLOB)',
              'INSERT INTO "odd ""name""" VALUES (1, x\'00ff10\')',
              "CREATE VIEW romans AS SELECT name, score FROM people WHERE city = 'Rome'"):
        db.execute(q)
    db.commit()
    db.close()
    return path


def test_database(t):
    t.init(INIT)
    p = make_db(t.path("people.db"))
    t.check("a database: its tables and views", run(t, "tablewait;frame;tabledump", p),
            "people.db 3 rows 4 cols tables | cursor 1,1 | cols nameT kindT rows# columns# | rows 1:odd \"name\",table,1,2 2:people,table,4,3 3:romans,view,,2")
    got = run(t, "tablewait;key:j;key:Return;tablewait;frame;tabledump;tabledump:opened", p)
    t.check("Enter: a table, its columns' kinds from its values", got,
            "people.db 4 rows 3 cols people | cursor 1,1 | cols nameT score. cityT | rows 1:ada,3.5,Paris 2:bob,12.0,Rome 3:cy,,Oslo 4:dee,7.0,Rome ;; opened: table people")
    got = run(t, "tablewait;key:j;key:Return;tablewait;key:l;key:s;tablewait;frame;tabledump;key:BackSpace;frame;tabledump", p)
    t.check("sorted as a CSV is; Backspace: the list again, the cursor where it was", " ;; ".join(l.split(" | cols")[0] for l in got.split(" ;; ")),
            "people.db 4 rows 3 cols people | cursor 1,2 | sorted score up ;; people.db 3 rows 4 cols tables | cursor 2,1")
    got = run(t, "tablewait;key:Return;tablewait;frame;tabledump", p)
    t.check("a quoted name, a blob as hex", got.split(" | cursor")[0] + " |" + got.split(" | rows")[1], 'people.db 1 rows 2 cols odd "name" | 1:1,x\'00ff10\'')
    got = run(t, "tablewait;key:3;key:shift+G;key:Return;tablewait;frame;tabledump", p)
    t.check("a view", got, "people.db 2 rows 2 cols romans | cursor 1,1 | cols nameT score. | rows 1:bob,12.0 2:dee,7.0")


def test_database_sql(t):
    t.init(INIT)
    p = make_db(t.path("people.db"))
    got = run(t, "tablewait;key:shift+semicolon;text:select city, count(*) n from people group by city order by n desc, city;key:Return;tablewait;frame;tabledump", p)
    t.check(": asks it in SQL", got, "people.db 3 rows 2 cols select city, count(*) n from people group by city order by n desc, city | cursor 1,1 | cols cityT n# | rows 1:Rome,2 2:Oslo,1 3:Paris,1")
    got = run(t, "tablewait;key:shift+semicolon;text:select nope from people;key:Return;tablewait;frame;tabledump", p)
    t.check("SQL that fails: the list, and why", got.split(" | ")[0] + " | " + got.split(" | ")[-1], "people.db 3 rows 4 cols tables | no such column: nope")
    got = run(t, "tablewait;key:shift+semicolon;text:delete from people;key:Return;tablewait;frame;tabledump", p)
    t.check("nothing written", got.split(" | ")[-1], "only what reads")


def test_database_not_one(t):
    t.init(INIT)
    p = t.write("notes.db", "just some text, not a database\n")
    t.check("a .db that is not SQLite's", run(t, "tablewait;frame;tabledump", p), "notes.db: not a SQLite database")
    empty = t.write("empty.db", "")
    t.check("an empty one: no tables", run(t, "tablewait;frame;tabledump", empty).split(" | cols")[0], "empty.db 0 rows 4 cols tables | cursor 1,1")


def test_database_on_another_machine(t):
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    make_db(T + "/work/people.db")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    got = run(t, "remotewait;frame;tablewait;frame;tabledump;tabledump:db;key:j;key:Return;tablewait;frame;tabledump", "ssh://box" + T + "/work/people.db")
    t.check("another machine's database, asked there by blit's agent (only answers cross)", " ;; ".join(l.split(" | cols")[0] for l in got.split(" ;; ")),
            "people.db 3 rows 4 cols tables | cursor 1,1 ;; database: asked there ;; people.db 4 rows 3 cols people | cursor 1,1")
    got = run(t, "remotewait;frame;tablewait;key:shift+semicolon;text:select city, count(*) n from people group by city order by n desc, city;key:Return;tablewait;frame;tabledump;key:shift+semicolon;text:delete from people;key:Return;tablewait;frame;tabledump", "ssh://box" + T + "/work/people.db")
    t.check("SQL asked there too, and nothing written there either", " ;; ".join(l.split(" | cursor")[0] + (" | " + l.split(" | ")[-1] if "only" in l else "") for l in got.split(" ;; ")),
            "people.db 3 rows 2 cols select city, count(*) n from people group by city order by n desc, city ;; people.db 3 rows 4 cols tables | only what reads")
    notdb = t.write("fake/work/notes.db", "just text\n")
    t.check("another machine's file that is not a database", run(t, "remotewait;frame;tablewait;frame;tabledump", "ssh://box" + T + "/work/notes.db"), "notes.db: not a SQLite database")


NUMBERS = "t,ms,mb,host\n1,10,5,a\n2,30,6,b\n3,20,9,a\n4,40,7,c\n5,25,8,a\n"
SCATTER = "x,y\n3,1\n1,2\n2,4\n"


def plot(got):
    return " ;; ".join(l.split(" | last mark at")[0] for l in got.split(" ;; "))


def test_plot(t):
    p = setup(t, NUMBERS, "n.csv")
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;tabledump:plot;key:j;frame;tabledump:plot", p)
    t.check("p: the column against the rows' places, a line; the cursor's point", plot(got),
            "plot line | x row 0.5..5.5 | y ms 5..45 | points 5 marks 5 | cursor row 1 · ms 10 ;; plot line | x row 0.5..5.5 | y ms 5..45 | points 5 marks 5 | cursor row 2 · ms 30")
    got = run(t, "tablewait;key:shift+4;key:p;frame;tablewait;tabledump:plot", p)
    t.check("p on a text column: its values counted, the commonest first", plot(got), "plot bars | x host -0.5..2.5 names a b c | y rows 0..3.5 | points 3 marks 3 | cursor a: 3 rows")
    got = run(t, "tablewait;key:ctrl+v;key:l;key:l;key:shift+G;key:p;frame;tablewait;tabledump:plot", p)
    t.check("a block: its first column along x, the numbers after it up, each a series", plot(got), "plot line | x t 0.5..5.5 | y ms mb 0..45 | points 10 marks 10 | cursor row 5 · t 5 · mb 8")
    people = t.write("people.csv", PEOPLE)
    got = run(t, "tablewait;key:ctrl+v;key:l;key:shift+G;key:p;frame;tablewait;tabledump:plot", people)
    t.check("a block whose first column is text: bars, named", plot(got), "plot bars | x name -0.5..3.5 names ada bob cy dee | y score 0..14 | points 4 marks 3 | cursor row 4 · name dee · score 7")
    got = run(t, "tablewait;key:l;key:l;key:ctrl+v;key:l;key:p;frame;tabledump", people)
    t.check("a block with no numbers after its first column", got.split(" | ")[-1], "Nothing to plot: no column of numbers after the first")
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;key:p;frame;tabledump:plot;key:p;frame;tablewait;key:Escape;frame;tabledump:plot", p)
    t.check("p again, or Escape: no plot", got, "no plot ;; no plot")


def test_plot_changes(t):
    """What is plotted changes while a plot is on show: columns fewer than before, none that can be plotted, no row left."""
    p = setup(t, NUMBERS, "n.csv")
    got = run(t, "tablewait;key:ctrl+v;key:l;key:l;key:shift+G;key:p;frame;tablewait;frame;key:Escape;key:g;key:g;key:0;key:l;key:p;frame;tablewait;frame;key:j;frame;tabledump:plot", p)
    t.check("two series, then one: the cursor's is the one there is", plot(got).split(" ;; ")[-1], "plot line | x row 0.5..5.5 | y ms 5..45 | points 5 marks 5 | cursor row 2 · ms 30")
    people = t.write("people.csv", PEOPLE)
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;frame;key:l;key:ctrl+v;key:l;key:p;frame;tabledump:plot;tabledump;frame;key:h;key:j;frame", people)
    t.check("text columns: the plot before is gone, and why is said", [got.split(" ;; ")[0], got.split(" | ")[-1].split(" ;; ")[-1]], ["no plot", "Nothing to plot: no column of numbers after the first"])
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;frame;key:f;text:> 1000;key:Return;tablewait;frame;tablewait;frame;key:j;key:k;frame;tabledump", p)
    t.check("no row left: nothing at the cursor", " (0 shown) " in got, True)
    got = run(t, "tablewait;key:shift+4;key:p;frame;tablewait;frame;key:f;text:== none;key:Return;tablewait;frame;tablewait;frame;key:j;key:k;frame;tabledump", p)
    t.check("nor of a text column's count", " (0 shown) " in got, True)


def test_plot_more(t):
    p = setup(t, SCATTER, "s.csv")
    got = run(t, "tablewait;key:ctrl+v;key:l;key:shift+G;key:p;frame;tablewait;tabledump:plot", p)
    t.check("numbers along x not rising: markers", plot(got), "plot markers | x x 0.5..3.5 | y y 0.5..4.5 | points 3 marks 3 | cursor row 3 · x 2 · y 4")
    n = setup(t, NUMBERS, "n.csv")
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;key:s;tablewait;key:s;tablewait;key:g;key:g;frame;tablewait;tabledump:plot", n)
    t.check("sorted: plotted again in the rows' new order", plot(got), "plot line | x row 0.5..5.5 | y ms 5..45 | points 5 marks 5 | cursor row 4 · ms 40")
    at = run(t, "tablewait;key:l;key:p;frame;tablewait;tabledump:plot", n).split(" | last mark at ")[1]
    got = run(t, "tablewait;key:l;key:p;frame;tablewait;mouse:%s;frame;tabledump:plot;click:%s;frame;tabledump" % (at, at), n)
    t.check("the pointer on a point: read out; a click: its row the cursor's", " ;; ".join(l.split(" | ")[-2] if "pointer" in l else l.split(" | ")[1] for l in got.split(" ;; ")), "pointer row 5 · ms 25 ;; cursor 5,2")


def test_plot_database(t):
    t.init(INIT)
    p = make_db(t.path("people.db"))
    got = run(t, "tablewait;key:shift+semicolon;text:select city, count(*) n from people group by city order by n desc, city;key:Return;tablewait;key:ctrl+v;key:l;key:shift+G;key:p;frame;tablewait;tabledump:plot", p)
    t.check("an answer in SQL, plotted", plot(got), "plot bars | x city -0.5..2.5 names Rome Oslo Paris | y n 0..2.5 | points 3 marks 3 | cursor row 3 · city Paris · n 1")


def gbench(times):
    """Google Benchmark's JSON: BM_fast's and BM_slow's repetitions (ns)."""
    import json as j
    bms = []
    for name, ts in times.items():
        for t_ in ts:
            bms.append({"name": name, "run_name": name, "run_type": "iteration", "repetitions": len(ts), "iterations": 1000, "real_time": t_, "cpu_time": t_, "time_unit": "ns"})
    return j.dumps({"context": {"date": "2026-12-03", "num_cpus": 8}, "benchmarks": bms})


def test_benchmarks(t):
    # Benchmark results: a run kept for the project with the power state
    # (in blit's state folder, not the project's .blit), two compared in
    # the table view: each benchmark's base, new and change, faster or
    # slower only beyond the noise (a U test with each run's time);
    # hyperfine's, and blit's bench tool's sides.
    t.init(INIT)
    import json as j
    t.write("p/base.json", gbench({"BM_fast": [100, 101, 99, 100, 102], "BM_same": [50, 52, 48, 51, 49], "BM_gone": [10, 10, 10]}))
    t.write("p/new.json", gbench({"BM_fast": [80, 81, 79, 80, 82], "BM_same": [51, 49, 50, 52, 48], "BM_new": [5, 5, 5]}))
    p = t.path("p")
    out = t.once("workdir:%s;open:%s/new.json;frame;command:Keep the benchmark results\u2026;frame;messagewait:Kept as" % (p, p), p + "/new.json", size="1400x700")
    kept = sorted(os.listdir(t.state(t.path("p"), "bench"))) if os.path.isdir(t.state(t.path("p"), "bench")) else []
    t.check("kept: the results and what they were made in", [re.sub(r"^[0-9-]{17}", "WHEN", k) for k in kept], ["WHEN.json", "WHEN.meta"])
    meta = open(t.state(t.path("p"), "bench", kept[1])).read() if len(kept) > 1 else ""
    t.check("its power state, said", "power " in meta and "power unknown" not in meta if t.mac else "power " in meta, True)
    got = run(t, "workdir:%s;command:Compare benchmark results\u2026;frame;key:Down;key:Return;frame;text:%s/base.json;key:Return;settle;frame;key:Up;key:Up;key:Up;key:Return;frame;text:%s/new.json;key:Return;settle;tablewait;frame;tabledump;tabsdump" % (p, p, p), p + "/new.json")
    t.check("the comparison: faster beyond the noise, the same within it, each side's own", got.split(" ;; ")[0],
            "compare-1.csv 4 rows 7 cols ',' | cursor 1,1 | cols benchmarkT base. new. unitT change %. verdictT byT | rows 1:BM_fast,100.4,80.4,ns,-19.9,faster,U p=0.012 2:BM_same,50,50,ns,+0.0,same,U p=1.000 3:BM_gone,10,,ns,,,only in the base 4:BM_new,,5,ns,,,only in the new")
    t.check("its tab: the two, how many changed", got.split(" ;; ")[-1], "new.json | Bench: base.json \u2192 new.json (1 faster, 0 slower)")
    got = run(t, "workdir:%s;command:Compare benchmark results\u2026;frame;key:Down;key:Return;frame;text:%s/base.json;key:Return;settle;frame;key:Up;key:Up;key:Up;key:Return;frame;text:%s/new.json;key:Return;settle;tablewait;frame;tabledump:inks" % (p, p, p), p + "/new.json")
    t.check("the change and the verdict in the theme's colours: faster as added lines, the same muted, none where a side is missing", got.split(" ;; ")[0], "inks 1,5:added 1,6:added 2,5:muted 2,6:muted")
    hf = {"results": [{"command": "sleep 0.1", "mean": 0.1, "stddev": 0.001, "times": [0.1, 0.101, 0.099]}]}
    t.write("p/h1.json", j.dumps(hf))
    hf["results"][0].update(mean=0.2, times=[0.2, 0.201, 0.199])
    t.write("p/h2.json", j.dumps(hf))
    got = run(t, "workdir:%s;command:Compare benchmark results\u2026;frame;key:Up;key:Return;frame;text:%s/h1.json;key:Return;settle;frame;key:Up;key:Return;frame;text:%s/h2.json;key:Return;settle;tablewait;frame;tabledump;tabledump:inks" % (p, p, p), p + "/new.json")
    t.check("hyperfine's (seconds; three runs, too few for the U test: a band from their spread)", got.split(" ;; ")[0].split(" | rows ")[-1], "1:sleep 0.1,0.1,0.2,s,+100.0,slower,band 1.6%")
    t.check("slower in the errors' colour", got.split(" ;; ")[-1], "inks 1,5:error 1,6:error")
    t.write("p/r.jsonl", "\n".join(j.dumps(x) for x in [
        {"side": "before", "case": "scroll", "frame_cpu_us": {"mean": 70.0, "p50": 53}},
        {"side": "after", "case": "scroll", "frame_cpu_us": {"mean": 50.0, "p50": 40}}]) + "\n")
    got = run(t, "workdir:%s;command:Compare benchmark results\u2026;frame;key:Up;key:Return;frame;text:%s/r.jsonl;key:Return;settle;tablewait;frame;tabledump" % (p, p), p + "/new.json")
    t.check("blit's bench tool's file: its sides, before against after (no spread: a 2% band)", got.split(" | rows ")[-1], "1:scroll: frame_cpu,70,50,us,-28.6,faster,band 2.0%")


def test_a_bench_tasks_results_kept(t):
    # A task's run that writes benchmark results keeps them by itself
    # (blit's state folder's bench/ for the project, with the power state): the file its command names
    # (--benchmark_out), else its output when that is a run's JSON; a task
    # whose output is other JSON keeps nothing.
    t.init(INIT)
    t.env["SHELL"] = "/bin/sh"
    t.write("p/new.json", gbench({"BM_fast": [80, 81, 79, 80, 82]}))
    t.write("p/bench.sh", 'for a; do case $a in --benchmark_out=*) echo "Running"; cp new.json "${a#--benchmark_out=}";; esac; done\n')
    t.write("p/.blit/tasks.json", """{ "tasks": [
  { "label": "Bench to a file", "command": "sh bench.sh --benchmark_out=out.json" },
  { "label": "Bench as output", "command": "echo 'CPU scaling is enabled'; cat new.json" },
  { "label": "Other JSON", "command": "echo '{\\"results\\": 1}'" } ] }
""")
    p = t.path("p")

    def kept():
        d = t.state(t.path("p"), "bench")
        return sorted(re.sub(r"^[0-9-]{17}", "WHEN", k) for k in os.listdir(d)) if os.path.isdir(d) else []

    def meta():
        d = t.state(t.path("p"), "bench")
        m = [k for k in sorted(os.listdir(d)) if k.endswith(".meta")] if os.path.isdir(d) else []
        return open(os.path.join(d, m[-1])).read() if m else ""

    got = t.once("workdir:%s;frame;buildsettle;buildrun:Other JSON;buildwait;frame;buildtextwait:results;frame" % p, size="1000x700")
    t.check("other JSON in a task's output: nothing kept", kept(), [])
    got = t.once("workdir:%s;frame;buildsettle;buildrun:Bench to a file;buildwait;messagewait:Kept as" % p, size="1000x700")
    t.check("the file its command names kept, with the power state", (kept(), meta().split("\n")[0].replace(t.dir, "@"), "power " in meta()), (["WHEN.json", "WHEN.meta"], "from @/p/out.json", True))
    t.check("said", any("Kept as" in l and "google benchmark, 1 benchmarks" in l for l in got), True)
    import shutil
    shutil.rmtree(t.state(t.path("p"), "bench"))
    t.once("workdir:%s;frame;buildsettle;buildrun:Bench as output;buildwait;messagewait:Kept as" % p, size="1000x700")
    t.check("its output kept when that is a run's JSON", (kept(), meta().split("\n")[0]), (["WHEN.json", "WHEN.meta"], "from the output of Bench as output"))


def test_two_benchmark_results_of_one_task(t):
    # A task that writes two results files (in one second, mostly): both
    # kept, under names of their own; and the list to compare them from has
    # both. A file that is no run's results beside them is passed over.
    t.init(INIT)
    t.env["SHELL"] = "/bin/sh"
    p = t.path("p")
    t.write("p/new.json", gbench({"BM_fast": [80, 81, 79, 80, 82]}))
    t.write("p/.blit/tasks.json", """{ "tasks": [ { "label": "Bench twice",
  "command": "for f in one two; do cp new.json $f.json; done; echo {} > no.json; : --benchmark_out=one.json --export-json two.json --benchmark-json=no.json" } ] }
""")
    out = t.once("workdir:%s;frame;buildsettle;buildrun:Bench twice;buildwait;messagewait:Kept as;settle;frame" % p, size="1000x700")
    d = t.state(p, "bench")
    kept = sorted(os.listdir(d)) if os.path.isdir(d) else []
    froms = sorted(open(os.path.join(d, k)).read().split("\n")[0].replace(t.dir, "@") for k in kept if k.endswith(".meta"))
    t.check("both kept", froms, ["from @/p/one.json", "from @/p/two.json"])
    t.check("each with its results", len([k for k in kept if k.endswith(".json")]), 2)
    t.check("both said", len([l for l in out if l.startswith("blit: Kept as")]), 2)


def test_read_there(t):
    # A CSV there larger than blit fetches (BLIT_TABLE_FETCH_MOST stands in
    # for 64 MB): read there by the agent (kTable), sorted, filtered, searched
    # and counted there, only the rows shown coming here.
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    with open(T + "/work/people.csv", "w") as f:
        f.write(PEOPLE)
    with open(T + "/work/big.csv", "w") as f:
        f.write("a,b\n" + "".join("%d,%d\n" % (i, i * 2) for i in range(1, 100_001)))
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T, "BLIT_TABLE_FETCH_MOST": "100"})
    there = "ssh://box" + T + "/work/"
    w = "remotewait;frame;tablewait;frame;tablewait;"
    t.check("read there: its columns and first rows", run(t, w + "tabledump", there + "people.csv"),
            "people.csv 4 rows 4 cols ',' | cursor 1,1 | cols nameT score. cityT noteT | rows 1:ada,3.5,Paris, FR,first 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say \"hi\" 4:dee,7,Rome,src/main.cpp:3")
    with open(T + "/work/u16.csv", "wb") as f:
        f.write(("ville,n\nOrl\u00e9ans,1\n" + "Paris,2\n" * 40).encode("utf-16"))
    t.check("one in UTF-16 read there", run(t, w + "tabledump", there + "u16.csv").split(" 3:")[0], "u16.csv 41 rows 2 cols ',' | cursor 1,1 | cols villeT n# | rows 1:Orl\u00e9ans,1 2:Paris,2")
    got = run(t, w + "key:l;key:s;tablewait;frame;tablewait;tabledump;key:s;tablewait;frame;tablewait;tabledump", there + "people.csv")
    t.check("sorted there, up and down, the cursor kept on its row", " ;; ".join(l.split(" | rows ")[1] for l in got.split(" ;; ")),
            '1:ada,3.5,Paris, FR,first 4:dee,7,Rome,src/main.cpp:3 2:bob,12,Rome,two\\nlines 3:cy,,Oslo,say "hi" ;; 2:bob,12,Rome,two\\nlines 4:dee,7,Rome,src/main.cpp:3 1:ada,3.5,Paris, FR,first 3:cy,,Oslo,say "hi"')
    got = run(t, w + "key:l;key:f;text:> 5;key:Return;tablewait;frame;tablewait;tabledump;key:f;text:> 100;key:Return;tablewait;frame;tablewait;tabledump", there + "people.csv")
    t.check("filtered there; one nothing passes", [l.split(" | cols")[0] + " | " + l.split(" | ")[-1] for l in got.split(" ;; ")],
            ["people.csv 4 rows 4 cols (2 shown) ',' | cursor 1,2 | filter score > 5 | rows 2:bob,12,Rome,two\\nlines 4:dee,7,Rome,src/main.cpp:3",
             "people.csv 4 rows 4 cols (0 shown) ',' | cursor 1,2 | filter score > 5 | filter score > 100 | No row passes the filter"])
    got = run(t, w + "key:/;text:rome;key:Return;tablewait;tabledump;key:n;tablewait;tabledump;key:l;key:i;tablewait;tabledump:info", there + "people.csv")
    t.check("found there; a column counted there", [l.split(" | ")[1] if "cursor" in l else l for l in got.split(" ;; ")],
            ["cursor 2,1", "cursor 4,1", "score: rows 4 empty 1 distinct 3 least 3.5 most 12 mean 7.5 spread 4.272 bins 1 0 0 0 0 0 1 0 0 0 0 0 0 0 0 1"])
    # Sorted by two columns, and grouped, there too.
    short = lambda s: s.replace("a" * 40, "A").replace("b" * 40, "B")
    with open(T + "/work/c.csv", "w") as f:
        f.write(re.sub(",a,|,b,", lambda m: m[0][0] + m[0][1] * 40 + ",", GROUPED))
    got = run(t, w + "key:l;key:s;tablewait;key:l;key:shift+s;tablewait;key:shift+s;tablewait;frame;tablewait;tabledump;key:g;key:b;tablewait;frame;tabledump", there + "c.csv")
    t.check("sorted there by two columns, and grouped there", [short(l).split(" | ", 2)[2] for l in got.split(" ;; ")],
            ["sorted kind up, n down | cols cityT kindT n# x. | rows 2:Oslo,A,10, 1:Rome,A,2,0.5 4:Bari,B,7,1 3:Rome,B,1,0.25",
             "cols n# rows# sum of x. | rows 1:1,1,0.25 2:2,1,0.5 3:7,1,1 4:10,1,"])
    t.env["BLIT_AGENT_LEVEL"] = "17"
    got = run(t, w + "key:s;tablewait;key:l;key:shift+s;tablewait;frame;tabledump;key:g;key:b;tablewait;frame;tabledump", there + "c.csv")
    t.check("an agent from before it: said, still sorted by one", ("| sorted city up |" in got, got.split(" | ")[-1]),
            (True, "blit's agent there is too old to sort by more than one column ;; kind in c.csv: blit's agent on box is too old to group a table there"))
    del t.env["BLIT_AGENT_LEVEL"]
    got = run(t, w + "key:shift+G;tablewait;frame;tablewait;frame;tabledump;key:y;tabledump:clip", there + "big.csv")
    first = got.split(" ;; ")[0]
    shown = first.split(" | rows ")[1].split(" ")
    t.check("a row far down: its block fetched as it is shown (each row's cells there); a cell copied",
            [first.split(" | ")[0], first.split(" | ")[1], all(re.fullmatch(r"(\d+):\1,\d+", x) and int(x.split(",")[1]) == 2 * int(x.split(":")[0]) for x in shown), got.split(" ;; ")[-1]],
            ["big.csv 100000 rows 2 cols ','", "cursor 100000,1", True, "copied: 100000"])
    # What needs rows that are not here yet waits for them (they are never copied or plotted as empty ones).
    got = run(t, w + "key:ctrl+v;key:l;key:shift+G;key:y;tablewait;tabledump:clip", there + "big.csv")
    copied = got.split("copied: ")[-1]
    rows = re.findall(r"(\d+)\\t(\d+)", copied)
    t.check("rows not here, copied: each read first", [len(rows), rows[:1], rows[-1:], all(int(y) == 2 * int(x) for x, y in rows)], [100_000, [("1", "2")], [("100000", "200000")], True])
    got = run(t, w + "key:l;key:p;frame;tablewait;frame;tablewait;tabledump:plot", there + "big.csv")
    t.check("plotted: each row read first", re.search(r"y b (\S+)\.\.(\S+) \| points (\d+)", got).group(3) if " y b " in got else got, "100000")


def test_not_fetched_whole(t):
    # A CSV or TSV there larger than blit fetches, opened as any file is: what
    # the machine sends is counted, and is its first rows, not the file.
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    rows = [(i, i * 7919 % 1000003) for i in range(1, 100_001)]
    for name, sep in (("big.csv", ","), ("big.tsv", "\t")):
        with open(T + "/work/" + name, "w") as f:
            f.write("a" + sep + "b\n" + "".join("%d%s%d\n" % (a, sep, b) for a, b in rows))
    size = os.path.getsize(T + "/work/big.csv")
    sent, ssh = t.path("sent"), t.path("counted-ssh.sh")
    with open(ssh, "w") as f:
        f.write('#!/bin/sh\n"%s" "$@" | tee -a "%s"\n' % (os.path.join(t.here, "fake-ssh.sh"), sent))
    os.chmod(ssh, 0o755)
    t.env.update({"BLIT_SSH": ssh, "BLIT_FAKE_HOME": T, "BLIT_TABLE_FETCH_MOST": "100000"})
    there = "ssh://box" + T + "/work/"

    def opened(name, script="tabledump", **env):
        open(sent, "w").close()
        got = run(t, "remotewait;frame;tablewait;frame;tablewait;" + script, there + name, env=env)
        return got.split(" | rows")[0], "whole" if os.path.getsize(sent) >= size else "a part" if os.path.getsize(sent) < size // 4 else os.path.getsize(sent)

    t.check("a large CSV there: its table, the file not fetched", opened("big.csv"), ("big.csv 100000 rows 2 cols ',' | cursor 1,1 | cols a# b#", "a part"))
    t.check("a TSV too", opened("big.tsv"), ("big.tsv 100000 rows 2 cols tab | cursor 1,1 | cols a# b#", "a part"))
    t.check("its text, asked for: fetched", opened("big.csv", "command:Show the CSV or TSV file as a table, or as text;remotewait;frame;dump;lua:print(blit.lines(0, 2, 2)[1])"),
            (">[big.csv big.csv*] ;; blit: 1,7919", "whole"))
    t.check("an agent from before it could read tables: fetched, and shown", opened("big.csv", BLIT_AGENT_LEVEL="8"),
            ("big.csv 100000 rows 2 cols ',' | cursor 1,1 | cols a# b#", "whole"))


def tfrecord(data):
    import struct
    return struct.pack("<Q", len(data)) + b"\0\0\0\0" + data + b"\0\0\0\0"


def pb_varint(n):
    out = b""
    while True:
        b = n & 0x7f
        n >>= 7
        out += bytes([b | (0x80 if n else 0)])
        if not n:
            return out


def pb_bytes(field, data):
    return pb_varint(field << 3 | 2) + pb_varint(len(data)) + data


def tf_event(step, tag=None, simple=None, tensor=None):
    import struct
    e = pb_varint(1 << 3 | 1) + struct.pack("<d", 1700000000.0 + step) + pb_varint(2 << 3) + pb_varint(step)
    if tag is None:
        return e + pb_bytes(3, b"brain.Event:2")
    v = pb_bytes(1, tag.encode())
    if simple is not None:
        v += pb_varint(2 << 3 | 5) + struct.pack("<f", simple)
    else:  # (TF2's: a scalar tensor, its dtype float, its content's bytes)
        v += pb_bytes(8, pb_varint(1 << 3) + pb_varint(1) + pb_bytes(2, b"") + pb_bytes(4, struct.pack("<f", tensor)))
    return e + pb_bytes(5, pb_bytes(1, v))


def test_tensorboard_logs(t):
    # TensorBoard's logs read without TensorFlow: each run's events file
    # (PyTorch's simple values; TF2's scalar tensors), a record cut short at
    # the end as a run still writing leaves it, its scalars by step in a
    # table, a column for each run's tag.
    t.init(INIT)
    os.makedirs(t.path("w/runs/a"))
    os.makedirs(t.path("w/runs/b"))
    with open(t.path("w/runs/a/events.out.tfevents.1.host"), "wb") as f:
        f.write(tfrecord(tf_event(0)))
        for step, loss in [(0, 2.5), (1, 1.5), (2, 0.75)]:
            f.write(tfrecord(tf_event(step, "loss", simple=loss)))
        f.write(tfrecord(tf_event(2, "lr", simple=0.125)))
        f.write(tfrecord(tf_event(3, "loss", simple=0.5))[:20])
    with open(t.path("w/runs/b/events.out.tfevents.2.host"), "wb") as f:
        for step, loss in [(0, 3.0), (2, 1.0)]:
            f.write(tfrecord(tf_event(step, "loss", tensor=loss)))
    w = t.path("w")
    got = run(t, "workdir:%s;command:Open TensorBoard's logs\u2026;key:Return;cppwait;tablewait;frame;tabledump" % w, w + "/x.txt")
    t.check("the runs' scalars by step, a column each run's tag", got.split(" ;; ")[-1],
            "runs.csv 3 rows 4 cols ',' | cursor 1,1 | cols step# a/loss. a/lr. b/loss# | rows 1:0,2.5,,3 2:1,1.5,, 3:2,0.75,0.125,1")
    got = run(t, "cppwait;tablewait;frame;tabledump", w + "/runs/b/events.out.tfevents.2.host")
    t.check("an events file opened: its run's", got.split(" ;; ")[-1], "b.csv 2 rows 2 cols ',' | cursor 1,1 | cols step# loss# | rows 1:0,3 2:2,1")
    # Another project's "runs": a table of its own, the first's as it was.
    os.makedirs(t.path("w2/runs/a"))
    with open(t.path("w2/runs/a/events.out.tfevents.1.host"), "wb") as f:
        f.write(tfrecord(tf_event(7, "acc", simple=0.5)))
    run(t, "cppwait;tablewait", t.path("w2/runs/a/events.out.tfevents.1.host"))
    run(t, "workdir:%s;command:Open TensorBoard's logs\u2026;key:Return;cppwait;tablewait" % t.path("w2"), t.path("w2/x.txt"))
    kept = sorted(open(os.path.join(d, f)).readline().strip() for d, _, fs in os.walk(t.path("cache/tensorboard")) for f in fs if f == "runs.csv")
    t.check("two projects' runs: two tables", kept, ["step,a/loss,a/lr,b/loss", "step,acc"])
