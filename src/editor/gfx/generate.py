#!/usr/bin/env python3
"""Writes calls.z: how RenderDoc writes each API's calls into a capture.

A capture (.rdc) holds each call's parameters one after another with no names,
kinds or sizes. RenderDoc's own source says what they are, in the functions
that write them, so this reads those (and the APIs' headers) and writes them
down as data, which gfxcapture.cpp reads captures by:

    generate.py RENDERDOC_SOURCE [--learn CAPTURE.zip.xml ...]

RENDERDOC_SOURCE is a checkout of https://github.com/baldurk/renderdoc (made
from v1.47). What is written by a loop rather than member by member (OpenGL's
state as the frame starts) is learned from captures RenderDoc itself wrote as
XML (renderdoccmd convert -c zip.xml).

The text, a line each, its parts between "|":

    api NAME VERSION                         the chunks after it are of this API, as of this version
    enum NAME BYTES|VALUE=WORD...            (flags NAME ...: any of them together)
    struct NAME|FIELD...
    chunk NUMBER NAME|FIELD...
    initial KIND|FIELD...                    what follows in initial contents of this kind of resource
    next NUMBER STRUCT                       a Vulkan pNext structure's sType

    FIELD   NAME KIND [mods], NAME with "~" for a space, KIND: u8 to u64, i8 to i64, f32, f64, bool, char,
            str, buf, rest (bytes left to the chunk's end), id (and what it is of: id:VkImage), or an enum's or a
            struct's name; mods: [] (a count, then that many), ? (whether it is
            there, then it), * (again and again to the chunk's end), since=N and
            until=N (written from that version, before that version), if=FIELD,
            ifnot=FIELD (only where that field is true, or with :V,V one of these). "next" alone is a
            Vulkan structure's sType and pNext.
"""
import os
import re
import sys
import xml.etree.ElementTree as ET
import zlib

BASIC = {
    "uint32_t": "u32", "int32_t": "i32", "uint64_t": "u64", "int64_t": "i64", "uint16_t": "u16", "int16_t": "i16",
    "uint8_t": "u8", "int8_t": "i8", "byte": "u8", "float": "f32", "double": "f64", "bool": "bool", "char": "char", "int": "i32",
    "unsigned int": "u32", "size_t": "u64", "rdcstr": "str", "rdcinflexiblestr": "str", "bytebuf": "buf", "ResourceId": "id",
    "VkBool32": "u32", "VkDeviceSize": "u64", "VkDeviceAddress": "u64", "VkSampleMask": "u32", "VkFlags": "u32", "VkFlags64": "u64",
    "GLResource": "id:GLResource", "GLenum": "RDCGLenum", "GLint": "i32", "GLsizei": "i32", "GLuint": "u32", "GLfloat": "f32", "GLclampf": "f32",
    "GLdouble": "f64", "GLclampd": "f64", "GLboolean": "bool", "GLubyte": "u8", "GLbyte": "i8", "GLshort": "i16", "GLushort": "u16",
    "GLintptr": "u64", "GLsizeiptr": "u64", "GLint64": "i64", "GLuint64": "u64", "GLbitfield": "u32", "GLchar": "char", "GLfixed": "i32", "DWORD": "u32", "VkPackedVersion": "u32", "rest": "rest", "GLvoid": "u8",
}
# What a local's initial value does not say by itself.
LOCALS = {"unpackbuf != 0": "bool", "present": "bool"}


def clean(s):
    s = re.sub(r"/\*.*?\*/", " ", s, flags=re.S)
    s = re.sub(r"//[^\n]*", "", s)
    s = re.sub(r"STRING_LITERAL\((\"\w+\")\)", r"\1_lit", s)
    return s


def body_at(s, i):  # the text between the { at or after i and its }
    i = s.index("{", i)
    d = 0
    for j in range(i, len(s)):
        if s[j] == "{":
            d += 1
        elif s[j] == "}":
            d -= 1
            if not d:
                return s[i + 1:j], j + 1
    raise ValueError("no end")


def split_args(s):
    out, d, at = [], 0, 0
    for i, c in enumerate(s):
        d += c in "(<[{"
        d -= c in ")>]}"
        if c == "," and not d:
            out.append(s[at:i].strip())
            at = i + 1
    out.append(s[at:].strip())
    return [a for a in out if a]


