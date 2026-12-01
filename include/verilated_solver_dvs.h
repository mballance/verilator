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
/// This file is included automatically by Verilator in some of the C++ files
/// it generates if randomization features are used with --solver-dvs.
///
/// This file is not part of the Verilated public-facing API.
/// It is only for internal use.
///
//*************************************************************************
#ifndef VERILATOR_VERILATED_SOLVER_DVS_H_
#define VERILATOR_VERILATED_SOLVER_DVS_H_

// The front end of randomization (VlStdRandomizer, __VBasicRand) is solver-neutral
#include "verilated_random.h"

//=============================================================================
// VlDvsArray

/// A dynamic array or queue argument of VL_DVS_SOLVE: a problem array, whose elements
/// dv-solve reads and writes as a packed buffer of elemBytes each
struct VlDvsArray final {
    void* queuep;  // The VlQueue
    std::size_t elemBytes;  // sizeof its element
    std::size_t (*size)(const void* queuep);
    // Copy the first n elements into a packed buffer, as many as there are
    void (*read)(void* queuep, void* datap, std::size_t n);
    // Resize to n elements (at the back, IEEE 1800-2023 18.4) and copy them from a buffer
    void (*write)(void* queuep, const void* datap, std::size_t n);
    // An array of a nested array (VlDvsNest) whose size follows its outer size: its size if
    // the outer size is 'rows', once an outer array of the same queuep is solved; or nullptr
    std::size_t (*derived)(const void* queuep, std::size_t rows) = nullptr;
    // The outer size of a nested array: written before the other arrays, as it resizes them
    bool outer = false;
};

//=============================================================================
// VlDvsSlot

/// A slot argument of VL_DVS_PART: a class handle, or a dynamic array or queue of them (a slot
/// array)
struct VlDvsSlot final {
    const void* objp;  // A handle: its object, or nullptr
    void* queuep = nullptr;  // A slot array: the VlQueue; else nullptr
    std::size_t (*size)(const void* queuep) = nullptr;
    const void* (*elem)(const void* queuep, std::size_t i) = nullptr;  // Object, or nullptr
    void (*resize)(void* queuep, std::size_t n) = nullptr;  // New handles are null
};

//=============================================================================
// VlDvsRandc

/// The randc cycles of an object (IEEE 1800-2023 18.4.2), a member of the base-most class of
/// a class with a randomize site that solves randc variables. dv-solve keeps the cycles in the
/// handle of a problem, so the object opens a handle of its own of each such site. A copy of
/// the object starts new cycles.
class VlDvsRandc final {
public:
    struct Handles;  // The handles of the object, by problem text

private:
    Handles* m_handlesp = nullptr;  // Opened on the first solve

public:
    VlDvsRandc() = default;
    VlDvsRandc(const VlDvsRandc&) {}
    VlDvsRandc& operator=(const VlDvsRandc&) { return *this; }
    ~VlDvsRandc();
    Handles*& handlesr() { return m_handlesp; }
};

//=============================================================================
// VlDvsSite

/// Solving of the dv-solve problems of a model. Each randomize site is a problem in
/// dv-solve's text form, a string literal of the generated model, which also gives the
/// location and source of the site's constraints. It is parsed on the first solve of the
/// site, and kept by the address of the text.
class VlDvsSite final {
public:
    /// Solve the problem of 'text' once, seeded from 'rng'. The variables of the problem are
    /// at varps, in order, nVarps entries: a variable wider than 64 bits takes one entry per
    /// 32-bit word (VlDvsVars), the first its address. Array i of the problem is arrays[i], of
    /// nArrays. On success write the random variables and return true; otherwise write
    /// nothing, warn, and return false. If randcp is not nullptr, the problem is solved on the
    /// object's handle of it, which keeps the object's randc cycles; else on one handle of the
    /// model.
    static bool solve(VlRNG& rng, const char* text, void* const* varps, size_t nVarps,
                      const VlDvsArray* arrays, size_t nArrays, VlDvsRandc* randcp = nullptr);
};

//=============================================================================
// VlDvsParts

/// Solving of the parts of the objects reached from one object (IEEE 1800-2023 18.5.8):
/// begin(), then VL_DVS_PART for each object, then solve().
class VlDvsParts final {
public:
    /// Start a solve of this thread: the parts added until the next solve() belong to it.
    /// Solves nest, a solve of another object may start before this one is solved.
    static void begin();
    /// Add the part of the object at objp, unless it is added already; return if it was
    /// added. The arguments are as for VlDvsSite::solve, except that an import of the
    /// problem is passed no variable, the arrays are those that are not slot arrays or
    /// imports, and slot k of the part is slots[k], inactive (each element of a slot array)
    /// if bit k of 'inactive' is set.
    static bool add(const void* objp, const char* text, QData inactive, void* const* varps,
                    size_t nVarps, const VlDvsArray* arrays, size_t nArrays,
                    const VlDvsSlot* slots, size_t nSlots);
    /// Solve the parts added since begin(), the first the object randomized, seeded from
    /// 'rng'; as VlDvsSite::solve.
    static bool solve(VlRNG& rng);
};

/// The problem variables, arrays and slots of an argument of VL_DVS_SOLVE or VL_DVS_PART:
/// a scalar is one variable
template <typename T_Var>
struct VlDvsVars final {
    static constexpr std::size_t count = 1;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = 0;
    static void addrs(T_Var& var, void**& varpr, VlDvsArray*&, VlDvsSlot*&) { *varpr++ = &var; }
};
/// A value wider than 64 bits is one entry per 32-bit word, least significant first: one
/// variable each, or one variable of all the words (a problem variable over 64 bits)
template <std::size_t N_Words>
struct VlDvsVars<VlWide<N_Words>> final {
    static constexpr std::size_t count = N_Words;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = 0;
    static void addrs(VlWide<N_Words>& var, void**& varpr, VlDvsArray*&, VlDvsSlot*&) {
        for (std::size_t i = 0; i < N_Words; ++i) *varpr++ = &var[i];
    }
};
/// A class handle is a slot, identified by the address of its object
template <typename T_Class>
struct VlDvsVars<VlClassRef<T_Class>> final {
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = 1;
    static const void* objp(const VlClassRef<T_Class>& var) {
        return var ? dynamic_cast<const void*>(var.operator->()) : nullptr;
    }
    static void addrs(VlClassRef<T_Class>& var, void**&, VlDvsArray*&, VlDvsSlot*& slotr) {
        *slotr++ = VlDvsSlot{objp(var)};
    }
};
/// A dynamic array or queue of class handles is a slot array
template <typename T_Class, std::size_t N_MaxSize>
struct VlDvsVars<VlQueue<VlClassRef<T_Class>, N_MaxSize>> final {
    using Queue = VlQueue<VlClassRef<T_Class>, N_MaxSize>;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = 1;
    static std::size_t size(const void* queuep) {
        return static_cast<const Queue*>(queuep)->size();
    }
    static const void* elem(const void* queuep, std::size_t i) {
        return VlDvsVars<VlClassRef<T_Class>>::objp(
            static_cast<const Queue*>(queuep)->at(static_cast<int32_t>(i)));
    }
    static void resize(void* queuep, std::size_t n) { static_cast<Queue*>(queuep)->resize(n); }
    static void addrs(Queue& var, void**&, VlDvsArray*&, VlDvsSlot*& slotr) {
        *slotr++ = VlDvsSlot{nullptr, &var, size, elem, resize};
    }
};
/// The objects of the class handles of a value (its leaves, through dynamic arrays, queues,
/// associative arrays and fixed-size unpacked arrays), in storage and key order, each
/// nullptr if null
template <typename T_Class>
void vlDvsHandleLeaves(const VlClassRef<T_Class>& value, std::vector<const void*>& leaves);
template <typename T_Elem, std::size_t N_Depth>
void vlDvsHandleLeaves(const VlUnpacked<T_Elem, N_Depth>& value, std::vector<const void*>& leaves);
template <typename T_Elem, std::size_t N_MaxSize>
void vlDvsHandleLeaves(const VlQueue<T_Elem, N_MaxSize>& value, std::vector<const void*>& leaves);
template <typename T_Key, typename T_Value>
void vlDvsHandleLeaves(const VlAssocArray<T_Key, T_Value>& value,
                       std::vector<const void*>& leaves);
