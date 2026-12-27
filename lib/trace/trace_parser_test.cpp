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
 * Tests that what Writer writes is what Parser reads, and that Parser reads old
 * versions of the format, and truncated files.
 */


#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <functional>
#include <iomanip>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include <brotli/encode.h>
#include <zstd.h>

#include "gtest/gtest.h"

#include "trace_file.hpp"
#include "trace_format.hpp"
#include "trace_ostream.hpp"
#include "trace_parser.hpp"
#include "trace_writer.hpp"


using namespace trace;


namespace {


typedef std::vector<std::string> Strings;


// Describes values unambiguously, unlike trace::dump()
class Describer : public Visitor {
public:
    std::ostringstream os;

    void describe(Value *value) {
        if (value) {
            value->visit(*this);
        } else {
            os << "?";
        }
    }

    void visit(Null *) override { os << "null"; }
    void visit(Bool *node) override { os << (node->value ? "true" : "false"); }
    void visit(SInt *node) override { os << "sint:" << node->value; }
    void visit(UInt *node) override { os << "uint:" << node->value; }
    void visit(Float *node) override { os << "float:" << std::setprecision(9) << node->value; }
    void visit(Double *node) override { os << "double:" << std::setprecision(17) << node->value; }
    void visit(String *node) override { os << '"' << node->value << '"'; }

    void visit(WString *node) override {
        os << "L\"";
        for (const wchar_t *p = node->value; *p; ++p) {
            os << "\\x" << std::hex << (unsigned)*p << std::dec;
        }
        os << '"';
    }

    void visit(Enum *node) override {
        const EnumValue *it = node->lookup();
        os << "enum:" << (it ? it->name : "?") << ":" << node->value << "/" << node->sig->num_values;
    }

    void visit(Bitmask *node) override {
        os << "bitmask:" << node->value;
        for (unsigned i = 0; i < node->sig->num_flags; ++i) {
            os << "," << node->sig->flags[i].name << "=" << node->sig->flags[i].value;
        }
    }

    void visit(Struct *node) override {
        os << node->sig->name << "{";
        for (unsigned i = 0; i < node->sig->num_members; ++i) {
            os << node->sig->member_names[i] << "=";
            describe(node->members[i]);
            os << ";";
        }
        os << "}";
    }

    void visit(Array *node) override {
        os << "[";
        for (auto value : node->values) {
            describe(value);
            os << ";";
        }
        os << "]";
    }

    void visit(Blob *node) override {
        size_t hash = std::hash<std::string>()(std::string(node->buf, node->size));
        os << "blob:" << node->size << ":" << hash;
    }

    void visit(Pointer *node) override { os << "pointer:" << node->value; }

    void visit(Repr *node) override {
        os << "repr(";
        describe(node->humanValue);
        os << ",";
        describe(node->machineValue);
        os << ")";
    }

    void describe(const Call &call) {
        os << call.no << " @" << call.thread_id << " " << call.name() << "(";
        for (size_t i = 0; i < call.args.size(); ++i) {
            os << (i < call.sig->num_args ? call.sig->arg_names[i] : "?") << "=";
            describe(call.args[i].value);
            os << ";";
        }
        os << ")";
        if (call.ret) {
            os << " = ";
            describe(call.ret);
        }
        if (call.flags & CALL_FLAG_FAKE) {
            os << " fake";
        }
        if (call.flags & CALL_FLAG_INCOMPLETE) {
            os << " incomplete";
        }
        if (call.backtrace) {
            for (auto frame : *call.backtrace) {
                os << " | ";
                frame->dump(os);
            }
        }
    }
};


std::string describe(Call *call)
{
    Describer describer;
    describer.describe(*call);
    return describer.os.str();
}


Strings parseCalls(AbstractParser &parser)
{
    Strings calls;
    while (std::unique_ptr<Call> call{parser.parse_call()}) {
        calls.push_back(describe(call.get()));
    }
    return calls;
}


Strings parseFile(const std::string &path)
{
    Parser parser;
    EXPECT_TRUE(parser.open(path.c_str()));
    return parseCalls(parser);
}


bool isIncomplete(const std::string &call)
{
    return call.find(" incomplete") != std::string::npos;
}


std::string readFile(const std::string &path)
{
    std::string contents;
    FILE *fp = fopen(path.c_str(), "rb");
    EXPECT_NE(fp, nullptr);
    char buf[4096];
    size_t size;
    while ((size = fread(buf, 1, sizeof buf, fp)) > 0) {
        contents.append(buf, size);
    }
    fclose(fp);
    return contents;
}


void writeFile(const std::string &path, const std::string &contents)
{
    FILE *fp = fopen(path.c_str(), "wb");
    ASSERT_NE(fp, nullptr);
    EXPECT_EQ(fwrite(contents.data(), 1, contents.size(), fp), contents.size());
    fclose(fp);
}


// Keeps the uncompressed stream
class StringOutStream : public OutStream {
public:
    StringOutStream(std::string &_contents) : contents(_contents) {}

