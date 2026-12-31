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
        "map_nested",
        NULL
    };
    RegisterClassEx(&wc);

    const int WindowWidth = 250;
    const int WindowHeight = 250;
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
        float x, y, z;
        DWORD color;
    };


    D3DCOLOR clearColor = D3DCOLOR_COLORVALUE(0.3f, 0.1f, 0.3f, 1.0f);
    pDevice->Clear(0, NULL, D3DCLEAR_TARGET, clearColor, 1.0f, 0);
    pDevice->BeginScene();

    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

    // Three triangles, side by side
    static const Vertex vertices[3][3] = {
        {
            { -0.9f, -0.9f, 0.5f, D3DCOLOR_XRGB(255, 0, 0) },
            { -0.4f, -0.9f, 0.5f, D3DCOLOR_XRGB(255, 0, 0) },
            { -0.7f,  0.9f, 0.5f, D3DCOLOR_XRGB(255, 0, 0) },
        },
        {
            { -0.3f, -0.9f, 0.5f, D3DCOLOR_XRGB(0, 255, 0) },
            {  0.3f, -0.9f, 0.5f, D3DCOLOR_XRGB(0, 255, 0) },
            {  0.0f,  0.9f, 0.5f, D3DCOLOR_XRGB(0, 255, 0) },
        },
        {
            {  0.4f, -0.9f, 0.5f, D3DCOLOR_XRGB(0, 0, 255) },
            {  0.9f, -0.9f, 0.5f, D3DCOLOR_XRGB(0, 0, 255) },
            {  0.7f,  0.9f, 0.5f, D3DCOLOR_XRGB(0, 0, 255) },
        },
    };
    const UINT Size = sizeof vertices[0];
    const UINT Stride = sizeof vertices[0][0];

    static const DWORD FVF = D3DFVF_XYZ | D3DFVF_DIFFUSE;

    pDevice->SetVertexShader(FVF);

    ComPtr<IDirect3DVertexBuffer8> pVertexBuffers[3];
    for (auto &pVertexBuffer : pVertexBuffers) {
        hr = pDevice->CreateVertexBuffer(Size, 0, FVF, D3DPOOL_MANAGED, &pVertexBuffer);
        CHECK_HR(hr);
    }

    BYTE *pOuter;
    BYTE *pInner;

    // Lock the same range twice, as D3DX does with meshes
    hr = pVertexBuffers[0]->Lock(0, 0, &pOuter, 0);
    CHECK_HR(hr);
    hr = pVertexBuffers[0]->Lock(0, 0, &pInner, 0);
    CHECK_HR(hr);
    memcpy(pInner, vertices[0], Size);
    pVertexBuffers[0]->Unlock();
    pVertexBuffers[0]->Unlock();

    // Lock a range, then another that contains it
    hr = pVertexBuffers[1]->Lock(Stride, Stride, &pOuter, 0);
    CHECK_HR(hr);
    hr = pVertexBuffers[1]->Lock(0, 0, &pInner, 0);
    CHECK_HR(hr);
    memcpy(pInner, vertices[1], Size);
    pVertexBuffers[1]->Unlock();
    pVertexBuffers[1]->Unlock();

    // Lock two separate ranges, and write to both, after filling the vertex
    // between them
    hr = pVertexBuffers[2]->Lock(0, 0, &pOuter, 0);
    CHECK_HR(hr);
    ZeroMemory(pOuter, Size);
    reinterpret_cast<Vertex *>(pOuter)[1] = vertices[2][1];
    pVertexBuffers[2]->Unlock();
    hr = pVertexBuffers[2]->Lock(0, Stride, &pOuter, 0);
    CHECK_HR(hr);
    hr = pVertexBuffers[2]->Lock(2*Stride, Stride, &pInner, 0);
    CHECK_HR(hr);
    memcpy(pOuter, &vertices[2][0], Stride);
    memcpy(pInner, &vertices[2][2], Stride);
    pVertexBuffers[2]->Unlock();
    pVertexBuffers[2]->Unlock();

    // Lock an index buffer, then a range inside it, and write to the whole
    static const WORD indices[] = { 0, 1, 2 };
    ComPtr<IDirect3DIndexBuffer8> pIndexBuffer;
    hr = pDevice->CreateIndexBuffer(sizeof indices, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &pIndexBuffer);
    CHECK_HR(hr);
    hr = pIndexBuffer->Lock(0, 0, &pOuter, 0);
    CHECK_HR(hr);
    hr = pIndexBuffer->Lock(sizeof indices[0], sizeof indices[0], &pInner, 0);
    CHECK_HR(hr);
    memcpy(pOuter, indices, sizeof indices);
    pIndexBuffer->Unlock();
    pIndexBuffer->Unlock();
    pDevice->SetIndices(pIndexBuffer.Get(), 0);

    // Textures can't be locked twice, but can be locked again after a read-only
    // lock, whose data isn't recorded
    ComPtr<IDirect3DTexture8> pTexture;
    hr = pDevice->CreateTexture(1, 1, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &pTexture);
    CHECK_HR(hr);
    D3DLOCKED_RECT LockedRect;
    D3DLOCKED_RECT NestedRect;
    hr = pTexture->LockRect(0, &LockedRect, NULL, 0);
    CHECK_HR(hr);
    *static_cast<DWORD *>(LockedRect.pBits) = D3DCOLOR_XRGB(0, 0, 0);
    if (SUCCEEDED(pTexture->LockRect(0, &NestedRect, NULL, D3DLOCK_READONLY))) {
        fprintf(stderr, "error: nested LockRect succeeded\n");
        return 1;
    }
    pTexture->UnlockRect(0);
    hr = pTexture->LockRect(0, &LockedRect, NULL, D3DLOCK_READONLY);
    CHECK_HR(hr);
    pTexture->UnlockRect(0);
    hr = pTexture->LockRect(0, &LockedRect, NULL, 0);
    CHECK_HR(hr);
    *static_cast<DWORD *>(LockedRect.pBits) = D3DCOLOR_XRGB(255, 255, 255);
    pTexture->UnlockRect(0);

    // Modulates the vertices' color
    pDevice->SetTexture(0, pTexture.Get());

    for (auto &pVertexBuffer : pVertexBuffers) {
        pDevice->SetStreamSource(0, pVertexBuffer.Get(), Stride);
        pDevice->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 3, 0, 1);
    }

    pDevice->EndScene();

    pDevice->Present(NULL, NULL, NULL, NULL);

    DestroyWindow(hWnd);

    return 0;
}

