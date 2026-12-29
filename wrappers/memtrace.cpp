/**************************************************************************
 *
 * Copyright 2014-2016 VMware, Inc.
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


#include "memtrace.hpp"

#include <assert.h>
#include <string.h>
#include <stdio.h>

#include <algorithm>

#include "crc32c.hpp"


#if \
    (defined(__i386__) && defined(__SSE2__)) /* gcc */ || \
    defined(_M_IX86) /* msvc */ || \
    defined(__x86_64__) /* gcc */ || \
    defined(_M_AMD64) /* msvc */

#  define HAVE_SSE2

#  include <nmmintrin.h>
#  ifdef _MSC_VER
#    include <intrin.h>
#  else
#    include <cpuid.h>
#  endif

#endif


// Blocks may extend beyond the mapped memory, as MemoryShadow::cover rounds it
// to whole blocks, so don't let Address Sanitizer complain about it.
#if defined(_MSC_VER) && !defined(__clang__)
#  define NO_SANITIZE_ADDRESS __declspec(no_sanitize_address)
#else
#  define NO_SANITIZE_ADDRESS __attribute__((no_sanitize_address))
#endif

// MSVC doesn't need to be told which instructions a function can use.
#if defined(_MSC_VER) && !defined(__clang__)
#  define TARGET_SSE42
#else
#  define TARGET_SSE42 __attribute__((target("sse4.2")))
#endif


#define BLOCK_SIZE 512


template< class T >
static inline T *
lAlignPtr(T *p, uintptr_t alignment)
{
    return reinterpret_cast<T *>(reinterpret_cast<uintptr_t>(p) & ~(alignment - 1));
}


template< class T >
static inline T *
rAlignPtr(T *p, uintptr_t alignment)
{
    return reinterpret_cast<T *>((reinterpret_cast<uintptr_t>(p) + alignment - 1) & ~(alignment - 1));
}


#ifdef HAVE_SSE2


static bool
haveSSE42(void)
{
    // The bit is the same as in GCC's bit_SSE4_2
    const unsigned SSE42 = 1 << 20;
#ifdef _MSC_VER
    int regs[4];
    __cpuid(regs, 1);
    return regs[2] & SSE42;
#else
    unsigned eax, ebx, ecx, edx;
    return __get_cpuid(1, &eax, &ebx, &ecx, &edx) && (ecx & SSE42);
#endif
}


TARGET_SSE42
static inline uint32_t
crc32_m128i(uint32_t crc, __m128i m)
{
#if defined(__x86_64__) || defined(_M_AMD64)
    crc = (uint32_t)_mm_crc32_u64(crc, _mm_cvtsi128_si64(m));
    crc = (uint32_t)_mm_crc32_u64(crc, _mm_extract_epi64(m, 1));
#else
    crc = _mm_crc32_u32(crc, _mm_cvtsi128_si32(m));
    crc = _mm_crc32_u32(crc, _mm_extract_epi32(m, 1));
    crc = _mm_crc32_u32(crc, _mm_extract_epi32(m, 2));
    crc = _mm_crc32_u32(crc, _mm_extract_epi32(m, 3));
#endif
    return crc;
}


NO_SANITIZE_ADDRESS
TARGET_SSE42
static uint32_t
hashBlockSSE42(const void *p)
{
    __m128i *q = (__m128i *)(void *)p;

    uint32_t crc = ~0U;

    for (unsigned c = BLOCK_SIZE / (4 * sizeof *q); c; --c) {
        // Drivers often return write-combined memory.  Reading it is very slow,
        // except with streaming loads of whole cache lines.
        __m128i m0 = _mm_stream_load_si128(q++);
        __m128i m1 = _mm_stream_load_si128(q++);
        __m128i m2 = _mm_stream_load_si128(q++);
        __m128i m3 = _mm_stream_load_si128(q++);

        crc = crc32_m128i(crc, m0);
        crc = crc32_m128i(crc, m1);
        crc = crc32_m128i(crc, m2);
        crc = crc32_m128i(crc, m3);
    }

    return ~crc;
}


static inline uint32_t
crc32_u32(uint32_t crc, uint32_t current)
{
    uint32_t one = current ^ crc;
    crc  = crc32c_8x256_table[0][ one >> 24        ] ^
           crc32c_8x256_table[1][(one >> 16) & 0xff] ^
           crc32c_8x256_table[2][(one >>  8) & 0xff] ^
           crc32c_8x256_table[3][ one        & 0xff];
    return crc;
}


