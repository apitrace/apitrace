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


// Include the source, to test each implementation of the hash.
#include "memtrace.cpp"

#include <utility>
#include <vector>

#include "gtest/gtest.h"


alignas(4096) static uint8_t memory[8 * BLOCK_SIZE];

static std::vector<std::pair<size_t, size_t>> ranges;

static void
callback(const void *ptr, size_t size)
{
    ranges.emplace_back((const uint8_t *)ptr - memory, size);
}

typedef std::vector<std::pair<size_t, size_t>> Ranges;


static void
fill(void)
{
    uint32_t x = 1;
    for (uint8_t & byte : memory) {
        x = x * 1664525 + 1013904223;
        byte = x >> 24;
    }
}


// A bit at a time, so slow, but simple.
static uint32_t
crc32c(const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = ~0U;
    while (size--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (crc & 1 ? 0x82f63b78 : 0);
        }
    }
    return ~crc;
}


static void
testHash(uint32_t (*hash)(const void *))
{
    memset(memory, 0, sizeof memory);
    EXPECT_EQ(hash(memory), crc32c(memory, BLOCK_SIZE));

    fill();
    for (size_t offset = 0; offset < sizeof memory; offset += BLOCK_SIZE) {
        EXPECT_EQ(hash(memory + offset), crc32c(memory + offset, BLOCK_SIZE));
    }

    // Any changed bit matters
    uint32_t before = hash(memory);
    for (size_t bit = 0; bit < BLOCK_SIZE * 8; ++bit) {
        memory[bit / 8] ^= 1 << (bit % 8);
        EXPECT_NE(hash(memory), before) << "bit " << bit;
        memory[bit / 8] ^= 1 << (bit % 8);
    }
    EXPECT_EQ(hash(memory), before);
}


TEST(memtrace, crc32c)
{
    // From RFC 3720, B.4
    uint8_t bytes[32] = {};
    EXPECT_EQ(crc32c(bytes, sizeof bytes), 0x8a9136aaU);
    for (unsigned i = 0; i < sizeof bytes; ++i) {
        bytes[i] = i;
    }
    EXPECT_EQ(crc32c(bytes, sizeof bytes), 0x46dd794eU);
}

static uint32_t
hashBlock8Bytes(const void *p)
{
    return crc32c_8bytes(p, BLOCK_SIZE);
}

TEST(memtrace, crc32c_8bytes)
{
    testHash(hashBlock8Bytes);
}

TEST(memtrace, hashBlock)
{
    testHash(hashBlock);
}

#ifdef HAVE_SSE2

TEST(memtrace, hashBlockSSE2)
{
    testHash(hashBlockSSE2);
}

TEST(memtrace, hashBlockSSE42)
{
    if (!haveSSE42()) {
        GTEST_SKIP() << "no SSE4.2";
    }
    testHash(hashBlockSSE42);
}

#endif


TEST(memtrace, update)
{
    // Neither end is aligned to a block
    const size_t start = 100, size = 5 * BLOCK_SIZE;

    fill();
    MemoryShadow shadow;
    shadow.cover(memory + start, size, false);

    ranges.clear();
    shadow.update(callback);
    EXPECT_EQ(ranges, Ranges());

    // A single range covers everything
    memory[start] ^= 1;
    memory[3 * BLOCK_SIZE] ^= 1;
    shadow.update(callback);
    EXPECT_EQ(ranges, Ranges({{start, 4 * BLOCK_SIZE - start}}));

    ranges.clear();
    memory[start + size - 1] ^= 1;
    shadow.update(callback);
    EXPECT_EQ(ranges, Ranges({{start, size}}));
}

TEST(memtrace, discard)
{
    fill();
    MemoryShadow shadow;
    shadow.cover(memory, 4 * BLOCK_SIZE, true);

    ranges.clear();
    shadow.update(callback);
    EXPECT_EQ(ranges, Ranges());

    memory[2 * BLOCK_SIZE + 7] = 0;
    shadow.update(callback);
    EXPECT_EQ(ranges, Ranges({{2 * BLOCK_SIZE, BLOCK_SIZE}}));
}

TEST(memtrace, flush)
{
    const size_t start = 100, size = 5 * BLOCK_SIZE;

    fill();
    MemoryShadow shadow;
    shadow.cover(memory + start, size, false);

    // One range for each run of changed blocks
    memory[start] ^= 1;
    memory[2 * BLOCK_SIZE] ^= 1;
    memory[4 * BLOCK_SIZE - 1] ^= 1;
    memory[start + size - 1] ^= 1;
    ranges.clear();
    shadow.flush(callback);
    EXPECT_EQ(ranges, Ranges({
        {start, BLOCK_SIZE - start},
        {2 * BLOCK_SIZE, 2 * BLOCK_SIZE},
        {5 * BLOCK_SIZE, start},
    }));

    // And only once
    ranges.clear();
    shadow.flush(callback);
    EXPECT_EQ(ranges, Ranges());
}


int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
