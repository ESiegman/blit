# A Triton kernel run on the GPU (tests/drive/realgpu.py): y = a*x + y.
import torch
import triton
import triton.language as tl


@triton.jit
def saxpy(x_ptr, y_ptr, a, n, BLOCK: tl.constexpr):
    pid = tl.program_id(0)
    at = pid * BLOCK + tl.arange(0, BLOCK)
    mask = at < n
    x = tl.load(x_ptr + at, mask=mask)
    y = tl.load(y_ptr + at, mask=mask)
    tl.store(y_ptr + at, a * x + y, mask=mask)


n = 4096
x = torch.ones(n, device="cuda")
y = torch.arange(n, device="cuda", dtype=torch.float32)
want = 2.0 * x + y
saxpy[(triton.cdiv(n, 256),)](x, y, 2.0, n, BLOCK=256)
print(torch.cuda.get_device_name(0), "right" if torch.equal(y, want) else "wrong")
