// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
//
// Code available from: https://verilator.org
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
///
/// \file
/// \brief Verilated randomization with the dv-solve library (--solver-dvs)
///
/// A problem is passed in dv-solve's text form, parsed and opened as a
/// dv-solve handle on its first solve. The problems and handles are kept for
/// the life of the process, keyed by the address of the text: each text is a
/// string literal of the generated model, so its address identifies its
/// randomize site, without any per-site object in the model.
///
/// A solve across objects collects the part of each object in a VlDvsParts
/// context of the thread, and solves them with dvs_randomize_parts().
///
//*************************************************************************

#include "verilated_solver_dvs.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

#include <dv_solve/dv_solve.h>
#include <dv_solve/dvs_writer.h>

//======================================================================
// Problem variables

namespace {

// Information of a problem variable (VlDvsProblem::m_infos): its width, an import (passed no
// argument), signed (bit 31)
constexpr IData VL_DVS_INFO_IMPORT = 1U << 30;
constexpr IData VL_DVS_INFO_WIDTH = VL_DVS_INFO_IMPORT - 1;

// Set ref, but its address, from info, the information of its problem variable; return the
// arguments the variable is passed as: a value wider than 64 bits is passed as one per 32-bit
// word (VlDvsVars), its first word the variable's
size_t vlDvsSetRef(dvs_ref_t& ref, IData info) {
    ref.width = info & VL_DVS_INFO_WIDTH;
    ref.is_signed = info >> 31;
    if (ref.width <= VL_QUADSIZE) {
        ref.layout = DVS_REF_SCALAR;
        return 1;
    }
    ref.layout = DVS_REF_WORDS;
    return VL_WORDS_I(ref.width);
}

// After the size phase, the size of each array of a nested array that follows its outer size
// (VlDvsArray::derived), from the outer size solved, if it is solved; arrays are each array
// argument (nullptr for a slot array) and its size
void vlDvsDeriveSizes(const std::vector<std::pair<const VlDvsArray*, uint32_t*>>& arrays) {
    for (const auto& it : arrays) {
        if (!it.first || !it.first->derived) continue;
        for (const auto& outerIt : arrays) {
            if (outerIt.first && outerIt.first->outer
                && outerIt.first->queuep == it.first->queuep) {
                *it.second
                    = static_cast<uint32_t>(it.first->derived(it.first->queuep, *outerIt.second));
                break;
            }
        }
    }
}

// Whether array a of the problem of handlep is an import array, passed no argument
bool vlDvsArrayImport(const dvs_handle_t* handlep, uint32_t a) {
#ifdef DVS_HAS_ARRAY_IMPORTS
    return dvs_handle_array_import(handlep, a) != DVS_NO_IMPORT;
#else
    (void)handlep;
    (void)a;
    return false;
#endif
}

[[noreturn]] void vlDvsReverilate(const std::string& why = "") {
    const std::string msg = "dv-solve cannot open the problem of a randomize site"
                            + (why.empty() ? "" : " (" + why + ")")
                            + "; re-verilate the model with the dv-solve it links";
    VL_FATAL_MT("", 0, "", msg.c_str());
    std::abort();  // VL_FATAL_MT does not return
}

// The problem of a randomize site, parsed from its text form
struct VlDvsProblem final {
    std::vector<uint64_t> m_image;  // The problem, aligned as dv-solve reads it
    size_t m_size = 0;  // Its size in bytes
    std::vector<IData> m_infos;  // Of each problem variable, set once its handle is open
    std::string m_site;  // Location of the site
    size_t m_textBytes;  // Size of its text form
    uint32_t m_nCons = 0;  // Its constraints, hard and soft
    // Location and source text of each hard constraint of the user's, in order
    std::vector<std::pair<std::string, std::string>> m_constraints;

