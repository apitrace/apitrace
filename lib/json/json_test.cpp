/**************************************************************************
 *
 * Copyright 2027 Broadcom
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


#include <stdlib.h>

#include <sstream>
#include <string>

#include "gtest/gtest.h"

#include "json.hpp"


static std::string
write(const char *s)
{
    std::ostringstream os;
    {
        JSONWriter json(os);
        json.beginMember("s");
        json.writeString(s);
        json.endMember();
    }
    return os.str();
}


TEST(JSONWriter, Escape)
{
    EXPECT_EQ(write("foo"), "{\n  \"s\": \"foo\"\n}\n");
    EXPECT_EQ(write("C:\\\"foo\""), "{\n  \"s\": \"C:\\\\\\\"foo\\\"\"\n}\n");
    EXPECT_EQ(write("\t\r\n\x01"), "{\n  \"s\": \"\\u0009\\u000d\\u000a\\u0001\"\n}\n");
}


#ifndef _WIN32

TEST(JSONWriter, Unicode)
{
    setenv("LC_ALL", "C.UTF-8", 1);

    // U+00E9 and U+1F600
    EXPECT_EQ(write("\xc3\xa9"), "{\n  \"s\": \"\\u00e9\"\n}\n");
    EXPECT_EQ(write("\xf0\x9f\x98\x80"), "{\n  \"s\": \"\\ud83d\\ude00\"\n}\n");
}

#endif


int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