    bool write(const void *buffer, size_t length) override {
        contents.append(static_cast<const char *>(buffer), length);
        return true;
    }

    void flush(void) override {}

private:
    std::string &contents;
};


class TraceTest : public ::testing::Test {
protected:
    std::string path;

    void SetUp() override {
        auto info = ::testing::UnitTest::GetInstance()->current_test_info();
        path = std::string(info->test_suite_name()) + "_" + info->name() + ".trace";
        for (char &c : path) {
            if (c == '/') {
                c = '_';
            }
        }
        path = ::testing::TempDir() + path;
    }

    void TearDown() override {
        remove(path.c_str());
    }

    // Writes a trace from the uncompressed stream
    void writeTrace(const std::string &stream) {
        std::unique_ptr<OutStream> out(createSnappyStream(path.c_str()));
        ASSERT_NE(out, nullptr);
        out->write(stream.data(), stream.size());
    }
};


const char *valueArgs[] = {"value"};
const FunctionSig valueSig = {0, "glValue", 1, valueArgs};
const FunctionSig swapSig = {1, "glXSwapBuffers", 0, nullptr};

const EnumValue enumValues[] = {
    {"GL_NEGATIVE", -5},
    {"GL_ZERO", 0},
    {"GL_LARGE", 0x80000000LL},
};
const EnumSig enumSig = {0, 3, enumValues};

const BitmaskFlag bitmaskFlags[] = {{"NONE", 0}, {"FOO", 1}, {"BAR", 0x8000000000000000ULL}};
const BitmaskSig bitmaskSig = {0, 3, bitmaskFlags};

const char *pointMembers[] = {"x", "y"};
const StructSig pointSig = {0, "Point", 2, pointMembers};


void writeCall(Writer &writer, const FunctionSig &sig, const std::function<void ()> &writeArg = nullptr, unsigned thread = 0)
{
    unsigned no = writer.beginEnter(&sig, thread);
    if (writeArg) {
        writer.beginArg(0);
        writeArg();
        writer.endArg();
    }
    writer.endEnter();
    writer.beginLeave(no);
    writer.endLeave();
}


// Writes calls that cover the whole format
void writeSample(Writer &writer)
{
    RawStackFrame frame;
    frame.id = 0;
    frame.module = "libfoo.so";
    frame.function = "main";
    frame.filename = "foo.c";
    frame.linenumber = 123;
    frame.offset = 0x456;
    RawStackFrame unknownFrame;
    unknownFrame.id = 1;

    // Twice, as signatures are only written the first time
    for (unsigned i = 0; i < 2; ++i) {
        unsigned outer = writer.beginEnter(&valueSig, 1);
        writer.writeFlags(FLAG_FAKE);
        writer.beginBacktrace(2);
        writer.writeStackFrame(&frame);
        writer.writeStackFrame(&unknownFrame);
        writer.endBacktrace();
        writer.beginArg(0);
        writer.beginArray(9);
        writer.writeEnum(&enumSig, -5);
        writer.writeBitmask(&bitmaskSig, 1);
        writer.beginStruct(&pointSig);
        writer.writeFloat(1.5f);
        writer.writeDouble(-0.1);
        writer.endStruct();
        writer.beginRepr();
        writer.writeString("human");
        writer.writeBlob("machine", 7);
        writer.endRepr();
        writer.writeSInt(-300);
        writer.writeUInt(300);
        writer.writeWString(L"wide");
        writer.writePointer(0x12345678);
        writer.writeNull();
        writer.endArray();
        writer.endArg();
        writer.endEnter();

        // Another thread's call, inside the first
        writeCall(writer, swapSig, nullptr, 2);

        writer.beginLeave(outer);
        writer.beginArg(0);
        writer.writeBool(true);
        writer.endArg();
        writer.beginReturn();
        writer.writeBool(false);
        writer.endReturn();
        writer.endLeave();
    }

    // Never returns
    writer.beginEnter(&swapSig, 3);
    writer.endEnter();
}


const std::string sampleBacktrace = " fake | libfoo.so: main+0x456: foo.c:123 | ?";

const Strings sampleCalls = {
    "1 @2 glXSwapBuffers()",
    "0 @1 glValue(value=true;) = false" + sampleBacktrace,
    "3 @2 glXSwapBuffers()",
    "2 @1 glValue(value=true;) = false" + sampleBacktrace,
    "4 @3 glXSwapBuffers() incomplete",
};


std::string sampleStream()
{
    std::string stream;
    Writer writer;
    EXPECT_TRUE(writer.open(new StringOutStream(stream), TRACE_VERSION, {{"process.name", "foo"}}));
    writeSample(writer);
    writer.close();
    return stream;
}


/*
 * Values
 */


struct ValueParam {
    const char *name;
    std::function<void (Writer &)> write;
    std::string expected;
};

void PrintTo(const ValueParam &param, std::ostream *os)
{
    *os << param.name;
}

class ValueTest : public TraceTest, public ::testing::WithParamInterface<ValueParam> {
};


TEST_P(ValueTest, roundtrip)
{
    auto & param = GetParam();
    Writer writer;
    ASSERT_TRUE(writer.open(path.c_str(), TRACE_VERSION, Properties()));
    // Twice, as signatures are only written the first time
    for (unsigned i = 0; i < 2; ++i) {
        writeCall(writer, valueSig, [&] { param.write(writer); });
    }
    writer.close();

    const Strings expected = {
        "0 @0 glValue(value=" + param.expected + ";)",
        "1 @0 glValue(value=" + param.expected + ";)",
    };
    EXPECT_EQ(parseFile(path), expected);

    // What was parsed can be written again
    std::string copy = path + ".copy";
    {
        Parser parser;
        ASSERT_TRUE(parser.open(path.c_str()));
        ASSERT_TRUE(writer.open(copy.c_str(), TRACE_VERSION, Properties()));
        while (std::unique_ptr<Call> call{parser.parse_call()}) {
            writer.writeCall(call.get());
        }
        writer.close();
    }
    EXPECT_EQ(parseFile(copy), expected);
    remove(copy.c_str());
}


const ValueParam valueParams[] = {
    {"null", [](Writer &w) { w.writeNull(); }, "null"},
    {"false", [](Writer &w) { w.writeBool(false); }, "false"},
    {"true", [](Writer &w) { w.writeBool(true); }, "true"},
    {"sint_negative", [](Writer &w) { w.writeSInt(-1); }, "sint:-1"},
    {"sint_positive", [](Writer &w) { w.writeSInt(1); }, "uint:1"},
    {"sint_min", [](Writer &w) { w.writeSInt(LLONG_MIN); }, "sint:-9223372036854775808"},
    {"uint_zero", [](Writer &w) { w.writeUInt(0); }, "uint:0"},
    {"uint_7bits", [](Writer &w) { w.writeUInt(127); }, "uint:127"},
    {"uint_8bits", [](Writer &w) { w.writeUInt(128); }, "uint:128"},
    {"uint_max", [](Writer &w) { w.writeUInt(ULLONG_MAX); }, "uint:18446744073709551615"},
    {"float", [](Writer &w) { w.writeFloat(-1.5f); }, "float:-1.5"},
    {"double", [](Writer &w) { w.writeDouble(0.1); }, "double:0.10000000000000001"},
    {"string", [](Writer &w) { w.writeString("foo\n\"bar\""); }, "\"foo\n\"bar\"\""},
    {"string_empty", [](Writer &w) { w.writeString(""); }, "\"\""},
    {"string_length", [](Writer &w) { w.writeString("foobar", 3); }, "\"foo\""},
    {"string_null", [](Writer &w) { w.writeString(nullptr); }, "null"},
    {"string_length_null", [](Writer &w) { w.writeString(nullptr, 3); }, "null"},
    {"wstring", [](Writer &w) { w.writeWString(L"a\u20ac"); }, "L\"\\x61\\x20ac\""},
    {"wstring_length", [](Writer &w) { w.writeWString(L"abc", 1); }, "L\"\\x61\""},
    {"wstring_null", [](Writer &w) { w.writeWString(nullptr); }, "null"},
    {"blob_empty", [](Writer &w) { w.writeBlob("", 0); },
     "blob:0:" + std::to_string(std::hash<std::string>()(""))},
    {"blob", [](Writer &w) { w.writeBlob("a\0b", 3); },
     "blob:3:" + std::to_string(std::hash<std::string>()(std::string("a\0b", 3)))},
    {"blob_null", [](Writer &w) { w.writeBlob(nullptr, 3); }, "null"},
    {"enum_negative", [](Writer &w) { w.writeEnum(&enumSig, -5); }, "enum:GL_NEGATIVE:-5/3"},
    {"enum_large", [](Writer &w) { w.writeEnum(&enumSig, 0x80000000LL); }, "enum:GL_LARGE:2147483648/3"},
    {"enum_unknown", [](Writer &w) { w.writeEnum(&enumSig, 7); }, "enum:?:7/3"},
    {"bitmask", [](Writer &w) { w.writeBitmask(&bitmaskSig, 3); },
     "bitmask:3,NONE=0,FOO=1,BAR=9223372036854775808"},
    {"array_empty", [](Writer &w) { w.beginArray(0); w.endArray(); }, "[]"},
    {"array", [](Writer &w) { w.beginArray(2); w.writeUInt(1); w.writeNull(); w.endArray(); }, "[uint:1;null;]"},
    {"struct", [](Writer &w) { w.beginStruct(&pointSig); w.writeSInt(-1); w.writeUInt(2); w.endStruct(); },
     "Point{x=sint:-1;y=uint:2;}"},
    {"pointer", [](Writer &w) { w.writePointer(0xffff800012345678ULL); }, "pointer:18446603336526616184"},
    {"pointer_null", [](Writer &w) { w.writePointer(0); }, "null"},
    {"repr", [](Writer &w) { w.beginRepr(); w.writeString("a"); w.writeUInt(97); w.endRepr(); },
     "repr(\"a\",uint:97)"},
};

INSTANTIATE_TEST_SUITE_P(all, ValueTest, ::testing::ValuesIn(valueParams),
                         [](const ::testing::TestParamInfo<ValueParam> &info) { return std::string(info.param.name); });


/*
 * Calls
 */


class ParserTest : public TraceTest {
};


TEST_F(ParserTest, sample)
{
    writeTrace(sampleStream());

    Parser parser;
    ASSERT_TRUE(parser.open(path.c_str()));
    EXPECT_EQ(parser.getVersion(), TRACE_VERSION);
    EXPECT_EQ(parser.getProperties(), Properties({{"process.name", "foo"}}));
    EXPECT_EQ(parseCalls(parser), sampleCalls);
    EXPECT_EQ(parser.api, API_GL);
}


// Like qapitrace, scan the whole trace and then parse it again
TEST_F(ParserTest, scan)
{
    writeTrace(sampleStream());

    Parser parser;
    ASSERT_TRUE(parser.open(path.c_str()));
    ParseBookmark start;
    parser.getBookmark(start);
    // The second time the signatures are known already
    for (unsigned i = 0; i < 2; ++i) {
        unsigned count = 0;
        while (std::unique_ptr<Call> call{parser.scan_call()}) {
            EXPECT_EQ(call->ret, nullptr);
            ++count;
        }
        EXPECT_EQ(count, sampleCalls.size());
        parser.setBookmark(start);
    }
    EXPECT_EQ(parseCalls(parser), sampleCalls);
}


TEST_F(ParserTest, reopen)
{
    std::string other = path + ".other";
    {
        Writer writer;
        ASSERT_TRUE(writer.open(other.c_str(), TRACE_VERSION, Properties()));
        RawStackFrame frame;
        frame.id = 0;
        frame.module = "other.so";
        unsigned no = writer.beginEnter(&swapSig, 0);
        writer.beginBacktrace(1);
        writer.writeStackFrame(&frame);
        writer.endBacktrace();
        writer.endEnter();
        writer.beginLeave(no);
        writer.endLeave();
    }
    writeTrace(sampleStream());

    // Nothing of the previous file must remain
    Parser parser;
    ASSERT_TRUE(parser.open(path.c_str()));
    EXPECT_EQ(parseCalls(parser), sampleCalls);
    parser.close();
    ASSERT_TRUE(parser.open(other.c_str()));
    EXPECT_EQ(parseCalls(parser), Strings({"0 @0 glXSwapBuffers() | other.so"}));
    remove(other.c_str());
}


TEST_F(ParserTest, missing)
{
    Parser parser;
    EXPECT_FALSE(parser.open(path.c_str()));
}


TEST_F(ParserTest, future_version)
{
    writeTrace(std::string(1, TRACE_VERSION + 1));
    Parser parser;
    EXPECT_FALSE(parser.open(path.c_str()));
}


TEST_F(ParserTest, loop)
{
    Writer writer;
    ASSERT_TRUE(writer.open(path.c_str(), TRACE_VERSION, Properties()));
    for (unsigned frame = 0; frame < 2; ++frame) {
        writeCall(writer, valueSig, [&] { writer.writeUInt(frame); });
        writeCall(writer, swapSig);
    }
    writer.close();

    std::unique_ptr<AbstractParser> parser(lastFrameLoopParser(new Parser, 2));
    ASSERT_TRUE(parser->open(path.c_str()));
    // The parser owns the calls
    Strings calls;
    while (Call *call = parser->parse_call()) {
        calls.push_back(describe(call));
    }
    const std::string value = "2 @0 glValue(value=uint:1;)", swap = "3 @0 glXSwapBuffers()";
    EXPECT_EQ(calls, Strings({"0 @0 glValue(value=uint:0;)", "1 @0 glXSwapBuffers()",
                              value, swap, value, swap, value, swap}));
}


TEST_F(ParserTest, loop_empty)
{
    Writer writer;
    ASSERT_TRUE(writer.open(path.c_str(), TRACE_VERSION, Properties()));
    writer.close();

    std::unique_ptr<AbstractParser> parser(lastFrameLoopParser(new Parser, 1));
    ASSERT_TRUE(parser->open(path.c_str()));
    EXPECT_EQ(parser->parse_call(), nullptr);
}


/*
 * Old versions, which can't be written anymore
 */


class OldVersionTest : public TraceTest {
protected:
    std::string stream;