template <typename T_Class>
void vlDvsHandleLeaves(const VlClassRef<T_Class>& value, std::vector<const void*>& leaves) {
    leaves.push_back(VlDvsVars<VlClassRef<T_Class>>::objp(value));
}
template <typename T_Elem, std::size_t N_Depth>
void vlDvsHandleLeaves(const VlUnpacked<T_Elem, N_Depth>& value,
                       std::vector<const void*>& leaves) {
    for (std::size_t i = 0; i < N_Depth; ++i) vlDvsHandleLeaves(value[i], leaves);
}
template <typename T_Elem, std::size_t N_MaxSize>
void vlDvsHandleLeaves(const VlQueue<T_Elem, N_MaxSize>& value, std::vector<const void*>& leaves) {
    for (int32_t i = 0; i < value.size(); ++i) vlDvsHandleLeaves(value.at(i), leaves);
}
template <typename T_Key, typename T_Value>
void vlDvsHandleLeaves(const VlAssocArray<T_Key, T_Value>& value,
                       std::vector<const void*>& leaves) {
    for (const auto& it : value) vlDvsHandleLeaves(it.second, leaves);
}
/// A slot argument that is an associative array of class handles, or an array of arrays of
/// them, one dimension dynamic at least (vlDvsHandles): a slot array of its leaves, in the
/// order of a 'foreach' over all its dimensions. Its size is not random.
template <typename T_Value>
struct VlDvsHandleView final {
    T_Value& value;
};
template <typename T_Value>
VlDvsHandleView<T_Value> vlDvsHandles(T_Value& value) {
    return VlDvsHandleView<T_Value>{value};
}
template <typename T_Value>
struct VlDvsVars<VlDvsHandleView<T_Value>> final {
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = 1;
    // The leaves of the value last sized, as a solve sizes a slot array before reading its
    // elements
    static std::vector<const void*>& leaves(const void* valuep, bool fresh) {
        static thread_local const void* t_valuep = nullptr;
        static thread_local std::vector<const void*> t_leaves;
        if (fresh || t_valuep != valuep) {
            t_valuep = valuep;
            t_leaves.clear();
            vlDvsHandleLeaves(*static_cast<const T_Value*>(valuep), t_leaves);
        }
        return t_leaves;
    }
    static std::size_t size(const void* valuep) { return leaves(valuep, true).size(); }
    static const void* elem(const void* valuep, std::size_t i) {
        const std::vector<const void*>& all = leaves(valuep, false);
        return i < all.size() ? all[i] : nullptr;
    }
    static void resize(void*, std::size_t) {}  // Its size is not random
    static void addrs(VlDvsHandleView<T_Value>& var, void**&, VlDvsArray*&, VlDvsSlot*& slotr) {
        *slotr++ = VlDvsSlot{nullptr, &var.value, size, elem, resize};
    }
};

//=============================================================================
// VlDvsRandcHist

/// The values a randc variable of an object took in its current cycle (IEEE 1800-2023
/// 18.4.2), when it is solved across objects: the part of its class excludes them, and
/// VlDvsParts adds the value solved, or starts new cycles if no value is left. A member of
/// the class declaring the variable; a copy of the object starts a new cycle.
class VlDvsRandcHistBase VL_NOT_FINAL {
public:
    virtual ~VlDvsRandcHistBase() = default;
    // Add the variable's value to the cycle, if it is solved
    virtual void push() = 0;
    // Start a new cycle; return whether the one ended took a value
    virtual bool clear() = 0;
};
template <typename T_Var>
class VlDvsRandcHist final : public VlDvsRandcHistBase {
    std::vector<T_Var> m_values;  // Of the current cycle
    T_Var* m_varp = nullptr;  // The variable, bound before each solve
    bool m_on = false;  // Its rand_mode() is on: it is solved

public:
    VlDvsRandcHist() = default;
    VlDvsRandcHist(const VlDvsRandcHist&) {}
    VlDvsRandcHist& operator=(const VlDvsRandcHist&) { return *this; }
    ~VlDvsRandcHist() override = default;
    // Bind the variable, before its part is added; while its rand_mode() is off, its value is
    // not excluded, nor added
    void bind(T_Var& var, bool on) {
        m_varp = &var;
        m_on = on;
    }
    std::size_t size() const { return m_on ? m_values.size() : 0; }
    const T_Var* data() const { return m_values.data(); }
    void push() override {
        if (m_on && m_varp) m_values.push_back(*m_varp);
    }
    bool clear() override {
        const bool any = !m_values.empty();
        m_values.clear();
        return any;
    }
};
/// Histories of the parts added by the VL_DVS_PART being evaluated (VlDvsParts::add takes them)
std::vector<VlDvsRandcHistBase*>& vlDvsRandcPending();
/// A randc history is a STATE problem array of the values excluded
template <typename T_Var>
struct VlDvsVars<VlDvsRandcHist<T_Var>> final {
    using Hist = VlDvsRandcHist<T_Var>;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* histp) { return static_cast<const Hist*>(histp)->size(); }
    static void read(void* histp, void* datap, std::size_t n) {
        const Hist& hist = *static_cast<const Hist*>(histp);
        for (std::size_t i = 0; i < n && i < hist.size(); ++i) {
            static_cast<T_Var*>(datap)[i] = hist.data()[i];
        }
    }
    static void write(void*, const void*, std::size_t) {}  // Not random
    static void addrs(Hist& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var, sizeof(T_Var), size, read, write};
        vlDvsRandcPending().push_back(&var);
    }
};