    explicit VlDvsProblem(const char* text)
        : m_textBytes{std::strlen(text)} {
        dvs_builder_t* const builderp = dvs_builder_create(0, nullptr);
        if (VL_UNLIKELY(!builderp)) vlDvsReverilate("out of memory");
        dvs_text_meta_t* metap = nullptr;
        char why[256];
        dvs_problem_t* const problemp = dvs_problem_parse_text(builderp, text, m_textBytes,
                                                               &m_size, &metap, why, sizeof(why));
        if (VL_UNLIKELY(!problemp)) vlDvsReverilate(why);
        m_image.resize((m_size + sizeof(uint64_t) - 1) / sizeof(uint64_t));
        std::memcpy(m_image.data(), problemp, m_size);
        dvs_builder_free_problem(builderp, problemp, m_size);
        dvs_builder_destroy(builderp);
        const auto location = [metap](uint32_t file, uint32_t line) {
            return std::string{file < metap->n_files ? metap->files[file] : ""} + ":"
                   + std::to_string(line);
        };
        m_site = location(0, metap->line);
        m_nCons = metap->n_cons;
        for (uint32_t i = 0; i < metap->n_cons; ++i) {
            const dvs_text_cons_t& cons = metap->cons[i];
            // Not the user's (a rand_mode() hold) if it has no location
            if (cons.soft || !cons.line) continue;
            m_constraints.emplace_back(location(cons.file, cons.line),
                                       cons.source ? cons.source : "");
        }
        dvs_text_meta_free(metap);
    }
    const dvs_problem_t* problemp() const {
        return reinterpret_cast<const dvs_problem_t*>(m_image.data());
    }
    // A new handle of the problem
    dvs_handle_t* newHandlep() const {
        dvs_handle_t* const handlep = dvs_handle_new(problemp(), m_size);
        // dv-solve checks the problem, including its format version
        if (VL_UNLIKELY(!handlep)) vlDvsReverilate();
        return handlep;
    }
    // Set the information of each variable of the problem, from handlep, a handle of it
    void setInfos(const dvs_handle_t* handlep) {
        for (uint32_t i = 0; i < dvs_handle_n_vars(handlep); ++i) {
            uint32_t width = 0;
            uint8_t isSigned = 0;
            uint8_t kind = 0;
            if (VL_UNLIKELY(dvs_handle_var(handlep, i, &width, &isSigned, &kind))) {
                vlDvsReverilate();
            }
            m_infos.push_back(width | (kind == DVS_VAR_IMPORT ? VL_DVS_INFO_IMPORT : 0)
                              | (isSigned ? 1U << 31 : 0));
        }
    }
};

}  // namespace

//======================================================================
// VlDvsHandles

// The problems of the sites solved so far, their handles, and the solver log
class VlDvsHandles final {
public:
    // TYPES
    struct Handle final {
        VerilatedMutex m_mutex;  // Serializes solves: a dv-solve handle is not reentrant
        dvs_handle_t* const m_handlep;  // The dv-solve handle
        bool m_nullWarned = false;  // Warned of a read through a null handle, as a root part
        explicit Handle(dvs_handle_t* handlep)
            : m_handlep{handlep} {}
        ~Handle() { dvs_handle_free(m_handlep); }
    };
    // A site: its problem, and the handle of the model solving it
    struct Site final {
        VlDvsProblem m_problem;  // The site's problem, parsed from its text
        Handle m_handle;  // Handle of the model solving m_problem
        explicit Site(const char* text)
            : m_problem{text}
            , m_handle{m_problem.newHandlep()} {
            m_problem.setInfos(m_handle.m_handlep);
        }
    };

private:
    // MEMBERS
    VerilatedMutex m_mutex;  // Protects m_sites
    std::unordered_map<const char*, std::unique_ptr<Site>> m_sites VL_GUARDED_BY(m_mutex);
    // Serializes solves across objects, whose parts' handles are used together
    VerilatedMutex m_partsMutex;
    VerilatedMutex m_logMutex;  // Protects m_logfp; taken after a Handle::m_mutex
    FILE* m_logfp VL_GUARDED_BY(m_logMutex) = nullptr;  // +verilator+solver+file+ log

