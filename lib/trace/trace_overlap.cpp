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


#include <string.h>

#include <iostream>
#include <string>

#include "trace_overlap.hpp"


namespace trace {


namespace {


bool
endsWith(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}


// Collects the values of all pointers inside a value.
class PointerCollector : public Visitor {
public:
    std::vector<uint64_t> pointers;

    void collect(Value *value) {
        _visit(value);
    }

    void visit(Null *) override {}
    void visit(Bool *) override {}
    void visit(SInt *) override {}
    void visit(UInt *) override {}
    void visit(Float *) override {}
    void visit(Double *) override {}
    void visit(String *) override {}
    void visit(WString *) override {}
    void visit(Enum *) override {}
    void visit(Bitmask *) override {}
    void visit(Blob *) override {}

    void visit(Struct *node) override {
        for (Value *member : node->members) {
            _visit(member);
        }
    }

    void visit(Array *node) override {
        for (Value *value : node->values) {
            _visit(value);
        }
    }

    void visit(Pointer *node) override {
        uint64_t p = node->toUIntPtr();
        if (p) {
            pointers.push_back(p);
        }
    }

    void visit(Repr *node) override {
        _visit(node->machineValue);
    }
};


// GL functions that create or delete names, as classified from their names.
struct GlName {
    enum Shape {
        // Names in an array argument
        SHAPE_ARRAY,
        // Name in the first argument
        SHAPE_ARG,
        // Name in the return value
        SHAPE_RETURN,
        // First name of a range in the first argument, and its length in the
        // second (glDeleteLists)
        SHAPE_ARG_RANGE,
    };

