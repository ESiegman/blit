"""Sound files as signals (src/app/appaudio.cpp): a WAV opened, its tones at
their frequencies in the spectrogram, zoomed and moved, its channels each
alone, a moment's samples and tone; raw samples, whose format is asked for;
files that cannot be read; one on another machine. The files are made here;
every kind of sample is tests/audio_test.cpp's. Nothing is played.
"""

import math
import os
import struct

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.look.motion = false\n"
RATE = 48000


def tones(seconds, *channels):
    """16-bit samples: for each channel, the (frequency, amplitude) of each second."""
    out = []
    for i in range(int(seconds * RATE)):
        for c in channels:
            hz, a = c[min(i // RATE, len(c) - 1)]
            out.append(int(a * 32767 * math.sin(2 * math.pi * hz * i / RATE)))
    return struct.pack("<%dh" % len(out), *out)


def wav(data, channels, tag=1, bits=16):
    size = channels * bits // 8
    fmt = struct.pack("<HHIIHH", tag, channels, RATE, RATE * size, size, bits)
    body = b"WAVEfmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def put(t, name, data):
    p = t.path(name)
    with open(p, "wb") as f:
        f.write(data)
    return p


def page(b):
    return b.one("audiodump").split("|")


def loudest(b):
    """Where the spectrogram is brightest, a quarter of what is on show at a time: Hz, to the nearest hundred."""
    return [round(float(p.split(" Hz")[0]) / 100) * 100 for p in b.one("audiowait;audiodump:picture").split(", ")[1:]]


def test_a_wav(t):
    t.init(INIT)
    left, right = [(1000, 0.5), (3000, 0.5)], [(8000, 0.25), (8000, 0.25)]
    p = put(t, "tones.wav", wav(tones(2, left, right), 2))
    text = t.write("a.txt", "text\n")
    b = t.blit(text, size="1400x900")
    b("open:" + p + ";audiowait")
    lines = page(b)
    t.check("what it is", "|".join(lines[:2]), "tones.wav \u00b7 WAV \u00b7 48000 Hz \u00b7 2 channels \u00b7 16-bit integer|2.000 s \u00b7 96000 samples each \u00b7 loudest -6.0 dB")
    t.check("all of it on show", lines[3].split(" \u00b7 ")[:3], ["Showing 0.000 s to 2.000 s", "all channels", "window 2048 (42.67 ms, 23.44 Hz)"])
    t.check("a lane to each channel", b.one("audiodump:picture").split(",")[0], "2 lanes")
    t.check("the louder channel's tones at their frequencies", loudest(b), [1000, 1000, 3000, 3000])
    b("key:c")
    t.check("the left alone", (loudest(b), page(b)[3].split(" \u00b7 ")[1]), ([1000, 1000, 3000, 3000], "channel 1"))
    b("key:c")
    t.check("the right alone", loudest(b), [8000] * 4)
    b("audiodump:click:0.25;settle")
    t.check("a moment of it: its samples and its loudest tone", page(b)[4].split(" \u00b7 ")[0::3], ["At 0.5000 s", "loudest tone 8000.0 Hz at -12.0 dB"])
    b("key:shift+c;settle")
    t.check("another channel: its tone there", page(b)[4].split(" \u00b7 ")[-1], "loudest tone 1000.0 Hz at -6.0 dB")
    b("key:o")
    t.check("by octaves: the same frequencies", (loudest(b)[0], "octaves" in page(b)[3]), (1000, True))
    b("key:o;key:w")
    t.check("a longer window", "window 4096" in page(b)[3], True)
    b("key:=;key:=")
    t.check("zoomed about the cursor", page(b)[3].split(" \u00b7 ")[0], "Showing 0.3750 s to 0.8750 s")
    t.check("what is on show drawn", loudest(b), [1000] * 4)
    b("key:Right")
    t.check("moved on", page(b)[3].split(" \u00b7 ")[0], "Showing 0.4375 s to 0.9375 s")
    b("key:0")
    t.check("all of it again", page(b)[3].split(" \u00b7 ")[0], "Showing 0.000 s to 2.000 s")
    b("key:Left;key:-")
    t.check("no further than its ends", page(b)[3].split(" \u00b7 ")[0], "Showing 0.000 s to 2.000 s")
    # The file changed: read again.
    put(t, "tones.wav", wav(tones(1, [(5000, 0.5)]), 1))
    b("key:r")
    t.check("read again", (loudest(b), page(b)[0].split(" \u00b7 ")[3]), ([5000] * 4, "1 channel"))
    b("open:" + text + ";open:" + p + ";settle")
    t.check("opened again: its tab", b.one("tabsdump"), "a.txt | tones.wav")


def test_raw_samples(t):
    t.init(INIT)
    data = tones(1, [(2000, 0.5)])
    p = put(t, "mic.pcm", data)
    b = t.blit(t.write("a.txt", "text\n"), size="1400x900")
    b("open:" + p + ";settle")
    t.check("it is asked what they are", page(b)[0], "mic.pcm \u00b7 Raw samples: the file does not say what they are")
    said = " ".join(b("text:x;key:Return;settle;finddump"))
    t.check("no format: said, and asked again", ("is no rate, number of channels or kind of sample" in said, page(b)[0].endswith("what they are")), (True, True))
    b("key:Escape;settle;key:f;settle;key:Return;settle")
    t.check("the format offered taken", "|".join(page(b)[:2]), "mic.pcm \u00b7 raw PCM \u00b7 48000 Hz \u00b7 1 channel \u00b7 16-bit integer|1.000 s \u00b7 48000 samples \u00b7 loudest -6.0 dB")
    t.check("the tone at its frequency", loudest(b), [2000] * 4)
    # Half the rate, by f: the same samples, an octave lower.
    b("key:f;settle;key:cmd+A;text:24000 1 s16le;key:Return;settle")
    t.check("another rate", (loudest(b), page(b)[0].split(" \u00b7 ")[2]), ([1000] * 4, "24000 Hz"))
    p = put(t, "mic.f32", struct.pack("<48000f", *[0.5 * math.sin(2 * math.pi * 6000 * i / RATE) for i in range(RATE)]))
    b("open:" + p + ";settle;key:Return;settle")
    t.check("samples its name says, at the last file's rate", (page(b)[0].split(" \u00b7 ")[2:5], loudest(b)), (["24000 Hz", "1 channel", "32-bit float"], [3000] * 4))


def test_not_read(t):
    t.init(INIT)
    b = t.blit(t.write("a.txt", "text\n"), size="1400x900")
    b("open:" + put(t, "packed.wav", wav(b"\0" * 64, 1, tag=0x11, bits=4)) + ";settle")
    t.check("samples blit does not unpack: named", page(b)[0], "packed.wav \u00b7 its samples are packed as IMA ADPCM, which blit does not unpack")
    b("open:" + put(t, "empty.wav", b"") + ";settle")
    t.check("an empty file", page(b)[0], "empty.wav \u00b7 the file is empty")
    b("open:" + put(t, "cut.wav", wav(tones(1, [(1000, 0.5)]), 1)[:48044]) + ";audiowait")
    t.check("one cut short: what there is, and said", (loudest(b), page(b)[1].split(" \u00b7 ")[-1]), ([1000] * 4, "cut short: it says it is 1.000 s long"))
    b("open:" + t.write("op.raw", "Title: * an operating point\nPlotname: Operating Point\n") + ";settle")
    t.check("a text called .raw: as text", b.one("tabsdump").split(" | ")[-1], "op.raw")
    t.check("and no sound", b.one("audiodump"), "no sound")


def test_the_command(t):
    t.init(INIT)
    p = put(t, "capture.bin", tones(1, [(4000, 0.5)]))
    b = t.blit(t.write("a.txt", "text\n"), size="1400x900")
    b.one("command:Open a file as audio\u2026")
    b("key:cmd+A;text:" + p + ";key:Return;settle;key:Return;settle")
    t.check("any file, its format given", loudest(b), [4000] * 4)


def test_on_another_machine(t):
    t.init(INIT)
    there = t.path("there")
    os.makedirs(there + "/work")
    with open(there + "/work/tone.wav", "wb") as f:
        f.write(wav(tones(1, [(7000, 0.5)]), 1))
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = there
    b = t.blit("ssh://box" + there + "/work/tone.wav", size="1400x900")
    b("remotewait;settle")
    t.check("read there", (loudest(b), page(b)[0].split(" \u00b7 ")[0]), ([7000] * 4, "tone.wav"))