# Structures whose members depend on each other's values, as DoSerialise has them.
IMAGES, BUFFERS, INLINE = "1,2,3,10", "6,7,8,9", "1000138000"
BY_HAND = {
    "DescriptorSetSlot": [
        "type VkDescriptorType since=21", "sampler id:VkSampler since=21 if=type:0,1",
        f"resource id since=21 ifnot=type:2147483647,{INLINE}", f"imageLayout VkImageLayout since=21 if=type:{IMAGES}",
        f"offset u64 since=21 if=type:{BUFFERS},{INLINE}", f"range u64 since=21 if=type:{BUFFERS},{INLINE}",
        "bufferInfo VkDescriptorBufferInfo until=21", "imageInfo VkDescriptorImageInfo until=21",
        "texelBufferView id:VkBufferView until=21", "InlineDataOffset u32 since=18 until=21"],
    "VkBufferCreateInfo": [
        "next", "flags VkBufferCreateFlags", "size u64", "usage VkBufferUsageFlags", "sharingMode VkSharingMode", "queueFamilyIndexCount u32",
        "pQueueFamilyIndices u32 [] if=sharingMode:1", "pQueueFamilyIndices u32 ? ifnot=sharingMode:1"],
    "VkAccelerationStructureGeometryKHR": [
        "next", "geometryType VkGeometryTypeKHR",
        "geometry.triangles VkAccelerationStructureGeometryTrianglesDataKHR if=geometryType:0",
        "geometry.aabbs VkAccelerationStructureGeometryAabbsDataKHR if=geometryType:1",
        "geometry.instances VkAccelerationStructureGeometryInstancesDataKHR if=geometryType:2",
        "flags VkGeometryFlagsKHR"],
}
CALL_BY_HAND = {
    "SetCommandAnnotation": ["key str", "valueType RENDERDOC_AnnotationType", "valueVectorWidth u32", "value str if=valueType:8", "value u64 [] ifnot=valueType:8"],
    "ContextConfiguration": ["Context id", "FBO id:GLResource", "InitParams GLInitParams"],
}


def by_value(field, kinds):  # "values", of a kind that another field's value says: {kind: values}
    return [f"values {k} [] if={field}:{','.join(map(str, v))}" for k, v in kinds.items()]


UNIFORMS = {"Float": "f32", "Double": "f64", "SInt": "i32", "UInt": "u32", "Bool": "u32"}
# (gl_common.h's AttribType, which of the calls it was beside it, and its UniformType.)
ATTRIBS = {k: [b | f for b in v for f in (0, 0x10, 0x20, 0x40)] for k, v in {"f64": [1], "f32": [2], "i16": [3], "u16": [4], "i8": [5], "u8": [6], "i32": [7], "u32": [8, 9]}.items()}
PACKED = ",".join(str(9 | f) for f in (0, 0x10, 0x20, 0x40))
STATE = ["state GLRenderState", "numAnnotations u32 since=36", "annotations rest since=36 if=numAnnotations"]
CALL_BY_HAND |= {
    "glVertexAttrib": ["attribtype AttribType", "count u32", "index u32", f"type RDCGLenum if=attribtype:{PACKED}", f"normalized bool if=attribtype:{PACKED}"] + by_value("attribtype", ATTRIBS),
    "glProgramUniformVector": ["Program id:GLResource", "location i32", "type UniformType", "count i32"] + by_value("type", {k: [i, i + 4, i + 8, i + 12] for i, k in ((1, "f32"), (2, "i32"), (3, "u32"), (4, "f64"))}),
    "glProgramUniformMatrix": ["Program id:GLResource", "location i32", "transpose bool", "type UniformType", "count i32"] + by_value("type", {"f32": range(17, 26), "f64": range(26, 35)}),
    "BeginCaptureFrame": STATE,
    "OpenGL 4": STATE,
    "Vulkan 4": ["ImageStates rest"],
    "ImageRefs": ["data rest"],
}
CALL_BY_HAND["SetQueueAnnotation"] = ["queue id:VkQueue"] + CALL_BY_HAND["SetCommandAnnotation"]


def locals_of(body):
    """The kinds of a function's own variables: {name: (kind, its [N])}."""
    out = {}
    for m in re.finditer(r"(?:^|[;{}])\s*(?:const )?((?:[\w:]+|rdcarray<[\w <>]+>)(?:\s*\*)?)\s+(\*?\w+(?:\[[^\]]*\])*(?:\s*=[^;,]*)?(?:,\s*\*?\w+(?:\s*=[^;,]*)?)*)\s*(?=;)|(?:^|[;{}])\s*(?:const )?([\w:]+(?:\s*\*)?)\s+(\*?\w+(?:\[[^\]]*\])*)\s*=[^;]*(?=;)", body):
        t, names = (m[1], m[2]) if m[1] else (m[3], m[4])
        if t in ("return", "delete", "else", "case", "goto"):
            continue
        for one in names.split(","):
            n = re.match(r"\s*(\*?)(\w+)((?:\[[^\]]*\])*)", one)
            if n:
                out.setdefault(n[2], (t + (" *" if n[1] else ""), n[3]))
    return out


