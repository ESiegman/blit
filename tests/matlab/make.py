"""The MAT-files and the live script tests/drive/matlab.py reads, made
again with `python3 tests/matlab/make.py tests/matlab` (SciPy and NumPy for
the MAT-files: no MATLAB writes them here). data.mat is compressed (what
MATLAB 7's save writes), plain.mat the same variables uncompressed
(MATLAB 5's and 6's); waves.mlx a live script's parts as MATLAB lays them
out (a zip, its paragraphs in matlab/document.xml), written by hand."""

import zipfile
import os
import sys

import numpy as np
import scipy.io as sio
import scipy.sparse as sp

out = sys.argv[1]
d = {
 "a": np.array([[1.5, 2, 3], [4, 5, 6]]),
 "v": np.arange(1, 6, dtype=np.int32).reshape(1, 5),
 "name": "hello wörld",
 "flag": np.array([[True, False]]),
 "z": np.array([[1+2j, 3-4j]]),
 "big": np.array([[2**62+1]], dtype=np.int64),
 "cube": np.arange(8.0).reshape(2, 2, 2),
 "s": {"x": 1.0, "label": "pt", "inner": {"k": np.array([[7, 8]], dtype=np.int16)}},
 "c": np.array([[1.0, "two"]], dtype=object),
 "sm": sp.csc_matrix(np.array([[0, 2.5], [3, 0]])),
}
arr = np.zeros((1,3), dtype=[('p','O'),('q','O')])
for i in range(3): arr[0,i]['p']=float(i+1); arr[0,i]['q']='n%d'%(i+1)
d["arr"] = arr
sio.savemat(os.path.join(out, "data.mat"), d, do_compression=True)
sio.savemat(os.path.join(out, "plain.mat"), d, do_compression=False)

DOCUMENT = '<?xml version="1.0" encoding="UTF-8" standalone="no"?><w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body><w:p><w:pPr><w:pStyle w:val="title"/></w:pPr><w:r><w:t>Waves</w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="text"/></w:pPr><w:r><w:t>A sine, </w:t></w:r><w:r><w:rPr><w:b/></w:rPr><w:t>plotted</w:t></w:r><w:r><w:t> &amp; saved.</w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t><![CDATA[x = linspace(0, 2*pi, 100);]]></w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t><![CDATA[if x(1) < 1 && true]]></w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t><![CDATA[    plot(x, sin(x));]]></w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t><![CDATA[end]]></w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="heading"/></w:pPr><w:r><w:t>Next</w:t></w:r></w:p><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr><w:r><w:t>disp(&quot;done&quot;)</w:t></w:r></w:p></w:body></w:document>'
with zipfile.ZipFile(os.path.join(out, "waves.mlx"), "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("[Content_Types].xml", "<Types/>")
    z.writestr("matlab/document.xml", DOCUMENT)
