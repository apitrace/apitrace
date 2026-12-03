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


bool
OverlapDetector::enter(const Call *call)
{
    Kind k = kind(call->sig);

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


void
OverlapCheckingParser::handleLeave(Call *leave)
{
    // Parser::handleLeave() pairs the leave with the enter, which has the
    // thread, name, and all arguments.
    Parser::handleLeave(leave);

    if (!completed || !detector.active()) {
        return;
    }

    OverlapDetector::Destroy finished;
    bool destroyed;
    if (!detector.leave(completed, completed->thread_id, completed->sig->name, finished, destroyed) ||
        !destroyed) {
        return;
    }

    static const unsigned maxWarnings = 5;

    for (const OverlapDetector::Conflict &c : finished.conflicts) {
        if (c.kind != OverlapDetector::CONFLICT_RETURN) {
            continue;
        }
        if (warnings++ >= maxWarnings) {
            if (warnings == maxWarnings + 1) {
                std::cerr << "warning: further overlapping calls not reported\n";
            }
            return;
        }
        std::cerr << "warning: call " << finished.no << " " << finished.name
                  << "(0x" << std::hex << finished.pointer << std::dec
                  << ") on thread " << finished.thread
                  << " overlaps call " << c.no << " " << c.name
                  << " on thread " << c.thread
                  << ", which returned the same pointer, so they are replayed in the wrong order;"
                     " replaying may crash.  Repair the trace with `apitrace fixup -o`\n";
        return;
    }
}


} /* namespace trace */
