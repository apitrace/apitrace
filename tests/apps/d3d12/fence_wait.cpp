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
 * Wait for fences with WaitForMultipleObjects and WaitForMultipleObjectsEx, or with
 * WaitForSingleObject and WaitForSingleObjectEx when given the "single" argument,
 * to test that all these waits are traced.
 */


#include <stdio.h>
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


#define EXIT_SKIP 125


int
main(int argc, char *argv[])
{
    const bool Single = argc > 1 && strcmp(argv[1], "single") == 0;

#ifdef _WIN64
    // 64-bit tracers record the system calls, and WINE waits for a single object
    // with the one for multiple objects.
    if (Single && GetProcAddress(GetModuleHandleA("ntdll"), "wine_get_version")) {
        return EXIT_SKIP;
    }
#endif

    HRESULT hr;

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

    D3D12_COMMAND_QUEUE_DESC CommandQueueDesc;
    ZeroMemory(&CommandQueueDesc, sizeof CommandQueueDesc);
    CommandQueueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

    ComPtr<ID3D12CommandQueue> pCommandQueue;
    hr = pDevice->CreateCommandQueue(&CommandQueueDesc, IID_PPV_ARGS(&pCommandQueue));
    CHECK_HR(hr);

    ComPtr<ID3D12Fence> pFence;
    hr = pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&pFence));
    CHECK_HR(hr);

    // Only one event is for the fence, the last that can be waited for.  Nothing
    // signals the others, nor should waiting for them be traced.
    HANDLE hEvents[MAXIMUM_WAIT_OBJECTS + 1];
    for (HANDLE & hEvent : hEvents) {
        hEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (!hEvent) {
            return 1;
        }
    }
    const DWORD Last = MAXIMUM_WAIT_OBJECTS - 1;
    const HANDLE hFenceEvent = hEvents[Last];

    // In milliseconds, and different for each wait, to tell them apart
    const DWORD Timeout = 60000;

    for (UINT i = 0; i < 3; ++i) {
        hr = pFence->SetEventOnCompletion(i + 1, hFenceEvent);
        CHECK_HR(hr);
        hr = pCommandQueue->Signal(pFence.Get(), i + 1);
        CHECK_HR(hr);

        DWORD dwResult = WAIT_FAILED;
        DWORD dwExpected = WAIT_OBJECT_0;
        switch (i) {
        case 0:
            if (Single) {
                dwResult = WaitForSingleObject(hFenceEvent, Timeout + i);
            } else {
                dwResult = WaitForMultipleObjects(1, &hFenceEvent, TRUE, Timeout + i);
            }
            break;
        case 1:
            if (Single) {
                dwResult = WaitForSingleObjectEx(hFenceEvent, Timeout + i, TRUE);
            } else {
                dwResult = WaitForMultipleObjectsEx(MAXIMUM_WAIT_OBJECTS, hEvents, FALSE, Timeout + i, TRUE);
                dwExpected = WAIT_OBJECT_0 + Last;
            }
            break;
        case 2:
            if (Single) {
                dwResult = WaitForSingleObjectEx(hFenceEvent, INFINITE, FALSE);
            } else {
                dwResult = WaitForMultipleObjectsEx(1, &hFenceEvent, TRUE, INFINITE, FALSE);
            }
            break;
        }
        if (dwResult != dwExpected) {
            fprintf(stderr, "error: wait %u returned %lu\n", i, dwResult);
            return 1;
        }

        if (pFence->GetCompletedValue() < i + 1) {
            fprintf(stderr, "error: wait %u returned too early\n", i);
            return 1;
        }

        // The wait resets the event
        if (WaitForSingleObject(hFenceEvent, 0) != WAIT_TIMEOUT) {
            fprintf(stderr, "error: event still signaled after wait %u\n", i);
            return 1;
        }
    }

    // Too many handles
    if (WaitForMultipleObjects(MAXIMUM_WAIT_OBJECTS + 1, hEvents, FALSE, 0) != WAIT_FAILED) {
        fprintf(stderr, "error: waited for too many handles\n");
        return 1;
    }

    for (HANDLE hEvent : hEvents) {
        CloseHandle(hEvent);
    }

    return 0;
}
