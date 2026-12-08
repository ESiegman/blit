/* A stand-in for MATLAB's mex.h (tests/fake-matlab-session.py's mex builds
   against it): the C API's types, enough for a mexFunction to compile. */
#pragma once
#include <stddef.h>
typedef struct mxArray_tag mxArray;
void mexFunction(int nlhs, mxArray* plhs[], int nrhs, const mxArray* prhs[]);
