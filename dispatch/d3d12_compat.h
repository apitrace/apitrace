/**************************************************************************
 *
 * Copyright 2026 Broadcom
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 **************************************************************************/

/*
 * Declarations of the Windows SDK that MinGW's d3d12.h lacks.
 *
 * MinGW's enumerations can't be extended, hence the macros.
 */

#pragma once


#include <d3d12.h>


#define D3D12_HEAP_TYPE_GPU_UPLOAD ((D3D12_HEAP_TYPE)5)
#define D3D12_HEAP_FLAG_TOOLS_USE_MANUAL_WRITE_TRACKING ((D3D12_HEAP_FLAGS)0x2000)

// Missing from mingw-w64 13, but not from llvm-mingw's headers
#define D3D12_FEATURE_D3D12_OPTIONS19 ((D3D12_FEATURE)48)
#define D3D12_FEATURE_D3D12_OPTIONS20 ((D3D12_FEATURE)49)
#define D3D12_FEATURE_PREDICATION ((D3D12_FEATURE)50)
#define D3D12_FEATURE_PLACED_RESOURCE_SUPPORT_INFO ((D3D12_FEATURE)51)
#define D3D12_FEATURE_HARDWARE_COPY ((D3D12_FEATURE)52)
#define D3D12_FEATURE_D3D12_OPTIONS21 ((D3D12_FEATURE)53)


#ifndef __ID3D12Device11_INTERFACE_DEFINED__

typedef enum D3D12_SAMPLER_FLAGS {
    D3D12_SAMPLER_FLAG_NONE = 0,
    D3D12_SAMPLER_FLAG_UINT_BORDER_COLOR = 0x1,
    D3D12_SAMPLER_FLAG_NON_NORMALIZED_COORDINATES = 0x2,
} D3D12_SAMPLER_FLAGS;

typedef struct D3D12_SAMPLER_DESC2 {
    D3D12_FILTER Filter;
    D3D12_TEXTURE_ADDRESS_MODE AddressU;
    D3D12_TEXTURE_ADDRESS_MODE AddressV;
    D3D12_TEXTURE_ADDRESS_MODE AddressW;
    FLOAT MipLODBias;
    UINT MaxAnisotropy;
    D3D12_COMPARISON_FUNC ComparisonFunc;
    union {
        FLOAT FloatBorderColor[4];
        UINT UintBorderColor[4];
    };
    FLOAT MinLOD;
    FLOAT MaxLOD;
    D3D12_SAMPLER_FLAGS Flags;
} D3D12_SAMPLER_DESC2;

DEFINE_GUID(IID_ID3D12Device11,0x5405c344,0xd457,0x444e,0xb4,0xdd,0x23,0x66,0xe4,0x5a,0xee,0x39);
struct ID3D12Device11: public ID3D12Device10
{
    virtual void STDMETHODCALLTYPE CreateSampler2(const D3D12_SAMPLER_DESC2 *pDesc, D3D12_CPU_DESCRIPTOR_HANDLE DestDescriptor) = 0;
};

#endif /* __ID3D12Device11_INTERFACE_DEFINED__ */


#ifndef __ID3D12Device12_INTERFACE_DEFINED__

