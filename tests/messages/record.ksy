# A made-up recorder's file, with a little of everything a .ksy can say.
meta:
  id: record
  title: Recorder's log
  file-extension: rec
  endian: le
  encoding: UTF-8
  imports:
    - unit
doc: |
  Written by hand for blit's tests.
seq:
  - id: magic
    contents: [0x52, "EC", 0x1a]
  - id: header
    type: header
    size: header_size
  - id: entries
    type: entry(_index)
    repeat: expr
    repeat-expr: header.count
  - id: readings
    type: u2
    repeat: until
    repeat-until: _ == 0xffff or _io.eof
  - id: big
    type: sizes
  - id: hidden
    size: 4
    process: xor(0x5a)
  - id: turned
    size: 2
    process: rol(3)
  - id: packed_size
    type: u2
  - id: packed
    size: packed_size
    process: zlib
    type: note
  - id: rest
    size-eos: true
instances:
  header_size:
    value: 12
  total:
    value: 'entries[0].len + entries[1].len'
    doc: Both entries' lengths.
  first_name:
    value: header.name.reverse
  trailer:
    pos: _io.size - 4
    type: u4be
  is_new:
    value: 'header.version.to_s + (header.version >= 2 ? " (new)" : " (old)")'
types:
  header:
    seq:
      - id: version
        type: u1
        valid:
          min: 1
          max: 9
      - id: flags
        type: flags
      - id: count
        type: u2
      - id: name
        type: strz
        size: 8
  flags:
    meta:
      bit-endian: be
    seq:
      - id: urgent
        type: b1
      - id: level
        type: b3
        enum: level
      - id: reserved
        type: b4
  entry:
    params:
      - id: number
        type: s4
    seq:
      - id: kind
        type: u1
        enum: kind
      - id: len
        type: u1
      - id: body
        size: len
        type:
          switch-on: kind
          cases:
            'kind::text': note
            'kind::point': point
            _: other
    instances:
      label:
        value: '"entry " + number.to_s'
  note:
    seq:
      - id: text
        type: str
        size-eos: true
  point:
    seq:
      - id: x
        type: s2
      - id: y
        type: f4
      - id: unit
        type: unit
  other:
    seq:
      - id: raw
        size-eos: true
  sizes:
    meta:
      endian: be
    seq:
      - id: words
        type: u4
        repeat: expr
        repeat-expr: 2
      - id: extra
        type: u1
        if: words[0] > words[1]
      - id: small
        type: b12le
      - id: small2
        type: b4le
enums:
  kind:
    1: text
    2:
      id: point
      doc: Where it was.
  level:
    0: low
    5: high