    void byte(unsigned value) {
        stream += static_cast<char>(value);
    }

    // Only for small numbers
    void uint(unsigned value) {
        ASSERT_LT(value, 0x80);
        byte(value);
    }

    void string(const char *str) {
        uint(strlen(str));
        stream += str;
    }

    void enter(unsigned version, bool first) {
        byte(EVENT_ENTER);
        if (version >= 4) {
            uint(7);  // thread
        }
        uint(0);
        if (first) {
            string("glEnable");
            uint(1);
            string("cap");
        }
        byte(CALL_ARG);
        uint(0);
    }

    void leave(unsigned no) {
        byte(CALL_END);
        byte(EVENT_LEAVE);
        uint(no);
        byte(CALL_END);
    }
};


// Up to version 2 there was a signature for each value of an enum
TEST_F(OldVersionTest, single_value_enums)
{
    for (unsigned version = 0; version <= 2; ++version) {
        stream.clear();
        uint(version);
        for (unsigned i = 0; i < 4; ++i) {
            enter(version, i == 0);
            byte(TYPE_ENUM);
            uint(i % 2);
            if (i < 2) {
                string(i ? "GL_BLEND" : "GL_FOG");
                byte(i ? TYPE_UINT : TYPE_SINT);
                uint(5 + i);
            }
            leave(i);
        }
        writeTrace(stream);

        Parser parser;
        ASSERT_TRUE(parser.open(path.c_str()));
        EXPECT_EQ(parser.getVersion(), version);
        EXPECT_TRUE(parser.getProperties().empty());
        ParseBookmark start;
        parser.getBookmark(start);
        const Strings expected = {
            "0 @0 glEnable(cap=enum:GL_FOG:-5/1;)",
            "1 @0 glEnable(cap=enum:GL_BLEND:6/1;)",
            "2 @0 glEnable(cap=enum:GL_FOG:-5/1;)",
            "3 @0 glEnable(cap=enum:GL_BLEND:6/1;)",
        };
        EXPECT_EQ(parseCalls(parser), expected) << "version " << version;

        // Again, now that the signatures are known
        parser.setBookmark(start);
        EXPECT_EQ(parseCalls(parser), expected) << "version " << version;
    }
}


// Version 4 added the thread, version 5 backtraces, version 6 a longer header
TEST_F(OldVersionTest, threads_and_backtraces)
{
    for (unsigned version = 3; version <= 6; ++version) {
        stream.clear();
        uint(version);
        if (version >= 6) {
            uint(5);  // semantic version
            uint(0);  // no properties
        }
        for (unsigned i = 0; i < 2; ++i) {
            enter(version, i == 0);
            byte(TYPE_ENUM);
            uint(0);
            if (i == 0) {
                uint(2);
                string("GL_FOG");
                byte(TYPE_UINT);
                uint(5);
                string("GL_BLEND");
                byte(TYPE_UINT);
                uint(6);
            }
            byte(TYPE_UINT);
            uint(6);
            if (version >= 5) {
                byte(CALL_BACKTRACE);
                uint(1);
                uint(0);
                if (i == 0) {
                    byte(BACKTRACE_MODULE);
                    string("foo.so");
                    byte(BACKTRACE_END);
                }
            }
            leave(i);
        }
        writeTrace(stream);

        Parser parser;
        ASSERT_TRUE(parser.open(path.c_str()));
        EXPECT_EQ(parser.getVersion(), std::min(version, 5U));
        std::string call = version >= 4 ? "@7 " : "@0 ";
        call += "glEnable(cap=enum:GL_BLEND:6/2;)";
        if (version >= 5) {
            call += " | foo.so";
        }
        EXPECT_EQ(parseCalls(parser), Strings({"0 " + call, "1 " + call})) << "version " << version;
    }
}


/*
 * Truncated and invalid files
 */


class TruncatedTest : public TraceTest {
};


// Every possible truncation of the stream
TEST_F(TruncatedTest, stream)
{
    const std::string stream = sampleStream();
    size_t previous = 0;
    for (size_t size = 0; size <= stream.size(); ++size) {
        SCOPED_TRACE(size);
        writeTrace(stream.substr(0, size));
        Strings calls = parseFile(path);

        // The complete calls are the first ones of the whole trace
        size_t complete = 0;
        while (complete < calls.size() && !isIncomplete(calls[complete])) {
            ASSERT_EQ(calls[complete], sampleCalls[complete]);
            ++complete;
        }
        // The rest never returned
        for (size_t i = complete; i < calls.size(); ++i) {
            ASSERT_TRUE(isIncomplete(calls[i])) << calls[i];
        }
        ASSERT_GE(complete, previous);
        previous = complete;
    }
    EXPECT_EQ(previous, sampleCalls.size() - 1);
}


// Files that aren't traces
TEST_F(TruncatedTest, invalid)
{
    for (const std::string &contents : {std::string(), std::string("a"), std::string("at"), std::string("at\x10"),
                                        std::string("\x1f\x8b"), std::string("Hello, world!\n"),
                                        std::string(100, '\xff')}) {
        SCOPED_TRACE(contents);
        writeFile(path, contents);
        Parser parser;
        if (parser.open(path.c_str())) {
            EXPECT_EQ(parseCalls(parser), Strings());
        }
    }
}


/*
 * Compression formats
 */


bool brotliCompress(const std::string &path, const std::string &stream)
{
    size_t size = BrotliEncoderMaxCompressedSize(stream.size());
    std::string compressed(size, '\0');
    if (!BrotliEncoderCompress(1, BROTLI_DEFAULT_WINDOW, BROTLI_MODE_GENERIC,
                               stream.size(), reinterpret_cast<const uint8_t *>(stream.data()),
                               &size, reinterpret_cast<uint8_t *>(&compressed[0]))) {
        return false;
    }
    compressed.resize(size);
    writeFile(path, compressed);
    return true;
}


struct FormatParam {
    const char *name;
    OutStream *(*create)(const char *filename);
    const char *type;
    bool supportsOffsets;
};

void PrintTo(const FormatParam &param, std::ostream *os)
{
    *os << param.name;
}

const FormatParam formatParams[] = {
    {"snappy", createSnappyStream, "Snappy", true},
    {"zlib", createZLibStream, "ZLib", false},
    {"zstd", [](const char *filename) { return createZstdStream(filename, 1); }, "Zstandard (seekable)", true},
    {"brotli", nullptr, "Brotli", false},
};


class FormatTest : public TraceTest, public ::testing::WithParamInterface<FormatParam> {
protected:
    // Large enough for several chunks of any of the formats, with data that
    // compresses very well, or not at all.
    static const unsigned numCalls = 100;
    static const size_t blobSize = 100000;

