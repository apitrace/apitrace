/**************************************************************************
 *
 * Copyright 2010-2022 VMware, Inc.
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


#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <climits>
#include <memory>

#include "trace_file.hpp"
#include "trace_dump.hpp"
#include "trace_parser.hpp"


#define TRACE_VERBOSE 0


namespace trace {


SimpleParser::SimpleParser() {
}


SimpleParser::~SimpleParser() {
    close();
}


bool SimpleParser::open(const char *filename) {
    assert(!file);
    file = File::createForRead(filename);
    if (!file) {
        return false;
    }

    version = read_uint();
    if (version > TRACE_VERSION) {
        std::cerr << "error: unsupported trace format version " << version << "\n";
        delete file;
        file = NULL;
        return false;
    }

    semanticVersion = version;
    if (version >= 6) {
        semanticVersion = read_uint();
        assert(semanticVersion <= version);
    }

    api = API_UNKNOWN;

    if (version >= 6) {
        parseProperties();
    }

    return true;
}

template <typename Iter>
inline void
deleteAll(Iter begin, Iter end)
{
    while (begin != end) {
        delete *begin;
        ++begin;
    }
}

template <typename Container>
inline void
deleteAll(Container &c)
{
    deleteAll(c.begin(), c.end());
    c.clear();
}

void SimpleParser::close(void) {
    if (file) {
        file->close();
        delete file;
        file = NULL;
    }

    properties.clear();

    // Delete all signature data.  Signatures are mere structures which don't
    // own their own memory, so we need to destroy all data we created here.

    for (auto sig : functions) {
        if (sig) {
            delete [] sig->name;
            for (unsigned arg = 0; arg < sig->num_args; ++arg) {
                delete [] sig->arg_names[arg];
            }
            delete [] sig->arg_names;
            delete sig;
        }
    }
    functions.clear();

    for (auto sig : structs) {
        if (sig) {
            delete [] sig->name;
            for (unsigned member = 0; member < sig->num_members; ++member) {
                delete [] sig->member_names[member];
            }
            delete [] sig->member_names;
            delete sig;
        }
    }
    structs.clear();

    for (auto sig : enums) {
        if (sig) {
            for (unsigned value = 0; value < sig->num_values; ++value) {
                delete [] sig->values[value].name;
            }
            delete [] sig->values;
            delete sig;
        }
    }
    enums.clear();
    
    for (auto sig : bitmasks) {
        if (sig) {
            for (unsigned flag = 0; flag < sig->num_flags; ++flag) {
                delete [] sig->flags[flag].name;
            }
            delete [] sig->flags;
            delete sig;
        }
    }
    bitmasks.clear();

    deleteAll(frames);

    glGetErrorSig = nullptr;

    next_call_no = 0;
}


void SimpleParser::getBookmark(ParseBookmark &bookmark) {
    bookmark.offset = file->currentOffset();
    bookmark.next_call_no = next_call_no;
}


void SimpleParser::setBookmark(const ParseBookmark &bookmark) {
    file->setCurrentOffset(bookmark.offset);
    next_call_no = bookmark.next_call_no;
}

void SimpleParser::parseProperties(void)
{
    if (TRACE_VERBOSE) {
        std::cerr << "\tPROPERTIES\n";
    }
    while (true) {
        std::unique_ptr<char []> name(read_string());
        if (name[0] == '\0') {
            break;
        }
        std::unique_ptr<char []> value(read_string());
        properties[name.get()] = value.get();
    }
}

bool SimpleParser::parse_event(Mode mode) {
    int c = read_byte();
    switch (c) {
    case trace::EVENT_ENTER:
        if (TRACE_VERBOSE) {
            std::cerr << "\tENTER\n";
        }
        parse_enter(mode);
        return true;
    case trace::EVENT_LEAVE:
        if (TRACE_VERBOSE) {
            std::cerr << "\tLEAVE\n";
        }
        parse_leave(mode);
        return true;
    default:
        std::cerr << "error: unknown event " << c << "\n";
        exit(1);
    case -1:
        return false;
    }
}


/**
 * Helper function to lookup an ID in a vector, resizing the vector if it doesn't fit.
 */