    // METHODS
    // The value of a problem variable, as hex digits
    static std::string value(const dvs_ref_t& ref) {
        char buf[VL_QUADSIZE / 4 + 1];
        if (ref.layout == DVS_REF_WORDS) {
            std::string result;
            const EData* const wordsp = static_cast<const EData*>(ref.addr);
            for (int i = VL_WORDS_I(ref.width); i-- > 0;) {
                VL_SNPRINTF(buf, sizeof(buf), "%08" PRIx32, wordsp[i]);
                result += buf;
            }
            return result;
        }
        uint64_t value;
        if (ref.width <= 8) {
            value = *static_cast<const CData*>(ref.addr);
        } else if (ref.width <= 16) {
            value = *static_cast<const SData*>(ref.addr);
        } else if (ref.width <= 32) {
            value = *static_cast<const IData*>(ref.addr);
        } else {
            value = *static_cast<const QData*>(ref.addr);
        }
        VL_SNPRINTF(buf, sizeof(buf), "%" PRIx64, value);
        return buf;
    }

public:
    // Log one solve as SMT-LIB2, with the seed, result and values after it; a solve of
    // nParts parts as its seed and result only
    void log(const VlDvsProblem* problemp, const dvs_ref_t* refs, uint32_t nVars, uint32_t nArrays,
             uint64_t seed, int result, size_t nParts = 0) VL_MT_SAFE_EXCLUDES(m_logMutex) {
        const std::string filename = Verilated::threadContextp()->solverLogFilename();
        if (VL_LIKELY(filename.empty())) return;
        const VerilatedLockGuard lock{m_logMutex};
        if (!m_logfp) {
            m_logfp = std::fopen(filename.c_str(), "w");
            if (!m_logfp) {
                const std::string msg = "%Error: Can't write '" + filename + "'";
                VL_FATAL_MT("", 0, "", msg.c_str());
                return;
            }
            std::fputs("# Verilator solver log\n", m_logfp);
        }
        const std::string timeStr = Verilated::threadContextp()->timeWithUnitString();
        std::fprintf(m_logfp, "# [%s]\n", timeStr.c_str());
        if (nParts) {
            std::fprintf(m_logfp, "; a problem of %zu objects\n; seed %" PRIu64 ", result %d\n",
                         nParts, static_cast<uint64_t>(seed), result);
            std::fflush(m_logfp);
            return;
        }
        if (nArrays) {
            // SMT-LIB2 has no arrays of a size given per call
            std::fprintf(m_logfp, "; a problem with %u arrays\n", nArrays);
        } else {
            dvs_problem_write_smt2(problemp->problemp(), m_logfp);
        }
        std::fprintf(m_logfp, "; seed %" PRIu64 ", result %d\n", static_cast<uint64_t>(seed),
                     result);
        for (uint32_t i = 0; i < nVars; ++i) {
            std::fprintf(m_logfp, "; v%u = 0x%s\n", i, value(refs[i]).c_str());
        }
        std::fflush(m_logfp);
    }