DEFINE_GUID(IID_ID3D12Device12,0x5af5c532,0x4c91,0x4cd0,0xb5,0x41,0x15,0xa4,0x05,0x39,0x5f,0xc5);
struct ID3D12Device12: public ID3D12Device11
{
    // GCC and Clang return structs from methods differently from MSVC, so
    // follow MinGW's headers.
#ifdef WIDL_EXPLICIT_AGGREGATE_RETURNS
    virtual D3D12_RESOURCE_ALLOCATION_INFO * STDMETHODCALLTYPE GetResourceAllocationInfo3(D3D12_RESOURCE_ALLOCATION_INFO *_ret, UINT visibleMask, UINT numResourceDescs, const D3D12_RESOURCE_DESC1 *pResourceDescs, const UINT32 *pNumCastableFormats, const DXGI_FORMAT * const *ppCastableFormats, D3D12_RESOURCE_ALLOCATION_INFO1 *pResourceAllocationInfo1) = 0;
    D3D12_RESOURCE_ALLOCATION_INFO STDMETHODCALLTYPE GetResourceAllocationInfo3(UINT visibleMask, UINT numResourceDescs, const D3D12_RESOURCE_DESC1 *pResourceDescs, const UINT32 *pNumCastableFormats, const DXGI_FORMAT * const *ppCastableFormats, D3D12_RESOURCE_ALLOCATION_INFO1 *pResourceAllocationInfo1)
    {
        D3D12_RESOURCE_ALLOCATION_INFO _ret;
        return *GetResourceAllocationInfo3(&_ret, visibleMask, numResourceDescs, pResourceDescs, pNumCastableFormats, ppCastableFormats, pResourceAllocationInfo1);
    }
#else
    virtual D3D12_RESOURCE_ALLOCATION_INFO STDMETHODCALLTYPE GetResourceAllocationInfo3(UINT visibleMask, UINT numResourceDescs, const D3D12_RESOURCE_DESC1 *pResourceDescs, const UINT32 *pNumCastableFormats, const DXGI_FORMAT * const *ppCastableFormats, D3D12_RESOURCE_ALLOCATION_INFO1 *pResourceAllocationInfo1) = 0;
#endif
};

#endif /* __ID3D12Device12_INTERFACE_DEFINED__ */


#ifndef __ID3D12Device13_INTERFACE_DEFINED__

DEFINE_GUID(IID_ID3D12Device13,0x14eecffc,0x4df8,0x40f7,0xa1,0x18,0x5c,0x81,0x6f,0x45,0x69,0x5e);
struct ID3D12Device13: public ID3D12Device12
{
    virtual HRESULT STDMETHODCALLTYPE OpenExistingHeapFromAddress1(const void *pAddress, SIZE_T size, REFIID riid, void **ppvHeap) = 0;
};

#endif /* __ID3D12Device13_INTERFACE_DEFINED__ */


#ifndef __ID3D12Device14_INTERFACE_DEFINED__

DEFINE_GUID(IID_ID3D12Device14,0x5f6e592d,0xd895,0x44c2,0x8e,0x4a,0x88,0xad,0x49,0x26,0xd3,0x23);
struct ID3D12Device14: public ID3D12Device13
{
    virtual HRESULT STDMETHODCALLTYPE CreateRootSignatureFromSubobjectInLibrary(UINT nodeMask, const void *pLibraryBlob, SIZE_T blobLengthInBytes, LPCWSTR subobjectName, REFIID riid, void **ppvRootSignature) = 0;
};

#endif /* __ID3D12Device14_INTERFACE_DEFINED__ */


#ifndef __ID3D12GraphicsCommandList8_INTERFACE_DEFINED__

#define D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL2 ((D3D12_PIPELINE_STATE_SUBOBJECT_TYPE)26)

typedef struct D3D12_DEPTH_STENCILOP_DESC1 {
    D3D12_STENCIL_OP StencilFailOp;
    D3D12_STENCIL_OP StencilDepthFailOp;
    D3D12_STENCIL_OP StencilPassOp;
    D3D12_COMPARISON_FUNC StencilFunc;
    UINT8 StencilReadMask;
    UINT8 StencilWriteMask;
} D3D12_DEPTH_STENCILOP_DESC1;

typedef struct D3D12_DEPTH_STENCIL_DESC2 {
    BOOL DepthEnable;
    D3D12_DEPTH_WRITE_MASK DepthWriteMask;
    D3D12_COMPARISON_FUNC DepthFunc;
    BOOL StencilEnable;
    D3D12_DEPTH_STENCILOP_DESC1 FrontFace;
    D3D12_DEPTH_STENCILOP_DESC1 BackFace;
    BOOL DepthBoundsTestEnable;
} D3D12_DEPTH_STENCIL_DESC2;