/// An unpacked array is one variable (or slot) per element, in storage order
template <typename T_Elem, std::size_t N_Depth>
struct VlDvsVars<VlUnpacked<T_Elem, N_Depth>> final {
    static constexpr std::size_t count = N_Depth * VlDvsVars<T_Elem>::count;
    static constexpr std::size_t arrays = 0;
    static constexpr std::size_t slots = N_Depth * VlDvsVars<T_Elem>::slots;
    static void addrs(VlUnpacked<T_Elem, N_Depth>& var, void**& varpr, VlDvsArray*& arrayr,
                      VlDvsSlot*& slotr) {
        for (std::size_t i = 0; i < N_Depth; ++i) {
            VlDvsVars<T_Elem>::addrs(var[i], varpr, arrayr, slotr);
        }
    }
};
/// A dynamic array or queue is one problem array
template <typename T_Elem, std::size_t N_MaxSize>
struct VlDvsVars<VlQueue<T_Elem, N_MaxSize>> final {
    using Queue = VlQueue<T_Elem, N_MaxSize>;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* queuep) {
        return static_cast<const Queue*>(queuep)->size();
    }
    static void read(void* queuep, void* datap, std::size_t n) {
        Queue& queue = *static_cast<Queue*>(queuep);
        for (std::size_t i = 0; i < n && i < static_cast<std::size_t>(queue.size()); ++i) {
            static_cast<T_Elem*>(datap)[i] = queue.atWrite(i);
        }
    }
    static void write(void* queuep, const void* datap, std::size_t n) {
        Queue& queue = *static_cast<Queue*>(queuep);
        if (n != static_cast<std::size_t>(queue.size())) queue.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            queue.atWrite(i) = static_cast<const T_Elem*>(datap)[i];
        }
    }
    static void addrs(Queue& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var, sizeof(T_Elem), size, read, write};
    }
};
/// The key of the element at 'ordinal' (in key order) of an associative array, as the
/// solver reads it: an integral key of at most 64 bits is itself; any other (a string, a
/// value wider than 64 bits) is its ordinal, as a constraint reads one only to select an
/// element (vlDvsOrdinal)
template <typename T_Key>
struct VlDvsKey final {
    using type = T_Key;
    static type get(const T_Key& key, std::size_t) { return key; }
};
template <>
struct VlDvsKey<std::string> final {
    using type = IData;
    static type get(const std::string&, std::size_t ordinal) {
        return static_cast<IData>(ordinal);
    }
};
template <std::size_t N_Words>
struct VlDvsKey<VlWide<N_Words>> final {
    using type = IData;
    static type get(const VlWide<N_Words>&, std::size_t ordinal) {
        return static_cast<IData>(ordinal);
    }
};

/// The elements of a value that are not arrays (its leaves), in storage and key order:
/// through fixed-size unpacked arrays and associative arrays (an associative array of them,
/// or of unpacked structs, is a problem array of its leaves, and one of their ordinals)
template <typename T_Value>
struct VlDvsFlat final {
    using Leaf = T_Value;
    static std::size_t count(const T_Value&) { return 1; }
    template <typename T_Func>
    static void each(const T_Value& value, T_Func& func) {
        func(const_cast<T_Value&>(value));  // The value itself is not const
    }
    // The ordinal of the leaf the keys select, added to ordinalr: true if it is the leaf
    static bool ordinal(const T_Value&, std::size_t&) { return true; }
};
template <typename T_Elem, std::size_t N_Depth>
struct VlDvsFlat<VlUnpacked<T_Elem, N_Depth>> final {
    using Value = VlUnpacked<T_Elem, N_Depth>;
    using Leaf = typename VlDvsFlat<T_Elem>::Leaf;
    static std::size_t count(const Value& value) {
        std::size_t total = 0;
        for (std::size_t i = 0; i < N_Depth; ++i) total += VlDvsFlat<T_Elem>::count(value[i]);
        return total;
    }
    template <typename T_Func>
    static void each(const Value& value, T_Func& func) {
        for (std::size_t i = 0; i < N_Depth; ++i) VlDvsFlat<T_Elem>::each(value[i], func);
    }
    template <typename T_Index, typename... T_Keys>
    static bool ordinal(const Value& value, std::size_t& ordinalr, const T_Index& index,
                        const T_Keys&... keys) {
        const uint64_t at = static_cast<uint64_t>(index);
        if (at >= N_Depth) return false;
        for (std::size_t i = 0; i < at; ++i) ordinalr += VlDvsFlat<T_Elem>::count(value[i]);
        return VlDvsFlat<T_Elem>::ordinal(value[at], ordinalr, keys...);
    }
};
template <typename T_Key, typename T_Value>
struct VlDvsFlat<VlAssocArray<T_Key, T_Value>> final {
    using Value = VlAssocArray<T_Key, T_Value>;
    using Leaf = typename VlDvsFlat<T_Value>::Leaf;
    static std::size_t count(const Value& value) {
        std::size_t total = 0;
        for (const auto& it : value) total += VlDvsFlat<T_Value>::count(it.second);
        return total;
    }
    template <typename T_Func>
    static void each(const Value& value, T_Func& func) {
        for (const auto& it : value) VlDvsFlat<T_Value>::each(it.second, func);
    }
    template <typename T_Index, typename... T_Keys>
    static bool ordinal(const Value& value, std::size_t& ordinalr, const T_Index& key,
                        const T_Keys&... keys) {
        for (const auto& it : value) {
            if (it.first == key) return VlDvsFlat<T_Value>::ordinal(it.second, ordinalr, keys...);
            ordinalr += VlDvsFlat<T_Value>::count(it.second);
        }
        return false;
    }
};
/// The ordinal of the leaf of an associative array 'value' that 'keys' select (its keys, and
/// indices of fixed-size unpacked arrays, outermost first; VlDvsFlat), or ~0 if there is
/// none: what a constraint reads as the key of an element (VlDvsKey, VlDvsOrdinals)
template <typename T_Value, typename... T_Keys>
IData vlDvsOrdinal(const T_Value& value, const T_Keys&... keys) {
    std::size_t ordinal = 0;
    if (!VlDvsFlat<T_Value>::ordinal(value, ordinal, keys...)) return ~IData{0};
    return static_cast<IData>(ordinal);
}