    void write(bool random) {
        std::string stream;
        Writer writer;
        ASSERT_TRUE(writer.open(new StringOutStream(stream), TRACE_VERSION, Properties()));
        std::minstd_rand generator;
        std::string blob(blobSize, '\0');
        for (unsigned i = 0; i < numCalls; ++i) {
            if (random) {
                for (char &c : blob) {
                    c = static_cast<char>(generator() >> 8);
                }
            } else {
                blob.assign(blobSize, static_cast<char>(i));
            }
            writeCall(writer, valueSig, [&] { writer.writeBlob(blob.data(), blob.size()); });
            expected.push_back(std::to_string(i) + " @0 glValue(value=blob:" + std::to_string(blobSize) + ":" +
                               std::to_string(std::hash<std::string>()(blob)) + ";)");
        }
        writer.close();

        if (!GetParam().create) {
            ASSERT_TRUE(brotliCompress(path, stream));
            return;
        }
        std::unique_ptr<OutStream> out(GetParam().create(path.c_str()));
        ASSERT_NE(out, nullptr);
        EXPECT_TRUE(out->write(stream.data(), stream.size()));
    }

    void testTruncated(bool random) {
        write(random);
        const std::string contents = readFile(path);
        size_t previous = 0;
        for (size_t size : {contents.size() / 4, contents.size() / 2, contents.size() - 1}) {
            SCOPED_TRACE(size);
            writeFile(path, contents.substr(0, size));
            Strings calls = parseFile(path);
            ASSERT_LE(calls.size(), expected.size());
            for (size_t i = 0; i < calls.size(); ++i) {
                ASSERT_TRUE(calls[i] == expected[i] || (i == calls.size() - 1 && isIncomplete(calls[i]))) << calls[i];
            }
            EXPECT_GE(calls.size(), previous);
            previous = calls.size();
        }
        // Only the last byte is missing
        EXPECT_GE(previous, numCalls * 3 / 4);
    }