template<class T>
T *lookup(std::vector<T *> &map, size_t index) {
    if (index >= map.size()) {
        map.resize(index + 1);
        return NULL;
    } else {
        return map[index];
    }
}


SimpleParser::FunctionSigFlags *
SimpleParser::parse_function_sig(void) {
    size_t id = read_uint();

    FunctionSigState *sig = lookup(functions, id);

    if (!sig) {
        /* parse the signature */
        sig = new FunctionSigState;
        sig->id = id;
        sig->name = read_string();
        sig->num_args = read_uint();
        const char **arg_names = new const char *[sig->num_args];
        for (unsigned i = 0; i < sig->num_args; ++i) {
            arg_names[i] = read_string();
        }
        sig->arg_names = arg_names;
        sig->flags = lookupCallFlags(sig->name);
        sig->fileOffset = file->currentOffset();
        functions[id] = sig;

        /**
         * Try to autodetect the API.
         *
         * XXX: Ideally we would allow to mix multiple APIs in a single trace,
         * but as it stands today, retrace is done separately for each API.
         */
        if (api == API_UNKNOWN) {
            const char *n = sig->name;
            if ((n[0] == 'g' && n[1] == 'l' && n[2] == 'X') || // glX*
                (n[0] == 'w' && n[1] == 'g' && n[2] == 'l' && n[3] >= 'A' && n[3] <= 'Z') || // wgl[A-Z]*
                (n[0] == 'C' && n[1] == 'G' && n[2] == 'L')) { // CGL*
                api = trace::API_GL;
            } else if (n[0] == 'e' && n[1] == 'g' && n[2] == 'l' && n[3] >= 'A' && n[3] <= 'Z') { // egl[A-Z]*
                api = trace::API_EGL;
            } else if ((n[0] == 'D' && n[1] == 'i' && n[2] == 'r' && n[3] == 'e' && n[4] == 'c' && n[5] == 't') || // Direct*
                       (n[0] == 'C' && n[1] == 'r' && n[2] == 'e' && n[3] == 'a' && n[4] == 't' && n[5] == 'e')) { // Create*
                api = trace::API_DX;
            } else if (n[0] == 'D' && n[1] == '3' && n[2] == 'D' && n[3] == '1' && (n[4] == '0' || n[4] == '1')) { // D3D1{0,1}*
                api = trace::API_DXGI;
            } else {
                /* TODO */
            }
        }

        /**
         * Note down the signature of special functions for future reference.
         *
         * NOTE: If the number of comparisons increases we should move this to a
         * separate function and use bisection.
         */
        if (sig->num_args == 0 &&
            strcmp(sig->name, "glGetError") == 0) {
            glGetErrorSig = sig;
        }

    } else if (file->currentOffset() < sig->fileOffset) {
        /* skip over the signature */
        skip_string(); /* name */
        unsigned num_args = read_uint();
        for (unsigned i = 0; i < num_args; ++i) {
             skip_string(); /*arg_name*/
        }
    }

    assert(sig);
    return sig;
}


StructSig *SimpleParser::parse_struct_sig() {
    size_t id = read_uint();

    StructSigState *sig = lookup(structs, id);

    if (!sig) {
        /* parse the signature */
        sig = new StructSigState;
        sig->id = id;
        sig->name = read_string();
        sig->num_members = read_uint();
        const char **member_names = new const char *[sig->num_members];
        for (unsigned i = 0; i < sig->num_members; ++i) {
            member_names[i] = read_string();
        }
        sig->member_names = member_names;
        sig->fileOffset = file->currentOffset();
        structs[id] = sig;
    } else if (file->currentOffset() < sig->fileOffset) {
        /* skip over the signature */
        skip_string(); /* name */
        unsigned num_members = read_uint();
        for (unsigned i = 0; i < num_members; ++i) {
            skip_string(); /* member_name */
        }
    }

    assert(sig);
    return sig;
}