/// An associative array is two problem arrays: its elements in key order, and (read only)
/// their keys (VlDvsKey)
template <typename T_Key, typename T_Value>
struct VlDvsVars<VlAssocArray<T_Key, T_Value>> final {
    using Assoc = VlAssocArray<T_Key, T_Value>;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 2;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* assocp) {
        return static_cast<const Assoc*>(assocp)->size();
    }
    static void read(void* assocp, void* datap, std::size_t n) {
        std::size_t i = 0;
        for (const auto& it : *static_cast<const Assoc*>(assocp)) {
            if (i == n) break;
            static_cast<T_Value*>(datap)[i++] = it.second;
        }
    }
    using Key = typename VlDvsKey<T_Key>::type;
    static void readKeys(void* assocp, void* datap, std::size_t n) {
        std::size_t i = 0;
        for (const auto& it : *static_cast<const Assoc*>(assocp)) {
            if (i == n) break;
            static_cast<Key*>(datap)[i] = VlDvsKey<T_Key>::get(it.first, i);
            ++i;
        }
    }
    // Its size is not random: the elements are written in place
    static void write(void* assocp, const void* datap, std::size_t n) {
        Assoc& assoc = *static_cast<Assoc*>(assocp);
        std::size_t i = 0;
        for (const auto& it : static_cast<const Assoc&>(assoc)) {
            if (i == n) break;
            assoc.atWrite(it.first) = static_cast<const T_Value*>(datap)[i++];
        }
    }
    static void writeKeys(void*, const void*, std::size_t) {}
    static void addrs(Assoc& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var, sizeof(T_Value), size, read, write};
        *arrayr++ = VlDvsArray{&var, sizeof(Key), size, readKeys, writeKeys};
    }
};
/// The leaves of an associative array of fixed-size unpacked arrays, associative arrays or
/// unpacked structs (VlDvsFlat), read and written through 'get' (Leaf& -> leaf or member&):
/// a problem array; and the ordinals of its leaves (VlDvsOrdinals), passed after the arrays
/// of its leaves
template <typename T_Assoc, typename T_Get>
struct VlDvsLeaves final {
    T_Assoc& assoc;
    T_Get get;
};
template <typename T_Assoc, typename T_Get>
VlDvsLeaves<T_Assoc, T_Get> vlDvsLeaves(T_Assoc& assoc, T_Get get) {
    return {assoc, get};
}
template <typename T_Assoc, typename T_Get>
struct VlDvsVars<VlDvsLeaves<T_Assoc, T_Get>> final {
    // As VlDvsField: the array is the associative array, the accessor a static copy
    using Leaves = VlDvsLeaves<T_Assoc, T_Get>;
    using Flat = VlDvsFlat<T_Assoc>;
    using Member = typename std::decay<decltype(std::declval<T_Get>()(
        std::declval<typename Flat::Leaf&>()))>::type;
    static_assert(std::is_empty<T_Get>::value, "VlDvsLeaves accessor has no captures");
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static T_Get& get(const T_Get* initp = nullptr) {
        static T_Get s_get{*initp};  // Initialized by addrs, before any read or write
        return s_get;
    }
    static std::size_t size(const void* assocp) {
        return Flat::count(*static_cast<const T_Assoc*>(assocp));
    }
    static void read(void* assocp, void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](typename Flat::Leaf& leaf) {
            if (i < n) static_cast<Member*>(datap)[i++] = get()(leaf);
        };
        Flat::each(*static_cast<const T_Assoc*>(assocp), func);
    }
    // Its size is not random: the leaves are written in place
    static void write(void* assocp, const void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](typename Flat::Leaf& leaf) {
            if (i < n) get()(leaf) = static_cast<const Member*>(datap)[i++];
        };
        Flat::each(*static_cast<const T_Assoc*>(assocp), func);
    }
    static void addrs(Leaves& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        get(&var.get);
        *arrayr++ = VlDvsArray{&var.assoc, sizeof(Member), size, read, write};
    }
};
/// The ordinals of the leaves of an associative array (VlDvsLeaves): their keys, read only
template <typename T_Assoc>
struct VlDvsOrdinals final {
    T_Assoc& assoc;
};
template <typename T_Assoc>
VlDvsOrdinals<T_Assoc> vlDvsOrdinals(T_Assoc& assoc) {
    return {assoc};
}
template <typename T_Assoc>
struct VlDvsVars<VlDvsOrdinals<T_Assoc>> final {
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* assocp) {
        return VlDvsFlat<T_Assoc>::count(*static_cast<const T_Assoc*>(assocp));
    }
    static void read(void* assocp, void* datap, std::size_t n) {
        const std::size_t leaves = std::min(n, size(assocp));
        for (std::size_t i = 0; i < leaves; ++i)
            static_cast<IData*>(datap)[i] = static_cast<IData>(i);
    }
    static void write(void*, const void*, std::size_t) {}
    static void addrs(VlDvsOrdinals<T_Assoc>& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var.assoc, sizeof(IData), size, read, write};
    }
};
/// The leaves of a fixed-size unpacked array (of any dimensions) in the order of a 'foreach'
/// over all its dimensions (IEEE 1800-2023 12.7.3): the leftmost dimension outermost, each
/// from its left index, so a dimension whose bit in N_Desc is set (the outermost bit 0)
/// descends: from the end of its storage
template <typename T_Value, uint64_t N_Desc>
struct VlDvsFixedOrder final {
    template <typename T_Func>
    static void each(T_Value& value, T_Func& func) {
        func(value);
    }
};
template <typename T_Elem, std::size_t N_Depth, uint64_t N_Desc>
struct VlDvsFixedOrder<VlUnpacked<T_Elem, N_Depth>, N_Desc> final {
    template <typename T_Func>
    static void each(VlUnpacked<T_Elem, N_Depth>& value, T_Func& func) {
        for (std::size_t i = 0; i < N_Depth; ++i) {
            VlDvsFixedOrder<T_Elem, (N_Desc >> 1)>::each(value[(N_Desc & 1) ? N_Depth - 1 - i : i],
                                                         func);
        }
    }
};
/// A fixed-size unpacked array (of any dimensions) of integral leaves as one problem array of
/// its leaves, in the order of a 'foreach' over it (VlDvsFixedOrder, N_Desc its descending
/// dimensions): its size is not random, so it is written in place
template <typename T_Value, uint64_t N_Desc = 0>
struct VlDvsFixed final {
    T_Value& value;
};
template <uint64_t N_Desc = 0, typename T_Value>
VlDvsFixed<T_Value, N_Desc> vlDvsFixed(T_Value& value) {
    return {value};
}
template <typename T_Value, uint64_t N_Desc>
struct VlDvsVars<VlDvsFixed<T_Value, N_Desc>> final {
    using Flat = VlDvsFlat<T_Value>;
    using Order = VlDvsFixedOrder<T_Value, N_Desc>;
    using Leaf = typename Flat::Leaf;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* valuep) {
        return Flat::count(*static_cast<const T_Value*>(valuep));
    }
    static void read(void* valuep, void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](Leaf& leaf) {
            if (i < n) static_cast<Leaf*>(datap)[i++] = leaf;
        };
        Order::each(*static_cast<T_Value*>(valuep), func);
    }
    static void write(void* valuep, const void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](Leaf& leaf) {
            if (i < n) leaf = static_cast<const Leaf*>(datap)[i++];
        };
        Order::each(*static_cast<T_Value*>(valuep), func);
    }
    static void addrs(VlDvsFixed<T_Value, N_Desc>& var, void**&, VlDvsArray*& arrayr,
                      VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var.value, sizeof(Leaf), size, read, write};
    }
};
/// A nested array (dynamic arrays, queues and fixed-size unpacked arrays of them): its leaves
/// in row-major order, in the order of a 'foreach' over all its dimensions (IEEE 1800-2023
/// 12.7.3): a fixed-size dimension whose bit in N_Desc is set (the outermost bit 0) descends,
/// so goes from the end of its storage; its rows too. Its outer size may be solved before it
/// is resized, so its first 'rows' rows are read: those past its size as a resize adds them.
template <typename T_Value, uint64_t N_Desc = 0>
struct VlDvsNest final {
    using Leaf = T_Value;
    static std::size_t size(const T_Value&) { return 0; }
    static std::size_t count(const T_Value&) { return 1; }
    static std::size_t count(const T_Value&, std::size_t) { return 1; }
    template <typename T_Func>
    static void each(T_Value& value, T_Func& func) {
        func(value);
    }
    template <typename T_Func>
    static void indices(const T_Value&, std::size_t, std::size_t, T_Func&) {}
    static std::size_t rowSize(const T_Value&, std::size_t) { return 0; }
    static void resize(T_Value&, std::size_t) {}
};
/// A dimension of a nested array (VlDvsNest), its elements of traits T_Sub; if N_Desc, a
/// fixed-size one that descends
template <typename T_Value, typename T_Sub, bool N_Desc = false>
struct VlDvsNestDim;
template <typename T_Elem, std::size_t N_MaxSize, typename T_Sub, bool N_Desc>
struct VlDvsNestDim<VlQueue<T_Elem, N_MaxSize>, T_Sub, N_Desc> VL_NOT_FINAL {
    using Value = VlQueue<T_Elem, N_MaxSize>;
    using Sub = T_Sub;
    using Leaf = typename Sub::Leaf;
    static std::size_t size(const Value& value) { return value.size(); }
    // Row i of the first 'rows': past the size, a new element
    static const T_Elem& row(const Value& value, std::size_t i) {
        static const T_Elem s_added{};
        return i < size(value) ? value.at(static_cast<int32_t>(i)) : s_added;
    }
    static std::size_t count(const Value& value) { return count(value, size(value)); }
    // The leaves of the first 'rows' rows
    static std::size_t count(const Value& value, std::size_t rows) {
        std::size_t total = 0;
        for (std::size_t i = 0; i < rows; ++i) total += Sub::count(row(value, i));
        return total;
    }
    template <typename T_Func>
    static void each(Value& value, T_Func& func) {
        for (std::size_t i = 0; i < size(value); ++i) {
            Sub::each(value.atWrite(static_cast<int32_t>(i)), func);
        }
    }
    // Call func(index) for each leaf of the first 'rows' rows, with its index in dimension
    // 'dim' (0 this one)
    template <typename T_Func>
    static void indices(const Value& value, std::size_t rows, std::size_t dim, T_Func& func) {
        for (std::size_t i = 0; i < rows; ++i) {
            const T_Elem& elem = row(value, i);
            if (dim) {
                Sub::indices(elem, Sub::size(elem), dim - 1, func);
                continue;
            }
            for (std::size_t n = Sub::count(elem); n; --n) func(static_cast<IData>(i));
        }
    }
    // The size of row i
    static std::size_t rowSize(const Value& value, std::size_t i) {
        return Sub::size(row(value, i));
    }
    static void resize(Value& value, std::size_t rows) { value.resize(rows); }
};
template <typename T_Elem, std::size_t N_Depth, typename T_Sub, bool N_Desc>
struct VlDvsNestDim<VlUnpacked<T_Elem, N_Depth>, T_Sub, N_Desc> VL_NOT_FINAL {
    using Value = VlUnpacked<T_Elem, N_Depth>;
    using Sub = T_Sub;
    using Leaf = typename Sub::Leaf;
    // The storage index of row i, in the order of a 'foreach' (VlDvsNest), its index (the
    // indices start at 0, dvsNestedUnsupported)
    static std::size_t at(std::size_t i) { return N_Desc ? N_Depth - 1 - i : i; }
    static std::size_t size(const Value&) { return N_Depth; }
    static std::size_t count(const Value& value) { return count(value, N_Depth); }
    static std::size_t count(const Value& value, std::size_t) {
        std::size_t total = 0;
        for (std::size_t i = 0; i < N_Depth; ++i) total += Sub::count(value[i]);
        return total;
    }
    template <typename T_Func>
    static void each(Value& value, T_Func& func) {
        for (std::size_t i = 0; i < N_Depth; ++i) Sub::each(value[at(i)], func);
    }
    template <typename T_Func>
    static void indices(const Value& value, std::size_t, std::size_t dim, T_Func& func) {
        for (std::size_t i = 0; i < N_Depth; ++i) {
            const T_Elem& elem = value[at(i)];
            if (dim) {
                Sub::indices(elem, Sub::size(elem), dim - 1, func);
                continue;
            }
            for (std::size_t n = Sub::count(elem); n; --n) func(static_cast<IData>(at(i)));
        }
    }
    static std::size_t rowSize(const Value& value, std::size_t i) {
        return i < N_Depth ? Sub::size(value[at(i)]) : 0;
    }
    static void resize(Value&, std::size_t) {}
};
template <typename T_Elem, std::size_t N_MaxSize, uint64_t N_Desc>
struct VlDvsNest<VlQueue<T_Elem, N_MaxSize>, N_Desc> final
    : VlDvsNestDim<VlQueue<T_Elem, N_MaxSize>, VlDvsNest<T_Elem, (N_Desc >> 1)>> {};
