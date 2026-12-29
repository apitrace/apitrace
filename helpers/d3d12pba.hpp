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

#include <assert.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "memtrace.hpp"

struct _D3D12_MAP_DESC
{
    void* pData;
    SIZE_T Size;

    // For memory allocated by the application, which can't have write watches
    std::unique_ptr<MemoryShadow> Shadow;

    _D3D12_MAP_DESC(void* pData, SIZE_T Size) :
        pData(pData),
        Size(Size)
    {}

    _D3D12_MAP_DESC() :
        pData(nullptr),
        Size(0)
    {}
};

extern std::map<SIZE_T, std::map<UINT, _D3D12_MAP_DESC>> g_D3D12AddressMappings;
extern std::recursive_mutex g_D3D12AddressMappingsMutex;

constexpr size_t PageSize = 4096;

static inline uintptr_t
get_offset_from_page(void* address) {
    return reinterpret_cast<uintptr_t>(address) & (PageSize - 1);
}

static inline void*
align_to_page(void* address) {
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address) - get_offset_from_page(address));
}


static inline void
_flush_mapping_watch_memcpys(_D3D12_MAP_DESC& mapping)
{
    static std::vector<void*> s_addresses;

    if (!mapping.pData)
        return;

    size_t page_offset     = get_offset_from_page(mapping.pData);
    void*  aligned_address = align_to_page(mapping.pData);
    SIZE_T watch_size      = align(mapping.Size + page_offset, PageSize);
    ULONG_PTR count        = ULONG_PTR(watch_size / PageSize);
    DWORD  granularity     = 0;

    s_addresses.resize(size_t(count));

    // Find out addresses that have changed
    if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, aligned_address, watch_size, s_addresses.data(), &count, &granularity) != 0)
    {
#ifndef NDEBUG
        MEMORY_BASIC_INFORMATION info;
        VirtualQuery(mapping.pData, &info, sizeof(info));
#endif
        os::log("apitrace: error: Failed to write watch - %lu\n", GetLastError());
        assert(false);
        return;
    }

    uintptr_t resource_start = reinterpret_cast<uintptr_t>(mapping.pData);
    for (ULONG_PTR i = 0; i < count; i++)
    {
        uintptr_t base_address = reinterpret_cast<uintptr_t>(s_addresses[i]);

        // Combine contiguous pages into a single memcpy!
#if 1
        SIZE_T contiguous_pages = 1;
        while (i + 1 != count && reinterpret_cast<uintptr_t>(s_addresses[i + 1]) == reinterpret_cast<uintptr_t>(s_addresses[i]) + PageSize)
        {
            contiguous_pages++;
            i++;
        }

        uintptr_t start_copy_range = std::max(base_address,                               resource_start);
        uintptr_t end_copy_range   = std::min(base_address + PageSize * contiguous_pages, resource_start + mapping.Size);

        if (end_copy_range <= start_copy_range) {
            os::log("end_copy_range <= start_copy_range: %llu <= %llu\n",
                    static_cast<unsigned long long>(end_copy_range), static_cast<unsigned long long>(start_copy_range));
            continue;
        }

        size_t size = size_t(end_copy_range - start_copy_range);
        assert(size <= mapping.Size);
        trace::fakeMemcpy(reinterpret_cast<void*>(start_copy_range), size);
#else
        uintptr_t start_copy_range = std::max(base_address,                               resource_start);
        uintptr_t end_copy_range   = std::min(base_address + PageSize * contiguous_pages, resource_start + mapping.Size);

        if (end_copy_range <= start_copy_range) {
            os::log("end_copy_range <= start_copy_range: %llu <= %llu\n",
                    static_cast<unsigned long long>(end_copy_range), static_cast<unsigned long long>(start_copy_range));
            continue;
        }

        size_t size = size_t(end_copy_range - start_copy_range);
        trace::fakeMemcpy(start_copy_range, size);
#endif
    }
}

static inline void
_reset_writewatch(_D3D12_MAP_DESC& mapping)
{
    constexpr size_t PageSize = 4096;
    size_t watch_size = align(mapping.Size, PageSize);

    if (ResetWriteWatch(mapping.pData, watch_size) != 0)
    {
        os::log("apitrace: Failed to reset write watch\n");
        assert(false);
        return;
    }
}

// Whether the application can write to the heap's memory through pointers
static inline bool
_needs_write_watch(const D3D12_HEAP_PROPERTIES& Properties)
{
    switch (Properties.Type) {
    case D3D12_HEAP_TYPE_UPLOAD:
        return true;
    case D3D12_HEAP_TYPE_CUSTOM:
        return Properties.CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE ||
               Properties.CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
    default:
        // Windows might keep these in system memory because of the write watches,
        // which is slower, but there's no other way to know what's written.
        // Not a case, as MinGW's enum lacks it.
        return Properties.Type == D3D12_HEAP_TYPE_GPU_UPLOAD;
    }
}

// Whether Map can return a pointer.  It can't for textures with an opaque layout,
// which are only written with WriteToSubresource.
static inline bool
_has_mappable_layout(D3D12_TEXTURE_LAYOUT Layout)
{
    // Buffers are always row major
    return Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR ||
           Layout == D3D12_TEXTURE_LAYOUT_64KB_STANDARD_SWIZZLE;
}

