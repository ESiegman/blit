#!/usr/bin/env python3
"""Makes the files of arrays beside it, with the libraries that own the
formats, for tests/arraystore_test.cpp and tests/drive/data.py:

    pip install netCDF4 zarr numcodecs h5py && python3 tests/arrays/make.py

Every array of numbers named t... holds i * 100 + j * 10 + k (its index), so
that a test knows each cell without a table of them.
"""

import os
import shutil
import sys
import zipfile

import netCDF4
import numcodecs
import numpy as np
import zarr

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = sys.argv[1] if len(sys.argv) > 1 else HERE


def cube(*shape, dtype="i4"):
    g = np.indices(shape)
    by = [100, 10, 1][-len(shape):]
    return sum(a * b for a, b in zip(g, by)).astype(dtype)


def classic(name, fmt):
    d = netCDF4.Dataset(os.path.join(OUT, name), "w", format=fmt)
    d.title = "A small ocean"
    d.createDimension("time", None)
    d.createDimension("lat", 4)
    d.createDimension("lon", 5)
    d.createDimension("name", 6)
    d.createDimension("spare", 9)
    v = d.createVariable("lat", "f8", ("lat",))
    v.units = "degrees_north"
    v[:] = [-45, -15.5, 15.5, 45]
    v = d.createVariable("time", "f8", ("time",))
    v.units = "days since 2000-01-01"
    v[:] = [0, 1, 2]
    v = d.createVariable("t", "i4", ("time", "lat", "lon"))
    v[:] = cube(3, 4, 5)
    v = d.createVariable("flag", "i1", ("time",))  # (three bytes a record are only padding)
    v[:] = [1, -2, 3]
    v = d.createVariable("temp", "i2", ("time", "lat", "lon"), fill_value=-999)
    v.scale_factor = 0.5
    v.add_offset = 10.0
    v.units = "degC"
    v.set_auto_maskandscale(False)
    raw = cube(3, 4, 5, dtype="i2")
    raw[0, 0, 0] = -999
    v[:] = raw
    v = d.createVariable("station", "S1", ("lat", "name"))
    v[:] = netCDF4.stringtochar(np.array(["north", "east", "south", "west"], "S6"))
    if fmt == "NETCDF3_64BIT_DATA":
        v = d.createVariable("big", "u8", ("lat",))
        v[:] = np.array([1, 2, 3, 18446744073709551615], "u8")
    d.close()


def nc4():
    d = netCDF4.Dataset(os.path.join(OUT, "ocean4.nc"), "w")
    d.title = "A small ocean"
    d.createDimension("time", None)
    d.createDimension("lat", 40)
    d.createDimension("lon", 50)
    v = d.createVariable("lat", "f4", ("lat",))
    v[:] = np.linspace(-78, 78, 40)
    g = d.createGroup("deep")
    v = g.createVariable("temp", "i2", ("time", "lat", "lon"), zlib=True, complevel=4, chunksizes=(1, 20, 25), fill_value=-999)
    v.scale_factor = 0.5
    v.units = "degC"
    v.set_auto_maskandscale(False)
    a = (np.indices((6, 40, 50)) * np.array([100, 10, 1])[:, None, None, None]).sum(0).astype("i2")
    a[0, 0, 0] = -999
    v[:] = a
    d.close()


def packed(name, fill):
    """A folder written by `fill`, zipped as it is (Zarr's own zip store keeps the same keys)."""
    folder = os.path.join(OUT, name)
    shutil.rmtree(folder, ignore_errors=True)
    fill(folder)
    with zipfile.ZipFile(folder + ".zip", "w", zipfile.ZIP_STORED) as z:
        for at, dirs, files in sorted(os.walk(folder)):
            dirs.sort()
            for f in sorted(files):
                p = os.path.join(at, f)
                how = zipfile.ZIP_DEFLATED if f in (".zattrs", "zarr.json") else zipfile.ZIP_STORED
                z.write(p, os.path.relpath(p, folder), how)
    shutil.rmtree(folder)


