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
 * Compression format options shared by the commands that write traces.
 */

#pragma once


#include <getopt.h>

#include <ostream>


enum Format {
    FORMAT_SNAPPY = 0,
    FORMAT_ZLIB,
    FORMAT_BROTLI,
    FORMAT_ZSTD,
};


/**
 * Long options that select the compression format.  Their values are
 * 'b', 's', 'z' and 'g', and may be passed to parseFormatOption().
 */
#define FORMAT_LONG_OPTIONS \
    {"brotli", optional_argument, 0, 'b'}, \
    {"snappy", no_argument, 0, 's'}, \
    {"zstd", optional_argument, 0, 'z'}, \
    {"zlib", no_argument, 0, 'g'}


/**
 * Describes the options above.
 */
void
usageFormatOptions(std::ostream &os);


/**
 * Handles one of the format options above.
 *
 * Returns 1 if the option was handled, 0 if it isn't a format option, or -1
 * if its argument is invalid (after printing an error).
 */
int
parseFormatOption(int opt, const char *arg, Format &format, int &quality);


/**
 * Rewrites a trace with a different compression.
 *
 * Returns EXIT_SUCCESS on success.
 */
int
repackTrace(const char *inFileName, const char *outFileName, Format format, int quality);
