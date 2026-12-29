/**************************************************************************
 *
 * Copyright 2020 Joshua Ashton for Valve Software
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sub license,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.  IN NO EVENT SHALL
 * AUTHORS,
 * AND/OR THEIR SUPPLIERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 * WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
 * OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 **************************************************************************/

#pragma once

#include <windows.h>
#include <set>
#include <mutex>
#include "detours.h"

namespace trace
{
    NTSTATUS fakeWaitForSingleObject(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER Timeout);
    NTSTATUS fakeWaitForMultipleObjects(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER Timeout);
}

extern std::mutex g_D3D12FenceEventSetMutex;
extern std::set<HANDLE> g_D3D12FenceEventSet;

// Whether a fence was going to signal this event, in which case forget it, as the
// wait is about to be traced.
static inline bool
_takeFenceEvent(HANDLE hHandle)
{
    std::unique_lock<std::mutex> lock{ g_D3D12FenceEventSetMutex };
    return g_D3D12FenceEventSet.erase(hHandle) != 0;
}

// Same for several handles.  Copies the events found, and returns how many.
static inline DWORD
_takeFenceEvents(DWORD nCount, const HANDLE* lpHandles, HANDLE (&fenceEvents)[MAXIMUM_WAIT_OBJECTS])
{
    // Let the wait fail
    if (nCount > MAXIMUM_WAIT_OBJECTS)
        return 0;

    DWORD fenceCount = 0;
    std::unique_lock<std::mutex> lock{ g_D3D12FenceEventSetMutex };
    for (DWORD i = 0; i < nCount; i++)
    {
        if (g_D3D12FenceEventSet.erase(lpHandles[i]))
            fenceEvents[fenceCount++] = lpHandles[i];
    }
    return fenceCount;
}

#ifdef _WIN64

using _ZwWaitForSingleObject = NTSTATUS(NTAPI *)(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER Timeout);
static _ZwWaitForSingleObject TrueZwWaitForSingleObject = (_ZwWaitForSingleObject) GetProcAddress(GetModuleHandleA("ntdll"), "ZwWaitForSingleObject");

using _ZwWaitForMultipleObjects = NTSTATUS(NTAPI *)(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER Timeout);
static _ZwWaitForMultipleObjects TrueZwWaitForMultipleObjects = (_ZwWaitForMultipleObjects) GetProcAddress(GetModuleHandleA("ntdll"), "ZwWaitForMultipleObjects");

namespace D3D12EventHooks
{
    NTSTATUS D3D12ZwWaitForSingleObject(HANDLE hHandle, BOOL bAlertable, PLARGE_INTEGER Timeout)
    {
        if (_takeFenceEvent(hHandle))
            return trace::fakeWaitForSingleObject(hHandle, bAlertable, Timeout);
        else
            return TrueZwWaitForSingleObject(hHandle, bAlertable, Timeout);
    }

    DWORD D3D12ZwWaitForMultipleObjects(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAny, BOOL bAlertable, PLARGE_INTEGER Timeout)
    {
        HANDLE fakeHandles[MAXIMUM_WAIT_OBJECTS];
        DWORD fakeCount = _takeFenceEvents(nCount, lpHandles, fakeHandles);
        if (fakeCount != 0)
            return trace::fakeWaitForMultipleObjects(nCount, lpHandles, fakeCount, fakeHandles, bWaitAny, bAlertable, Timeout);
        else
            return TrueZwWaitForMultipleObjects(nCount, lpHandles, bWaitAny, bAlertable, Timeout);
    }
}

static void _setup_event_hooking()
{
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) {
        return;
    }
    DetourUpdateThread(GetCurrentThread());
    error = DetourAttach(reinterpret_cast<PVOID*>(&TrueZwWaitForSingleObject), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12ZwWaitForSingleObject));
    if (error == NO_ERROR) {
        error = DetourAttach(reinterpret_cast<PVOID*>(&TrueZwWaitForMultipleObjects), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12ZwWaitForMultipleObjects));
    }
    if (error == NO_ERROR) {
        DetourTransactionCommit();
    } else {
        DetourTransactionAbort();
    }
}

#else // !_WIN64

/*
 * On WOW64 the ntdll Zw* stubs dispatch through a WOW64 transition thunk
 * whose instructions Detours cannot safely relocate.  Hook one layer up
 * instead, at the Win32 wait APIs, which have ordinary, relocatable
 * prologues.
 *
 * ZwWaitForSingleObject/ZwWaitForMultipleObjects's NTSTATUS results
 * (STATUS_WAIT_0, STATUS_ABANDONED_WAIT_0, STATUS_TIMEOUT) are numerically
 * identical to the Win32 WAIT_OBJECT_0/WAIT_ABANDONED/WAIT_TIMEOUT they're
 * built from, as is STATUS_USER_APC to WAIT_IO_COMPLETION, so they can be
 * returned as-is without translation.
 */