template <typename T_Elem, std::size_t N_Depth, uint64_t N_Desc>
struct VlDvsNest<VlUnpacked<T_Elem, N_Depth>, N_Desc> final
    : VlDvsNestDim<VlUnpacked<T_Elem, N_Depth>, VlDvsNest<T_Elem, (N_Desc >> 1)>,
                   (N_Desc & 1) != 0> {};
/// The elements of a dimension of a nested array reached through a member of unpacked structs
/// ('q[i].m[j]'): the member, through 'get' (Elem& -> member&, a static copy, VlDvsNestVia),
/// of traits T_Sub
template <typename T_Elem, typename T_Get, typename T_Sub>
struct VlDvsNestMember final {
    static_assert(std::is_empty<T_Get>::value, "VlDvsNestVia accessor has no captures");
    using Leaf = typename T_Sub::Leaf;
    static T_Get& get(const T_Get* initp = nullptr) {
        static T_Get s_get{*initp};  // Initialized by vlDvsNestVia, before any use
        return s_get;
    }
    static std::size_t size(const T_Elem& value) { return T_Sub::size(get()(value)); }
    static std::size_t count(const T_Elem& value) { return T_Sub::count(get()(value)); }
    static std::size_t count(const T_Elem& value, std::size_t rows) {
        return T_Sub::count(get()(value), rows);
    }
    template <typename T_Func>
    static void each(T_Elem& value, T_Func& func) {
        T_Sub::each(get()(value), func);
    }
    template <typename T_Func>
    static void indices(const T_Elem& value, std::size_t rows, std::size_t dim, T_Func& func) {
        T_Sub::indices(get()(value), rows, dim, func);
    }
    static std::size_t rowSize(const T_Elem& value, std::size_t i) {
        return T_Sub::rowSize(get()(value), i);
    }
    static void resize(T_Elem& value, std::size_t rows) { T_Sub::resize(get()(value), rows); }
};
/// No member between a dimension of a nested array and the next (VlDvsNestVia)
struct VlDvsNoVia final {};
template <typename T_Value>
struct VlDvsNestElem;
template <typename T_Elem, std::size_t N_MaxSize>
struct VlDvsNestElem<VlQueue<T_Elem, N_MaxSize>> final {
    using type = T_Elem;
};
template <typename T_Elem, std::size_t N_Depth>
struct VlDvsNestElem<VlUnpacked<T_Elem, N_Depth>> final {
    using type = T_Elem;
};
/// The traits of a nested array of T_Value whose dimensions are reached through members of
/// unpacked structs: per dimension, the member of its elements that is the next, or VlDvsNoVia;
/// N_Desc its descending dimensions (VlDvsNest)
template <typename T_Value, uint64_t N_Desc, typename... T_Vias>
struct VlDvsNestPath;
// The last dimension: no member left to go through
template <typename T_Value, uint64_t N_Desc>
struct VlDvsNestPath<T_Value, N_Desc> final {
    using Traits = VlDvsNest<T_Value, N_Desc>;
    static void init() {}
};
template <typename T_Elem, uint64_t N_Desc, typename T_Via, typename... T_Rest>
struct VlDvsNestStep final {
    using Member =
        typename std::decay<decltype(std::declval<T_Via&>()(std::declval<T_Elem&>()))>::type;
    using Next = VlDvsNestPath<Member, N_Desc, T_Rest...>;
    using Traits = VlDvsNestMember<T_Elem, T_Via, typename Next::Traits>;
    static void init(const T_Via& via, const T_Rest&... rest) {
        Traits::get(&via);
        Next::init(rest...);
    }
};
template <typename T_Elem, uint64_t N_Desc, typename... T_Rest>
struct VlDvsNestStep<T_Elem, N_Desc, VlDvsNoVia, T_Rest...> final {
    using Next = VlDvsNestPath<T_Elem, N_Desc, T_Rest...>;
    using Traits = typename Next::Traits;
    static void init(const VlDvsNoVia&, const T_Rest&... rest) { Next::init(rest...); }
};
template <typename T_Value, uint64_t N_Desc, typename T_Via, typename... T_Rest>
struct VlDvsNestPath<T_Value, N_Desc, T_Via, T_Rest...> final {
    using Step
        = VlDvsNestStep<typename VlDvsNestElem<T_Value>::type, (N_Desc >> 1), T_Via, T_Rest...>;
    using Traits = VlDvsNestDim<T_Value, typename Step::Traits, (N_Desc & 1) != 0>;
    static void init(const T_Via& via, const T_Rest&... rest) { Step::init(via, rest...); }
};
/// A nested array reached through members of unpacked structs, or with a descending dimension
/// (N_Desc, VlDvsNest), of traits T_Traits: passed to vlDvsNested, vlDvsNestIndex,
/// vlDvsNestRows and vlDvsNestOuter in place of the array
template <typename T_Value, typename T_Traits>
struct VlDvsNestVia final {
    T_Value& value;
};
template <uint64_t N_Desc = 0, typename T_Value, typename... T_Vias>
VlDvsNestVia<T_Value, typename VlDvsNestPath<T_Value, N_Desc, T_Vias...>::Traits>
vlDvsNestVia(T_Value& value, const T_Vias&... vias) {
    VlDvsNestPath<T_Value, N_Desc, T_Vias...>::init(vias...);
    return {value};
}
/// The leaves of a nested array (VlDvsNest), read and written through 'get' (Leaf& -> leaf or
/// member&): a problem array, sized from its outer size
template <typename T_Nest, typename T_Get, typename T_Traits = VlDvsNest<T_Nest>>
struct VlDvsNested final {
    T_Nest& nest;
    T_Get get;
};
template <typename T_Nest, typename T_Get>
VlDvsNested<T_Nest, T_Get> vlDvsNested(T_Nest& nest, T_Get get) {
    return {nest, get};
}
template <typename T_Nest, typename T_Traits, typename T_Get>
VlDvsNested<T_Nest, T_Get, T_Traits> vlDvsNested(VlDvsNestVia<T_Nest, T_Traits> via, T_Get get) {
    return {via.value, get};
}
template <typename T_Nest, typename T_Get, typename T_Traits>
struct VlDvsVars<VlDvsNested<T_Nest, T_Get, T_Traits>> final {
    // As VlDvsField: the array is the nested array, the accessor a static copy
    using Nest = T_Traits;
    using Member = typename std::decay<decltype(std::declval<T_Get>()(
        std::declval<typename Nest::Leaf&>()))>::type;
    static_assert(std::is_empty<T_Get>::value, "VlDvsNested accessor has no captures");
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static T_Get& get(const T_Get* initp = nullptr) {
        static T_Get s_get{*initp};  // Initialized by addrs, before any read or write
        return s_get;
    }
    static std::size_t size(const void* nestp) {
        return Nest::count(*static_cast<const T_Nest*>(nestp));
    }
    static std::size_t derived(const void* nestp, std::size_t rows) {
        return Nest::count(*static_cast<const T_Nest*>(nestp), rows);
    }
    // The leaves of new rows read as 0 (the buffer is cleared)
    static void read(void* nestp, void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](typename Nest::Leaf& leaf) {
            if (i < n) static_cast<Member*>(datap)[i++] = get()(leaf);
        };
        Nest::each(*static_cast<T_Nest*>(nestp), func);
    }
    // In place, after the outer size is written (VlDvsNestOuter)
    static void write(void* nestp, const void* datap, std::size_t n) {
        std::size_t i = 0;
        auto func = [&](typename Nest::Leaf& leaf) {
            if (i < n) get()(leaf) = static_cast<const Member*>(datap)[i++];
        };
        Nest::each(*static_cast<T_Nest*>(nestp), func);
    }
    static void addrs(VlDvsNested<T_Nest, T_Get, T_Traits>& var, void**&, VlDvsArray*& arrayr,
                      VlDvsSlot*&) {
        get(&var.get);
        *arrayr++ = VlDvsArray{&var.nest, sizeof(Member), size, read, write, derived};
    }
};
/// The index of each leaf of a nested array (VlDvsNest) in its dimension N_Dim, read only
template <std::size_t N_Dim, typename T_Nest, typename T_Traits = VlDvsNest<T_Nest>>
struct VlDvsNestIndex final {
    T_Nest& nest;
};
template <std::size_t N_Dim, typename T_Nest>
VlDvsNestIndex<N_Dim, T_Nest> vlDvsNestIndex(T_Nest& nest) {
    return {nest};
}
template <std::size_t N_Dim, typename T_Nest, typename T_Traits>
VlDvsNestIndex<N_Dim, T_Nest, T_Traits> vlDvsNestIndex(VlDvsNestVia<T_Nest, T_Traits> via) {
    return {via.value};
}
template <std::size_t N_Dim, typename T_Nest, typename T_Traits>
struct VlDvsVars<VlDvsNestIndex<N_Dim, T_Nest, T_Traits>> final {
    using Nest = T_Traits;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* nestp) {
        return Nest::count(*static_cast<const T_Nest*>(nestp));
    }
    static std::size_t derived(const void* nestp, std::size_t rows) {
        return Nest::count(*static_cast<const T_Nest*>(nestp), rows);
    }
    // Of the leaves of the rows its outer size leaves, new rows' included
    static void read(void* nestp, void* datap, std::size_t n) {
        const T_Nest& nest = *static_cast<const T_Nest*>(nestp);
        // New rows, until their leaves are n (as their sizes are, if their leaves are none)
        const std::size_t size = Nest::size(nest);
        std::size_t rows = size;
        while (Nest::count(nest, rows) < n && rows < size + n) ++rows;
        std::size_t i = 0;
        auto func = [&](IData index) {
            if (i < n) static_cast<IData*>(datap)[i++] = index;
        };
        Nest::indices(nest, rows, N_Dim, func);
    }
    static void write(void*, const void*, std::size_t) {}
    static void addrs(VlDvsNestIndex<N_Dim, T_Nest, T_Traits>& var, void**&, VlDvsArray*& arrayr,
                      VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var.nest, sizeof(IData), size, read, write, derived};
    }
};
/// The size of each row of a nested array (VlDvsNest), read only: a problem array of its
/// outer size
template <typename T_Nest, typename T_Traits = VlDvsNest<T_Nest>>
struct VlDvsNestRows final {
    T_Nest& nest;
};
template <typename T_Nest>
VlDvsNestRows<T_Nest> vlDvsNestRows(T_Nest& nest) {
    return {nest};
}
template <typename T_Nest, typename T_Traits>
VlDvsNestRows<T_Nest, T_Traits> vlDvsNestRows(VlDvsNestVia<T_Nest, T_Traits> via) {
    return {via.value};
}
template <typename T_Nest, typename T_Traits>
struct VlDvsVars<VlDvsNestRows<T_Nest, T_Traits>> final {
    using Nest = T_Traits;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* nestp) {
        return Nest::size(*static_cast<const T_Nest*>(nestp));
    }
    static std::size_t derived(const void*, std::size_t rows) { return rows; }
    static void read(void* nestp, void* datap, std::size_t n) {
        const T_Nest& nest = *static_cast<const T_Nest*>(nestp);
        for (std::size_t i = 0; i < n; ++i) {
            static_cast<IData*>(datap)[i] = static_cast<IData>(Nest::rowSize(nest, i));
        }
    }
    static void write(void*, const void*, std::size_t) {}
    static void addrs(VlDvsNestRows<T_Nest, T_Traits>& var, void**&, VlDvsArray*& arrayr,
                      VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var.nest, sizeof(IData), size, read, write, derived};
    }
};
/// The outer size of a nested array (VlDvsNest) whose size() is constrained: a problem array
/// whose elements are not read; written first, resizing it at the back (IEEE 1800-2023 18.4)
template <typename T_Nest, typename T_Traits = VlDvsNest<T_Nest>>
struct VlDvsNestOuter final {
    T_Nest& nest;
};
template <typename T_Nest>
VlDvsNestOuter<T_Nest> vlDvsNestOuter(T_Nest& nest) {
    return {nest};
}
template <typename T_Nest, typename T_Traits>
VlDvsNestOuter<T_Nest, T_Traits> vlDvsNestOuter(VlDvsNestVia<T_Nest, T_Traits> via) {
    return {via.value};
}
template <typename T_Nest, typename T_Traits>
struct VlDvsVars<VlDvsNestOuter<T_Nest, T_Traits>> final {
    using Nest = T_Traits;
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static std::size_t size(const void* nestp) {
        return Nest::size(*static_cast<const T_Nest*>(nestp));
    }
    static void read(void*, void*, std::size_t) {}
    static void write(void* nestp, const void*, std::size_t n) {
        T_Nest& nest = *static_cast<T_Nest*>(nestp);
        if (n != Nest::size(nest)) Nest::resize(nest, n);
    }
    static void addrs(VlDvsNestOuter<T_Nest, T_Traits>& var, void**&, VlDvsArray*& arrayr,
                      VlDvsSlot*&) {
        *arrayr++ = VlDvsArray{&var.nest, sizeof(CData), size, read, write, nullptr, true};
    }
};
/// A member of the elements of a dynamic array or queue of unpacked structs, read and written
/// through 'get' (Elem& -> member&): an argument of its own, a problem array
template <typename T_Queue, typename T_Get>
struct VlDvsField final {
    T_Queue& queue;
    T_Get get;
};
template <typename T_Queue, typename T_Get>
VlDvsField<T_Queue, T_Get> vlDvsField(T_Queue& queue, T_Get get) {
    return {queue, get};
}
template <typename T_Elem, std::size_t N_MaxSize, typename T_Get>
struct VlDvsVars<VlDvsField<VlQueue<T_Elem, N_MaxSize>, T_Get>> final {
    // The array is the queue: the field is a temporary, while a part outlives the call
    // adding it. Its 'get' has no state, so one copy serves every call.
    using Queue = VlQueue<T_Elem, N_MaxSize>;
    using Field = VlDvsField<Queue, T_Get>;
    using Member =
        typename std::decay<decltype(std::declval<T_Get>()(std::declval<T_Elem&>()))>::type;
    static_assert(std::is_empty<T_Get>::value, "VlDvsField accessor has no captures");
    static constexpr std::size_t count = 0;
    static constexpr std::size_t arrays = 1;
    static constexpr std::size_t slots = 0;
    static T_Get& get(const T_Get* initp = nullptr) {
        static T_Get s_get{*initp};  // Initialized by addrs, before any read or write
        return s_get;
    }
    static std::size_t size(const void* queuep) {
        return static_cast<const Queue*>(queuep)->size();
    }
    static void read(void* queuep, void* datap, std::size_t n) {
        Queue& queue = *static_cast<Queue*>(queuep);
        for (std::size_t i = 0; i < n && i < static_cast<std::size_t>(queue.size()); ++i) {
            static_cast<Member*>(datap)[i] = get()(queue.atWrite(i));
        }
    }
    static void write(void* queuep, const void* datap, std::size_t n) {
        Queue& queue = *static_cast<Queue*>(queuep);
        if (n != static_cast<std::size_t>(queue.size())) queue.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            get()(queue.atWrite(i)) = static_cast<const Member*>(datap)[i];
        }
    }
    static void addrs(Field& var, void**&, VlDvsArray*& arrayr, VlDvsSlot*&) {
        get(&var.get);
        *arrayr++ = VlDvsArray{&var.queue, sizeof(Member), size, read, write};
    }
};
template <typename... T_Vars>
constexpr std::size_t vlDvsCount() {
    const std::size_t counts[] = {0, VlDvsVars<typename std::decay<T_Vars>::type>::count...};
    std::size_t total = 0;
    for (const std::size_t count : counts) total += count;
    return total;
}
template <typename... T_Vars>
constexpr std::size_t vlDvsArrays() {
    const std::size_t counts[] = {0, VlDvsVars<typename std::decay<T_Vars>::type>::arrays...};
    std::size_t total = 0;
    for (const std::size_t count : counts) total += count;
    return total;
}
template <typename... T_Vars>
constexpr std::size_t vlDvsSlots() {
    const std::size_t counts[] = {0, VlDvsVars<typename std::decay<T_Vars>::type>::slots...};
    std::size_t total = 0;
    for (const std::size_t count : counts) total += count;
    return total;
}

