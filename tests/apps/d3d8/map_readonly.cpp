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


#include <windows.h>

#include <d3d8.h>

#include "check_hr.h"

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;


int
main(int argc, char *argv[])
{
    HRESULT hr;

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
        "map_readonly",
        NULL
    };
    RegisterClassEx(&wc);

    const int WindowWidth = 256;
    const int WindowHeight = 256;
    BOOL Windowed = TRUE;

    DWORD dwStyle = WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_OVERLAPPEDWINDOW;

    RECT rect = {0, 0, WindowWidth, WindowHeight};
    AdjustWindowRect(&rect, dwStyle, FALSE);

    HWND hWnd = CreateWindow(wc.lpszClassName,
                             "Simple example using DirectX8",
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

    ComPtr<IDirect3D8> pD3D;
    pD3D.Attach(Direct3DCreate8(D3D_SDK_VERSION));
    if (!pD3D) {
        return 1;
    }

    D3DCAPS8 caps;
    hr = pD3D->GetDeviceCaps(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, &caps);
    if (FAILED(hr)) {
       return EXIT_SKIP;
    }

    DWORD dwBehaviorFlags;
    if ((caps.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT) == 0 ||
        caps.VertexShaderVersion < D3DVS_VERSION(1, 1)) {
       dwBehaviorFlags = D3DCREATE_SOFTWARE_VERTEXPROCESSING;
    } else {
       dwBehaviorFlags = D3DCREATE_HARDWARE_VERTEXPROCESSING;
    }

    D3DDISPLAYMODE Mode;
    hr = pD3D->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &Mode);
    CHECK_HR(hr);

    D3DPRESENT_PARAMETERS PresentationParameters;
    ZeroMemory(&PresentationParameters, sizeof PresentationParameters);
    PresentationParameters.Windowed = Windowed;
    if (Windowed) {
        PresentationParameters.BackBufferWidth = WindowWidth;
        PresentationParameters.BackBufferHeight = WindowHeight;
    } else {
        PresentationParameters.BackBufferWidth = Mode.Width;
        PresentationParameters.BackBufferHeight = Mode.Height;
    }
    PresentationParameters.BackBufferFormat = Mode.Format;
    PresentationParameters.BackBufferCount = 1;
    PresentationParameters.SwapEffect = D3DSWAPEFFECT_DISCARD;
    if (!Windowed) {
        PresentationParameters.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    }
    PresentationParameters.hDeviceWindow = hWnd;

    PresentationParameters.EnableAutoDepthStencil = FALSE;

    ComPtr<IDirect3DDevice8> pDevice;
    hr = pD3D->CreateDevice(D3DADAPTER_DEFAULT,
                            D3DDEVTYPE_HAL,
                            hWnd,
                            dwBehaviorFlags,
                            &PresentationParameters,
                            &pDevice);
    CHECK_HR(hr);

    struct Vertex {
        float x, y, z, rhw;
        DWORD color;
    };

    // Covers whole pixels
    static const Vertex vertices[4] = {
        {  31.5f,  31.5f, 0.5f, 1.0f, D3DCOLOR_XRGB(0, 255, 0) },
        { 223.5f,  31.5f, 0.5f, 1.0f, D3DCOLOR_XRGB(0, 255, 0) },
        {  31.5f, 223.5f, 0.5f, 1.0f, D3DCOLOR_XRGB(0, 255, 0) },
        { 223.5f, 223.5f, 0.5f, 1.0f, D3DCOLOR_XRGB(0, 255, 0) },
    };

    static const DWORD FVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

    // Some applications fill buffers with read-only locks
    ComPtr<IDirect3DVertexBuffer8> pVertexBuffer;
    hr = pDevice->CreateVertexBuffer(sizeof vertices, 0, FVF, D3DPOOL_DEFAULT, &pVertexBuffer);
    CHECK_HR(hr);
    BYTE *pData;
    hr = pVertexBuffer->Lock(0, 0, &pData, D3DLOCK_READONLY);
    CHECK_HR(hr);
    memcpy(pData, vertices, sizeof vertices);
    pVertexBuffer->Unlock();

    D3DCOLOR clearColor = D3DCOLOR_XRGB(0, 0, 255);
    pDevice->Clear(0, NULL, D3DCLEAR_TARGET, clearColor, 1.0f, 0);
    pDevice->BeginScene();

    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

    pDevice->SetVertexShader(FVF);
    pDevice->SetStreamSource(0, pVertexBuffer.Get(), sizeof vertices[0]);
    pDevice->DrawPrimitive(D3DPT_TRIANGLESTRIP, 0, 2);

    pDevice->EndScene();

    pDevice->Present(NULL, NULL, NULL, NULL);

    DestroyWindow(hWnd);

    return 0;
}

