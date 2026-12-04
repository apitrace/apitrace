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


#include <stdio.h>

#include <string>

#include "gtest/gtest.h"

#include "trace_format.hpp"
#include "trace_ostream.hpp"
#include "trace_overlap.hpp"
#include "trace_parser.hpp"
#include "trace_writer.hpp"


using namespace trace;


namespace {


const char *releaseArgs[] = {"this"};
const char *createArgs[] = {"this", "ppFoo"};
const char *drawArgs[] = {"this"};

const FunctionSig releaseSig = {0, "IFoo::Release", 1, releaseArgs};
const FunctionSig createSig = {1, "IDevice::CreateFoo", 2, createArgs};
const FunctionSig drawSig = {2, "IFoo::Draw", 1, drawArgs};

const char *glNamesArgs[] = {"n", "names"};

const FunctionSig deleteTexturesSig = {3, "glDeleteTextures", 2, glNamesArgs};
const FunctionSig genTexturesSig = {4, "glGenTextures", 2, glNamesArgs};
const FunctionSig genBuffersSig = {5, "glGenBuffers", 2, glNamesArgs};
const FunctionSig genFramebuffersSig = {6, "glGenFramebuffers", 2, glNamesArgs};
const FunctionSig deleteFramebuffersSig = {7, "glDeleteFramebuffers", 2, glNamesArgs};

const unsigned long long A = 0x1000;
const unsigned long long B = 0x2000;
const unsigned long long DEVICE = 0x100;


// Writes traces enter and leave events one by one, to interleave calls of
// different threads.
class TestWriter {
public:
    TestWriter(const std::string &_path) : path(_path) {
        bool ok = writer.open(createSnappyStream(path.c_str()), TRACE_VERSION, Properties());
        EXPECT_TRUE(ok);
    }

    ~TestWriter() {
        writer.close();
        remove(path.c_str());
    }

    unsigned enter(const FunctionSig &sig, unsigned thread, unsigned long long object) {
        unsigned no = writer.beginEnter(&sig, thread);
        writer.beginArg(0);
        writer.writePointer(object);
        writer.endEnter();
        return no;
    }

    // Leaves a call returning refCount (Release) or an object (CreateFoo).
    void leaveRelease(unsigned no, unsigned refCount) {
        writer.beginLeave(no);
        writer.beginReturn();
        writer.writeUInt(refCount);
        writer.endLeave();
    }

    void leaveCreate(unsigned no, unsigned long long created) {
        writer.beginLeave(no);
        writer.beginArg(1);
        writer.beginArray(1);
        writer.writePointer(created);
        writer.endLeave();
    }

    // glDelete*(1, &name)
    unsigned enterDeleteName(const FunctionSig &sig, unsigned thread, unsigned long long name) {
        unsigned no = writer.beginEnter(&sig, thread);
        writer.beginArg(0);
        writer.writeUInt(1);
        writer.beginArg(1);
        writer.beginArray(1);
        writer.writeUInt(name);
        writer.endEnter();
        return no;
    }

    // glGen*(1, &name)
    unsigned enterGenName(const FunctionSig &sig, unsigned thread) {
        unsigned no = writer.beginEnter(&sig, thread);
        writer.beginArg(0);
        writer.writeUInt(1);
        writer.endEnter();
        return no;
    }

    void leaveGenName(unsigned no, unsigned long long name) {
        writer.beginLeave(no);
        writer.beginArg(1);
        writer.beginArray(1);
        writer.writeUInt(name);
        writer.endLeave();
    }

    void leave(unsigned no) {
        writer.beginLeave(no);
        writer.endLeave();
    }

    // Parses the trace with the parser, returning what it warned.
    std::string parse(Parser &parser) {
        writer.close();
        EXPECT_TRUE(parser.open(path.c_str()));
        testing::internal::CaptureStderr();
        while (Call *call = parser.parse_call()) {
            delete call;
        }
        std::string warnings = testing::internal::GetCapturedStderr();
        parser.close();
        return warnings;
    }

private:
    std::string path;
    Writer writer;
};


std::string
tracePath(const char *name)
{
    return testing::TempDir() + name;
}


} // anonymous namespace


// Release enter, CreateFoo enter and leave returning the same pointer,
// Release leave
TEST(OverlapCheckingParser, ReleaseOverlappedByCreate)
{
    TestWriter w(tracePath("overlap-create.trace"));

    unsigned r = w.enter(releaseSig, 1, A);
    unsigned c = w.enter(createSig, 2, DEVICE);
    w.leaveCreate(c, A);
    w.leaveRelease(r, 0);

    OverlapCheckingParser parser;
    std::string warnings = w.parse(parser);

    EXPECT_NE(warnings.find("call 0 IFoo::Release(0x1000) on thread 1 overlaps call 1 IDevice::CreateFoo on thread 2"),
              std::string::npos) << warnings;
    EXPECT_NE(warnings.find("apitrace fixup"), std::string::npos) << warnings;
}


