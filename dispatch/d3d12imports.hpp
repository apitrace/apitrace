/**************************************************************************
 *
 * Copyright 2020 Joshua Ashton for Valve Software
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
 * Central place for all D3D12 includes, and respective OS dependent headers.
 */

#pragma once


#include <type_traits>

#include <windows.h>

#include "winsdk_compat.h"

#include <d3d12.h>

#ifdef __MINGW32__
#include "d3d12_compat.h"
#define D3D12_PIPELINE_STATE_FLAG_TOOL_DEBUG ((D3D12_PIPELINE_STATE_FLAGS)0x1)
#define D3D12_BARRIER_SYNC_INDEX_INPUT ((D3D12_BARRIER_SYNC)0x4)
#define D3D12_BARRIER_SYNC_CLEAR_UNORDERED_ACCESS_VIEW ((D3D12_BARRIER_SYNC)0x8000)
#endif

/*
 * The castable formats of ID3D12Device10's methods are const in the Windows SDK,
 * but not in MinGW's headers, and our wrappers must match.
 */
template< class T >
T
_getCastableFormat(HRESULT (STDMETHODCALLTYPE ID3D12Device10::*)(
    const D3D12_RESOURCE_DESC *, D3D12_BARRIER_LAYOUT, const D3D12_CLEAR_VALUE *,
    ID3D12ProtectedResourceSession *, UINT32, T, REFIID, void **));

typedef std::remove_pointer<
    decltype(_getCastableFormat(&ID3D12Device10::CreateReservedResource2))
>::type D3D12_CASTABLE_FORMAT;

#include "dxgiint.h"