DEFINE_GUID(IID_ID3D12GraphicsCommandList8,0xee936ef9,0x599d,0x4d28,0x93,0x8e,0x23,0xc4,0xad,0x05,0xce,0x51);
struct ID3D12GraphicsCommandList8: public ID3D12GraphicsCommandList7
{
    virtual void STDMETHODCALLTYPE OMSetFrontAndBackStencilRef(UINT FrontStencilRef, UINT BackStencilRef) = 0;
};

#endif /* __ID3D12GraphicsCommandList8_INTERFACE_DEFINED__ */


#ifndef __ID3D12GraphicsCommandList9_INTERFACE_DEFINED__

#define D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS ((D3D12_PIPELINE_STATE_FLAGS)0x4)
#define D3D12_PIPELINE_STATE_FLAG_DYNAMIC_INDEX_BUFFER_STRIP_CUT ((D3D12_PIPELINE_STATE_FLAGS)0x8)

#define D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER1 ((D3D12_PIPELINE_STATE_SUBOBJECT_TYPE)27)
#define D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER2 ((D3D12_PIPELINE_STATE_SUBOBJECT_TYPE)28)

typedef struct D3D12_RASTERIZER_DESC1 {
    D3D12_FILL_MODE FillMode;
    D3D12_CULL_MODE CullMode;
    BOOL FrontCounterClockwise;
    FLOAT DepthBias;
    FLOAT DepthBiasClamp;
    FLOAT SlopeScaledDepthBias;
    BOOL DepthClipEnable;
    BOOL MultisampleEnable;
    BOOL AntialiasedLineEnable;
    UINT ForcedSampleCount;
    D3D12_CONSERVATIVE_RASTERIZATION_MODE ConservativeRaster;
} D3D12_RASTERIZER_DESC1;

typedef enum D3D12_LINE_RASTERIZATION_MODE {
    D3D12_LINE_RASTERIZATION_MODE_ALIASED = 0,
    D3D12_LINE_RASTERIZATION_MODE_ALPHA_ANTIALIASED = 1,
    D3D12_LINE_RASTERIZATION_MODE_QUADRILATERAL_WIDE = 2,
    D3D12_LINE_RASTERIZATION_MODE_QUADRILATERAL_NARROW = 3,
} D3D12_LINE_RASTERIZATION_MODE;

typedef struct D3D12_RASTERIZER_DESC2 {
    D3D12_FILL_MODE FillMode;
    D3D12_CULL_MODE CullMode;
    BOOL FrontCounterClockwise;
    FLOAT DepthBias;
    FLOAT DepthBiasClamp;
    FLOAT SlopeScaledDepthBias;
    BOOL DepthClipEnable;
    D3D12_LINE_RASTERIZATION_MODE LineRasterizationMode;
    UINT ForcedSampleCount;
    D3D12_CONSERVATIVE_RASTERIZATION_MODE ConservativeRaster;
} D3D12_RASTERIZER_DESC2;

DEFINE_GUID(IID_ID3D12GraphicsCommandList9,0x34ed2808,0xffe6,0x4c2b,0xb1,0x1a,0xca,0xbd,0x2b,0x0c,0x59,0xe1);
struct ID3D12GraphicsCommandList9: public ID3D12GraphicsCommandList8
{
    virtual void STDMETHODCALLTYPE RSSetDepthBias(FLOAT DepthBias, FLOAT DepthBiasClamp, FLOAT SlopeScaledDepthBias) = 0;
    virtual void STDMETHODCALLTYPE IASetIndexBufferStripCutValue(D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBStripCutValue) = 0;
};

#endif /* __ID3D12GraphicsCommandList9_INTERFACE_DEFINED__ */


#ifndef __ID3D12GraphicsCommandList10_INTERFACE_DEFINED__

typedef enum D3D12_PROGRAM_TYPE {
    D3D12_PROGRAM_TYPE_GENERIC_PIPELINE = 1,
    D3D12_PROGRAM_TYPE_RAYTRACING_PIPELINE = 4,
    D3D12_PROGRAM_TYPE_WORK_GRAPH = 5,
} D3D12_PROGRAM_TYPE;

typedef struct D3D12_PROGRAM_IDENTIFIER {
    UINT64 OpaqueData[4];
} D3D12_PROGRAM_IDENTIFIER;