    ~VlDvsHandles() {
        if (m_logfp) std::fclose(m_logfp);
    }
    static VlDvsHandles& instance() VL_MT_SAFE {
        static VlDvsHandles s_handles;
        return s_handles;
    }
    // The site of text, its problem parsed and its handle opened on first use
    Site& site(const char* text) VL_MT_SAFE_EXCLUDES(m_mutex) {
        const VerilatedLockGuard lock{m_mutex};
        std::unique_ptr<Site>& sitepr = m_sites[text];
        if (VL_UNLIKELY(!sitepr)) sitepr.reset(new Site{text});
        return *sitepr;
    }
    // The refs of the problem variables of problem, whose arguments are varps, nVarps entries
    // but the imports'
    static std::vector<dvs_ref_t> refs(const VlDvsProblem& problem, void* const* varps,
                                       size_t nVarps) {
        std::vector<dvs_ref_t> refs(problem.m_infos.size());
        size_t nPassed = 0;
        for (size_t i = 0; i < refs.size(); ++i) {
            const size_t nArgs = vlDvsSetRef(refs[i], problem.m_infos[i]);
            if (problem.m_infos[i] & VL_DVS_INFO_IMPORT) continue;
            if (VL_UNLIKELY(nPassed + nArgs > nVarps)) vlDvsReverilate();
            refs[i].addr = varps[nPassed];
            nPassed += nArgs;
        }
        if (VL_UNLIKELY(nPassed != nVarps)) vlDvsReverilate();
        return refs;
    }
    bool solve(VlRNG& rng, const char* text, void* const* varps, size_t nVarps,
               const VlDvsArray* arrays, size_t nArrays, VlDvsRandc* randcp) {
        Site& site = this->site(text);
        const VlDvsProblem& problem = site.m_problem;
        Handle& handle = randcp ? randcHandle(*randcp, text, problem) : site.m_handle;
        const VerilatedLockGuard lock{handle.m_mutex};
        const uint32_t nVars = static_cast<uint32_t>(problem.m_infos.size());
        if (VL_UNLIKELY(dvs_handle_n_arrays(handle.m_handlep) != nArrays)) vlDvsReverilate();
        std::vector<dvs_ref_t> refs = this->refs(problem, varps, nVarps);
        // dv-solve takes a seed of 0 as deterministic, without diversity sampling
        uint64_t seed = rng.rand64();
        if (VL_UNLIKELY(!seed)) seed = 1;
        const bool stats = VlSolverStats::enabled();
        const VlSolverStats::TimePoint start
            = stats ? VlSolverStats::now() : VlSolverStats::TimePoint{};
        int result;
        if (!nArrays) {
            result = dvs_randomize(handle.m_handlep, refs.data(), nullptr, seed);
        } else {
            // The sizes first (IEEE 1800-2023 18.5.8.1): a random one is solved, any other
            // kept. Then each array is solved at its size, in a packed copy of its elements,
            // and written back, resized, only if both succeed
            std::vector<uint32_t> sizes(nArrays);
            for (size_t i = 0; i < nArrays; ++i) {
                sizes[i] = static_cast<uint32_t>(arrays[i].size(arrays[i].queuep));
            }
            result = dvs_randomize_sizes(handle.m_handlep, refs.data(), sizes.data(), seed);
            std::vector<std::pair<const VlDvsArray*, uint32_t*>> sized;
            for (size_t i = 0; i < nArrays; ++i) sized.emplace_back(&arrays[i], &sizes[i]);
            vlDvsDeriveSizes(sized);
            std::vector<std::vector<uint8_t>> datas(nArrays);
            std::vector<dvs_array_ref_t> arrayRefs(nArrays);
            for (size_t i = 0; i < nArrays && result == DVS_RANDOMIZE_OK; ++i) {
                datas[i].resize(sizes[i] * arrays[i].elemBytes + 1);
                arrays[i].read(arrays[i].queuep, datas[i].data(), sizes[i]);
                arrayRefs[i].data = datas[i].data();
                arrayRefs[i].n_elems = sizes[i];
            }
            if (result == DVS_RANDOMIZE_OK) {
                result = dvs_randomize_arrays(handle.m_handlep, refs.data(), arrayRefs.data(),
                                              nullptr, seed);
            }
            if (result == DVS_RANDOMIZE_OK) {
                // The outer size of a nested array first, as it resizes it
                for (const bool outer : {true, false}) {
                    for (size_t i = 0; i < nArrays; ++i) {
                        if (arrays[i].outer != outer) continue;
                        arrays[i].write(arrays[i].queuep, datas[i].data(), sizes[i]);
                    }
                }
            }
        }
        if (VL_UNLIKELY(stats)) {
            VlSolverStats::Size size;
            size.vars = nVars;
            size.arrays = static_cast<uint32_t>(nArrays);
            size.cons = problem.m_nCons;
            size.bytes = problem.m_textBytes;
            VlSolverStats::record(problem.m_site, "dvs", outcome(result), start, size);
        }
        log(&problem, refs.data(), nVars, static_cast<uint32_t>(nArrays), seed, result);
        return report(result, problem, nullptr);
    }
    // The outcome of a solve of result, for VlSolverStats
    static VlSolverStats::Outcome outcome(int result) {
        return result == DVS_RANDOMIZE_OK      ? VlSolverStats::OK
               : result == DVS_RANDOMIZE_UNSAT ? VlSolverStats::UNSAT
                                               : VlSolverStats::FAIL;
    }
    // Warn of a failed solve of the site of problem; return if it succeeded. For a solve
    // across objects, 'parts' gives the problem of each part, the first that of the site
    static bool report(int result, const VlDvsProblem& problem,
                       const std::vector<const VlDvsProblem*>* partsp) {
        if (VL_LIKELY(result == DVS_RANDOMIZE_OK)) return true;
        if (result == DVS_RANDOMIZE_TOO_LARGE) {
            const std::string msg = "dv-solve could not solve the constraints of the"
                                    " randomize() call at "
                                    + problem.m_site
                                    + ": an array size over 65535, arrays too large to"
                                      " solve together, more than 4096 objects, more"
                                      " than 65535 stages of 'solve before', or a search"
                                      " past dv-solve's memory cap (e.g. a[i] > a[i-1]"
                                      " over about 8000 elements)";
            VL_WARN_MT("", 0, "", msg.c_str());
            return false;
        }
#ifdef DVS_HAS_SOLVE_BEFORE
        if (result == DVS_RANDOMIZE_ORDER_CYCLE) {
            const std::string msg = "dv-solve could not solve the constraints of the"
                                    " randomize() call at "
                                    + problem.m_site
                                    + ": 'solve before' orders the elements of arrays in a"
                                      " circle at these sizes";
            VL_WARN_MT("", 0, "", msg.c_str());
            return false;
        }
#endif
        if (result != DVS_RANDOMIZE_UNSAT) {
            const std::string msg = "dv-solve could not solve the constraints of the"
                                    " randomize() call at "
                                    + problem.m_site;
            VL_WARN_MT("", 0, "", msg.c_str());
            return false;
        }
        if (!Verilated::threadContextp()->warnUnsatConstr()) return false;
        // There is no unsat core yet: list all the hard constraints of the site
        std::string msg
            = "UNSATCONSTR: " + problem.m_site + ": Unsatisfied constraints in randomize() call";
        VL_WARN_MT("", 0, "", msg.c_str());
        const std::vector<const VlDvsProblem*> site{&problem};
        for (const VlDvsProblem* const partp : partsp ? *partsp : site) {
            for (const auto& cons : partp->m_constraints) {
                msg = "UNSATCONSTR: " + cons.first + ": Unsatisfied constraint";
                if (!cons.second.empty()) msg += ": '" + cons.second + "'";
                VL_WARN_MT("", 0, "", msg.c_str());
            }
        }
        return false;
    }
    VerilatedMutex& partsMutex() VL_RETURN_CAPABILITY(m_partsMutex) { return m_partsMutex; }
    // The handle of the problem of text of the object whose randc cycles are randc, opened on
    // first use
    static Handle& randcHandle(VlDvsRandc& randc, const char* text, const VlDvsProblem& problem);
};

