# Power reports for the tests

`opensta.log` is what OpenSTA 3.2.0 printed for its own example, the gcd
in sky130hd, with the script blit writes and the SAIF blit wrote from the
example's VCD: the same power as with the example's own SAIF file.
`vivado.rpt` was written by hand from `../reports/power.rpt` in the shape
AMD documents (UG907), with an activity file's rows filled in. It is not
Vivado's own output: when a real one reads wrongly, replace the file.
