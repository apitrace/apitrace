/**************************************************************************
 *
 * Copyright 2027 Jose Fonseca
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


#include "os_memory.hpp"

#include <string.h>
#include <sys/mman.h>

#include "gtest/gtest.h"


TEST(os_memory, nonzero)
{
    long long rss = os::getRss();
    long long vsize = os::getVsize();
    EXPECT_GT(rss, 0);
    EXPECT_GE(vsize, rss);
}


TEST(os_memory, growth)
{
    const long long size = 64 << 20;
    // The kernel's RSS counters are approximate
    const long long tolerance = 8 << 20;

    long long vsizeBefore = os::getVsize();
    long long rssBefore = os::getRss();

    void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(p, MAP_FAILED);
    memset(p, 1, size);

    long long vsizeAfter = os::getVsize();
    long long rssAfter = os::getRss();

    munmap(p, size);

    EXPECT_NEAR(vsizeAfter - vsizeBefore, size, tolerance);
    EXPECT_NEAR(rssAfter - rssBefore, size, tolerance);
}


int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