    bool isDelete;
    OverlapDetector::NameSpace space;
    Shape shape;
};


// Names of the namespaces shared between contexts, from the plural form
// used by glGen*s, glCreate*s, and glDelete*s.
const struct {
    const char *stem;
    OverlapDetector::NameSpace space;
} nameStems[] = {
    {"Textures", OverlapDetector::NAMESPACE_TEXTURE},
    {"Buffers", OverlapDetector::NAMESPACE_BUFFER},
    {"Renderbuffers", OverlapDetector::NAMESPACE_RENDERBUFFER},
    {"Samplers", OverlapDetector::NAMESPACE_SAMPLER},
    {"Programs", OverlapDetector::NAMESPACE_PROGRAM_ARB},
};


// Returns false for functions that don't create or delete names in a
// namespace shared between contexts.
bool
parseGlName(const char *name, GlName &out)
{
    if (strncmp(name, "gl", 2) != 0) {
        return false;
    }
    name += 2;

    bool isDelete;
    if (strncmp(name, "Delete", 6) == 0) {
        isDelete = true;
        name += 6;
    } else if (strncmp(name, "Gen", 3) == 0) {
        isDelete = false;
        name += 3;
    } else if (strncmp(name, "Create", 6) == 0) {
        isDelete = false;
        name += 6;
    } else {
        return false;
    }

    // Drop the extension suffix
    std::string stem(name);
    static const char *const suffixes[] = {"ARB", "EXT", "OES", "ANGLE", "APPLE", "NV"};
    for (const char *suffix : suffixes) {
        if (endsWith(stem.c_str(), suffix) && stem.size() > strlen(suffix)) {
            stem.resize(stem.size() - strlen(suffix));
            break;
        }
    }

    out.isDelete = isDelete;

    if (stem == "Lists") {
        // glGenLists(range) and glDeleteLists(list, range)
        out.space = OverlapDetector::NAMESPACE_LIST;
        out.shape = isDelete ? GlName::SHAPE_ARG_RANGE : GlName::SHAPE_RETURN;
        return true;
    }

    if (stem == "Shader" || stem == "Program") {
        out.space = OverlapDetector::NAMESPACE_SHADER_PROGRAM;
        out.shape = isDelete ? GlName::SHAPE_ARG : GlName::SHAPE_RETURN;
        return true;
    }
    if (!isDelete && (stem == "ShaderProgramv" || stem == "ShaderProgram")) {
        out.space = OverlapDetector::NAMESPACE_SHADER_PROGRAM;
        out.shape = GlName::SHAPE_RETURN;
        return true;
    }

    for (const auto &ns : nameStems) {
        if (stem == ns.stem) {
            out.space = ns.space;
            out.shape = GlName::SHAPE_ARRAY;
            return true;
        }
    }

    return false;
}


// Collects the unsigned values in the arrays of a call.
void
collectArrayNames(const Call *call, std::vector<uint64_t> &names)
{
    for (const Arg &arg : call->args) {
        if (!arg.value) {
            continue;
        }
        const Array *array = arg.value->toArray();
        if (!array) {
            continue;
        }
        for (const Value *v : array->values) {
            if (v) {
                names.push_back(v->toUInt());
            }
        }
    }
}


} // anonymous namespace


OverlapDetector::Kind
OverlapDetector::kind(const FunctionSig *sig)
{
    if (sig->id >= kinds.size()) {
        kinds.resize(sig->id + 1, KIND_UNKNOWN);
    }

    unsigned char &k = kinds[sig->id];
    if (k == KIND_UNKNOWN) {
        const char *name = sig->name;
        if (endsWith(name, "::Release") && sig->num_args == 1 &&
            strcmp(sig->arg_names[0], "this") == 0) {
            k = KIND_RELEASE;
        } else if (strcmp(name, "glDeleteSync") == 0 && sig->num_args == 1) {
            k = KIND_DELETE_SYNC;
        } else if (endsWith(name, "::AddRef")) {
            k = KIND_ADDREF;
        } else {
            k = KIND_OTHER;
        }
    }

    return static_cast<Kind>(k);
}


const char *
OverlapDetector::nameSpaceName(NameSpace space)
{
    switch (space) {
    case NAMESPACE_TEXTURE: return "texture";
    case NAMESPACE_BUFFER: return "buffer";
    case NAMESPACE_RENDERBUFFER: return "renderbuffer";
    case NAMESPACE_SAMPLER: return "sampler";
    case NAMESPACE_SHADER_PROGRAM: return "shader/program";
    case NAMESPACE_PROGRAM_ARB: return "program-arb";
    case NAMESPACE_LIST: return "list";
    default: return "unknown";
    }
}


void
OverlapDetector::enterName(const Call *call)
{
    if (call->sig->id >= nameKinds.size()) {
        nameKinds.resize(call->sig->id + 1, 0);
    }
    unsigned char &k = nameKinds[call->sig->id];
    GlName info;
    if (k == 0) {
        k = parseGlName(call->sig->name, info) && info.isDelete ? 2 : 1;
    }
    if (k != 2 || !parseGlName(call->sig->name, info)) {
        return;
    }

    NameDestroy d;
    d.no = call->no;
    d.thread = call->thread_id;
    d.name = call->sig->name;
    d.space = info.space;

    switch (info.shape) {
    case GlName::SHAPE_ARRAY: {
        std::vector<uint64_t> names;
        collectArrayNames(call, names);
        for (uint64_t n : names) {
            if (n) {
                d.ranges.push_back({n, 1});
            }
        }
        break;
    }
    case GlName::SHAPE_ARG:
        if (!call->args.empty() && call->args[0].value && call->args[0].value->toUInt()) {
            d.ranges.push_back({call->args[0].value->toUInt(), 1});
        }
        break;
    case GlName::SHAPE_ARG_RANGE:
        if (call->args.size() >= 2 && call->args[0].value && call->args[1].value) {
            uint64_t first = call->args[0].value->toUInt();
            uint64_t count = call->args[1].value->toUInt();
            if (first && count) {
                d.ranges.push_back({first, count});
            }
        }
        break;
    default:
        break;
    }

    if (!d.ranges.empty()) {
        nameDestroys[call->no] = d;
    }
}


bool
OverlapDetector::leaveName(const Call *call, unsigned thread, const char *name,
                           NameDestroy &finished)
{
    if (nameDestroys.empty()) {
        return false;
    }

    auto dit = nameDestroys.find(call->no);
    if (dit != nameDestroys.end()) {
        finished = dit->second;
        nameDestroys.erase(dit);
        return true;
    }

    GlName info;
    if (strncmp(name, "glGen", 5) != 0 && strncmp(name, "glCreate", 8) != 0) {
        return false;
    }
    if (!parseGlName(name, info) || info.isDelete) {
        return false;
    }

    std::vector<uint64_t> names;
    if (info.shape == GlName::SHAPE_ARRAY) {
        collectArrayNames(call, names);
    } else if (call->ret) {
        names.push_back(call->ret->toUInt());
    }

    for (auto &it : nameDestroys) {
        NameDestroy &d = it.second;
        if (d.thread == thread || d.space != info.space) {
            continue;
        }
        for (uint64_t n : names) {
            bool found = false;
            for (const NameRange &r : d.ranges) {
                if (n >= r.first && n - r.first < r.count) {
                    found = true;
                    break;
                }
            }
            if (found) {
                d.conflicts.push_back({call->no, thread, name, n});
                break;
            }
        }
    }

    return false;
}


bool
OverlapDetector::enter(const Call *call)
{
    Kind k = kind(call->sig);

    if (k == KIND_OTHER) {
        enterName(call);
    }

    if (k == KIND_RELEASE || k == KIND_DELETE_SYNC) {
        const Value *value = call->args[0].value;
        uint64_t pointer = value ? value->toUIntPtr() : 0;
        if (pointer) {
            Destroy d;
            d.no = call->no;
            d.thread = call->thread_id;
            d.name = call->sig->name;
            d.pointer = pointer;
            d.isRelease = k == KIND_RELEASE;
            d.overlapLeaves = 0;
            destroys[call->no] = d;
            return true;
        }
        return false;
    }

    // Passing the pointer of an object being destroyed on another thread.
    // Reference counting calls are fine, as the object is only freed when the
    // Release call returns zero.
    if (!destroys.empty() && k != KIND_ADDREF) {
        PointerCollector collector;
        for (const Arg &arg : call->args) {
            collector.collect(arg.value);
        }
        for (auto &it : destroys) {
            Destroy &d = it.second;
            if (d.thread == call->thread_id) {
                continue;
            }
            // If another call already returned the pointer, this call can
            // only be using that new object, not the one being destroyed.
            // Repairing the creation takes care of it.
            bool recreated = false;
            for (const Conflict &c : d.conflicts) {
                if (c.kind == CONFLICT_RETURN) {
                    recreated = true;
                    break;
                }
            }
            if (recreated) {
                continue;
            }
            for (uint64_t p : collector.pointers) {
                if (p == d.pointer) {
                    d.conflicts.push_back({call->no, call->thread_id, call->sig->name,
                                           CONFLICT_USE, nullptr});
                    break;
                }
            }
        }
    }

    return false;
}


bool
OverlapDetector::leave(const Call *call, unsigned thread, const char *name,
                       Destroy &finished, bool &destroyed)
{
    if (destroys.empty()) {
        return false;
    }

    // Every call leaving while a destroy is in flight on another thread would
    // be replayed after it, even though it overlapped it.
    for (auto &it : destroys) {
        Destroy &d = it.second;
        if (d.thread != thread && d.no != call->no) {
            ++d.overlapLeaves;
        }
    }

    auto dit = destroys.find(call->no);
    if (dit != destroys.end()) {
        destroyed = true;
        if (dit->second.isRelease) {
            // The Release returns the remaining reference count
            destroyed = call->ret && call->ret->toUInt() == 0;
        }
        finished = dit->second;
        destroys.erase(dit);
        return true;
    }

    PointerCollector collector;
    collector.collect(call->ret);
    for (const Arg &arg : call->args) {
        collector.collect(arg.value);
    }
    for (auto &it : destroys) {
        Destroy &d = it.second;
        if (d.thread == thread) {
            continue;
        }
        for (uint64_t p : collector.pointers) {
            if (p == d.pointer) {
                d.conflicts.push_back({call->no, thread, name, CONFLICT_RETURN, call});
                break;
            }
        }
    }

    return false;
}


void
OverlapCheckingParser::close(void)
{
    detector.clear();
    Parser::close();
}


void
OverlapCheckingParser::setBookmark(const ParseBookmark &bookmark)
{
    // Calls in flight are ignored when seeking
    detector.clear();
    Parser::setBookmark(bookmark);
}


void
OverlapCheckingParser::handleEnter(Call *call)
{
    if (!(call->flags & CALL_FLAG_INCOMPLETE)) {
        detector.enter(call);
    }

    Parser::handleEnter(call);
}


bool
OverlapCheckingParser::mayWarn(void)
{
    static const unsigned maxWarnings = 5;

    if (warnings++ < maxWarnings) {
        return true;
    }
    if (warnings == maxWarnings + 1) {
        std::cerr << "warning: further overlapping calls not reported\n";
    }
    return false;
}


void
OverlapCheckingParser::handleLeave(Call *leave)
{
    // Parser::handleLeave() pairs the leave with the enter, which has the
    // thread, name, and all arguments.
    Parser::handleLeave(leave);

    if (!completed || (!detector.active() && !detector.nameActive())) {
        return;
    }

    OverlapDetector::NameDestroy finishedName;
    if (detector.leaveName(completed, completed->thread_id, completed->sig->name, finishedName) &&
        !finishedName.conflicts.empty() && mayWarn()) {
        const OverlapDetector::NameConflict &c = finishedName.conflicts[0];
        std::cerr << "warning: call " << finishedName.no << " " << finishedName.name
                  << " on thread " << finishedName.thread
                  << " overlaps call " << c.no << " " << c.name
                  << " on thread " << c.thread
                  << ", which returned the same " << OverlapDetector::nameSpaceName(finishedName.space)
                  << " name " << c.value
                  << ", so they are replayed in the wrong order;"
                     " replaying may fail (`apitrace fixup` can't repair GL names yet)\n";
    }

    OverlapDetector::Destroy finished;
    bool destroyed;
    if (!detector.leave(completed, completed->thread_id, completed->sig->name, finished, destroyed) ||
        !destroyed) {
        return;
    }

    for (const OverlapDetector::Conflict &c : finished.conflicts) {
        if (c.kind != OverlapDetector::CONFLICT_RETURN) {
            continue;
        }
        if (mayWarn()) {
            std::cerr << "warning: call " << finished.no << " " << finished.name
                      << "(0x" << std::hex << finished.pointer << std::dec
                      << ") on thread " << finished.thread
                      << " overlaps call " << c.no << " " << c.name
                      << " on thread " << c.thread
                      << ", which returned the same pointer, so they are replayed in the wrong order;"
                         " replaying may crash.  Repair the trace with `apitrace fixup -o`\n";
        }
        return;
    }
}


} /* namespace trace */