//======================================================================
// VlDvsRandc

struct VlDvsRandc::Handles final {
    std::unordered_map<const char*, std::unique_ptr<VlDvsHandles::Handle>> m_handles;
};

VlDvsRandc::~VlDvsRandc() { delete m_handlesp; }

VlDvsHandles::Handle& VlDvsHandles::randcHandle(VlDvsRandc& randc, const char* text,
                                                const VlDvsProblem& problem) {
    // The object's handles are used by its randomize() calls only, which do not overlap
    VlDvsRandc::Handles*& handlespr = randc.handlesr();
    if (!handlespr) handlespr = new VlDvsRandc::Handles;
    std::unique_ptr<Handle>& handlepr = handlespr->m_handles[text];
    if (VL_UNLIKELY(!handlepr)) handlepr.reset(new Handle{problem.newHandlep()});
    return *handlepr;
}

//======================================================================
// VlDvsSite

bool VlDvsSite::solve(VlRNG& rng, const char* text, void* const* varps, size_t nVarps,
                      const VlDvsArray* arrays, size_t nArrays, VlDvsRandc* randcp) {
    return VlDvsHandles::instance().solve(rng, text, varps, nVarps, arrays, nArrays, randcp);
}

//======================================================================
// VlDvsParts

namespace {

// The part of one object
struct VlDvsPart final {
    VlDvsHandles::Handle* handlep;  // Of its problem
    const VlDvsProblem* problemp;  // Its problem
    QData inactive;  // Bit k: slot k is inactive
    std::vector<dvs_ref_t> refs;  // Of each problem variable
    std::vector<VlDvsArray> arrays;  // Of each problem array but the slot arrays
    std::vector<VlDvsSlot> slots;
    std::vector<VlDvsRandcHistBase*> randcs;  // The randc histories of its variables
};

// The parts of one solve across objects, the first the object randomized
struct VlDvsPartsContext final {
    std::vector<VlDvsPart> parts;
    std::unordered_map<const void*, size_t> index;  // Part of each object
};

// Solves of this thread begun and not yet solved, innermost last
thread_local std::vector<VlDvsPartsContext> t_dvsPartsStack;

}  // namespace