/*
 * Old enum signatures would cover a single name/value only:
 *
 *   enum_sig = id name value
 *            | id
 */
EnumSig *SimpleParser::parse_old_enum_sig() {
    size_t id = read_uint();

    EnumSigState *sig = lookup(enums, id);

    if (!sig) {
        /* parse the signature */
        sig = new EnumSigState;
        sig->id = id;
        sig->num_values = 1;
        EnumValue *values = new EnumValue[sig->num_values];
        values->name = read_string();
        values->value = read_sint();
        sig->values = values;
        sig->fileOffset = file->currentOffset();
        enums[id] = sig;
    } else if (file->currentOffset() < sig->fileOffset) {
        /* skip over the signature */
        skip_string(); /*name*/
        scan_value();
    }

    assert(sig);
    return sig;
}


EnumSig *SimpleParser::parse_enum_sig() {
    size_t id = read_uint();

    EnumSigState *sig = lookup(enums, id);

    if (!sig) {
        /* parse the signature */
        sig = new EnumSigState;
        sig->id = id;
        sig->num_values = read_uint();
        EnumValue *values = new EnumValue[sig->num_values];
        for (EnumValue *it = values; it != values + sig->num_values; ++it) {
            it->name = read_string();
            it->value = read_sint();
        }
        sig->values = values;
        sig->fileOffset = file->currentOffset();
        enums[id] = sig;
    } else if (file->currentOffset() < sig->fileOffset) {
        /* skip over the signature */
        int num_values = read_uint();
        for (int i = 0; i < num_values; ++i) {
            skip_string(); /*name */
            skip_sint(); /* value */
        }
    }

    assert(sig);
    return sig;
}


BitmaskSig *SimpleParser::parse_bitmask_sig() {
    size_t id = read_uint();

    BitmaskSigState *sig = lookup(bitmasks, id);

    if (!sig) {
        /* parse the signature */
        sig = new BitmaskSigState;
        sig->id = id;
        sig->num_flags = read_uint();
        BitmaskFlag *flags = new BitmaskFlag[sig->num_flags];
        for (BitmaskFlag *it = flags; it != flags + sig->num_flags; ++it) {
            it->name = read_string();
            it->value = read_uint();
            if (it->value == 0 && it != flags) {
                std::cerr << "warning: bitmask " << it->name << " is zero but is not first flag\n";
            }
        }
        sig->flags = flags;
        sig->fileOffset = file->currentOffset();
        bitmasks[id] = sig;
    } else if (file->currentOffset() < sig->fileOffset) {
        /* skip over the signature */
        int num_flags = read_uint();
        for (int i = 0; i < num_flags; ++i) {
            skip_string(); /*name */
            skip_uint(); /* value */
        }
    }

    assert(sig);
    return sig;
}


void SimpleParser::parse_enter(Mode mode) {
    unsigned thread_id;

    if (version >= 4) {
        thread_id = read_uint();
    } else {
        thread_id = 0;
    }

    FunctionSigFlags *sig = parse_function_sig();

    Call *call = new Call(sig, sig->flags, thread_id);

    call->no = next_call_no++;

    if (!parse_call_details(call, mode)) {
        call->flags |= CALL_FLAG_INCOMPLETE;
    }

    handleEnter(call);
}


// Signature of the calls passed to handleLeave()
static const FunctionSig leaveSig = {0, NULL, 0, NULL};


void SimpleParser::parse_leave(Mode mode) {
    unsigned call_no = read_uint();

    Call *call = new Call(&leaveSig, 0, 0);

    call->no = call_no;

    if (!parse_call_details(call, mode)) {
        call->flags |= CALL_FLAG_INCOMPLETE;
    }

    handleLeave(call);
}