class Source:
    def __init__(self, root):
        self.text = {}
        for folder, _, files in os.walk(root):
            for f in files:
                if f.endswith((".h", ".cpp")):
                    self.text[f] = clean(open(os.path.join(folder, f), encoding="utf-8", errors="replace").read())
        self.structs, self.enums, self.typedefs, self.handles = {}, {}, {}, set()
        self.kinds, self.serialisers, self.flagbits, self.notes = {}, {}, {}, []

    def declare(self, files):
        for f in files:
            t = self.text[f]
            for m in re.finditer(r"VK_DEFINE_(?:NON_DISPATCHABLE_)?HANDLE\((\w+)\)", t):
                self.handles.add(m[1])
            for m in re.finditer(r"typedef\s+(?:enum|struct|union)\s+(\w+)\s*\{", t):
                self.member_text(m, t)
            for m in re.finditer(r"\b(?:enum class|enum|struct|union)\s+(\w+)\s*(?::\s*[\w:<> ]+)?\s*\{", t):
                self.member_text(m, t)
            for m in re.finditer(r"typedef\s+([\w ]+?)\s+(\w+)\s*;", t):
                self.typedefs.setdefault(m[2], m[1].strip())

    def member_text(self, m, t):
        name = m[1]
        body, _ = body_at(t, m.end() - 1)
        head = m[0]
        if "enum" in head.split(name)[0]:
            if name in self.enums:
                return
            under = re.search(r":\s*(\w+)", head)
            size = {"uint8_t": 1, "byte": 1, "uint16_t": 2, "uint64_t": 8}.get(under[1] if under else "", 4)
            self.enums[name] = (size, body)
        elif name not in self.structs:
            self.structs[name] = body

    def enum_values(self, name):
        size, body = self.enums[name]
        all_gl = {}
        if name.startswith("GL") and "eGL_" in body and name != "GLenum":
            all_gl = dict((w, v) for v, w in self.enum_values("RDCGLenum")[1])
        body = re.sub(r"#\s*(?:if|endif|else|ifdef|define)[^\n]*", "", body)
        out, last, known = [], -1, {}
        for part in split_args(body):
            m = re.match(r"(\w+)\s*(?:=\s*(.*))?$", part, re.S)
            if not m:
                continue
            word, value = m[1], m[2]
            if value is None:
                v = last + 1
            else:
                value = re.sub(r"\((?:uint32_t|int|uint64_t)\)", "", value).strip()
                value = re.sub(r"\b(0x[0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", value)
                value = re.sub(r"\b(?:\w+::)?([A-Za-z_]\w*)\b", lambda k: str(known.get(k[1], all_gl.get(k[1], "?"))) if not re.match(r"0x", k[0]) else k[0], value)
                try:
                    v = int(eval(value, {"__builtins__": {}}, {}))
                except Exception:
                    continue
            known[word] = last = v
            if re.search(r"_(MAX_ENUM\w*|BEGIN_RANGE\w*|END_RANGE\w*|RANGE_SIZE\w*)$", word):
                continue
            if v not in [o[0] for o in out]:
                out.append((v, word))
        return size, out

    def fields_of(self, struct):  # a struct's members and their kinds as its header has them
        out = {}
        for m in re.finditer(r"([^;{}]+);", self.structs[struct]):
            line = re.sub(r"\s+", " ", m[1]).strip()
            line = re.sub(r"\b(const|struct|VKAPI_PTR|typename)\b", "", re.sub(r"=[^,]*", "", line)).strip()
            for k, one in enumerate(line.split(",")) if "<" not in line else [(0, line)]:
                if k == 0:
                    mm = re.match(r"(.*?[\s\*>])(\w+)((?:\[\w*\])*)(?:\s*:\s*\d+)?$", one.strip())
                    if not mm:
                        break
                    kind, name, dims = mm[1].strip(), mm[2], mm[3]
                else:
                    mm = re.match(r"\s*(\w+)((?:\[\w*\])*)$", one)
                    if not mm:
                        break
                    name, dims = mm[1], mm[2]
                out[name] = (re.sub(r"\s+", " ", kind), dims)
        return out

    def find_words(self):
        """The words RenderDoc shows some values as, by their enum's."""
        self.shown = {}
        for t in self.text.values():
            for m in re.finditer(r"rdcstr DoStringise\(const (\w+) &el\)\s*\{", t):
                self.shown[m[1]] = dict(re.findall(r"STRINGISE_\w*NAMED\(\s*(\w+),\s*\"([^\"]+)\"\s*\)", body_at(t, m.end() - 1)[0]))

    def find_serialisers(self, files):
        for f in files:
            t = self.text[f]
            for m in re.finditer(r"void DoSerialise\(SerialiserType &ser, (?:const )?(\w+) &el\)\s*\{", t):
                self.serialisers.setdefault(m[1], body_at(t, m.end() - 1)[0])