std::vector<VlDvsRandcHistBase*>& vlDvsRandcPending() {
    static thread_local std::vector<VlDvsRandcHistBase*> t_pending;
    return t_pending;
}

// After a solve, add the value of each randc variable solved to its cycle: of the parts
// reached from the first through active slots, those dv-solve solved
static void vlDvsPushRandcs(const VlDvsPartsContext& context) {
    std::vector<bool> reached(context.parts.size());
    std::vector<size_t> todo{0};
    reached[0] = true;
    const auto reach = [&](const void* objp) {
        if (!objp) return;
        const auto it = context.index.find(objp);
        if (it == context.index.end() || reached[it->second]) return;
        reached[it->second] = true;
        todo.push_back(it->second);
    };
    while (!todo.empty()) {
        const VlDvsPart& part = context.parts[todo.back()];
        todo.pop_back();
        for (VlDvsRandcHistBase* const histp : part.randcs) histp->push();
        for (size_t k = 0; k < part.slots.size(); ++k) {
            if ((part.inactive >> k) & 1) continue;
            const VlDvsSlot& vslot = part.slots[k];
            if (!vslot.queuep) {
                reach(vslot.objp);
                continue;
            }
            const size_t n = vslot.size(vslot.queuep);
            for (size_t e = 0; e < n; ++e) reach(vslot.elem(vslot.queuep, e));
        }
    }
}

void VlDvsParts::begin() { t_dvsPartsStack.emplace_back(); }

bool VlDvsParts::add(const void* objp, const char* text, QData inactive, void* const* varps,
                     size_t nVarps, const VlDvsArray* arrays, size_t nArrays,
                     const VlDvsSlot* slots, size_t nSlots) {
    // The randc histories of the arguments, taken whether or not the part is added
    std::vector<VlDvsRandcHistBase*> randcs;
    randcs.swap(vlDvsRandcPending());
    VlDvsPartsContext& context = t_dvsPartsStack.back();
    if (!context.index.emplace(objp, context.parts.size()).second) return false;
    VlDvsHandles::Site& site = VlDvsHandles::instance().site(text);
    VlDvsHandles::Handle& handle = site.m_handle;
    VlDvsPart part{&handle,
                   &site.m_problem,
                   inactive,
                   VlDvsHandles::refs(site.m_problem, varps, nVarps),
                   std::vector<VlDvsArray>(arrays, arrays + nArrays),
                   std::vector<VlDvsSlot>(slots, slots + nSlots),
                   std::move(randcs)};
    // Slot arrays and import arrays are passed no argument
    size_t nSlotArrays = 0;
    for (uint32_t i = 0; i < dvs_handle_n_arrays(handle.m_handlep); ++i) {
        nSlotArrays += dvs_handle_array_slot(handle.m_handlep, i) != DVS_NO_SLOT
                       || vlDvsArrayImport(handle.m_handlep, i);
    }
    if (VL_UNLIKELY(dvs_handle_n_arrays(handle.m_handlep) != nArrays + nSlotArrays
                    || dvs_handle_n_slots(handle.m_handlep) != nSlots)) {
        vlDvsReverilate();
    }
    context.parts.push_back(std::move(part));
    return true;
}

