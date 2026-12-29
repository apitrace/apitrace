/**************************************************************************
 *
 * Copyright (c) 2012-2024 Broadcom. All Rights Reserved.
 * The term “Broadcom” refers to Broadcom Inc.
 * and/or its subsidiaries.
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
 * Draw from upload buffers that stay mapped, or are mapped again, while they are
 * written in several frames, to test that no write is lost.
 *
 * Each buffer is a row of the image, with 4 quads.  All are written before the
 * first frame, and then only some before each of the others.
 *
 * With the "existing_heap" argument, the heap that some buffers share is memory
 * that the application allocates, and writes to without mapping the buffers.
 *
 * With the "device10" argument, everything's created with the methods added up to
 * ID3D12Device10, and uses enhanced barriers.
 *
 * With the "gpu_upload" argument, the buffers are in GPU upload heaps, and so is a
 * texture, which such heaps also allow, that can't be mapped to a pointer.
 */


#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <initguid.h>
#include <windows.h>

#include "winsdk_compat.h"

#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>

#include "check_hr.h"

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

#include "tri_vs_5_0.h"
#include "tri_ps_5_0.h"


#define EXIT_SKIP 125

#ifdef __MINGW32__
#define D3D12_HEAP_TYPE_GPU_UPLOAD ((D3D12_HEAP_TYPE)5)
#endif

struct Vertex {
    float position[4];
    float color[4];
};

const UINT NumFrames = 3;
const UINT NumRows = 4;
const UINT NumColumns = 4;

const UINT PageSize = 4096;
const UINT QuadSize = 4 * sizeof(Vertex);

struct Buffer {
    const wchar_t *Name;

    // Whether to map it for each write, instead of leaving it mapped
    bool Remap;

    // Whether it's in the heap shared with others, instead of its own
    bool Placed;

    UINT Offsets[NumColumns];

    // Bitmask of the quads to write before each frame
    UINT Writes[NumFrames];
};

static const Buffer Buffers[NumRows] = {
    // One quad crosses a page boundary, and the buffer ends midway through a page
    { L"Persistent", false, false, { 0, PageSize + 1024, 2*PageSize - QuadSize/2, 3*PageSize }, { 0xf, 0x4, 0x9 } },
    { L"Remapped",   true,  false, { 0, QuadSize, 2*QuadSize, 3*QuadSize },                    { 0xf, 0x2, 0x4 } },
    { L"Placed0",    false, true,  { 0, QuadSize, 2*QuadSize, 3*QuadSize },                    { 0xf, 0x2, 0x0 } },
    { L"Placed1",    false, true,  { 0, QuadSize, 2*QuadSize, 3*QuadSize },                    { 0xf, 0x0, 0x4 } },
};

static const float FrameColors[NumFrames][4] = {
    { 0.8f, 0.0f, 0.0f, 1.0f },
    { 0.0f, 0.8f, 0.0f, 1.0f },
    { 0.0f, 0.0f, 0.8f, 1.0f },
};


static void
writeQuad(void *pMappedData, UINT Row, UINT Column, UINT Frame)
{
    // 48x48 pixels, inside 64x64 ones
    const float left = -1.0f + Column * 0.5f + 0.0625f;
    const float top  =  1.0f - Row    * 0.5f - 0.0625f;
    const float right  = left + 0.375f;
    const float bottom = top  - 0.375f;
    const float positions[4][2] = {
        { left,  bottom },
        { right, bottom },
        { left,  top },
        { right, top },
    };

    Vertex vertices[4];
    for (UINT i = 0; i < 4; ++i) {
        vertices[i].position[0] = positions[i][0];
        vertices[i].position[1] = positions[i][1];
        vertices[i].position[2] = 0.5f;
        vertices[i].position[3] = 1.0f;
        memcpy(vertices[i].color, FrameColors[Frame], sizeof vertices[i].color);
    }

    memcpy(static_cast<char *>(pMappedData) + Buffers[Row].Offsets[Column], vertices, sizeof vertices);
}