class Writer:
    def __init__(self, src, learned):
        self.src, self.learned = src, learned
        self.structs, self.enums, self.busy, self.wanted = {}, {}, set(), {}

    # A C++ kind as a capture's, or None.
    def kind(self, t):
        t = re.sub(r"\b(const|struct|enum)\b", "", t).replace("&", "").strip()
        m = re.match(r"rdcarray<(.*)>$", t)
        if m:
            k = self.kind(m[1])
            return k and k + " []"
        if re.sub(r"\s", "", t) in ("char*", "GLchar*", "LPCWSTR", "LPCSTR"):
            return "str"
        t = {"rdcwstr": "rdcstr", "DescriptorSetSlotBufferInfo": "VkDescriptorBufferInfo", "DescriptorSetSlotImageInfo": "VkDescriptorImageInfo"}.get(t, t)
        if t in BASIC:
            k = BASIC[t]
            if k == "RDCGLenum":
                self.enum(k)
            return k
        if t in self.src.handles:
            return "id:" + t
        if t in self.src.enums:
            self.enum(t)
            return t
        m = re.match(r"(Vk\w+?)Flags(\d?)(\w*)$", t)
        if m and (bits := f"{m[1]}FlagBits{m[2]}{m[3]}") in self.src.enums:
            self.enum(bits, t)
            return t
        if t in self.src.serialisers or t in self.learned:
            return t if self.struct(t) else None
        if t in self.src.typedefs and self.src.typedefs[t] != t:
            return self.kind(self.src.typedefs[t])
        return None

    def enum(self, name, flags=None):
        if (flags or name) not in self.enums:
            size, values = self.src.enum_values(name)
            if flags and (flags.endswith("Flags2") or "Flags2" in flags):
                size = 8
            words = self.src.shown.get(name, {})
            values = [(v, words.get(word, word)) for v, word in values]
            if not flags and (re.match(r"Vk\w+FlagBits", name) or (all(v & (v - 1) == 0 or not v for v, _ in values) and re.search(r"(bitfield|Bits|Flags)", name))):
                flags = name
            if name == "GLframebufferbitfield":
                flags = name
            self.enums[flags or name] = (bool(flags), size, values)

    def struct(self, name):
        if name in self.structs:
            return self.structs[name] is not None
        self.structs[name] = []  # (one in itself is being read)
        body = self.src.serialisers.get(name)
        if name == "ProgramUniformValue" and body:
            fields = [f.replace("values ", "data ") for f in self.by_switch(body)]
            self.kind("RDCGLenum")
        elif name in BY_HAND:
            fields = BY_HAND[name]
            for f in fields:
                if f != "next":
                    self.kind(f.split()[1])
        else:
            fields = self.members(name, body) if body is not None else None
        if fields is None and name in self.learned:
            fields = self.learned[name]
        self.structs[name] = fields
        if fields is None:
            self.src.notes.append("struct " + name)
        return fields is not None

    def by_switch(self, body):
        """OpenGL's uniforms: which kind of values follow is a switch on its Type."""
        gl = dict((word, v) for v, word in self.src.enum_values("RDCGLenum")[1])
        by = {}
        for m in re.finditer(r"((?:case eGL_\w+:\s*)+)baseType = VarType::(\w+)", body):
            by.setdefault(UNIFORMS[m[2]], []).extend(gl[w] for w in re.findall(r"eGL_\w+", m[1]) if w in gl)
        other = [v for k, vs in by.items() if k != "f32" for v in vs]
        return ["Type RDCGLenum", "Location i32"] + by_value("Type", {k: v for k, v in by.items() if k != "f32"}) + ["values f32 [] ifnot=Type:" + ",".join(map(str, other))]

    def statements(self, body):
        """The writing statements of a function's body: (statement, since, condition), of an if and its else the one that writes something."""
        body = re.sub(r"#if ENABLED\(RDOC_(?:DEVEL|WIN32)\).*?#endif", "", body, flags=re.S)
        body = re.sub(r"^\s*#.*$", "", body, flags=re.M)
        i, out = 0, []

        def skip(i):
            while i < len(body) and body[i].isspace():
                i += 1
            return i

        def paren(i):
            d = 0
            for j in range(i, len(body)):
                d += body[j] == "("
                d -= body[j] == ")"
                if not d:
                    return j + 1

        def one(i, since, cond):
            i = skip(i)
            if i >= len(body):
                return i, []
            if body[i] == "{":
                got, i = [], i + 1
                while True:
                    i = skip(i)
                    if i >= len(body) or body[i] == "}":
                        return i + 1, got
                    i, g = one(i, since, cond)
                    got += g
            m = re.compile(r"(if|for|while|switch)\s*(?=\()").match(body, i)
            if m:
                e = paren(m.end())
                c = re.sub(r"\s+", " ", body[m.end() + 1:e - 1])
                s2, c2 = since, cond
                v = re.search(r"VersionAtLeast\((\w+)\)", c)
                if v:
                    s2 = int(v[1], 0)
                v = v or re.search(r"VersionLess\((\w+)\)", c)
                if v and not s2:
                    s2 = -int(v[1], 0)
                j, got = one(e, s2, cond)
                k = skip(j)
                other = None
                if re.compile(r"else\b").match(body, k):
                    j, other = one(k + 4, since, cond)
                if m[1] == "if" and "SerialiseUnmap(" in c:
                    return j, [("SerialiseUnmap()", since, cond)]
                if m[1] == "if" and "ser.IsWriting()" in c and "IsReading()" not in c:
                    return j, other or []
                if m[1] in ("for", "while") and any(g[0].startswith(("SERIALISE", "ser.")) for g in got):
                    raise ValueError("a loop")
                if m[1] == "if" and any("SERIALISE" in g[0] or "ser.Ser" in g[0] for g in got + (other or [])):
                    b = re.match(r"(!?)(\w+)$", c)
                    if b and not any("EMPTY" in g[0] for g in other or []):
                        got = [(g[0], g[1], (("ifnot=" if b[1] else "if=") + b[2])) for g in got]
                        other = [(g[0], g[1], (("if=" if b[1] else "ifnot=") + b[2])) for g in other or []]
                        return j, got + other
                    arms = [sorted(re.sub(r"_EMPTY|_TYPED|\(.*", "", g[0]) for g in arm if g[0].startswith("SERIALISE_")) for arm in (got, other or [])]
                    if any("EMPTY" in g[0] for g in got + (other or [])) and arms[0] != arms[1]:
                        raise ValueError("arms that differ, by " + c)
                    if other and any("EMPTY" in g[0] for g in got) and not any("EMPTY" in g[0] for g in other):
                        return j, other
                    if not v and not other and "el." in c or (not v and not other and not c.startswith("ser.IsReading")):
                        raise ValueError("if " + c)
                return j, got
            m = re.compile(r"(do|else|try)\b").match(body, i)
            if m:
                return one(m.end(), since, cond)
            d = 0
            for j in range(i, len(body)):
                d += body[j] in "({"
                d -= body[j] in ")}"
                if body[j] == ";" and not d:
                    return j + 1, [(re.sub(r"\s+", " ", body[i:j]).strip(), since, cond)]
                if d < 0:
                    return j, []
                if body[j] == ")" and not d and re.compile(r"\s*\n\s*(SERIALISE|if|ser\.|\{)").match(body, j + 1):
                    return j + 1, [(re.sub(r"\s+", " ", body[i:j + 1]).strip(), since, cond)]
            return len(body), []

        while i < len(body):
            i, got = one(i, 0, "")
            if got and got[-1][0] == "" and i >= len(body):
                break
            out += got
        return out

    def finish(self, name, kind, stmt, since, cond, opt=False):
        t = re.search(r"\.TypedAs\(\"([\w ]+)\"_lit\)", stmt)
        if t and kind and kind.split()[0].startswith("id"):
            kind = "id:" + t[1] + kind[len(kind.split()[0]):]
        n = re.search(r"\.Named\(\"([^\"]+)\"_lit\)", stmt)
        if n:
            name = n[1]
        return name.replace(" ", "~") + " " + kind + (" ?" if opt else "") + (f" since={since}" if since > 0 else f" until={-since}" if since else "") + (" " + cond if cond else "")

    def by_name(self, stmt, kinds, since, cond):
        """A ser.Serialise("name"_lit, what, how many...) as a field, or None."""
        m = re.match(r"ser\.Serialise\(", stmt)
        d = 0
        for j in range(m.end() - 1, len(stmt)):
            d += stmt[j] == "("
            d -= stmt[j] == ")"
            if not d:
                break
        args = split_args(stmt[m.end():j])
        name = re.match(r"\"([^\"]+)\"_lit$", args[0])[1]
        what = re.sub(r"\.data\(\)$", "", args[1])
        kind, dims = kinds.get(re.sub(r"^el\.", "", what), (None, ""))
        t = re.search(r"\.TypedAs\(\"(\w+)\"_lit\)", stmt)
        if kind is None and t:
            kind = t[1] + (" *" if len(args) > 2 else "")
        if kind is None:
            return None
        kind = kind.replace("const ", "").strip()
        many = len(args) > 2 and "SerialiserFlags" not in args[2]
        if many:
            kind = re.sub(r"\*\s*$", "", kind).strip()
            if kind in ("void", "byte", "GLubyte", "uint8_t"):
                return self.finish(name, "buf", stmt, since, cond)
        k = self.kind(kind)
        return k and self.finish(name, k + (" []" if many or dims else ""), stmt, since, cond)

    def members(self, struct, body):
        have = self.src.fields_of(struct) if struct in self.src.structs else {}
        own = {**have, **locals_of(body)}
        out = []
        try:
            for stmt, since, cond in self.statements(body):
                if stmt.startswith("SerialiseNext("):
                    out.append("next")
                    continue
                m = re.match(r"SERIALISE_(MEMBER\w*|ELEMENT\w*)\((.*?)\)(?:\s*\.|$)", stmt) or re.match(r"SERIALISE_(MEMBER\w*|ELEMENT\w*)\((.*)\)", stmt)
                if not m:
                    if stmt.startswith("ser.Serialise(\"") and (f := self.by_name(stmt, own, since, cond)):
                        out.append(f)
                        continue
                    if re.match(r"(ser\.Serialise|DoSerialise|SERIALISE_)", stmt) and not stmt.startswith(("SERIALISE_CHECK",)):
                        raise ValueError(stmt)
                    continue
                how, args = m[1], split_args(m[2])
                if how == "MEMBER_SIZE_T":
                    out.append(self.finish(args[0], "u64", stmt, since, cond))
                    continue
                typed = args.pop(0) if "TYPED" in how or "VKFLAGS" in how else None
                name = args[0]
                kind, dims = (own if how.startswith("ELEMENT") else have).get(name, (None, ""))
                if "." in name:
                    outer, inner = name.split(".", 1)
                    kind, dims = self.src.fields_of(have[outer][0]).get(inner, (None, "")) if outer in have and have[outer][0] in self.src.structs else (None, "")
                if typed:
                    kind = typed + (" *" if "ARRAY" in how else "")
                if kind is None:
                    raise ValueError("what " + struct + "." + name + " is")
                if "ARRAY" in how or "OPT" in how:
                    kind = re.sub(r"\*\s*$", "", kind).strip()
                    if "ARRAY" in how and kind in ("void", "GLvoid", "byte", "uint8_t"):
                        out.append(self.finish(name, "buf", stmt, since, cond))
                        continue
                if dims and kind == "char":
                    kind, dims = "char *", ""
                k = self.kind(kind)
                if not k:
                    raise ValueError(f"{struct}.{name}: {kind}")
                out.append(self.finish(name, k + (" []" if "ARRAY" in how or dims else ""), stmt, since, cond, "OPT" in how))
        except (ValueError, KeyError) as e:
            self.src.notes.append(f"{struct}: {e}")
            return None
        return out

    def call(self, name, params, body):
        kinds = {}
        for p in split_args(params)[1:]:
            m = re.match(r"(.*?[\s\*&])(\w+)((?:\[\w*\])*)$", p.strip())
            if m:
                kinds[m[2]] = (m[1].strip(), m[3])
        for n, k in locals_of(body).items():
            kinds.setdefault(n, k)
        kinds["apply.writes"] = ("rdcarray<VkWriteDescriptorSet>", "")
        end = re.search(r"SERIALISE_CHECK_READ_ERRORS\(\)", body)
        out = []
        for stmt, since, cond in self.statements(body[:end.start()] if end else body):
            if "SerialiseUnmap(" in stmt:
                out.append("MapData buf")
                continue
            if re.match(r"Serialise_DebugMessages\(", stmt):
                out.append("DebugMessages DebugMessage []")
                self.kind("DebugMessage")
                continue
            if stmt.startswith("ser.Serialise(\"") and (f := self.by_name(stmt, kinds, since, cond)):
                out.append(f)
                continue
            m = re.match(r"SERIALISE_ELEMENT(\w*)\(", stmt)
            if not m:
                if re.match(r"(ser\.Serialise|Serialise_)", stmt):
                    raise ValueError(stmt)
                continue
            d = 0
            for j in range(m.end() - 1, len(stmt)):
                d += stmt[j] == "("
                d -= stmt[j] == ")"
                if not d:
                    break
            how, args = m[1], split_args(stmt[m.end():j])
            if how in ("", "_ARRAY", "_OPT", "_TYPED", "_ARRAY_TYPED"):
                typed = args.pop(0) if "TYPED" in how else None
                field = args[0]
                if field not in kinds and not typed:
                    raise ValueError("what " + field + " is")
                kind, dims = (typed + (" *" if "ARRAY" in how else ""), "") if typed else kinds[field]
                kind = kind.replace("const ", "").strip()
                if "ARRAY" in how or "OPT" in how:
                    kind = re.sub(r"\*\s*(const)?\s*$", "", kind).strip()
                    if "ARRAY" in how and kind in ("void", "GLvoid", "byte", "GLubyte", "uint8_t"):
                        out.append(self.finish(field, "buf", stmt, since, cond))
                        continue
                k = self.kind(kind)
                if not k:
                    raise ValueError(field + ": " + kind)
                out.append(self.finish(field, k + (" []" if "ARRAY" in how or dims else ""), stmt, since, cond, "OPT" in how))
            elif how == "_LOCAL":
                field, value = args[0], ", ".join(args[1:])
                k = None
                if value in LOCALS:
                    k = LOCALS[value]
                elif re.search(r"(GetResID\(|->GetResourceID\(\)|GetSyncID\(|GetUndoID|GetResourceManager\(\)->GetOriginalID|\bResourceId\(|GetCtxData|\.id$|FakeVAO)", value) and not re.search(r"\bGetSize", value):
                    k = "id:GLResource" if name.startswith("gl") else "id"
                elif re.match(r"\w+Res\(", value):
                    k = "id:GLResource"
                elif (m := re.match(r"\((\w+)\)\s*\(?\w", value)) or (m := re.match(r"(uint\d+_t|bool|rdcstr|bytebuf)\(", value)):
                    k = self.kind(m[1])
                elif (m := re.match(r"\*(\w+)$", value)) and m[1] in kinds:
                    k = self.kind(re.sub(r"\*\s*$", "", kinds[m[1]][0]))
                elif "rdcstr(" in value or "Wide2UTF8(" in value or value.endswith("->pObjectName"):
                    k = "str"
                elif value in kinds:
                    k = self.kind(kinds[value][0]) or (self.kind(kinds[value][0].replace("*", "").strip()))
                elif re.search(r"(==|!=|&&|\|\||^!)", value):
                    k = "bool"
                if not k:
                    raise ValueError(f"{field} = {value}")
                out.append(self.finish(field, k, stmt, since, cond))
        return out


