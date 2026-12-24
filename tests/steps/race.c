/* The program tests/steps/pocl.txt is a recording of: six runs under PoCL 6.0,
 * on four cores. "smooth" reads its neighbours where other work-items write:
 * a race in the kernel itself. With an argument it is left out.
 *     cc -g race.c -o race -lOpenCL */
#define CL_TARGET_OPENCL_VERSION 120
#include <CL/cl.h>
#include <stdio.h>
#include <stdlib.h>
static const char* src =
"kernel void fill(global float* a){ int i=get_global_id(0); a[i]=(float)((i*7919)%1000)/1000.0f; }\n"
"kernel void scale(global float* a){ int i=get_global_id(0); a[i]=a[i]*2.5f+0.1f; }\n"
"kernel void smooth(global float* a, global float* h){ int i=get_global_id(0), n=get_global_size(0); a[i]=(a[i]+a[(i+n/3)%n])*0.5f; }\n"
"kernel void total(global float* a, global float* h){ int i=get_global_id(0); float t=0; for(int k=0;k<4096;++k) t+=a[i*65536+k*16]; h[i]=t; }\n";
int main(int argc,char**argv){
  cl_platform_id p; cl_device_id d; int e; clGetPlatformIDs(1,&p,0); clGetDeviceIDs(p,CL_DEVICE_TYPE_ALL,1,&d,0);
  cl_context c=clCreateContext(0,1,&d,0,0,&e); cl_command_queue q=clCreateCommandQueue(c,d,0,&e);
  cl_program g=clCreateProgramWithSource(c,1,&src,0,&e); clBuildProgram(g,1,&d,"",0,0);
  size_t n=1<<20, m=16, l=4096, one=16;
  cl_mem a=clCreateBuffer(c,CL_MEM_READ_WRITE,n*4,0,&e), h=clCreateBuffer(c,CL_MEM_READ_WRITE,m*4,0,&e);
  const char* names[]={"fill","scale","smooth","total"};
  for(int i=0;i<4;i++){ if (i==2 && argc>1) continue; cl_kernel k=clCreateKernel(g,names[i],&e); cl_mem x=a; clSetKernelArg(k,0,sizeof x,&x); if(i>=2)clSetKernelArg(k,1,sizeof h,&h);
    size_t s=i==3?m:n, w=i==3?one:l; e=clEnqueueNDRangeKernel(q,k,1,0,&s,&w,0,0,0); if(e)printf("err %d\n",e); }
  float out[16]; clEnqueueReadBuffer(q,h,1,0,sizeof out,out,0,0,0); printf("%g %g\n",out[0],out[1]);
  clReleaseMemObject(a);clReleaseMemObject(h);clReleaseCommandQueue(q); return 0; }