using _WaitForSingleObject = DWORD(WINAPI *)(HANDLE hHandle, DWORD dwMilliseconds);
static _WaitForSingleObject TrueWaitForSingleObject = (_WaitForSingleObject) GetProcAddress(GetModuleHandleA("kernel32"), "WaitForSingleObject");

using _WaitForSingleObjectEx = DWORD(WINAPI *)(HANDLE hHandle, DWORD dwMilliseconds, BOOL bAlertable);
static _WaitForSingleObjectEx TrueWaitForSingleObjectEx = (_WaitForSingleObjectEx) GetProcAddress(GetModuleHandleA("kernel32"), "WaitForSingleObjectEx");

using _WaitForMultipleObjects = DWORD(WINAPI *)(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAll, DWORD dwMilliseconds);
static _WaitForMultipleObjects TrueWaitForMultipleObjects = (_WaitForMultipleObjects) GetProcAddress(GetModuleHandleA("kernel32"), "WaitForMultipleObjects");

using _WaitForMultipleObjectsEx = DWORD(WINAPI *)(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAll, DWORD dwMilliseconds, BOOL bAlertable);
static _WaitForMultipleObjectsEx TrueWaitForMultipleObjectsEx = (_WaitForMultipleObjectsEx) GetProcAddress(GetModuleHandleA("kernel32"), "WaitForMultipleObjectsEx");

static inline PLARGE_INTEGER _millisecondsToRelativeTimeout(DWORD dwMilliseconds, LARGE_INTEGER& timeout)
{
    if (dwMilliseconds == INFINITE) {
        return nullptr;
    }
    timeout.QuadPart = -(static_cast<LONGLONG>(dwMilliseconds) * 10000);
    return &timeout;
}

namespace D3D12EventHooks
{
    // One of these APIs might call another, but only the first finds the events.

    DWORD WINAPI D3D12WaitForSingleObjectEx(HANDLE hHandle, DWORD dwMilliseconds, BOOL bAlertable)
    {
        if (!_takeFenceEvent(hHandle))
            return TrueWaitForSingleObjectEx(hHandle, dwMilliseconds, bAlertable);

        LARGE_INTEGER timeout;
        PLARGE_INTEGER pTimeout = _millisecondsToRelativeTimeout(dwMilliseconds, timeout);
        return static_cast<DWORD>(trace::fakeWaitForSingleObject(hHandle, bAlertable, pTimeout));
    }

    DWORD WINAPI D3D12WaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds)
    {
        return D3D12WaitForSingleObjectEx(hHandle, dwMilliseconds, FALSE);
    }

    DWORD WINAPI D3D12WaitForMultipleObjectsEx(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAll, DWORD dwMilliseconds, BOOL bAlertable)
    {
        HANDLE fakeHandles[MAXIMUM_WAIT_OBJECTS];
        DWORD fakeCount = _takeFenceEvents(nCount, lpHandles, fakeHandles);
        if (fakeCount == 0)
            return TrueWaitForMultipleObjectsEx(nCount, lpHandles, bWaitAll, dwMilliseconds, bAlertable);

        LARGE_INTEGER timeout;
        PLARGE_INTEGER pTimeout = _millisecondsToRelativeTimeout(dwMilliseconds, timeout);
        return static_cast<DWORD>(trace::fakeWaitForMultipleObjects(nCount, lpHandles, fakeCount, fakeHandles, !bWaitAll, bAlertable, pTimeout));
    }

    DWORD WINAPI D3D12WaitForMultipleObjects(DWORD nCount, const HANDLE* lpHandles, BOOL bWaitAll, DWORD dwMilliseconds)
    {
        return D3D12WaitForMultipleObjectsEx(nCount, lpHandles, bWaitAll, dwMilliseconds, FALSE);
    }
}

static void _setup_event_hooking()
{
    LONG error = DetourTransactionBegin();
    if (error != NO_ERROR) {
        return;
    }
    DetourUpdateThread(GetCurrentThread());
    error = DetourAttach(reinterpret_cast<PVOID*>(&TrueWaitForSingleObject), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12WaitForSingleObject));
    if (error == NO_ERROR) {
        error = DetourAttach(reinterpret_cast<PVOID*>(&TrueWaitForSingleObjectEx), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12WaitForSingleObjectEx));
    }
    if (error == NO_ERROR) {
        error = DetourAttach(reinterpret_cast<PVOID*>(&TrueWaitForMultipleObjects), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12WaitForMultipleObjects));
    }
    if (error == NO_ERROR) {
        error = DetourAttach(reinterpret_cast<PVOID*>(&TrueWaitForMultipleObjectsEx), reinterpret_cast<PVOID>(D3D12EventHooks::D3D12WaitForMultipleObjectsEx));
    }
    if (error == NO_ERROR) {
        DetourTransactionCommit();
    } else {
        DetourTransactionAbort();
    }
}

#endif // _WIN64