def chunk_names(src, file, enum, first=1000):
    """(number, function) by an API's enumeration of its chunks, and what RenderDoc calls each."""
    _, values = src.enum_values(enum) if enum in src.enums else (0, [])
    body = src.enums[enum][1]
    out, at = [], first
    for part in split_args(re.sub(r"\(uint32_t\)SystemChunk::FirstDriverChunk", str(first), body)):
        m = re.match(r"(\w+)(?:\s*=\s*(\w+))?$", part)
        if not m:
            continue
        if m[2]:
            at = int(m[2]) if m[2].isdigit() else dict((b, a) for a, b in out).get(m[2], at)
        out.append((at, m[1]))
        at += 1
    names = dict(re.findall(r"STRINGISE_ENUM_CLASS_NAMED\((\w+),\s*\"([^\"]+)\"\)", src.text[file].split(f"DoStringise(const {enum} ")[1].split("END_ENUM")[0])) if f"DoStringise(const {enum} " in src.text[file] else {}
    seen, got = set(), []
    for n, w in out:
        if w == "Max" or n in seen or w == "Count":
            continue
        seen.add(n)
        got.append((n, w, names.get(w, w)))
    return got


def learn(paths):
    """Structures as captures in XML have them: {name: fields}, and an API's chunks that only they show."""
    structs, chunks = {}, {}

    def kind(e):
        t, a = e.tag, e.attrib
        w = int(a.get("width", 4))
        if t in ("uint", "int", "float"):
            return {"uint": "u", "int": "i", "float": "f"}[t] + str(8 * w)
        if t == "bool":
            return "bool"
        if t == "string":
            return "str"
        if t == "buffer":
            return "buf"
        if t == "ResourceId":
            return "id:" + a.get("typename", "") if a.get("typename") not in (None, "ResourceId") else "id"
        if t == "enum":
            return a["typename"]
        if t == "struct":
            note(a["typename"], list(e))
            return a["typename"]
        if t == "array":
            if len(e):
                return kind(e[0]) + " []"
            return {"uint32_t": "u32", "int32_t": "i32", "float": "f32", "ResourceId": "id", "string": "str"}.get(a.get("typename"), a.get("typename", "u32")) + " []"
        return None

    def note(name, members):
        fields = []
        for c in members:
            k = kind(c)
            if k is None:
                fields = None
                break
            fields.append(c.get("name").replace(" ", "~") + " " + k + (" ?" if c.get("nullable") else ""))
        if fields is not None and name not in structs:
            structs[name] = fields

    for p in paths:
        root = ET.parse(p).getroot()
        api = root.find("header/driver").text
        for c in root.find("chunks"):
            if c.get("opaque"):
                continue
            fields = [(x.get("name").replace(" ", "~"), kind(x), x.get("nullable")) for x in c]
            if all(f[1] for f in fields):
                chunks.setdefault((api, int(c.get("id"))), (c.get("name"), [n + " " + k + (" ?" if o else "") for n, k, o in fields]))
    return structs, chunks


