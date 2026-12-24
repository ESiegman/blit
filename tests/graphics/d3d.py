#!/usr/bin/env python3
"""Two small Direct3D captures as RenderDoc's XML export has them.

    d3d.py FOLDER          writes d3d11.zip.xml, d3d11.zip, d3d12.zip.xml and d3d12.zip there

Direct3D needs Windows, so these are written by hand after RenderDoc 1.47's
source: the names of its calls (d3d11_stringise.cpp, d3d12_stringise.cpp)
and the order each call's parameters are written in.
"""

import os
import sys
import zipfile
from xml.sax.saxutils import escape


class Capture:
    def __init__(self, driver, number):
        self.driver, self.number, self.calls, self.buffers = driver, number, [], []

    def call(self, kind, name, *kids):
        at = len(self.calls)
        self.calls.append(f'\t\t<chunk id="{kind}" chunkIndex="{at}" name="{name}" length="64" threadID="1" timestamp="{at}" duration="0">\n' + "".join(kids) + "\t\t</chunk>\n")

    def bytes(self, name, data):
        self.buffers.append(data)
        return f'<buffer name="{name}" typename="Byte Buffer" byteLength="{len(data)}">{len(self.buffers) - 1}</buffer>\n'

    def write(self, path):
        with open(path + ".zip.xml", "w", newline="\n") as f:
            f.write('<?xml version="1.0"?>\n<rdc>\n\t<header>\n')
            f.write(f'\t\t<driver id="{self.number}">{self.driver}</driver>\n\t\t<machineIdent>1</machineIdent>\n\t\t<thumbnail width="0" height="0" />\n\t</header>\n\t<chunks version="1">\n')
            f.write("".join(self.calls) + "\t</chunks>\n</rdc>\n")
        with zipfile.ZipFile(path + ".zip", "w", zipfile.ZIP_DEFLATED) as z:
            for i, b in enumerate(self.buffers):
                z.writestr(zipfile.ZipInfo(f"{i:06}"), b)


def res(name, kind, n):
    return f'<ResourceId name="{name}" typename="{kind}" width="8">{n}</ResourceId>\n'


def uint(name, n):
    return f'<uint name="{name}" typename="uint32_t" width="4">{n}</uint>\n'


def text(name, s):
    return f'<string name="{name}" typename="string">{escape(s)}</string>\n'


def enum(name, kind, n, s):
    return f'<enum name="{name}" typename="{kind}" width="4" string="{s}">{n}</enum>\n'


def struct(name, kind, *kids):
    return f'<struct name="{name}" typename="{kind}">\n' + "".join(kids) + "</struct>\n"


def array(name, *kids):
    return f'<array name="{name}">\n' + "".join(kids) + "</array>\n"