bool SimpleParser::parse_call_details(Call *call, Mode mode) {
    do {
        int c = read_byte();
        switch (c) {
        case trace::CALL_END:
            if (TRACE_VERBOSE) {
                std::cerr << "\tCALL_END\n";
            }
            return true;
        case trace::CALL_ARG:
            if (TRACE_VERBOSE) {
                std::cerr << "\tCALL_ARG\n";
            }
            parse_arg(call, mode);
            break;
        case trace::CALL_RET:
            if (TRACE_VERBOSE) {
                std::cerr << "\tCALL_RET\n";
            }
            call->ret = parse_value(mode);
            break;
        case trace::CALL_BACKTRACE:
            if (TRACE_VERBOSE) {
                std::cerr << "\tCALL_BACKTRACE\n";
            }
            parse_call_backtrace(call, mode);
            break;
        case trace::CALL_FLAGS:
            if (TRACE_VERBOSE) {
                std::cerr << "\tCALL_FLAGS\n";
            }
            {
                unsigned flags = read_uint();
                if (flags & FLAG_FAKE) {
                    call->flags |= CALL_FLAG_FAKE;
                }
            }
            break;
        default:
            std::cerr << "error: ("<<call->name()<< ") unknown call detail "
                      << c << "\n";
            exit(1);
        case -1:
            return false;
        }
    } while(true);
}

bool SimpleParser::parse_call_backtrace(Call *call, Mode mode) {
    unsigned num_frames = read_uint();
    Backtrace* backtrace = new Backtrace(num_frames);
    for (unsigned i = 0; i < num_frames; ++i) {
        (*backtrace)[i] = parse_backtrace_frame(mode);
    }
    call->backtrace = backtrace;
    return true;
}

StackFrame * SimpleParser::parse_backtrace_frame(Mode mode) {
    size_t id = read_uint();

    StackFrameState *frame = lookup(frames, id);

    if (!frame) {
        frame = new StackFrameState;
        int c = read_byte();
        while (c != trace::BACKTRACE_END &&
               c != -1) {
            switch (c) {
            case trace::BACKTRACE_MODULE:
                frame->module = read_string();
                break;
            case trace::BACKTRACE_FUNCTION:
                frame->function = read_string();
                break;
            case trace::BACKTRACE_FILENAME:
                frame->filename = read_string();
                break;
            case trace::BACKTRACE_LINENUMBER:
                frame->linenumber = read_uint();
                break;
            case trace::BACKTRACE_OFFSET:
                frame->offset = read_uint();
                break;
            default:
                std::cerr << "error: unknown backtrace detail "
                          << c << "\n";
                exit(1);
            }
            c = read_byte();
        }

        frame->fileOffset = file->currentOffset();
        frames[id] = frame;
    } else if (file->currentOffset() < frame->fileOffset) {
        int c = read_byte();
        while (c != trace::BACKTRACE_END &&
               c != -1) {
            switch (c) {
            case trace::BACKTRACE_MODULE:
                scan_string();
                break;
            case trace::BACKTRACE_FUNCTION:
                scan_string();
                break;
            case trace::BACKTRACE_FILENAME:
                scan_string();
                break;
            case trace::BACKTRACE_LINENUMBER:
                scan_uint();
                break;
            case trace::BACKTRACE_OFFSET:
                scan_uint();
                break;
            default:
                std::cerr << "error: unknown backtrace detail "
                          << c << "\n";
                exit(1);
            }
            c = read_byte();
        }
    }

    return frame;
}

void SimpleParser::parse_arg(Call *call, Mode mode) {
    size_t index = (size_t)read_uint();
    Value *value = parse_value(mode);
    if (value) {
        if (index >= call->args.size()) {
            call->args.resize(index + 1);
        }
        call->args[index].value = value;
    }
}