def api(w, src, name, version, enum, stringise, klass):
    lines, good, missed = [], 0, []
    functions = {}
    for t in src.text.values():
        for m in re.finditer(r"bool " + (klass or "NONE") + r"::Serialise_(\w+)\(\s*SerialiserType &ser([^)]*)\)\s*\{", t):
            functions.setdefault(m[1], ("ser" + m[2], body_at(t, m.end() - 1)[0]))
    # (Several calls are written by one function: RenderDoc's switch says which.)
    written = {}
    for t in src.text.values():
        for m in re.finditer(r"((?:case " + enum + r"::\w+:\s*)+)(?:\{[^}]*?)?return [^;]*?Serialise_(\w+)\(\s*ser", t):
            for word in re.findall(r"::(\w+):", m[1]):
                written[word] = m[2]
    for number, word, shown in chunk_names(src, stringise, enum):
        fields = (CALL_BY_HAND.get(word) or CALL_BY_HAND.get(written.get(word))) if klass else None
        for f in fields or []:
            w.kind(f.split()[1])
        learned = w.chunks.get((name, number))
        f = functions.get(written.get(word, word))
        if f and not fields:
            try:
                fields = w.call(word, *f)
            except ValueError as e:
                src.notes.append(f"{word}: {e}")
        if fields is None and learned:
            fields = learned[1]
            for x in fields:
                w.kind(x.split()[1])
        if fields is None:
            missed += [word] if klass else []
            lines.append(f"chunk {number} {shown}|?")
        else:
            good += 1
            lines.append("|".join([f"chunk {number} {shown}"] + fields))
    print(f"{name}: {good} calls, {len(missed)} by name only: {' '.join(missed[:400])}", file=sys.stderr)
    return [f"api {name} {version}"] + lines