# 8 × 8 pixels: red goes right, green goes down.
def pixels(w, h, pitch):
    return b"".join(b"".join(bytes((x * 255 // max(1, w - 1), y * 255 // max(1, h - 1), 0, 255)) for x in range(w)).ljust(pitch, b"\0") for y in range(h))


def d3d11():
    c = Capture("D3D11", 1)
    device, context = "ID3D11Device *", "ID3D11DeviceContext *"
    c.call(1001, "ID3D11Device::CreateTexture2D",
           struct("Descriptor", "D3D11_TEXTURE2D_DESC", uint("Width", 8), uint("Height", 8), uint("MipLevels", 2), uint("ArraySize", 1), enum("Format", "DXGI_FORMAT", 28, "DXGI_FORMAT_R8G8B8A8_UNORM"), struct("SampleDesc", "DXGI_SAMPLE_DESC", uint("Count", 1), uint("Quality", 0))),
           array("pInitialData"), res("pTexture", "ID3D11Texture2D *", 20))
    c.call(1002, "ID3D11Resource::SetDebugName", res("pResource", "ID3D11DeviceChild *", 20), text("Name", "Bricks"))
    c.call(1003, "ID3D11Device::CreateShaderResourceView", res("pResource", "ID3D11Resource *", 20), res("pView", "ID3D11ShaderResourceView *", 21))
    c.call(1004, "ID3D11Device::CreatePixelShader", c.bytes("pShaderBytecode", b"DXBC" + bytes(28)), uint("BytecodeLength", 32), res("pClassLinkage", "ID3D11ClassLinkage *", 0), res("pShader", "ID3D11PixelShader *", 22))
    c.call(3, "Internal::Initial Contents", enum("type", "D3D11ResourceType", 4, "Resource_Texture2D"), res("id", "ID3D11DeviceChild *", 20), uint("NumSubresources", 2), uint("RowPitch", 48), c.bytes("SubresourceContents", pixels(8, 8, 48)), uint("RowPitch", 32), c.bytes("SubresourceContents", pixels(4, 4, 32)))
    c.call(4, "Internal::Beginning of Capture")
    on = res("pContext", context, 5)
    c.call(1010, "ID3DUserDefinedAnnotation::BeginEvent", on, uint("Color", 0), text("MarkerText", "Walls"))
    c.call(1011, "ID3D11DeviceContext::PSSetShader", on, res("pShader", "ID3D11PixelShader *", 22), array("ppClassInstances"), uint("NumClassInstances", 0))
    c.call(1012, "ID3D11DeviceContext::PSSetShaderResources", on, uint("StartSlot", 0), uint("NumViews", 1), array("ppShaderResourceViews", res("", "ID3D11ShaderResourceView *", 21).replace(' name=""', "")))
    c.call(1013, "ID3D11DeviceContext::DrawIndexed", on, uint("IndexCount", 36), uint("StartIndexLocation", 0), '<int name="BaseVertexLocation" typename="int32_t" width="4">-4</int>\n')
    c.call(1014, "ID3DUserDefinedAnnotation::EndEvent", on)
    c.call(1015, "ID3D11DeviceContext::Dispatch", on, uint("ThreadGroupCountX", 4), uint("ThreadGroupCountY", 2), uint("ThreadGroupCountZ", 1))
    c.call(1016, "IDXGISwapChain::Present", on, uint("SyncInterval", 1), uint("Flags", 0))
    return c


def d3d12():
    c = Capture("D3D12", 9)
    c.call(1001, "ID3D12Device::CreateCommittedResource",
           struct("desc", "D3D12_RESOURCE_DESC", enum("Dimension", "D3D12_RESOURCE_DIMENSION", 3, "D3D12_RESOURCE_DIMENSION_TEXTURE2D"), uint("Width", 8), uint("Height", 8), uint("DepthOrArraySize", 2), uint("MipLevels", 1), enum("Format", "DXGI_FORMAT", 28, "DXGI_FORMAT_R8G8B8A8_UNORM")),
           res("pResource", "ID3D12Resource *", 30))
    c.call(1002, "ID3D12Resource::SetName", res("pResource", "ID3D12DeviceChild *", 30), text("Name", "Tiles"))
    c.call(1003, "ID3D12Device::CreateGraphicsPipeline", struct("Descriptor", "D3D12_GRAPHICS_PIPELINE_STATE_DESC", uint("SampleMask", 1)), res("pPipelineState", "ID3D12PipelineState *", 31))
    # (Rows at 256 bytes, each part at 512; the second layer upside down.)
    first = pixels(8, 8, 256)
    second = b"".join(first[i * 256:(i + 1) * 256] for i in reversed(range(8)))
    c.call(3, "Internal::Initial Contents", res("id", "ID3D12DeviceChild *", 30), enum("type", "D3D12ResourceType", 8, "Resource_Resource"), c.bytes("ResourceContents", first + second), uint("ContentsLength", 4096))
    c.call(4, "Internal::Beginning of Capture")
    on = res("pCommandList", "ID3D12GraphicsCommandList *", 40)
    for n, count in ((40, 3), (41, 6)):  # recorded one after another, given to the GPU the other way round
        on = res("pCommandList", "ID3D12GraphicsCommandList *", n)
        c.call(1010, "ID3D12GraphicsCommandList::Reset", res("BakedCommandList", "ID3D12GraphicsCommandList *", n + 10), on, res("pAllocator", "ID3D12CommandAllocator *", 42), res("pInitialState", "ID3D12PipelineState *", 0))
        c.call(1011, "ID3D12GraphicsCommandList::SetPipelineState", on, res("pPipelineState", "ID3D12PipelineState *", 31))
        c.call(1012, "ID3D12GraphicsCommandList::DrawInstanced", on, uint("VertexCountPerInstance", count), uint("InstanceCount", 2), uint("StartVertexLocation", 0), uint("StartInstanceLocation", 0))
        c.call(1013, "ID3D12GraphicsCommandList::Close", on)
    c.call(1020, "ID3D12CommandQueue::ExecuteCommandLists", res("pQueue", "ID3D12CommandQueue *", 6), uint("NumCommandLists", 2),
           array("ppCommandLists", *[res("", "ID3D12GraphicsCommandList *", n).replace(' name=""', "") for n in (41, 40)]))
    c.call(1021, "IDXGISwapChain::Present", uint("SyncInterval", 1), uint("Flags", 0))
    return c


if __name__ == "__main__":
    d3d11().write(os.path.join(sys.argv[1], "d3d11"))
    d3d12().write(os.path.join(sys.argv[1], "d3d12"))