Value *SimpleParser::parse_value(void) {
    int c;
    Value *value;
    c = read_byte();
    switch (c) {
    case trace::TYPE_NULL:
        value = new Null;
        break;
    case trace::TYPE_FALSE:
        value = new Bool(false);
        break;
    case trace::TYPE_TRUE:
        value = new Bool(true);
        break;
    case trace::TYPE_SINT:
        value = parse_sint();
        break;
    case trace::TYPE_UINT:
        value = parse_uint();
        break;
    case trace::TYPE_FLOAT:
        value = parse_float();
        break;
    case trace::TYPE_DOUBLE:
        value = parse_double();
        break;
    case trace::TYPE_STRING:
        value = parse_string();
        break;
    case trace::TYPE_ENUM:
        value = parse_enum();
        break;
    case trace::TYPE_BITMASK:
        value = parse_bitmask();
        break;
    case trace::TYPE_ARRAY:
        value = parse_array();
        break;
    case trace::TYPE_STRUCT:
        value = parse_struct();
        break;
    case trace::TYPE_BLOB:
        value = parse_blob();
        break;
    case trace::TYPE_OPAQUE:
        value = parse_opaque();
        break;
    case trace::TYPE_REPR:
        value = parse_repr();
        break;
    case trace::TYPE_WSTRING:
        value = parse_wstring();
        break;
    default:
        std::cerr << "error: unknown type " << c << "\n";
        exit(1);
    case -1:
        value = NULL;
        break;
    }
    if (TRACE_VERBOSE) {
        if (value) {
            std::cerr << "\tVALUE ";
            trace::dump(value, std::cerr);
            std::cerr << "\n";
        }
    }
    return value;
}


void SimpleParser::scan_value(void) {
    int c = read_byte();
    switch (c) {
    case trace::TYPE_NULL:
    case trace::TYPE_FALSE:
    case trace::TYPE_TRUE:
        break;
    case trace::TYPE_SINT:
        scan_sint();
        break;
    case trace::TYPE_UINT:
        scan_uint();
        break;
    case trace::TYPE_FLOAT:
        scan_float();
        break;
    case trace::TYPE_DOUBLE:
        scan_double();
        break;
    case trace::TYPE_STRING:
        scan_string();
        break;
    case trace::TYPE_ENUM:
        scan_enum();
        break;
    case trace::TYPE_BITMASK:
        scan_bitmask();
        break;
    case trace::TYPE_ARRAY:
        scan_array();
        break;
    case trace::TYPE_STRUCT:
        scan_struct();
        break;
    case trace::TYPE_BLOB:
        scan_blob();
        break;
    case trace::TYPE_OPAQUE:
        scan_opaque();
        break;
    case trace::TYPE_REPR:
        scan_repr();
        break;
    case trace::TYPE_WSTRING:
        scan_wstring();
        break;
    default:
        std::cerr << "error: unknown type " << c << "\n";
        exit(1);
    case -1:
        break;
    }
}


// Negates without overflowing, as the magnitude of LLONG_MIN isn't representable
static inline signed long long
negate(unsigned long long magnitude) {
    return static_cast<signed long long>(0 - magnitude);
}


Value *SimpleParser::parse_sint() {
    return new SInt(negate(read_uint()));
}


void SimpleParser::scan_sint() {
    skip_uint();
}


Value *SimpleParser::parse_uint() {
    return new UInt(read_uint());
}


void SimpleParser::scan_uint() {
    skip_uint();
}


Value *SimpleParser::parse_float() {
    float value = 0;
    file->read(&value, sizeof value);
    return new Float(value);
}


void SimpleParser::scan_float() {
    file->skip(sizeof(float));
}


Value *SimpleParser::parse_double() {
    double value = 0;
    file->read(&value, sizeof value);
    return new Double(value);
}


void SimpleParser::scan_double() {
    file->skip(sizeof(double));
}


Value *SimpleParser::parse_string() {
    return new String(read_string());
}


void SimpleParser::scan_string() {
    skip_string();
}