/// Solve the problem of a randomize site, see VlDvsSite::solve
template <typename... T_Vars>
bool vlDvsSolve(VlRNG& rng, VlDvsRandc* randcp, const char* text, T_Vars&&... vars) {
    // An entry per variable, or per 32-bit word of one wider than 64 bits
    constexpr std::size_t nVars = vlDvsCount<T_Vars...>();
    static_assert(vlDvsSlots<T_Vars...>() == 0, "No slots");
    constexpr std::size_t nArrays = vlDvsArrays<T_Vars...>();
    void* varps[nVars + 1];  // + 1: no zero-length arrays
    void** varpr = varps;
    VlDvsArray arrays[nArrays + 1];
    VlDvsArray* arrayr = arrays;
    VlDvsSlot* slotr = nullptr;
    // Braced initializers are evaluated in order, so arguments fill varps and arrays in order
    (void)std::initializer_list<int>{
        (VlDvsVars<typename std::decay<T_Vars>::type>::addrs(vars, varpr, arrayr, slotr), 0)...};
    return VlDvsSite::solve(rng, text, varps, nVars, arrays, nArrays, randcp);
}
template <typename... T_Vars>
bool VL_DVS_SOLVE_RNG(VlRNG& rng, const char* text, T_Vars&&... vars) {
    return vlDvsSolve(rng, nullptr, text, vars...);
}