static inline D3D12_HEAP_FLAGS
_get_heap_flags(ID3D12Resource* pResource)
{
    D3D12_HEAP_FLAGS flags = D3D12_HEAP_FLAG_NONE;
    if (FAILED(pResource->GetHeapProperties(nullptr, &flags)))
    {
        // This is probably a reserved resource...
        // These cannot be mapped to lets say FLAG_NONE!
        return D3D12_HEAP_FLAG_NONE;
    }

    return flags;
}

static inline void
_map_subresource(ID3D12Resource* pResource, UINT Subresource, void* pData)
{
    // Without a pointer there's nothing to track
    if (!pData)
        return;

    D3D12_HEAP_FLAGS flags = _get_heap_flags(pResource);

    if (!(flags & D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH))
        return;

    SIZE_T key = reinterpret_cast<SIZE_T>(pResource);
    // Assert we're page aligned... If we aren't we need to do more work here.
    // TODO(Josh) : Placed resources.
    assert(reinterpret_cast<uintptr_t>(pData) % 4096 == 0);

    // Ensure we have a resource mapping.
    auto resource_iter = g_D3D12AddressMappings.find(key);
    if (resource_iter == g_D3D12AddressMappings.end())
        g_D3D12AddressMappings.try_emplace(key);
    resource_iter = g_D3D12AddressMappings.find(key);

    auto subresource_iter = resource_iter->second.find(Subresource);
    if (subresource_iter == resource_iter->second.end())
        resource_iter->second[Subresource] = _D3D12_MAP_DESC(pData, _getMapSize(pResource, Subresource));
}

// Arguments and result of the VirtualAlloc call that memory came from
struct _VIRTUAL_ALLOC_DESC
{
    void* lpAddress;
    SIZE_T dwSize;
    DWORD flAllocationType;
    DWORD flProtect;
    void* Result;
};

// Infer the VirtualAlloc call for the whole allocation that an address belongs to.
// Fails if any of it can't be read.
static inline bool
_infer_virtual_alloc(const void* pAddress, _VIRTUAL_ALLOC_DESC& desc)
{
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(pAddress, &info, sizeof info) || info.State == MEM_FREE)
        return false;

    uint8_t* const base = static_cast<uint8_t*>(info.AllocationBase);

    // There's a region for each range of pages with the same attributes
    SIZE_T size = 0;
    DWORD protect = 0;
    while (VirtualQuery(base + size, &info, sizeof info) &&
           info.State != MEM_FREE &&
           info.AllocationBase == base)
    {
        if (info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_EXECUTE | PAGE_GUARD)))
            return false;
        if (!size)
            protect = info.Protect;
        size += info.RegionSize;
    }
    if (!size)
        return false;

    // Whether the application asked for a specific address isn't known, nor are
    // other allocation types, such as MEM_TOP_DOWN.  It might also have reserved,
    // committed, and protected the memory with separate calls, so this is the one
    // that gives its current state.
    desc.lpAddress = nullptr;
    desc.dwSize = size;
    desc.flAllocationType = MEM_RESERVE | MEM_COMMIT;
    desc.flProtect = protect;
    desc.Result = base;
    return true;
}


// Start tracking memory that the application allocated for a heap, recording its
// allocation and current contents.
static inline _D3D12_MAP_DESC
_shadow_heap_memory(const void* pAddress)
{
    _VIRTUAL_ALLOC_DESC desc;
    if (!_infer_virtual_alloc(pAddress, desc)) {
        os::log("apitrace: warning: unknown allocation of heap memory at %p\n", pAddress);
        return _D3D12_MAP_DESC();
    }

    _D3D12_MAP_DESC mapping(desc.Result, desc.dwSize);
    mapping.Shadow = std::make_unique<MemoryShadow>();
    mapping.Shadow->cover(mapping.pData, mapping.Size, false);

    trace::fakeVirtualAlloc(desc.lpAddress, desc.dwSize, desc.flAllocationType, desc.flProtect, desc.Result);
    trace::fakeMemcpy(mapping.pData, mapping.Size);

    return mapping;
}

static inline void
_map_heap(ID3D12Heap* pHeap, _D3D12_MAP_DESC&& mapping)
{
    if (!mapping.pData)
        return;

    SIZE_T key = reinterpret_cast<SIZE_T>(pHeap);
    g_D3D12AddressMappings[key][0] = std::move(mapping);
}

static inline void
_flush_mapping(_D3D12_MAP_DESC& mapping)
{
    if (mapping.Shadow)
        mapping.Shadow->flush(trace::fakeMemcpy);
    else
        _flush_mapping_watch_memcpys(mapping);
}

// Stop tracking the memory of a resource or heap that's about to be destroyed
static inline void
_unmap_all(IUnknown* pResourceOrHeap)
{
    g_D3D12AddressMappings.erase(reinterpret_cast<SIZE_T>(pResourceOrHeap));
}

static inline void
_flush_mappings()
{
    for (auto& resource : g_D3D12AddressMappings)
    {
        for (auto& element : resource.second)
        {
            auto& mapping = element.second;

            assert(mapping.Shadow ||
                   _getMapSize((ID3D12Resource*)resource.first, element.first) == mapping.Size);

            _flush_mapping(mapping);
        }
    }

    // Reset writewatches after to deal with aliased resources
    // (and placed resources that may not be aligned to pages?)
    /*for (auto& element : g_D3D12AddressMappings)
    {
        auto& mapping = element.second;

        _reset_writewatch(mapping);
    }*/
}
