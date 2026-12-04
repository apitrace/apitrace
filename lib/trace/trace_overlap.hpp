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
 * Detection of calls that destroy an object (IUnknown::Release, glDeleteSync)
 * on one thread while another thread creates an object that reuses its
 * address.
 *
 * Calls are numbered in enter order, but parsers return them in leave order.
 * So if a destroy call is entered, and before it leaves another thread's call
 * returns the same pointer, the creation is replayed first, and then the new
 * object is destroyed.  `apitrace fixup` repairs such traces.
 *
 * GL named objects (glGenTextures against glDeleteTextures, etc) have the same
 * problem, as the driver can reuse a name that another thread is deleting.
 * These are only detected so far, and kept apart from the pointers: see
 * nameDestroys.
 */

#pragma once


#include <stdint.h>

#include <map>
#include <vector>

#include "trace_model.hpp"
#include "trace_parser.hpp"


namespace trace {


class OverlapDetector
{
public:
    enum ConflictKind {
        // A call returned the pointer of the object being destroyed
        CONFLICT_RETURN,
        // A call was given the pointer of the object being destroyed
        CONFLICT_USE,
    };

    struct Conflict {
        unsigned no;
        unsigned thread;
        const char *name;
        ConflictKind kind;
        // The call (as passed to leave()) that returned the pointer; only
        // useful by the caller while it's alive.
        const Call *leaveCall;
    };

    struct Destroy {
        unsigned no;
        unsigned thread;
        const char *name;
        uint64_t pointer;
        bool isRelease;
        // Calls from other threads that left while this was in flight
        unsigned overlapLeaves;
        // In the order of the leave events
        std::vector<Conflict> conflicts;
    };

    // Destroy calls entered but not left yet, by call number
    std::map<unsigned, Destroy> destroys;

    // GL object namespaces whose names are shared between contexts.  Names
    // of the other namespaces (framebuffers, vertex arrays, queries, ...)
    // are per context, and a thread uses one context at a time, so they
    // can't overlap between threads and are ignored.  Contexts are not
    // tracked, so any two threads are assumed to share their contexts: this
    // can only over-report.
    enum NameSpace {
        NAMESPACE_NONE = 0,
        NAMESPACE_TEXTURE,
        NAMESPACE_BUFFER,
        NAMESPACE_RENDERBUFFER,
        NAMESPACE_SAMPLER,
        NAMESPACE_SHADER_PROGRAM,
        NAMESPACE_PROGRAM_ARB,
        NAMESPACE_LIST,
        NAMESPACE_COUNT
    };

    static const char *nameSpaceName(NameSpace space);

    struct NameRange {
        uint64_t first;
        uint64_t count;
    };

    struct NameConflict {
        unsigned no;
        unsigned thread;
        const char *name;
        // The name returned by the call that is also being deleted
        uint64_t value;
    };

    // A call deleting GL names (glDeleteTextures, ...)
    struct NameDestroy {
        unsigned no;
        unsigned thread;
        const char *name;
        NameSpace space;
        std::vector<NameRange> ranges;
        // In the order of the leave events
        std::vector<NameConflict> conflicts;
    };

    // GL name deletes entered but not left yet, by call number
    std::map<unsigned, NameDestroy> nameDestroys;

    bool nameActive(void) const {
        return !nameDestroys.empty();
    }

    /**
     * To be called for every leave event, like leave(), but for GL name
     * deletes: if the call is one, returns true, and removes it from the
     * nameDestroys in flight, passing it in finished.  Any call creating a
     * name being deleted on another thread is recorded as a conflict.
     */
    bool leaveName(const Call *call, unsigned thread, const char *name,
                   NameDestroy &finished);

    bool active(void) const {
        return !destroys.empty();
    }

    void clear(void) {
        destroys.clear();
        nameDestroys.clear();
    }

    /**
     * To be called for every enter event.
     *
     * Returns true if the call is a destroy call.
     */
    bool enter(const Call *call);

    /**
     * To be called for every leave event, with the call's output arguments and
     * return value, and the thread and name of the call being left (as the
     * leave events don't have them).
     *
     * If the call is a destroy call, returns true, and removes it from the
     * destroys in flight, passing it in finished, and whether it freed the
     * object (as opposed to dropping a reference).
     */
    bool leave(const Call *call, unsigned thread, const char *name,
               Destroy &finished, bool &destroyed);

private:
    enum Kind {
        KIND_UNKNOWN = 0,
        KIND_OTHER,
        KIND_RELEASE,
        KIND_DELETE_SYNC,
        KIND_ADDREF,
    };

    // Classification of the function signatures, by id.
    std::vector<unsigned char> kinds;

    // Whether the function signatures are GL name deletes, by id (0 is not
    // known yet, 1 is not, 2 is).
    std::vector<unsigned char> nameKinds;

    void enterName(const Call *call);

    Kind kind(const FunctionSig *sig);
};


/**
 * Parser that warns when the trace has destroy calls overlapped by calls
 * returning the same pointer, as these are replayed in the wrong order.
 *
 * It's meant for the replayers, which are the ones that suffer from the
 * overlaps.  Nothing is done unless a destroy call is in flight, so it adds
 * very little cost.
 */
class OverlapCheckingParser : public Parser
{
public:
    void close(void) override;

    void setBookmark(const ParseBookmark &bookmark) override;

protected:
    void handleEnter(Call *call) override;

    void handleLeave(Call *call) override;

private:
    OverlapDetector detector;

    unsigned warnings = 0;

    // Whether to print one more warning
    bool mayWarn(void);
};


} /* namespace trace */