typedef struct D3D12_SET_GENERIC_PIPELINE_DESC {
    D3D12_PROGRAM_IDENTIFIER ProgramIdentifier;
} D3D12_SET_GENERIC_PIPELINE_DESC;

typedef struct D3D12_SET_RAYTRACING_PIPELINE_DESC {
    D3D12_PROGRAM_IDENTIFIER ProgramIdentifier;
} D3D12_SET_RAYTRACING_PIPELINE_DESC;

typedef enum D3D12_SET_WORK_GRAPH_FLAGS {
    D3D12_SET_WORK_GRAPH_FLAG_NONE = 0,
    D3D12_SET_WORK_GRAPH_FLAG_INITIALIZE = 0x1,
} D3D12_SET_WORK_GRAPH_FLAGS;

typedef struct D3D12_SET_WORK_GRAPH_DESC {
    D3D12_PROGRAM_IDENTIFIER ProgramIdentifier;
    D3D12_SET_WORK_GRAPH_FLAGS Flags;
    D3D12_GPU_VIRTUAL_ADDRESS_RANGE BackingMemory;
    D3D12_GPU_VIRTUAL_ADDRESS_RANGE_AND_STRIDE NodeLocalRootArgumentsTable;
} D3D12_SET_WORK_GRAPH_DESC;

typedef struct D3D12_SET_PROGRAM_DESC {
    D3D12_PROGRAM_TYPE Type;
    union {
        D3D12_SET_GENERIC_PIPELINE_DESC GenericPipeline;
        D3D12_SET_RAYTRACING_PIPELINE_DESC RaytracingPipeline;
        D3D12_SET_WORK_GRAPH_DESC WorkGraph;
    };
} D3D12_SET_PROGRAM_DESC;

typedef enum D3D12_DISPATCH_MODE {
    D3D12_DISPATCH_MODE_NODE_CPU_INPUT = 0,
    D3D12_DISPATCH_MODE_NODE_GPU_INPUT = 1,
    D3D12_DISPATCH_MODE_MULTI_NODE_CPU_INPUT = 2,
    D3D12_DISPATCH_MODE_MULTI_NODE_GPU_INPUT = 3,
} D3D12_DISPATCH_MODE;

typedef struct D3D12_NODE_CPU_INPUT {
    UINT EntrypointIndex;
    UINT NumRecords;
    const void *pRecords;
    UINT64 RecordStrideInBytes;
} D3D12_NODE_CPU_INPUT;

typedef struct D3D12_MULTI_NODE_CPU_INPUT {
    UINT NumNodeInputs;
    const D3D12_NODE_CPU_INPUT *pNodeInputs;
    UINT64 NodeInputStrideInBytes;
} D3D12_MULTI_NODE_CPU_INPUT;

typedef struct D3D12_DISPATCH_GRAPH_DESC {
    D3D12_DISPATCH_MODE Mode;
    union {
        D3D12_NODE_CPU_INPUT NodeCPUInput;
        D3D12_GPU_VIRTUAL_ADDRESS NodeGPUInput;
        D3D12_MULTI_NODE_CPU_INPUT MultiNodeCPUInput;
        D3D12_GPU_VIRTUAL_ADDRESS MultiNodeGPUInput;
    };
} D3D12_DISPATCH_GRAPH_DESC;

DEFINE_GUID(IID_ID3D12GraphicsCommandList10,0x7013c015,0xd161,0x4b63,0xa0,0x8c,0x23,0x85,0x52,0xdd,0x8a,0xcc);
struct ID3D12GraphicsCommandList10: public ID3D12GraphicsCommandList9
{
    virtual void STDMETHODCALLTYPE SetProgram(const D3D12_SET_PROGRAM_DESC *pDesc) = 0;
    virtual void STDMETHODCALLTYPE DispatchGraph(const D3D12_DISPATCH_GRAPH_DESC *pDesc) = 0;
};

#endif /* __ID3D12GraphicsCommandList10_INTERFACE_DEFINED__ */