SYSTEM = {1: "Internal::Driver Initialisation Parameters", 2: "Internal::List of Initial Contents Resources", 3: "Internal::Initial Contents", 4: "Internal::Beginning of Capture", 5: "Internal::Frame Metadata", 6: "Internal::End of Capture"}


def main():
    args = sys.argv[1:]
    learned, chunks = learn(args[args.index("--learn") + 1:]) if "--learn" in args else ({}, {})
    src = Source(args[0])
    src.declare([f for f in ("vulkan_core.h", "vulkan_win32.h", "vulkan_android.h", "renderdoc_app.h", "d3d11_common.h", "d3d12_common.h", "vk_common.h", "vk_manager.h", "vk_core.h", "vk_resources.h", "vk_state.h", "vk_info.h", "core.h", "resource_manager.h", "replay_enums.h", "data_types.h", "gl_common.h", "gl_driver.h", "gl_manager.h", "gl_enum.h", "gl_renderstate.h", "gl_resources.h", "gl_initstate.h", "gl_shader_refl.h", "gl_program_iterate.cpp", "gl_draw_funcs.cpp", "gl_shader_funcs.cpp", "gl_buffer_funcs.cpp", "gl_query_funcs.cpp") if f in src.text])
    src.find_serialisers(list(src.text))
    src.find_words()
    # (What writes itself as one value.)
    for t in ("ResourceId", "GLResource"):
        src.serialisers.pop(t, None)
    w = Writer(src, learned)
    w.chunks = chunks
    out = []
    for name, version, enum, stringise, klass in (("Vulkan", 0x20, "VulkanChunk", "vk_stringise.cpp", "WrappedVulkan"), ("OpenGL", 0x24, "GLChunk", "gl_stringise.cpp", "WrappedOpenGL"),
                                                  ("D3D11", 0, "D3D11Chunk", "d3d11_stringise.cpp", ""), ("D3D12", 0, "D3D12Chunk", "d3d12_stringise.cpp", "")):
        # (Of Direct3D only the calls' names: their parameters are Windows' own structures.):
        got = api(w, src, name, version, enum, stringise, klass)
        first = []
        for n, title in SYSTEM.items():
            have = chunks.get((name, n))
            fields = CALL_BY_HAND.get(f"{name} {n}") or (have and have[1])
            if n != 3 and fields is not None:
                first.append("|".join([f"chunk {n} {have[0] if have else title}"] + fields))
                for f in fields:
                    w.kind(f.split()[1])
        out += got[:1] + first + EXTRA.get(name, []) + got[1:]
        for line in EXTRA.get(name, []):
            for f in line.split("|")[1:]:
                w.kind(f.split()[1])
    # (Vulkan's structures that come behind another.)
    nexts = []
    values = {word: v for v, word in src.enum_values("VkStructureType")[1]}
    for m in re.finditer(r"PNEXT_STRUCT\(\s*(VK_STRUCTURE_TYPE_\w+)\s*,\s*\\?\s*(Vk\w+)\s*\)", src.text["vk_serialise.cpp"]):
        if m[1] in values and w.kind(m[2]):
            nexts.append(f"next {values[m[1]]} {m[2]}")
    w.enum("VkStructureType")
    for s in list(w.structs):  # (what only a capture showed)
        for f in w.structs[s] or []:
            if f != "next":
                w.kind(f.split()[1])
    # (Both arms of an if by what is no parameter write the same.)
    for i, line in enumerate(out):
        parts = line.split("|")
        names, kept = set(), []
        for f in parts[1:]:
            m = re.search(r" (if|ifnot)=(\w+)\S*", f)
            if m and m[2] not in names:
                f = f.replace(m[0], "")
                if kept and kept[-1] == f:
                    continue
                src.notes.append(parts[0] + ": by " + m[2])
            names.add(f.split()[0])
            kept.append(f)
        out[i] = "|".join(parts[:1] + kept)
    head = []
    for n, (flags, size, values) in sorted(w.enums.items()):
        prefix = "e" if n == "RDCGLenum" or n.startswith("GL") else ""
        head.append("|".join([("flags " if flags else "enum ") + f"{n} {size}"] + [f"{v}={word[1:] if prefix and word.startswith('eGL_') else word}" for v, word in values]))
    head += ["|".join(["struct " + n] + f) for n, f in sorted(w.structs.items()) if f is not None]
    text = "\n".join(head + sorted(set(nexts)) + out) + "\n"
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "calls.z"), "wb") as f:
        f.write(zlib.compress(text.encode(), 9))
    if "GFX_TEXT" in os.environ:
        open(os.environ["GFX_TEXT"], "w").write(text)
    print(len(text), "bytes of text", file=sys.stderr)
    if "GFX_NOTES" in os.environ:
        open(os.environ["GFX_NOTES"], "w").write("\n".join(src.notes) + "\n")