    // Like qapitrace, scan the whole trace and then parse parts of it
    void testBookmarks(Parser &parser, unsigned minCalls) {
        std::vector<ParseBookmark> bookmarks(1);
        parser.getBookmark(bookmarks.back());
        while (std::unique_ptr<Call> call{parser.scan_call()}) {
            bookmarks.emplace_back();
            parser.getBookmark(bookmarks.back());
        }
        // The last call may be incomplete
        unsigned count = std::min<unsigned>(bookmarks.size() - 1, minCalls);
        ASSERT_EQ(count, minCalls);
        for (unsigned i : {count - 1, 0U, count / 2, count / 2 + 1, count / 2}) {
            SCOPED_TRACE(i);
            parser.setBookmark(bookmarks[i]);
            std::unique_ptr<Call> call(parser.parse_call());
            ASSERT_NE(call, nullptr);
            EXPECT_EQ(describe(call.get()), expected[i]);
        }
    }

    Strings expected;
};


TEST_P(FormatTest, compressible)
{
    write(false);
    EXPECT_EQ(parseFile(path), expected);
}


TEST_P(FormatTest, random)
{
    write(true);
    EXPECT_EQ(parseFile(path), expected);
}


TEST_P(FormatTest, truncated_compressible)
{
    testTruncated(false);
}


TEST_P(FormatTest, truncated_random)
{
    testTruncated(true);
}


TEST_P(FormatTest, bookmarks)
{
    write(true);
    Parser parser;
    ASSERT_TRUE(parser.open(path.c_str()));
    EXPECT_STREQ(parser.containerType(), GetParam().type);
    ASSERT_EQ(parser.supportsOffsets(), GetParam().supportsOffsets);
    if (parser.supportsOffsets()) {
        testBookmarks(parser, numCalls);
    }
}


// Without the seek table, which is missing when the application crashes
TEST_P(FormatTest, truncated_bookmarks)
{
    if (!GetParam().supportsOffsets) {
        GTEST_SKIP() << "not supported";
    }
    for (bool random : {false, true}) {
        SCOPED_TRACE(random);
        expected.clear();
        write(random);
        const std::string contents = readFile(path);
        writeFile(path, contents.substr(0, contents.size() - 1));
        Parser parser;
        ASSERT_TRUE(parser.open(path.c_str()));
        ASSERT_TRUE(parser.supportsOffsets());
        testBookmarks(parser, numCalls * 3 / 4);
    }
}


// What was written before a flush can be read, even if the file isn't closed
TEST_P(FormatTest, flush)
{
    if (!GetParam().create) {
        GTEST_SKIP() << "not supported";
    }
    const std::string stream = sampleStream();
    std::unique_ptr<OutStream> out(GetParam().create(path.c_str()));
    ASSERT_NE(out, nullptr);
    out->write(stream.data(), stream.size());
    out->flush();
    const std::string contents = readFile(path);
    out.reset();

    writeFile(path, contents);
    EXPECT_EQ(parseFile(path), sampleCalls);
}


// The zstd tool writes a single frame, where seeking would be too slow
TEST_F(TraceTest, zstd_single_frame)
{
    std::string stream;
    Writer writer;
    ASSERT_TRUE(writer.open(new StringOutStream(stream), TRACE_VERSION, Properties()));
    const std::string blob(3 << 20, 'x');
    writeCall(writer, valueSig, [&] { writer.writeBlob(blob.data(), blob.size()); });
    writer.close();

    std::string compressed(ZSTD_compressBound(stream.size()), '\0');
    size_t size = ZSTD_compress(&compressed[0], compressed.size(), stream.data(), stream.size(), 1);
    ASSERT_FALSE(ZSTD_isError(size));
    writeFile(path, compressed.substr(0, size));

    Parser parser;
    ASSERT_TRUE(parser.open(path.c_str()));
    EXPECT_STREQ(parser.containerType(), "Zstandard");
    EXPECT_FALSE(parser.supportsOffsets());
    EXPECT_EQ(parseCalls(parser).size(), 1U);
}


INSTANTIATE_TEST_SUITE_P(all, FormatTest, ::testing::ValuesIn(formatParams),
                         [](const ::testing::TestParamInfo<FormatParam> &info) { return std::string(info.param.name); });


} /* anonymous namespace */


int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
