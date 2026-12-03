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
 * Creates and destroys a lightweight COM object (an event query) from several
 * threads at once.
 *
 * The runtime frees the object (and reuses its address) inside Release(),
 * before the tracer writes the leave event.  So a thread can enter
 * Release(P), while another thread's CreateQuery() returns P, and leaves
 * before Release(P) does.  The trace then records the creation before the
 * destruction, and replaying it destroys the new object.
 *
 * See tests/overlap_driver.py.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <thread>
#include <vector>

#include <initguid.h>
#include <windows.h>

#include "winsdk_compat.h"

#include <d3d11.h>

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;


int
main(int argc, char *argv[])
{
    unsigned numThreads = 8;
    unsigned numIterations = 20000;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "-threads") == 0 && i + 1 < argc) {
            numThreads = atoi(argv[++i]);
        } else if (strcmp(arg, "-iterations") == 0 && i + 1 < argc) {
            numIterations = atoi(argv[++i]);
        } else {
            fprintf(stderr, "error: unknown arg %s\n", arg);
            return 1;
        }
    }

    ComPtr<ID3D11Device> pDevice;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                   nullptr, 0, D3D11_SDK_VERSION,
                                   &pDevice, nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
                               nullptr, 0, D3D11_SDK_VERSION,
                               &pDevice, nullptr, nullptr);
    }
    if (FAILED(hr)) {
        // Skip
        return 125;
    }

    // Start all threads at the same time, to maximize the overlap
    std::atomic<bool> go(false);
    std::atomic<unsigned> failures(0);

    std::vector<std::thread> threads;
    for (unsigned t = 0; t < numThreads; ++t) {
        threads.emplace_back([&] {
            while (!go) {
                std::this_thread::yield();
            }

            D3D11_QUERY_DESC desc = {};
            desc.Query = D3D11_QUERY_EVENT;

            for (unsigned i = 0; i < numIterations; ++i) {
                ID3D11Query *pQuery = nullptr;
                if (FAILED(pDevice->CreateQuery(&desc, &pQuery))) {
                    ++failures;
                    return;
                }
                pQuery->Release();
            }
        });
    }

    go = true;

    for (std::thread &thread : threads) {
        thread.join();
    }

    return failures ? 1 : 0;
}