# What a resource held as the frame started: written by kind of resource, in RenderDoc's Serialise_InitialState.
EXTRA = {
    "Vulkan": [
        "chunk 3 Internal::Initial Contents|type VkResourceType|id id",
        "initial eResDescriptorSet|Bindings DescriptorSetSlot []|NumBindings u32|InlineData buf since=18",
        "initial eResBuffer|sparseTables rest",
        "initial eResDeviceMemory|IsSparse bool since=9|ContentsSize u64|Contents buf",
        "initial eResImage|IsSparse bool since=9|sparseTables rest if=IsSparse|ContentsSize u64 ifnot=IsSparse|Contents buf ifnot=IsSparse",
    ],
    "OpenGL": [
        "chunk 3 Internal::Initial Contents|id id:GLResource|Type GLNamespace",
        "initial Buffer|BufferContentsSize u64|BufferContents buf",
        "initial Program|InputBindings ProgramBinding []|OutputBindings ProgramBinding []|ProgramUniforms ProgramUniforms",
        "initial Texture|TextureState TextureStateInitialData|SubresourceContents buf *",
        "initial Framebuffer|FramebufferState FramebufferInitialData",
        "initial Sampler|SamplerState SamplerInitialData",
        "initial Feedback|TransformFeedbackState FeedbackInitialData",
        "initial Program Pipeline|ProgramPipelineState PipelineInitialData",
        "initial Vertex Array|VAOState VAOInitialData",
        "initial Renderbuffer",
    ],
}

if __name__ == "__main__":
    main()