Value *SimpleParser::parse_enum() {
    EnumSig *sig;
    signed long long value;
    if (version >= 3) {
        sig = parse_enum_sig();
        value = read_sint();
    } else {
        sig = parse_old_enum_sig();
        assert(sig->num_values == 1);
        value = sig->values->value;
    }
    return new Enum(sig, value);
}


void SimpleParser::scan_enum() {
    if (version >= 3) {
        parse_enum_sig();
        skip_sint();
    } else {
        parse_old_enum_sig();
    }
}


Value *SimpleParser::parse_bitmask() {
    BitmaskSig *sig = parse_bitmask_sig();

    unsigned long long value = read_uint();

    return new Bitmask(sig, value);
}


void SimpleParser::scan_bitmask() {
    parse_bitmask_sig();
    skip_uint(); /* value */
}


Value *SimpleParser::parse_array(void) {
    size_t len = read_uint();
    Array *array = new Array(len);
    for (size_t i = 0; i < len; ++i) {
        array->values[i] = parse_value();
    }
    return array;
}


void SimpleParser::scan_array(void) {
    size_t len = read_uint();
    for (size_t i = 0; i < len; ++i) {
        scan_value();
    }
}


Value *SimpleParser::parse_blob(void) {
    size_t size = read_uint();
    Blob *blob = new Blob(size);
    if (size) {
        file->read(blob->buf, size);
    }
    return blob;
}


void SimpleParser::scan_blob(void) {
    size_t size = read_uint();
    if (size) {
        file->skip(size);
    }
}


Value *SimpleParser::parse_struct() {
    StructSig *sig = parse_struct_sig();
    Struct *value = new Struct(sig);

    for (size_t i = 0; i < sig->num_members; ++i) {
        value->members[i] = parse_value();
    }

    return value;
}


void SimpleParser::scan_struct() {
    StructSig *sig = parse_struct_sig();
    for (size_t i = 0; i < sig->num_members; ++i) {
        scan_value();
    }
}


Value *SimpleParser::parse_opaque() {
    unsigned long long addr;
    addr = read_uint();
    return new Pointer(addr);
}


void SimpleParser::scan_opaque() {
    skip_uint();
}


Value *SimpleParser::parse_repr() {
    Value *humanValue = parse_value();
    Value *machineValue = parse_value();
    return new Repr(humanValue, machineValue);
}


void SimpleParser::scan_repr() {
    scan_value();
    scan_value();
}


Value *SimpleParser::parse_wstring() {
    size_t len = std::min(read_uint(), (long long unsigned int)PTRDIFF_MAX);
    wchar_t * value = new wchar_t[len + 1];
    for (size_t i = 0; i < len; ++i) {
        value[i] = read_uint();
    }
    value[len] = 0;
    if (TRACE_VERBOSE) {
        std::cerr << "\tWSTRING \"" << value << "\"\n";
    }
    return new WString(value);
}


void SimpleParser::scan_wstring() {
    size_t len = read_uint();
    for (size_t i = 0; i < len; ++i) {
        skip_uint();
    }
}


char * SimpleParser::read_string(void) {
    size_t len = read_uint();
    char * value = new char[len + 1];
    if (len) {
        len = file->read(value, len);
    }
    value[len] = 0;
    if (TRACE_VERBOSE) {
        std::cerr << "\tSTRING \"" << value << "\"\n";
    }
    return value;
}


void SimpleParser::skip_string(void) {
    size_t len = read_uint();
    file->skip(len);
}


/*
 * For the time being, a signed int is encoded as any other value, but we here parse
 * it without the extra baggage of the Value class.
 */
signed long long
SimpleParser::read_sint(void) {
    int c;
    c = read_byte();
    switch (c) {
    case trace::TYPE_SINT:
        return negate(read_uint());
    case trace::TYPE_UINT:
        return read_uint();
    default:
        std::cerr << "error: unexpected type " << c << "\n";
        exit(1);
    case -1:
        return 0;
    }
}

