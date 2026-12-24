#!/bin/sh
# Makes the files tests/nest has, with the tools that make such files for
# real: squashfs-tools, e2fsprogs, dosfstools and mtools, cpio, GNU tar,
# zip, dtc and U-Boot's mkimage, gptfdisk, and from pip littlefs-python,
# imgtool and esptool; ESP-IDF's spiffsgen.py and gen_esp32part.py are
# given by their folder. They are kept in the repository (the large ones
# packed by xz), so that the tests need none of these.
#   sh make.sh ESP_IDF_SCRIPTS [OUT]
set -e
cd "$(dirname "$0")"
idf=$1
out=$(cd "${2:-.}" && pwd)
bins=$(cd ../binaries && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export SOURCE_DATE_EPOCH=1700000000 TZ=UTC LC_ALL=C
r=$tmp/root
mkdir -p "$r/etc" "$r/bin" "$r/usr/lib/apk/db" "$r/a folder/deeper"
echo 'hello from the inside' >"$r/etc/motd"
: >"$r/etc/empty"
printf 'NAME="Test Linux"\nID=testlinux\nVERSION_ID="4.2"\n' >"$r/etc/os-release"
printf 'P:busybox\nV:1.36.1-r5\nA:armv7\nT:Size optimized toolbox\nL:GPL-2.0-only\n\nP:musl\nV:1.2.4-r2\nA:armv7\nL:MIT\n' >"$r/usr/lib/apk/db/installed"
python3 - "$r" <<'P'
import random, sys
r = sys.argv[1]
rnd = random.Random(7)
# (Random and even stretches, over more than one of any filesystem's blocks, a hole in it.)
open(r + '/bin/busybox', 'wb').write(b'\x00BusyBox v1.36.1 (2023-11-01)\x00' + b''.join(rnd.randbytes(1200) + b'text that packs well ' * 900 for _ in range(6)) + bytes(140000) + rnd.randbytes(5000))
open(r + '/a folder/deeper/long name with spaces.txt', 'w').write('\n'.join(f'line {i}' for i in range(700)) + '\n')
P
ln -s busybox "$r/bin/sh"
find "$r" -exec touch -h -d @1700000000 {} +
(cd "$r" && find . -type f | sort | xargs -d '\n' sha256sum | sed 's#\./##') >"$out/root.sha256"

sq="-quiet -no-progress -all-root -noappend"
for c in gzip xz zstd lz4 lzo; do
    b=131072
    [ $c = xz ] && b=16384
    mksquashfs "$r" "$out/root-$c.squashfs" $sq -comp $c -b $b
done
rm "$out/root-gzip.squashfs"
mksquashfs "$r" "$out/root-gzip.squashfs" $sq -comp gzip -b 4096 -no-fragments
for k in 2 4; do
    rm -f "$tmp/root.ext$k"
    b=1024
    [ $k = 4 ] && b=4096
    mke2fs -q -O ^has_journal -t ext$k -b $b -d "$r" -L data$k -U 00000000-0000-0000-0000-00000000000$k -E hash_seed=00000000-0000-0000-0000-000000000001 "$tmp/root.ext$k" 2M
    xz -9 -c "$tmp/root.ext$k" >"$out/root.ext$k.xz"
done
for f in 12 16 32; do
    s=$tmp/root.fat$f
    size=2048
    [ $f = 16 ] && size=9000
    mkfs.fat -C -F $f -i 1234ABCD -n CARD -S 512 -s 1 "$s" $size >/dev/null
    (cd "$r" && MTOOLS_SKIP_CHECK=1 mcopy -i "$s" -s -m etc usr 'a folder' :: && mmd -i "$s" ::bin && mcopy -i "$s" -m bin/busybox ::bin/)
    xz -9 -c "$s" >"$out/root.fat$f.xz"
done
(cd "$r" && find . | sort | cpio -o -H newc --reproducible --quiet) | gzip -9n >"$out/root.cpio.gz"
(cd "$r" && tar --sort=name --owner=0 --group=0 -cf - *) | bzip2 -9 >"$out/root.tar.bz2"
(cd "$r" && find . -type f | sort | zip -q -X "$tmp/root.zip" -@ && cp "$tmp/root.zip" "$out/root.zip")

# A microcontroller's: LittleFS and SPIFFS, an ESP32's whole flash with both.
python3 - "$r" "$tmp" <<'P'
import os, sys
from littlefs import LittleFS
r, tmp = sys.argv[1:]
fs = LittleFS(block_size=4096, block_count=128, read_size=16, prog_size=16)
fs.mkdir('/scratch')
for i in range(200):  # (logs folded together, folders split over several blocks)
    with fs.open(f'/scratch/file{i:03}', 'w') as f: f.write('x' * (i % 40 if i % 8 == 0 else i % 10))
for i in range(0, 200, 2): fs.remove(f'/scratch/file{i:03}')
for d, _, files in os.walk(r):
    at = d[len(r):] or '/'
    if at != '/': fs.mkdir(at)
    for n in files:
        if not os.path.islink(d + '/' + n):
            with fs.open(at.rstrip('/') + '/' + n, 'wb') as f: f.write(open(d + '/' + n, 'rb').read())
open(tmp + '/root.littlefs', 'wb').write(fs.context.buffer)
os.makedirs(tmp + '/spiffs/www')
open(tmp + '/spiffs/www/index.html', 'w').write('<h1>served</h1>\n' * 100)
open(tmp + '/spiffs/wifi.json', 'w').write('{"ssid": "test"}\n')
P
xz -9 -c "$tmp/root.littlefs" >"$out/root.littlefs.xz"
python3 "$idf/spiffsgen.py" 65536 "$tmp/spiffs" "$tmp/www.spiffs"
xz -9 -c "$tmp/www.spiffs" >"$out/www.spiffs.xz"
printf 'nvs,data,nvs,0x9000,0x6000\nfactory,app,factory,0x10000,0x20000\nstorage,data,spiffs,0x30000,0x10000\nfiles,data,littlefs,0x40000,0x80000\nspare,data,0x40,0xc0000,0x1000\n' >"$tmp/parts.csv"
python3 "$idf/gen_esp32part.py" -q "$tmp/parts.csv" "$tmp/parts.bin"
python3 - "$tmp" <<'P'
# An app as esptool's elf2image lays it out, its description first (esp_app_desc_t).
import hashlib, struct, sys
tmp = sys.argv[1]
def s(t, n): return t.encode().ljust(n, b'\0')
desc = struct.pack('<IIII', 0xABCD5432, 0, 0, 0) + s('1.4.0', 32) + s('weather', 32) + s('12:00:00', 16) + s('Nov 14 2023', 16) + s('v5.1.2', 32) + bytes(32 + 80)
segs = [(0x3F400020, desc + s('mbed TLS 3.4.1', 32)), (0x40080000, bytes(range(256)) * 8)]
img = struct.pack('<BBBBI', 0xE9, len(segs), 2, 0x20, 0x40080000) + bytes([0xEE, 0, 0, 0]) + struct.pack('<HBHH', 0, 0, 0, 0xFFFF) + bytes(4) + b'\x01'
x = 0xEF
for at, b in segs:
    img += struct.pack('<II', at, len(b)) + b
    for c in b: x ^= c
img += bytes(15 - len(img) % 16) + bytes([x])
img += hashlib.sha256(img).digest()
open(tmp + '/app.bin', 'wb').write(img)
flash = bytearray(b'\xff' * 0xC1000)
for at, name in ((0x1000, 'app.bin'), (0x8000, 'parts.bin'), (0x10000, 'app.bin'), (0x30000, 'www.spiffs'), (0x40000, 'root.littlefs')):
    b = open(tmp + '/' + name, 'rb').read()
    flash[at:at + len(b)] = b
open(tmp + '/flash.bin', 'wb').write(flash)
P
cp "$tmp/app.bin" "$out/esp-app.bin"
xz -9 -c "$tmp/flash.bin" >"$out/esp-flash.bin.xz"
head -c 3000 "$r/bin/busybox" >"$tmp/fw.bin"
imgtool sign --header-size 0x200 --pad-header --align 4 --version 1.2.3+4 --slot-size 0x8000 "$tmp/fw.bin" "$out/mcuboot.signed.bin" >/dev/null

# An embedded Linux's: a board's tree, a FIT, a uImage, a whole router's flash and an SD card.
cat >"$tmp/board.dts" <<'D'
/dts-v1/;
/ {
	model = "Test board \"A\"";
	compatible = "test,board-a", "test,board";
	#address-cells = <1>;
	uart@4000 { reg = <0x4000 0x100>; status = "okay"; mac = [02 00 5e]; no-loopback-test; };
};
D
dtc -q -O dtb -o "$out/board.dtb" "$tmp/board.dts"
cp "$out/board.dtb" "$tmp/"
gzip -9nc "$bins/prog-rv32.elf" >"$tmp/kernel.gz"
cp "$out/root.cpio.gz" "$tmp/"
cat >"$tmp/fit.its" <<'D'
/dts-v1/;
/ {
	description = "Test release 7";
	images {
		kernel { description = "Linux"; data = /incbin/("kernel.gz"); type = "kernel"; arch = "riscv"; os = "linux"; compression = "gzip"; load = <0x80000000>; entry = <0x80000000>; hash-1 { algo = "sha256"; }; hash-2 { algo = "crc32"; }; };
		fdt { description = "board"; data = /incbin/("board.dtb"); type = "flat_dt"; arch = "riscv"; compression = "none"; hash-1 { algo = "sha1"; }; };
		ramdisk { data = /incbin/("root.cpio.gz"); type = "ramdisk"; arch = "riscv"; os = "linux"; compression = "none"; hash-1 { algo = "md5"; }; };
	};
	configurations { default = "conf"; conf { kernel = "kernel"; fdt = "fdt"; ramdisk = "ramdisk"; }; };
};
D
(cd "$tmp" && mkimage -q -f fit.its fit.itb && mkimage -q -E -f fit.its fit-outside.itb && mkimage -q -A riscv -O linux -T kernel -C gzip -a 0x80000000 -e 0x80000000 -n 'Linux-6.1.0' -d kernel.gz uImage &&
    mkimage -q -A riscv -O linux -T multi -C none -n two -d kernel.gz:board.dtb multi.uimage)
cp "$tmp/fit.itb" "$out/fit.itb"
cp "$tmp/fit-outside.itb" "$out/fit-outside.itb"
cp "$tmp/multi.uimage" "$out/multi.uimage"
python3 - "$tmp" "$out" <<'P'
import sys
tmp, out = sys.argv[1:]
b = bytearray(b'\xff' * 0x20000)
def put(at, name, d=tmp):
    x = open(d + '/' + name, 'rb').read()
    b[at:at + len(x)] = x
    if len(b) % 4096: b.extend(b'\xff' * (4096 - len(b) % 4096))
b[0:32] = b'U-Boot 2023.07.02 (Nov 14 2023)\0'
put(0x4000, 'uImage')
put(0x10000, 'root-xz.squashfs', out)
open(out + '/router.bin', 'wb').write(b)
P
truncate -s 6M "$tmp/card.img"
sgdisk -Z "$tmp/card.img" >/dev/null 2>&1 || true
sgdisk -U 00000000-0000-0000-0000-000000000009 -n 1:2048:+2M -c 1:boot -t 1:EF00 -u 1:00000000-0000-0000-0000-00000000000a -n 2:6144:+2M -c 2:rootfs -t 2:8300 -u 2:00000000-0000-0000-0000-00000000000b "$tmp/card.img" >/dev/null
dd if="$tmp/root.fat12" of="$tmp/card.img" bs=512 seek=2048 conv=notrunc status=none
dd if="$tmp/root.ext4" of="$tmp/card.img" bs=512 seek=6144 conv=notrunc status=none
xz -9 -c "$tmp/card.img" >"$out/card-gpt.img.xz"

dd if=/dev/zero of="$tmp/mbr.img" bs=1M count=6 status=none
printf 'label: dos\nlabel-id: 0x1234\n2048,4096,c,*\n6144,4096,83\n' | sfdisk -q "$tmp/mbr.img"
dd if="$tmp/root.fat12" of="$tmp/mbr.img" bs=512 seek=2048 conv=notrunc status=none
dd if="$tmp/root.ext2" of="$tmp/mbr.img" bs=512 seek=6144 conv=notrunc status=none
xz -9 -c "$tmp/mbr.img" >"$out/card-mbr.img.xz"

# Streams for the unpackers, each of the same bytes: a program's, and text.
head -c 60000 "$bins/prog-x64.elf" >"$tmp/plain"
cat "$out/make.sh" "$r/a folder/deeper/long name with spaces.txt" >>"$tmp/plain"
python3 - "$tmp/plain" <<'P'
# (Branches of each processor the filters of xz know, near and far.)
import random, struct, sys
rnd = random.Random(3)
with open(sys.argv[1], 'ab') as f:
    f.write(bytes(-f.tell() % 16))
    for n in range(400):
        f.write(b'\xe8' + struct.pack('<i', rnd.randrange(-70000, 70000)) + b'\xe9' + struct.pack('<i', rnd.randrange(-9, 9)) + b'\x90' * 6)
        f.write(struct.pack('<III', 0xEB000000 | rnd.randrange(1 << 24), 0x94000000 | rnd.randrange(1 << 26), 0x90000000 | rnd.randrange(4) << 29 | rnd.randrange(1 << 11) << 5 | 3))
        f.write(struct.pack('<HH', 0xF000 | rnd.randrange(1 << 11), 0xF800 | rnd.randrange(1 << 11)))
        f.write(struct.pack('>II', 0x48000001 | rnd.randrange(1 << 24) << 2, 0x40000000 | rnd.randrange(1 << 22)) + bytes(8))
P
cp "$tmp/plain" "$out/plain"
mkdir -p "$out/packed"
p=$out/packed
gzip -9nc "$tmp/plain" >"$p/plain.gz"
bzip2 -9c "$tmp/plain" >"$p/plain.bz2"
zstd -q -19 -c "$tmp/plain" >"$p/plain.zst"
lz4 -q -9 -c "$tmp/plain" >"$p/plain.lz4"
lz4 -q -9 -BD --content-size -c "$tmp/plain" >"$p/linked.lz4"
lz4 -q -l -c "$tmp/plain" >"$p/legacy.lz4"
xz -9 -c "$tmp/plain" >"$p/plain.xz"
xz -9 --format=lzma -c "$tmp/plain" >"$p/plain.lzma"
xz --check=crc32 --lzma2=preset=9,lc=0,lp=2,pb=0 -c "$tmp/plain" >"$p/lc0.xz"
xz --delta=dist=4 --lzma2 -c "$tmp/plain" >"$p/delta.xz"
for f in x86 arm armthumb arm64 powerpc sparc; do xz --$f --lzma2 -c "$tmp/plain" >"$p/$f.xz"; done
python3 -c "import sys,zlib; sys.stdout.buffer.write(zlib.compress(open(sys.argv[1],'rb').read(), 9))" "$tmp/plain" >"$p/plain.zlib"
