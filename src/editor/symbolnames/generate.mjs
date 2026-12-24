// Makes names.z, the characters src/editor/symbolnames.cpp knows by name:
// Unicode's (but for those whose name is their number: CJK, Hangul, Tangut
// and the like) and the icons of Nerd Fonts. Run on a new Unicode or a new
// Nerd Fonts:
//
//   npm pack @unicode/unicode-18.0.0      (unpacked: DIR/package)
//   curl -O https://raw.githubusercontent.com/ryanoasis/nerd-fonts/v3.4.0/glyphnames.json
//   node generate.mjs DIR/package glyphnames.json names.z
//
// The file is zlib's, of a line for each name in the order of the
// characters: how far its number is past the line before's in hex (nothing
// for the same one again), "=" for a mathematical character, "+" for a Nerd
// Fonts icon or " " for any other, and the name in lower case (Unicode's
// "lamda" as everyone else writes it).
import { readFileSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { deflateSync } from 'node:zlib';

const [dir, glyphs, out] = process.argv.slice(2);
const load = async (p) => (await import(pathToFileURL(resolve(dir, p)))).default;

const names = await load('Names/index.mjs');  // (a Map of numbers to names)
const math = new Set(await load('Binary_Property/Math/code-points.mjs'));
const numbered = /-[0-9A-F]{4,6}$|^HANGUL SYLLABLE |^<|^VARIATION SELECTOR-|^TAG /;

const all = [];
for (const [cp, name] of names)
    if (cp > 0x20 && !(cp >= 0x7f && cp < 0xa0) && !numbered.test(name)) all.push([cp, math.has(cp) ? '=' : ' ', name.toLowerCase().replaceAll('lamda', 'lambda')]);
const icons = JSON.parse(readFileSync(glyphs, 'utf8'));
delete icons.METADATA;
for (const [name, { code }] of Object.entries(icons)) all.push([parseInt(code, 16), '+', name.toLowerCase().replaceAll('lamda', 'lambda')]);
all.sort((a, b) => a[0] - b[0] || (a[2] < b[2] ? -1 : a[2] > b[2] ? 1 : 0));

let text = '', last = 0;
for (const [cp, kind, name] of all) {
    text += (cp === last ? '' : (cp - last).toString(16)) + kind + name + '\n';
    last = cp;
}
const packed = deflateSync(Buffer.from(text), { level: 9, memLevel: 9 });
writeFileSync(out, packed);
console.log(`${all.length} names, ${text.length} bytes, ${packed.length} packed`);