NO_SANITIZE_ADDRESS
static uint32_t
hashBlockSSE2(const void *p)
{
    const __m128i *q = (const __m128i *)p;

    uint32_t crc = ~0U;

    for (unsigned c = BLOCK_SIZE / sizeof *q; c; --c) {
        __m128i m = _mm_load_si128(q++);

        crc = crc32_u32(crc, _mm_cvtsi128_si32(m));
        crc = crc32_u32(crc, _mm_cvtsi128_si32(_mm_shuffle_epi32(m, _MM_SHUFFLE(1,1,1,1))));
        crc = crc32_u32(crc, _mm_cvtsi128_si32(_mm_shuffle_epi32(m, _MM_SHUFFLE(2,2,2,2))));
        crc = crc32_u32(crc, _mm_cvtsi128_si32(_mm_shuffle_epi32(m, _MM_SHUFFLE(3,3,3,3))));
    }

    return ~crc;
}


#endif /* HAVE_SSE2 */


// CRC-32C of a block.  All implementations give the same result.
NO_SANITIZE_ADDRESS
static uint32_t
hashBlock(const void *p)
{
    assert((uintptr_t)p % BLOCK_SIZE == 0);

#ifdef HAVE_SSE2
    static const bool sse42 = haveSSE42();
    return sse42 ? hashBlockSSE42(p) : hashBlockSSE2(p);
#else
    return crc32c_8bytes(p, BLOCK_SIZE);
#endif
}


// We must reset the data on discard, otherwise the old data could match just
// by chance.
//
// XXX: if the application writes 0xCDCDCDCD at the start or the end of the
// buffer range, we'll fail to detect.  The only way to be 100% sure things
// won't fall through would be to setup memory traps.
void MemoryShadow::zero(void *_ptr, size_t _size)
{
    memset(_ptr, 0xCD, _size);
}


void MemoryShadow::cover(void *_ptr, size_t _size, bool _discard)
{
    assert(_ptr);

    if (_size != size || _ptr != realPtr) {
        nBlocks = ((uintptr_t)_ptr + _size + BLOCK_SIZE - 1)/BLOCK_SIZE - (uintptr_t)_ptr/BLOCK_SIZE;

        hashPtr = (uint32_t *)realloc(hashPtr, nBlocks * sizeof *hashPtr);
        size = _size;
    }

    realPtr = (const uint8_t *)_ptr;

    if (_discard) {
        zero(_ptr, size);
    }

    const uint8_t *p = lAlignPtr((const uint8_t *)_ptr, BLOCK_SIZE);
    if (_discard) {
        hashPtr[0] = hashBlock(p);
        for (size_t i = 1; i < nBlocks; ++i) {
            hashPtr[i] = hashPtr[0];
        }
    } else {
        for (size_t i = 0; i < nBlocks; ++i) {
            hashPtr[i] = hashBlock(p);
            p += BLOCK_SIZE;
        }
    }
}


void MemoryShadow::update(Callback callback) const
{
    const uint8_t *realStart   = realPtr   + size;
    const uint8_t *realStop    = realPtr;

    const uint8_t *p = lAlignPtr(realPtr, BLOCK_SIZE);
    for (size_t i = 0; i < nBlocks; ++i) {
        uint32_t crc = hashBlock(p);
        if (crc != hashPtr[i]) {
            realStart = std::min(realStart, p);
            realStop  = std::max(realStop,  p + BLOCK_SIZE);
        }
        p += BLOCK_SIZE;
    }

    realStart = std::max(realStart, realPtr);
    realStop  = std::min(realStop,  realPtr + size);

    // Update the rest
    if (realStart < realStop) {
        callback(realStart, realStop - realStart);
    }
}


void MemoryShadow::flush(Callback callback)
{
    const uint8_t *realStop = realPtr + size;
    const uint8_t *p = lAlignPtr(realPtr, BLOCK_SIZE);
    const uint8_t *start = nullptr;

    for (size_t i = 0; i < nBlocks; ++i) {
        // Other threads might be writing, so hash before calling back: whatever
        // is written in between will be found on the next call.
        uint32_t crc = hashBlock(p);
        if (crc != hashPtr[i]) {
            hashPtr[i] = crc;
            if (!start) {
                start = std::max(p, realPtr);
            }
        } else if (start) {
            callback(start, p - start);
            start = nullptr;
        }
        p += BLOCK_SIZE;
    }

    if (start) {
        callback(start, realStop - start);
    }
}