int
main(int argc, char *argv[])
{
    HRESULT hr;

    const bool ExistingHeap = argc > 1 && strcmp(argv[1], "existing_heap") == 0;
    const bool UseDevice10 = argc > 1 && strcmp(argv[1], "device10") == 0;
    const bool GPUUpload = argc > 1 && strcmp(argv[1], "gpu_upload") == 0;

    HINSTANCE hInstance = GetModuleHandle(NULL);

    WNDCLASSEX wc = {
        sizeof(WNDCLASSEX),
        CS_CLASSDC,
        DefWindowProc,
        0,
        0,
        hInstance,
        NULL,
        NULL,
        NULL,
        NULL,
        "MapBufferDX12",
        NULL
    };
    RegisterClassEx(&wc);

    const int WindowWidth = 256;
    const int WindowHeight = 256;

    DWORD dwStyle = WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_OVERLAPPEDWINDOW;

    RECT rect = {0, 0, WindowWidth, WindowHeight};
    AdjustWindowRect(&rect, dwStyle, FALSE);

    HWND hWnd = CreateWindow(wc.lpszClassName,
                             "Mapped buffers using DirectX12",
                             dwStyle,
                             CW_USEDEFAULT, CW_USEDEFAULT,
                             rect.right - rect.left,
                             rect.bottom - rect.top,
                             NULL,
                             NULL,
                             hInstance,
                             NULL);
    if (!hWnd) {
        return 1;
    }

    ComPtr<ID3D12Debug> pDebug;
    hr = D3D12GetDebugInterface(IID_PPV_ARGS(&pDebug));
    if (SUCCEEDED(hr)) {
        pDebug->EnableDebugLayer();
    }

    ComPtr<IDXGIFactory4> pFactory;
    hr = CreateDXGIFactory1(IID_PPV_ARGS(&pFactory));
    CHECK_HR(hr);

    ComPtr<IDXGIAdapter> pAdapter;
    hr = pFactory->EnumAdapters(0, &pAdapter);
    CHECK_HR(hr);

    ComPtr<ID3D12Device> pDevice;
    hr = D3D12CreateDevice(pAdapter.Get(),
                           D3D_FEATURE_LEVEL_11_0,
                           IID_PPV_ARGS(&pDevice));
    CHECK_HR(hr);

    pDevice->SetName(L"Device");

    ComPtr<ID3D12Device10> pDevice10;
    if (UseDevice10) {
        hr = pDevice->QueryInterface(IID_PPV_ARGS(&pDevice10));
        if (FAILED(hr)) {
            return EXIT_SKIP;
        }
        D3D12_FEATURE_DATA_D3D12_OPTIONS12 Options12 = {};
        hr = pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &Options12, sizeof Options12);
        if (FAILED(hr) || !Options12.EnhancedBarriersSupported) {
            return EXIT_SKIP;
        }
    }

    D3D12_COMMAND_QUEUE_DESC CommandQueueDesc;
    ZeroMemory(&CommandQueueDesc, sizeof CommandQueueDesc);
    CommandQueueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    CommandQueueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    CommandQueueDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

    ComPtr<ID3D12CommandQueue> pCommandQueue;
    if (UseDevice10) {
        // Any GUID will do for the creator
        hr = pDevice10->CreateCommandQueue1(&CommandQueueDesc, IID_ID3D12Device, IID_PPV_ARGS(&pCommandQueue));
    } else {
        hr = pDevice->CreateCommandQueue(&CommandQueueDesc, IID_PPV_ARGS(&pCommandQueue));
    }
    CHECK_HR(hr);

    pCommandQueue->SetName(L"CommandQueue");

    const UINT NumBuffers = 2;

    DXGI_SWAP_CHAIN_DESC1 SwapChainDesc;
    ZeroMemory(&SwapChainDesc, sizeof SwapChainDesc);
    SwapChainDesc.Width = WindowWidth;
    SwapChainDesc.Height = WindowHeight;
    SwapChainDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    SwapChainDesc.SampleDesc.Count = 1;
    SwapChainDesc.SampleDesc.Quality = 0;
    SwapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    SwapChainDesc.BufferCount = NumBuffers;
    SwapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    ComPtr<IDXGISwapChain1> pSwapChain1;
    hr = pFactory->CreateSwapChainForHwnd(pCommandQueue.Get(), // the queue is flushed on Present
                                          hWnd,
                                          &SwapChainDesc,
                                          NULL, /* pFullscreenDesc */
                                          NULL, /* pRestrictToOutput */
                                          &pSwapChain1);
    CHECK_HR(hr);

    ComPtr<IDXGISwapChain3> pSwapChain;
    hr = pSwapChain1->QueryInterface(IID_PPV_ARGS(&pSwapChain));
    CHECK_HR(hr);

    D3D12_DESCRIPTOR_HEAP_DESC DescriptorHeapDesc;
    ZeroMemory(&DescriptorHeapDesc, sizeof DescriptorHeapDesc);
    DescriptorHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    DescriptorHeapDesc.NumDescriptors = NumBuffers;
    DescriptorHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

    ComPtr<ID3D12DescriptorHeap> pRenderTargetViewHeap;
    hr = pDevice->CreateDescriptorHeap(&DescriptorHeapDesc, IID_PPV_ARGS(&pRenderTargetViewHeap));
    CHECK_HR(hr);

    pRenderTargetViewHeap->SetName(L"RenderTargetViewHeap");

    UINT RenderTargetViewSize = pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    D3D12_RENDER_TARGET_VIEW_DESC RenderTargetViewDesc;
    ZeroMemory(&RenderTargetViewDesc, sizeof RenderTargetViewDesc);
    RenderTargetViewDesc.Format = SwapChainDesc.Format;
    RenderTargetViewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    RenderTargetViewDesc.Texture2D.MipSlice = 0;

    ComPtr<ID3D12Resource> pBackBuffers[NumBuffers];
    D3D12_CPU_DESCRIPTOR_HANDLE RenderTargetViewHandle = pRenderTargetViewHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < NumBuffers; ++i) {
        hr = pSwapChain->GetBuffer(i, IID_PPV_ARGS(&pBackBuffers[i]));
        CHECK_HR(hr);

        pBackBuffers[i]->SetName(L"BackBuffer");

        pDevice->CreateRenderTargetView(pBackBuffers[i].Get(), &RenderTargetViewDesc, RenderTargetViewHandle);
        RenderTargetViewHandle.ptr += RenderTargetViewSize;
    }

    // Empty root signature, as the shaders take no resources
    D3D12_ROOT_SIGNATURE_DESC RootSignatureDesc;
    ZeroMemory(&RootSignatureDesc, sizeof RootSignatureDesc);
    RootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

    ComPtr<ID3DBlob> pRootSignatureBlob;
    hr = D3D12SerializeRootSignature(&RootSignatureDesc,
                                     D3D_ROOT_SIGNATURE_VERSION_1,
                                     &pRootSignatureBlob,
                                     NULL); /* ppErrorBlob */
    CHECK_HR(hr);

    ComPtr<ID3D12RootSignature> pRootSignature;
    hr = pDevice->CreateRootSignature(0,
                                      pRootSignatureBlob->GetBufferPointer(),
                                      pRootSignatureBlob->GetBufferSize(),
                                      IID_PPV_ARGS(&pRootSignature));
    CHECK_HR(hr);

    pRootSignature->SetName(L"RootSignature");

    static const D3D12_INPUT_ELEMENT_DESC InputElementDescs[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, position), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Vertex, color),    D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC PipelineStateDesc;
    ZeroMemory(&PipelineStateDesc, sizeof PipelineStateDesc);
    PipelineStateDesc.pRootSignature = pRootSignature.Get();
    PipelineStateDesc.VS.pShaderBytecode = g_VS;
    PipelineStateDesc.VS.BytecodeLength = sizeof g_VS;
    PipelineStateDesc.PS.pShaderBytecode = g_PS;
    PipelineStateDesc.PS.BytecodeLength = sizeof g_PS;
    PipelineStateDesc.SampleMask = UINT_MAX;
    PipelineStateDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    PipelineStateDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    PipelineStateDesc.RasterizerState.FrontCounterClockwise = true;
    PipelineStateDesc.RasterizerState.DepthClipEnable = true;
    PipelineStateDesc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
    for (UINT i = 0; i < D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
        PipelineStateDesc.BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    PipelineStateDesc.InputLayout.pInputElementDescs = InputElementDescs;
    PipelineStateDesc.InputLayout.NumElements = 2;
    PipelineStateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    PipelineStateDesc.NumRenderTargets = 1;
    PipelineStateDesc.RTVFormats[0] = SwapChainDesc.Format;
    PipelineStateDesc.DSVFormat = DXGI_FORMAT_UNKNOWN;
    PipelineStateDesc.SampleDesc.Count = 1;

    ComPtr<ID3D12PipelineState> pPipelineState;
    hr = pDevice->CreateGraphicsPipelineState(&PipelineStateDesc, IID_PPV_ARGS(&pPipelineState));
    CHECK_HR(hr);

    pPipelineState->SetName(L"PipelineState");

    if (GPUUpload) {
        D3D12_FEATURE_DATA_D3D12_OPTIONS16 Options16 = {};
        hr = pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS16, &Options16, sizeof Options16);
        if (FAILED(hr) || !Options16.GPUUploadHeapSupported) {
            return EXIT_SKIP;
        }
    }

    D3D12_HEAP_PROPERTIES HeapProperties;
    ZeroMemory(&HeapProperties, sizeof HeapProperties);
    HeapProperties.Type = GPUUpload ? D3D12_HEAP_TYPE_GPU_UPLOAD : D3D12_HEAP_TYPE_UPLOAD;
    HeapProperties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    HeapProperties.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;

    D3D12_HEAP_DESC HeapDesc;
    ZeroMemory(&HeapDesc, sizeof HeapDesc);
    HeapDesc.SizeInBytes = NumRows * D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
    HeapDesc.Properties = HeapProperties;
    HeapDesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;

    ComPtr<ID3D12Heap> pHeap;
    void *pHeapData = NULL;
    if (ExistingHeap) {
        ComPtr<ID3D12Device3> pDevice3;
        hr = pDevice->QueryInterface(IID_PPV_ARGS(&pDevice3));
        if (FAILED(hr)) {
            return EXIT_SKIP;
        }
        D3D12_FEATURE_DATA_EXISTING_HEAPS ExistingHeaps = {};
        hr = pDevice->CheckFeatureSupport(D3D12_FEATURE_EXISTING_HEAPS, &ExistingHeaps, sizeof ExistingHeaps);
        if (FAILED(hr) || !ExistingHeaps.Supported) {
            return EXIT_SKIP;
        }

        pHeapData = VirtualAlloc(NULL, HeapDesc.SizeInBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!pHeapData) {
            return 1;
        }
        hr = pDevice3->OpenExistingHeapFromAddress(pHeapData, IID_PPV_ARGS(&pHeap));
    } else {
        hr = pDevice->CreateHeap(&HeapDesc, IID_PPV_ARGS(&pHeap));
    }
    CHECK_HR(hr);

    pHeap->SetName(L"Heap");

    const D3D12_RANGE EmptyRange = { 0, 0 };

    ComPtr<ID3D12Resource> pBuffers[NumRows];
    void *pMappedData[NumRows] = {};
    D3D12_GPU_VIRTUAL_ADDRESS BufferLocations[NumRows];
    for (UINT Row = 0; Row < NumRows; ++Row) {
        D3D12_RESOURCE_DESC ResourceDesc;
        ZeroMemory(&ResourceDesc, sizeof ResourceDesc);
        ResourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        ResourceDesc.Width = Buffers[Row].Offsets[NumColumns - 1] + QuadSize;
        ResourceDesc.Height = 1;
        ResourceDesc.DepthOrArraySize = 1;
        ResourceDesc.MipLevels = 1;
        ResourceDesc.Format = DXGI_FORMAT_UNKNOWN;
        ResourceDesc.SampleDesc.Count = 1;
        ResourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ResourceDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        const bool Existing = Buffers[Row].Placed && ExistingHeap;
        const UINT HeapOffset = Row * D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
        if (Existing) {
            // Such heaps are shared across adapters
            ResourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER;
        }

        D3D12_RESOURCE_DESC1 ResourceDesc1;
        ZeroMemory(&ResourceDesc1, sizeof ResourceDesc1);
        ResourceDesc1.Dimension = ResourceDesc.Dimension;
        ResourceDesc1.Width = ResourceDesc.Width;
        ResourceDesc1.Height = ResourceDesc.Height;
        ResourceDesc1.DepthOrArraySize = ResourceDesc.DepthOrArraySize;
        ResourceDesc1.MipLevels = ResourceDesc.MipLevels;
        ResourceDesc1.Format = ResourceDesc.Format;
        ResourceDesc1.SampleDesc = ResourceDesc.SampleDesc;
        ResourceDesc1.Layout = ResourceDesc.Layout;
        ResourceDesc1.Flags = ResourceDesc.Flags;

        if (UseDevice10 && Buffers[Row].Placed) {
            hr = pDevice10->CreatePlacedResource2(pHeap.Get(),
                                                  HeapOffset,
                                                  &ResourceDesc1,
                                                  D3D12_BARRIER_LAYOUT_UNDEFINED,
                                                  NULL, /* pOptimizedClearValue */
                                                  0, NULL, /* pCastableFormats */
                                                  IID_PPV_ARGS(&pBuffers[Row]));
        } else if (UseDevice10 && Buffers[Row].Remap) {
            hr = pDevice10->CreateCommittedResource2(&HeapProperties,
                                                     D3D12_HEAP_FLAG_NONE,
                                                     &ResourceDesc1,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ,
                                                     NULL, /* pOptimizedClearValue */
                                                     NULL, /* pProtectedSession */
                                                     IID_PPV_ARGS(&pBuffers[Row]));
        } else if (UseDevice10) {
            // Only validate the arguments
            hr = pDevice10->CreateCommittedResource3(&HeapProperties,
                                                     D3D12_HEAP_FLAG_NONE,
                                                     &ResourceDesc1,
                                                     D3D12_BARRIER_LAYOUT_UNDEFINED,
                                                     NULL, /* pOptimizedClearValue */
                                                     NULL, /* pProtectedSession */
                                                     0, NULL, /* pCastableFormats */
                                                     IID_ID3D12Resource, NULL);
            CHECK_HR(hr);

            hr = pDevice10->CreateCommittedResource3(&HeapProperties,
                                                     D3D12_HEAP_FLAG_NONE,
                                                     &ResourceDesc1,
                                                     D3D12_BARRIER_LAYOUT_UNDEFINED,
                                                     NULL, /* pOptimizedClearValue */
                                                     NULL, /* pProtectedSession */
                                                     0, NULL, /* pCastableFormats */
                                                     IID_PPV_ARGS(&pBuffers[Row]));
        } else if (Buffers[Row].Placed) {
            hr = pDevice->CreatePlacedResource(pHeap.Get(),
                                               HeapOffset,
                                               &ResourceDesc,
                                               Existing ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_GENERIC_READ,
                                               NULL, /* pOptimizedClearValue */
                                               IID_PPV_ARGS(&pBuffers[Row]));
        } else {
            hr = pDevice->CreateCommittedResource(&HeapProperties,
                                                  D3D12_HEAP_FLAG_NONE,
                                                  &ResourceDesc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ,
                                                  NULL, /* pOptimizedClearValue */
                                                  IID_PPV_ARGS(&pBuffers[Row]));
        }
        CHECK_HR(hr);

        pBuffers[Row]->SetName(Buffers[Row].Name);
        BufferLocations[Row] = pBuffers[Row]->GetGPUVirtualAddress();

        if (Existing) {
            pMappedData[Row] = static_cast<char *>(pHeapData) + HeapOffset;
        } else if (!Buffers[Row].Remap) {
            hr = pBuffers[Row]->Map(0, &EmptyRange, &pMappedData[Row]);
            CHECK_HR(hr);
        }
    }

    ComPtr<ID3D12Resource> pTexture;
    if (GPUUpload) {
        D3D12_RESOURCE_DESC TextureDesc;
        ZeroMemory(&TextureDesc, sizeof TextureDesc);
        TextureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        TextureDesc.Width = 4;
        TextureDesc.Height = 4;
        TextureDesc.DepthOrArraySize = 1;
        TextureDesc.MipLevels = 1;
        TextureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        TextureDesc.SampleDesc.Count = 1;
        TextureDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        TextureDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        hr = pDevice->CreateCommittedResource(&HeapProperties,
                                              D3D12_HEAP_FLAG_NONE,
                                              &TextureDesc,
                                              D3D12_RESOURCE_STATE_COMMON,
                                              NULL, /* pOptimizedClearValue */
                                              IID_PPV_ARGS(&pTexture));
        CHECK_HR(hr);

        pTexture->SetName(L"Texture");

        hr = pTexture->Map(0, &EmptyRange, NULL);
        CHECK_HR(hr);

        const UINT32 Texels[4][4] = {};
        hr = pTexture->WriteToSubresource(0, NULL, Texels, sizeof Texels[0], sizeof Texels);
        CHECK_HR(hr);

        pTexture->Unmap(0, NULL);
    }

    ComPtr<ID3D12CommandAllocator> pCommandAllocator;
    hr = pDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&pCommandAllocator));
    CHECK_HR(hr);

    ComPtr<ID3D12GraphicsCommandList> pCommandList;
    hr = pDevice->CreateCommandList(0,
                                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    pCommandAllocator.Get(),
                                    NULL, /* pInitialState */
                                    IID_PPV_ARGS(&pCommandList));
    CHECK_HR(hr);

    pCommandList->SetName(L"CommandList");

    // Read only, and used in every frame, to test that the tracer doesn't write
    // to the application's memory
    struct Barriers {
        D3D12_TEXTURE_BARRIER Render[NumBuffers];
        D3D12_TEXTURE_BARRIER Present[NumBuffers];
        D3D12_BUFFER_BARRIER Vertex[NumRows];
    };
    ComPtr<ID3D12GraphicsCommandList7> pCommandList7;
    Barriers *pBarriers = NULL;
    if (UseDevice10) {
        hr = pCommandList->QueryInterface(IID_PPV_ARGS(&pCommandList7));
        CHECK_HR(hr);

        pBarriers = static_cast<Barriers *>(VirtualAlloc(NULL, sizeof *pBarriers, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!pBarriers) {
            return 1;
        }
        for (UINT i = 0; i < NumBuffers; ++i) {
            D3D12_TEXTURE_BARRIER &Render = pBarriers->Render[i];
            Render.SyncBefore = D3D12_BARRIER_SYNC_NONE;
            Render.SyncAfter = D3D12_BARRIER_SYNC_RENDER_TARGET;
            Render.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
            Render.AccessAfter = D3D12_BARRIER_ACCESS_RENDER_TARGET;
            Render.LayoutBefore = D3D12_BARRIER_LAYOUT_PRESENT;
            Render.LayoutAfter = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            Render.pResource = pBackBuffers[i].Get();
            Render.Subresources.IndexOrFirstMipLevel = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            Render.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;

            D3D12_TEXTURE_BARRIER &Present = pBarriers->Present[i];
            Present = Render;
            Present.SyncBefore = Render.SyncAfter;
            Present.SyncAfter = Render.SyncBefore;
            Present.AccessBefore = Render.AccessAfter;
            Present.AccessAfter = Render.AccessBefore;
            Present.LayoutBefore = Render.LayoutAfter;
            Present.LayoutAfter = Render.LayoutBefore;
        }
        for (UINT Row = 0; Row < NumRows; ++Row) {
            D3D12_BUFFER_BARRIER &Vertex = pBarriers->Vertex[Row];
            Vertex.SyncBefore = D3D12_BARRIER_SYNC_NONE;
            Vertex.SyncAfter = D3D12_BARRIER_SYNC_DRAW;
            Vertex.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
            Vertex.AccessAfter = D3D12_BARRIER_ACCESS_VERTEX_BUFFER;
            Vertex.pResource = pBuffers[Row].Get();
            Vertex.Offset = 0;
            Vertex.Size = UINT64_MAX;
        }
        DWORD OldProtect;
        if (!VirtualProtect(pBarriers, sizeof *pBarriers, PAGE_READONLY, &OldProtect)) {
            return 1;
        }
    }

    ComPtr<ID3D12Fence> pFence;
    hr = pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&pFence));
    CHECK_HR(hr);

    HANDLE hFenceEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
    if (!hFenceEvent) {
        return 1;
    }

    for (UINT Frame = 0; Frame < NumFrames; ++Frame) {
        if (Frame > 0) {
            hr = pCommandAllocator->Reset();
            CHECK_HR(hr);
            hr = pCommandList->Reset(pCommandAllocator.Get(), NULL);
            CHECK_HR(hr);
        }

        // The GPU is done with the previous frame, so it's safe to overwrite
        // what it read
        for (UINT Row = 0; Row < NumRows; ++Row) {
            const UINT Writes = Buffers[Row].Writes[Frame];
            if (Buffers[Row].Remap) {
                hr = pBuffers[Row]->Map(0, &EmptyRange, &pMappedData[Row]);
                CHECK_HR(hr);
            }
            D3D12_RANGE WrittenRange = { SIZE_MAX, 0 };
            for (UINT Column = 0; Column < NumColumns; ++Column) {
                if (Writes & (1 << Column)) {
                    writeQuad(pMappedData[Row], Row, Column, Frame);
                    if (WrittenRange.Begin == SIZE_MAX) {
                        WrittenRange.Begin = Buffers[Row].Offsets[Column];
                    }
                    WrittenRange.End = Buffers[Row].Offsets[Column] + QuadSize;
                }
            }
            if (Buffers[Row].Remap) {
                pBuffers[Row]->Unmap(0, &WrittenRange);
                pMappedData[Row] = NULL;
            }
        }

        UINT BackBufferIndex = pSwapChain->GetCurrentBackBufferIndex();

        RenderTargetViewHandle = pRenderTargetViewHeap->GetCPUDescriptorHandleForHeapStart();
        RenderTargetViewHandle.ptr += BackBufferIndex * RenderTargetViewSize;

        D3D12_RESOURCE_BARRIER ResourceBarrier;
        ZeroMemory(&ResourceBarrier, sizeof ResourceBarrier);
        ResourceBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        ResourceBarrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
        ResourceBarrier.Transition.pResource = pBackBuffers[BackBufferIndex].Get();
        ResourceBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        ResourceBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        ResourceBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (UseDevice10) {
            D3D12_BARRIER_GROUP BarrierGroups[2] = {};
            BarrierGroups[0].Type = D3D12_BARRIER_TYPE_TEXTURE;
            BarrierGroups[0].NumBarriers = 1;
            BarrierGroups[0].pTextureBarriers = &pBarriers->Render[BackBufferIndex];
            BarrierGroups[1].Type = D3D12_BARRIER_TYPE_BUFFER;
            BarrierGroups[1].NumBarriers = NumRows;
            BarrierGroups[1].pBufferBarriers = pBarriers->Vertex;
            pCommandList7->Barrier(2, BarrierGroups);
        } else {
            pCommandList->ResourceBarrier(1, &ResourceBarrier);
        }

        pCommandList->OMSetRenderTargets(1, &RenderTargetViewHandle, FALSE, NULL);

        const float clearColor[4] = { 0.2f, 0.2f, 0.2f, 1.0f };
        pCommandList->ClearRenderTargetView(RenderTargetViewHandle, clearColor, 0, NULL);

        pCommandList->SetGraphicsRootSignature(pRootSignature.Get());
        pCommandList->SetPipelineState(pPipelineState.Get());

        D3D12_VIEWPORT ViewPort;
        ViewPort.TopLeftX = 0;
        ViewPort.TopLeftY = 0;
        ViewPort.Width = WindowWidth;
        ViewPort.Height = WindowHeight;
        ViewPort.MinDepth = 0.0f;
        ViewPort.MaxDepth = 1.0f;
        pCommandList->RSSetViewports(1, &ViewPort);

        D3D12_RECT ScissorRect = { 0, 0, WindowWidth, WindowHeight };
        pCommandList->RSSetScissorRects(1, &ScissorRect);

        pCommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

        for (UINT Row = 0; Row < NumRows; ++Row) {
            for (UINT Column = 0; Column < NumColumns; ++Column) {
                D3D12_VERTEX_BUFFER_VIEW VertexBufferView;
                VertexBufferView.BufferLocation = BufferLocations[Row] + Buffers[Row].Offsets[Column];
                VertexBufferView.SizeInBytes = QuadSize;
                VertexBufferView.StrideInBytes = sizeof(Vertex);
                pCommandList->IASetVertexBuffers(0, 1, &VertexBufferView);
                pCommandList->DrawInstanced(4, 1, 0, 0);
            }
        }

        ResourceBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        ResourceBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        if (UseDevice10) {
            D3D12_BARRIER_GROUP BarrierGroup = {};
            BarrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
            BarrierGroup.NumBarriers = 1;
            BarrierGroup.pTextureBarriers = &pBarriers->Present[BackBufferIndex];
            pCommandList7->Barrier(1, &BarrierGroup);
        } else {
            pCommandList->ResourceBarrier(1, &ResourceBarrier);
        }

        hr = pCommandList->Close();
        CHECK_HR(hr);

        pCommandQueue->ExecuteCommandLists(1, (ID3D12CommandList **)pCommandList.GetAddressOf());

        hr = pSwapChain->Present(0, 0);
        CHECK_HR(hr);

        // Wait for the GPU to be done with the frame
        hr = pFence->SetEventOnCompletion(Frame + 1, hFenceEvent);
        CHECK_HR(hr);

        hr = pCommandQueue->Signal(pFence.Get(), Frame + 1);
        CHECK_HR(hr);

        WaitForSingleObject(hFenceEvent, INFINITE);
    }

    if (ExistingHeap) {
        // Execute commands after freeing the memory
        for (UINT Row = 0; Row < NumRows; ++Row) {
            if (Buffers[Row].Placed) {
                pBuffers[Row].Reset();
            }
        }
        pHeap.Reset();
        VirtualFree(pHeapData, 0, MEM_RELEASE);

        hr = pCommandAllocator->Reset();
        CHECK_HR(hr);
        hr = pCommandList->Reset(pCommandAllocator.Get(), NULL);
        CHECK_HR(hr);
        hr = pCommandList->Close();
        CHECK_HR(hr);
        pCommandQueue->ExecuteCommandLists(1, (ID3D12CommandList **)pCommandList.GetAddressOf());

        hr = pFence->SetEventOnCompletion(NumFrames + 1, hFenceEvent);
        CHECK_HR(hr);
        hr = pCommandQueue->Signal(pFence.Get(), NumFrames + 1);
        CHECK_HR(hr);
        WaitForSingleObject(hFenceEvent, INFINITE);
    }

    if (pBarriers) {
        VirtualFree(pBarriers, 0, MEM_RELEASE);
    }

    CloseHandle(hFenceEvent);

    DestroyWindow(hWnd);

    return 0;
}