void
SimpleParser::skip_sint(void) {
    skip_byte();
    skip_uint();
}

unsigned long long SimpleParser::read_uint(void) {
    unsigned long long value = 0;
    int c;
    unsigned shift = 0;
    do {
        c = file->getc();
        if (c == -1) {
            break;
        }
        value |= (unsigned long long)(c & 0x7f) << shift;
        shift += 7;
    } while(c & 0x80);
    if (TRACE_VERBOSE) {
        std::cerr << "\tUINT " << value << "\n";
    }
    return value;
}


void SimpleParser::skip_uint(void) {
    int c;
    do {
        c = file->getc();
        if (c == -1) {
            break;
        }
    } while(c & 0x80);
}


inline int SimpleParser::read_byte(void) {
    int c = file->getc();
    if (TRACE_VERBOSE) {
        if (c < 0)
            std::cerr << "\tEOF" << "\n";
        else
            std::cerr << "\tBYTE 0x" << std::hex << c << std::dec << "\n";
    }
    return c;
}


inline void SimpleParser::skip_byte(void) {
    file->skip(1);
}


Parser::Parser() {
}


Parser::~Parser() {
    close();
}


void Parser::close(void) {
    deleteAll(calls);

    delete completed;
    completed = nullptr;

    SimpleParser::close();
}


void Parser::setBookmark(const ParseBookmark &bookmark) {
    SimpleParser::setBookmark(bookmark);

    // Simply ignore all pending calls
    deleteAll(calls);
}


Call *Parser::parse_call(Mode mode) {
    while (parse_event(mode)) {
        if (completed) {
            Call *call = completed;
            completed = nullptr;
            return call;
        }
    }

    if (!calls.empty()) {
        Call *call = calls.front();
        call->flags |= CALL_FLAG_INCOMPLETE;
        calls.pop_front();
        adjust_call_flags(call);
        return call;
    }

    return NULL;
}


void Parser::handleEnter(Call *call) {
    if (call->flags & CALL_FLAG_INCOMPLETE) {
        delete call;
        return;
    }

    calls.push_back(call);
}


void Parser::handleLeave(Call *leave) {
    Call *call = NULL;
    for (CallList::iterator it = calls.begin(); it != calls.end(); ++it) {
        if ((*it)->no == leave->no) {
            call = *it;
            calls.erase(it);
            break;
        }
    }

    if (!call) {
        /* This might happen on random access, when an asynchronous call is stranded
         * between two frames.  We won't return this call.
         */
        delete leave;
        return;
    }

    if (leave->flags & CALL_FLAG_INCOMPLETE) {
        delete leave;
        delete call;
        return;
    }

    // Move the details of the leave event into the call
    for (size_t index = 0; index < leave->args.size(); ++index) {
        Value *value = leave->args[index].value;
        if (value) {
            if (index >= call->args.size()) {
                call->args.resize(index + 1);
            }
            delete call->args[index].value;
            call->args[index].value = value;
            leave->args[index].value = nullptr;
        }
    }
    if (leave->ret) {
        delete call->ret;
        call->ret = leave->ret;
        leave->ret = nullptr;
    }
    if (leave->backtrace) {
        delete call->backtrace;
        call->backtrace = leave->backtrace;
        leave->backtrace = nullptr;
    }
    call->flags |= leave->flags;

    delete leave;

    adjust_call_flags(call);

    assert(!completed);
    completed = call;
}


/**
 * Make adjustments to this particular call flags.
 *
 * NOTE: This is called per-call so no string comparisons should be done here.
 * All name comparisons should be done when the signature is parsed instead.
 */
void Parser::adjust_call_flags(Call *call) {
    // Mark glGetError() = GL_NO_ERROR as verbose
    if (call->sig == glGetErrorSig &&
        call->ret &&
        call->ret->toSInt() == 0) {
        call->flags |= CALL_FLAG_VERBOSE;
    }
}


} /* namespace trace */
