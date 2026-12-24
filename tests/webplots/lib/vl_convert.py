"""A stand-in for vl-convert: a picture and a page of any specification."""
import json
import struct
import zlib


def vegalite_to_png(spec, vl_version=None, scale=1):
    def part(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d) & 0xffffffff)
    w, h = int(300 * scale), int(200 * scale)
    return (b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            part(b"IDAT", zlib.compress((b"\0" + b"\x40\x80\xc0" * w) * h)) + part(b"IEND", b""))


def vegalite_to_html(spec, vl_version=None, bundle=False):
    if not bundle:
        raise RuntimeError("a page that is not whole")
    return "<html><body><script type=\"text/javascript\">/* vega.js %s */%s</script><script>embed(%s)</script></body></html>" % (vl_version, " " * 120000, json.dumps(spec))