bool VlDvsParts::solve(VlRNG& rng) {
    const VlDvsPartsContext context = std::move(t_dvsPartsStack.back());
    t_dvsPartsStack.pop_back();
    VlDvsHandles& handles = VlDvsHandles::instance();
    const VerilatedLockGuard lock{handles.partsMutex()};
    const size_t nParts = context.parts.size();
    std::vector<const VlDvsProblem*> problems;
    uint64_t seed = 0;
    int result = DVS_RANDOMIZE_OK;
    const bool stats = VlSolverStats::enabled();
    const VlSolverStats::TimePoint start
        = stats ? VlSolverStats::now() : VlSolverStats::TimePoint{};
    // An unsatisfied call ends the cycles of the randc variables solved across objects
    // (VlDvsRandcHist), and is solved once more if a cycle took a value, as dv-solve
    // does for the randc variables of a problem solved alone
    for (int attempt = 0;; ++attempt) {
        problems.clear();
        std::vector<dvs_part_t> parts(nParts);
        std::vector<std::vector<dvs_slot_t>> slots(nParts);
        std::deque<std::vector<dvs_slot_t>> elems;  // Of each slot array
        std::vector<std::vector<dvs_array_ref_t>> arrayRefs(nParts);
        // Of each problem array: its argument, or for a slot array nullptr and its slot, or for an
        // import array neither (its ref is {nullptr, 0}: dv-solve reads the exporter's)
        std::vector<std::vector<std::pair<const VlDvsArray*, const VlDvsSlot*>>> arrayArgs(nParts);
        bool hasArrays = false;
        for (size_t i = 0; i < nParts; ++i) {
            const VlDvsPart& part = context.parts[i];
            for (size_t k = 0; k < part.slots.size(); ++k) {
                const VlDvsSlot& vslot = part.slots[k];
                // The object of a non-null handle added its part after this one
                const auto slotOf = [&](const void* objp) {
                    dvs_slot_t slot{};
                    if (objp) {
                        slot.state
                            = (part.inactive >> k) & 1 ? DVS_SLOT_INACTIVE : DVS_SLOT_ACTIVE;
                        slot.child = &parts[context.index.at(objp)];
                    }
                    return slot;
                };
                if (!vslot.queuep) {
                    slots[i].push_back(slotOf(vslot.objp));
                    continue;
                }
                elems.emplace_back();
                const size_t nElems = vslot.size(vslot.queuep);
                for (size_t e = 0; e < nElems; ++e) {
                    elems.back().push_back(slotOf(vslot.elem(vslot.queuep, e)));
                }
                slots[i].push_back(dvs_slot_t{0, static_cast<uint32_t>(elems.back().size()),
                                              nullptr, elems.back().data()});
            }
            dvs_handle_t* const handlep = part.handlep->m_handlep;
            auto argIt = part.arrays.begin();
            for (uint32_t a = 0; a < dvs_handle_n_arrays(handlep); ++a) {
                if (vlDvsArrayImport(handlep, a)) {
                    arrayRefs[i].push_back({nullptr, 0, 0});
                    arrayArgs[i].emplace_back(nullptr, nullptr);
                    continue;
                }
                const uint32_t k = dvs_handle_array_slot(handlep, a);
                const VlDvsArray* const arrayp = k == DVS_NO_SLOT ? &*argIt++ : nullptr;
                const VlDvsSlot* const slotp = arrayp ? nullptr : &part.slots[k];
                arrayRefs[i].push_back({nullptr,
                                        static_cast<uint32_t>(arrayp ? arrayp->size(arrayp->queuep)
                                                                     : slotp->size(slotp->queuep)),
                                        0});
                arrayArgs[i].emplace_back(arrayp, slotp);
                hasArrays = true;
            }
            parts[i].handle = part.handlep->m_handlep;
            parts[i].refs = part.refs.data();
            parts[i].arrays = arrayRefs[i].data();
            parts[i].slots = slots[i].data();
            problems.push_back(part.problemp);
        }
        // dv-solve takes a seed of 0 as deterministic, without diversity sampling
        seed = rng.rand64();
        if (VL_UNLIKELY(!seed)) seed = 1;
        // As VlDvsSite::solve: the sizes first, then the elements, written back on success only
        result = hasArrays ? dvs_randomize_parts_sizes(&parts[0], seed) : DVS_RANDOMIZE_OK;
        // A slot array's new size is that of each slot array of the same queue: a site part's
        // mirror of the object's
        std::map<const void*, uint32_t> newSizes;
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < nParts; ++i) {
                for (size_t j = 0; j < arrayArgs[i].size(); ++j) {
                    const VlDvsSlot* const slotp = arrayArgs[i][j].second;
                    if (!slotp) continue;
                    uint32_t& n = arrayRefs[i][j].n_elems;
                    if (pass && newSizes.count(slotp->queuep)) {
                        n = newSizes[slotp->queuep];
                    } else if (!pass && n != slotp->size(slotp->queuep)) {
                        newSizes[slotp->queuep] = n;
                    }
                }
            }
        }
        for (size_t i = 0; i < nParts; ++i) {
            std::vector<std::pair<const VlDvsArray*, uint32_t*>> sized;
            for (size_t j = 0; j < arrayArgs[i].size(); ++j) {
                sized.emplace_back(arrayArgs[i][j].first, &arrayRefs[i][j].n_elems);
            }
            vlDvsDeriveSizes(sized);
        }
        std::vector<std::vector<std::vector<uint8_t>>> datas(nParts);
        for (size_t i = 0; i < nParts && result == DVS_RANDOMIZE_OK; ++i) {
            for (size_t j = 0; j < arrayArgs[i].size(); ++j) {
                const VlDvsArray* const arrayp = arrayArgs[i][j].first;
                datas[i].emplace_back(arrayp ? arrayRefs[i][j].n_elems * arrayp->elemBytes + 1
                                             : 0);
                if (!arrayp) continue;
                arrayp->read(arrayp->queuep, datas[i][j].data(), arrayRefs[i][j].n_elems);
                arrayRefs[i][j].data = datas[i][j].data();
            }
        }
        if (result == DVS_RANDOMIZE_OK) result = dvs_randomize_parts(&parts[0], seed);
        if (result == DVS_RANDOMIZE_OK) {
            for (size_t i = 0; i < nParts; ++i) {
                // The outer size of a nested array first, as it resizes it
                for (size_t j = 0; j < arrayArgs[i].size(); ++j) {
                    const VlDvsArray* const arrayp = arrayArgs[i][j].first;
                    if (arrayp && arrayp->outer) {
                        arrayp->write(arrayp->queuep, datas[i][j].data(), arrayRefs[i][j].n_elems);
                    }
                }
                for (size_t j = 0; j < arrayArgs[i].size(); ++j) {
                    const VlDvsArray* const arrayp = arrayArgs[i][j].first;
                    const VlDvsSlot* const slotp = arrayArgs[i][j].second;
                    if (arrayp && arrayp->outer) continue;
                    if (arrayp) {
                        arrayp->write(arrayp->queuep, datas[i][j].data(), arrayRefs[i][j].n_elems);
                    } else if (slotp && arrayRefs[i][j].n_elems != slotp->size(slotp->queuep)) {
                        // Resized at the back, new handles null (IEEE 1800-2023 7.5.1, 7.10)
                        slotp->resize(slotp->queuep, arrayRefs[i][j].n_elems);
                    }
                }
            }
        }
        if (result != DVS_RANDOMIZE_UNSAT || attempt) break;
        bool cycled = false;
        for (const VlDvsPart& part : context.parts) {
            for (VlDvsRandcHistBase* const histp : part.randcs) cycled |= histp->clear();
        }
        if (!cycled) break;
    }
    if (VL_UNLIKELY(stats)) {
        VlSolverStats::Size size;
        size.objs = static_cast<uint32_t>(nParts);
        for (const VlDvsPart& part : context.parts) {
            size.vars += static_cast<uint32_t>(part.problemp->m_infos.size());
            size.arrays += dvs_handle_n_arrays(part.handlep->m_handlep);
            size.cons += part.problemp->m_nCons;
            size.bytes += part.problemp->m_textBytes;
        }
        VlSolverStats::record(context.parts[0].problemp->m_site, "dvs",
                              VlDvsHandles::outcome(result), start, size);
    }
    if (result == DVS_RANDOMIZE_OK) vlDvsPushRandcs(context);
    VlDvsHandles::Handle& root = *context.parts[0].handlep;
    handles.log(nullptr, nullptr, 0, 0, seed, result, nParts);
    if (result == DVS_RANDOMIZE_NULL) {
        // Warned once per site: the call fails each time
        const VerilatedLockGuard rootLock{root.m_mutex};
        if (!root.m_nullWarned) {
            root.m_nullWarned = true;
            const std::string msg = "dv-solve could not solve the constraints of the randomize()"
                                    " call at "
                                    + context.parts[0].problemp->m_site
                                    + ": a constraint reads a variable through a null handle";
            VL_WARN_MT("", 0, "", msg.c_str());
        }
        return false;
    }
    return VlDvsHandles::report(result, *context.parts[0].problemp, &problems);
}