def v2(folder):
    g = zarr.open_group(folder, mode="w", zarr_format=2, attributes={"title": "Version 2"})
    c = numcodecs

    def put(at, data, chunks, **kw):
        a = g.create_array(at, shape=data.shape, dtype=data.dtype, chunks=chunks, **kw)
        a[...] = data
        return a

    cube3 = cube(5, 6, 7)
    put("t_none", cube3, (2, 4, 3), compressors=None)
    put("t_gzip", cube3, (2, 4, 3), compressors=c.GZip(5))
    put("t_zlib", cube3, (2, 4, 3), compressors=c.Zlib(5))
    put("t_zstd", cube3, (2, 4, 3), compressors=c.Zstd(3))
    put("t_lz4", cube3, (2, 4, 3), compressors=c.LZ4())
    put("t_big", cube3.astype(">i4"), (2, 4, 3), compressors=c.Zstd(3))
    put("t_f", cube3, (2, 4, 3), compressors=c.Zstd(3), order="F")
    put("t_delta", cube3, (2, 4, 3), filters=[c.Delta("<i4")], compressors=c.Zlib(1))
    put("t_check", cube3, (2, 4, 3), filters=[c.Shuffle(4)], compressors=c.CRC32())
    put("t_bz2", cube3, (2, 4, 3), compressors=c.BZ2(1))
    wide = cube(2, 90, 100, dtype="i4")
    for cname in ("lz4", "zstd", "blosclz", "zlib"):
        for shuffle in (0, 1, 2):
            put("blosc/t_%s_%d" % (cname, shuffle), wide, (2, 60, 100), compressors=c.Blosc(cname, 5, shuffle))
    half = g.create_array("sub/t_half", shape=(4, 6), dtype="f4", chunks=(2, 3), fill_value=-1.5, compressors=None,
                          chunk_key_encoding={"name": "v2", "separator": "/"})
    half[:2, :3] = cube(2, 3)
    half.attrs["_ARRAY_DIMENSIONS"] = ["y", "x"]
    put("when", np.array(["2024-02-29T12:30:00", "1969-12-31T23:59:59.5", "NaT"], "M8[ms]"), (2,), compressors=None)
    put("rec", np.array([(1, 2.5), (3, 4.5)], [("n", "<i4"), ("x", "<f8")]), (2,), compressors=None)
    a = g.create_array("words", shape=(3,), dtype=str, chunks=(2,), compressors=c.Zstd(1))
    a[:] = np.array(["one", "", "drei\u00df"], dtype=object)


def v3(folder):
    g = zarr.open_group(folder, mode="w", zarr_format=3, attributes={"title": "Version 3"})
    z = zarr.codecs
    cube3 = cube(5, 6, 7)

    def put(at, data, chunks, **kw):
        a = g.create_array(at, shape=data.shape, dtype=data.dtype, chunks=chunks, **kw)
        a[...] = data
        return a

    put("t_zstd", cube3, (2, 4, 3), dimension_names=["time", "lat", "lon"], attributes={"units": "K"})
    put("t_gzip", cube3, (2, 4, 3), compressors=z.GzipCodec(level=5))
    put("t_turned", cube3, (2, 4, 3), filters=[z.TransposeCodec(order=(2, 0, 1))])
    put("t_big", cube3, (2, 4, 3), serializer=z.BytesCodec(endian="big"))
    put("t_check", cube3, (2, 4, 3), compressors=[z.ZstdCodec(), z.Crc32cCodec()])
    put("t_shards", cube3, (1, 2, 3), shards=(2, 4, 6))
    put("t_blosc", cube(2, 90, 100), (2, 60, 100), compressors=z.BloscCodec(cname="zstd", shuffle="bitshuffle", typesize=4))
    a = g.create_array("deep/t_shards_part", shape=(4, 6), dtype="f4", chunks=(1, 2), shards=(2, 6), fill_value=float("nan"))
    a[0, 0:2] = [0, 1]
    a = g.create_array("deep/words", shape=(3,), dtype=str, chunks=(2,))
    a[:] = np.array(["one", "", "drei\u00df"], dtype=object)


if __name__ == "__main__":
    classic("ocean1.nc", "NETCDF3_CLASSIC")
    classic("ocean2.nc", "NETCDF3_64BIT_OFFSET")
    classic("ocean5.nc", "NETCDF3_64BIT_DATA")
    nc4()
    packed("two.zarr", v2)
    packed("three.zarr", v3)