/// Solve the problem of a randomize site of a class, using the RNG of the object
#define VL_DVS_SOLVE(...) VL_DVS_SOLVE_RNG(__Vm_rng, __VA_ARGS__)
/// Solve the problem of a randomize site of a class with randc variables, keeping the randc
/// cycles of the object in 'randc' (VlDvsRandc), using the RNG of the object
#define VL_DVS_SOLVE_RANDC(randc, ...) vlDvsSolve(__Vm_rng, &(randc), __VA_ARGS__)

/// Solve the problem of a std::randomize() with {...} site, seeded from the generator of
/// std::randomize() 'stdrand'
template <typename... T_Vars>
bool VL_DVS_SOLVE_STD(VlStdRandomizer& stdrand, const char* text, T_Vars&&... vars) {
    QData seed;
    stdrand.basicStdRandomization(seed, VL_QUADSIZE);
    VlRNG rng{seed};
    return VL_DVS_SOLVE_RNG(rng, text, vars...);
}

/// Add the part of the object at objp, see VlDvsParts::add; the arguments are its variables
/// (but its imports), arrays and slots
template <typename... T_Vars>
bool vlDvsAddPart(const void* objp, const char* text, QData inactive, T_Vars&&... vars) {
    constexpr std::size_t nVars = vlDvsCount<T_Vars...>();
    constexpr std::size_t nArrays = vlDvsArrays<T_Vars...>();
    constexpr std::size_t nSlots = vlDvsSlots<T_Vars...>();
    void* varps[nVars + 1];  // + 1: no zero-length arrays
    void** varpr = varps;
    VlDvsArray arrays[nArrays + 1];
    VlDvsArray* arrayr = arrays;
    VlDvsSlot slots[nSlots + 1];
    VlDvsSlot* slotr = slots;
    (void)std::initializer_list<int>{
        (VlDvsVars<typename std::decay<T_Vars>::type>::addrs(vars, varpr, arrayr, slotr), 0)...};
    return VlDvsParts::add(objp, text, inactive, varps, nVars, arrays, nArrays, slots, nSlots);
}

/// Add the part of the object 'self', see vlDvsAddPart
template <typename T_Class, typename... T_Vars>
bool VL_DVS_PART(const char* text, const VlClassRef<T_Class>& self, QData inactive,
                 T_Vars&&... vars) {
    return vlDvsAddPart(dynamic_cast<const void*>(self.operator->()), text, inactive, vars...);
}

/// Add the site part of a randomize() with {...} on the object 'target', its slot 0, see
/// vlDvsAddPart. Its site is its identity, as it is no object. Its other slots are the slot
/// arrays of the object it iterates, inactive: the object's own reach their objects.
template <typename T_Class, typename... T_Vars>
void VL_DVS_SITE_PART(const char* text, const VlClassRef<T_Class>& target, T_Vars&&... vars) {
    VlClassRef<T_Class> slot = target;
    vlDvsAddPart(text, text, ~QData{1}, slot, vars...);
}

/// Start a solve of the parts of objects, see VlDvsParts::begin
#define VL_DVS_PARTS_BEGIN() VlDvsParts::begin()
/// Solve the parts added since VL_DVS_PARTS_BEGIN, using the RNG of the object
#define VL_DVS_SOLVE_PARTS() VlDvsParts::solve(__Vm_rng)

#endif  // Guard