// The same events with the plain parser don't warn, and are not an error
TEST(OverlapCheckingParser, PlainParserIsSilent)
{
    TestWriter w(tracePath("overlap-plain.trace"));

    unsigned r = w.enter(releaseSig, 1, A);
    unsigned c = w.enter(createSig, 2, DEVICE);
    w.leaveCreate(c, A);
    w.leaveRelease(r, 0);

    Parser parser;
    EXPECT_EQ(w.parse(parser), "");
}


// The pattern that made the previous attempt (aee153a4) reorder calls that
// didn't overlap: R1 is pending, X leaves, then R2 enters and leaves.
TEST(OverlapCheckingParser, NoOverlap)
{
    TestWriter w(tracePath("overlap-none.trace"));

    unsigned r1 = w.enter(releaseSig, 1, A);
    unsigned x = w.enter(drawSig, 2, B);
    w.leave(x);
    unsigned r2 = w.enter(releaseSig, 2, B);
    w.leaveRelease(r2, 0);
    w.leaveRelease(r1, 1);

    // Release that completes before the creation starts
    unsigned r3 = w.enter(releaseSig, 1, A);
    w.leaveRelease(r3, 0);
    unsigned c = w.enter(createSig, 2, DEVICE);
    w.leaveCreate(c, A);

    OverlapCheckingParser parser;
    EXPECT_EQ(w.parse(parser), "");
}


// Releasing one of several references doesn't free the object, so the pointer
// can't be recreated by the call that overlapped it.
TEST(OverlapCheckingParser, ReleaseWithRemainingReferences)
{
    TestWriter w(tracePath("overlap-refs.trace"));

    unsigned r = w.enter(releaseSig, 1, A);
    unsigned c = w.enter(createSig, 2, DEVICE);
    w.leaveCreate(c, A);
    w.leaveRelease(r, 1);

    OverlapCheckingParser parser;
    EXPECT_EQ(w.parse(parser), "");
}


// Same thread: the creation can't overlap the Release
TEST(OverlapCheckingParser, SameThread)
{
    TestWriter w(tracePath("overlap-thread.trace"));

    unsigned r = w.enter(releaseSig, 1, A);
    unsigned c = w.enter(createSig, 1, DEVICE);
    w.leaveCreate(c, A);
    w.leaveRelease(r, 0);

    OverlapCheckingParser parser;
    EXPECT_EQ(w.parse(parser), "");
}


// The trace ends in the middle of the Release
TEST(OverlapCheckingParser, Truncated)
{
    TestWriter w(tracePath("overlap-truncated.trace"));

    w.enter(releaseSig, 1, A);
    unsigned c = w.enter(createSig, 2, DEVICE);
    w.leaveCreate(c, A);

    OverlapCheckingParser parser;
    EXPECT_EQ(w.parse(parser), "");
}


// glDeleteTextures enter, glGenTextures enter and leave returning the same
// name, glDeleteTextures leave
TEST(OverlapCheckingParser, TextureNameOverlap)
{
    TestWriter w(tracePath("overlap-texture.trace"));

    unsigned d = w.enterDeleteName(deleteTexturesSig, 1, 5);
    unsigned g = w.enterGenName(genTexturesSig, 2);
    w.leaveGenName(g, 5);
    w.leave(d);

    OverlapCheckingParser parser;
    std::string warnings = w.parse(parser);

    EXPECT_NE(warnings.find("call 0 glDeleteTextures on thread 1 overlaps call 1 glGenTextures on thread 2, "
                            "which returned the same texture name 5"),
              std::string::npos) << warnings;
}


// Same name, but another namespace, the same thread, or a namespace that is
// not shared between contexts
TEST(OverlapCheckingParser, NameNoOverlap)
{
    TestWriter w(tracePath("overlap-name-none.trace"));

    unsigned d = w.enterDeleteName(deleteTexturesSig, 1, 5);
    unsigned g = w.enterGenName(genBuffersSig, 2);
    w.leaveGenName(g, 5);
    w.leave(d);

    d = w.enterDeleteName(deleteTexturesSig, 1, 6);
    g = w.enterGenName(genTexturesSig, 1);
    w.leaveGenName(g, 6);
    w.leave(d);

    d = w.enterDeleteName(deleteFramebuffersSig, 1, 7);
    g = w.enterGenName(genFramebuffersSig, 2);
    w.leaveGenName(g, 7);
    w.leave(d);

    // Not overlapped at all
    d = w.enterDeleteName(deleteTexturesSig, 1, 8);
    w.leave(d);
    g = w.enterGenName(genTexturesSig, 2);
    w.leaveGenName(g, 8);

    // Name 0 is nothing
    d = w.enterDeleteName(deleteTexturesSig, 1, 0);
    g = w.enterGenName(genTexturesSig, 2);
    w.leaveGenName(g, 0);
    w.leave(d);

    OverlapCheckingParser parser;
    EXPECT_EQ(w.parse(parser), "");
}


int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
