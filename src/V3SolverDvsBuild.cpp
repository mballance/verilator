// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: dv-solve constraint solver back-end: problem builder
//
// Code available from: https://verilator.org
//
//*************************************************************************
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of either the GNU Lesser General Public License Version 3
// or the Perl Artistic License Version 2.0.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0
//
//*************************************************************************
// V3SolverDvsBuild's Transformations:
//
// Builds the dv-solve problem of one randomize site with the dv-solve writer
// library, after V3SolverDvsCheck has accepted the site, and emits the call
// that solves it (see V3SolverDvs.cpp).
//
// The problem is EXPLICIT: V3Width has fixed every width and signedness, so
// each Verilator operator maps to one dv-solve operator over operands that
// already have its width. dv-solve takes the signedness of an operator from
// its operands, so the builder tracks the signedness of each expression it
// builds, and makes the operands of an operator agree: a full-width extract
// reads a signed value as unsigned, and a cast of the same width (dv-solve's
// conversion of an EXPLICIT problem) reads an unsigned value as signed.
//
// Problem variables, numbered in the order they are met:
//  * RAND: a random variable of the site, passed by reference. A random
//    unpacked array is one per element, numbered in storage order, and is
//    passed as one argument. A packed value wider than 64 bits (a vector or a
//    packed struct) is one per 32-bit word, least significant first, as
//    VlWide stores it; it is read through bit selects at constant positions,
//    which select from its words. Where the constraints read such a value
//    otherwise (whole, an element of a dynamic array of them, a wide operand or
//    expression), every value wider than 64 bits of the site is one variable
//    instead, passed as its words (DVS_REF_WORDS), and dv-solve solves the
//    problem on its bit-blast engine (dvsWideSite). That engine takes no soft
//    constraints, 'dist' or randc variables, so a site with them, and the part
//    of a class (whose layout is fixed), keep the words: a whole read is the
//    concatenation of its words (as is a STATE value wider than 64 bits, of
//    STATE words), and dv-solve narrows each expression over 64 bits to one of
//    64 bits or less; dvs_problem_validate refuses one it cannot narrow
//    (reported when the problem is validated). V3SolverDvsCheck reports a
//    whole read in the part of a class, and the reads that need one variable
//    (a 'dist' of it, 'unique', an element of a dynamic array). For a
//    randomize(null) site they are STATE instead, so they are checked, not
//    solved. One with a rand_mode() bit is
//    still RAND, constrained to its value before the call (a STATE copy)
//    while the bit is off, so randomize(args) needs nothing more.
//    A random unpacked struct is one per element of each of its rand members
//    (recursively, through unpacked structs and fixed-size arrays of them, one
//    of type real left out), and of each member the constraints read, rand or
//    not (as the SMT back-end), in declaration order. Each such member is an
//    argument of its own (an unpacked array of them, of each element's). They
//    are not exports of the part of a class (isLayoutVar).
//  * STATE: each maximal sub-expression that does not depend on a random
//    variable (AstNodeExpr::user1() clear, as marked by the front end), other
//    than a constant expression (folded by V3Const), and the constraint_mode()
//    bit of each block that has one. It is evaluated into a local of the
//    function before the call, and the local is passed by reference. A
//    variable read directly is one STATE variable however often it is read.
//  * The enable of a block is applied as 'en -> c' to each of its items, as
//    are the conditions of 'if' constraints.
//  * A random variable that another site's constraints named is solved at
//    every class site, since __VBasicRand skips it (AstVar::user3()).
//
// A random fixed-size unpacked array of integral leaves of at most 64 bits, not
// randc and without a rand_mode() bit, is a problem array of its leaves in the
// order of a 'foreach' over all its dimensions (IEEE 1800-2023 12.7.3: the
// leftmost dimension outermost, each from its left index, so a descending one
// from the end of its storage), of the array's size (not random), passed as a
// view of the variable (vlDvsFixed), when every read of it can be so
// (FixedScan): a leaf, a 'foreach' over all its dimensions, a reduction or
// 'inside' set over one of one dimension, an unguarded 'unique' of it whole,
// and 'solve before' of it whole or of a leaf at constant indices. A 'foreach'
// over it is a dv-solve foreach over its leaves, each loop variable its leaf's
// index in its dimension (low index + k, k = (idx / stride) % size; left index
// - k if the dimension descends); a leaf at the loop variables is the leaf of
// the loop, one at other indices the leaf at that index (0 out of range, as
// below; of several dimensions, each a constant or the loop variable of its
// dimension). Its body has no 'dist', 'unique', 'solve before' or function of
// bits, and reads the loop variables only through operators and indices of such
// arrays. Not in the part of a class, whose layout exports each leaf, nor for
// randomize(null) or a site solved on the bit-blast engine.
//
// Any other 'foreach' is unrolled over the declared indices of the array (or the
// bits of a vector), and any other fixed-size array is a variable per leaf. While
// it is unrolled, a sub-expression that reads a loop variable is built from a
// copy with the loop variables replaced by their values, so element indices are
// constants.
// An element at an index out of range reads 0, as an out-of-range read does
// (IEEE 1800-2023 7.4.6), so 'i > 0 -> a[i] > a[i - 1]' needs no special case;
// so does a bit past the end of a vector (11.5.1).
// An index that is not a constant (random, or read before the call) selects
// with a choice over the elements, 0 if none matches.
//
// Soft constraints are numbered in the order they are added, each later one
// more important (IEEE 1800-2023 18.5.13.1). An unrolled 'foreach' goes from
// the left index to the right one (12.7.3), so a later iteration's are later.
// One in the body of a dv-solve foreach is one soft constraint of the body;
// the problem then has dv-solve's soft-iter flag, with which each instance has
// a priority of its own, in iteration order, at the place of the body's
// numbers: the order of the 'foreach' unrolled.
//
// An array reduction (sum, product, and, or, xor) folds the elements of a
// random array, or the 'with' expression built once per element, with 'item'
// the element and 'item.index' its index (IEEE 1800-2023 7.12.3). An array
// in an 'inside' set is the OR reduction of 'item == x' (11.4.13); a fixed-size
// one read before the call is one STATE variable per element.
//
// A dynamic array or queue is a problem array: its size is given on each
// call, so its constraints are written once, over a loop index, and dv-solve
// instantiates them for the sizes of the call. A 'foreach' over it is a
// dv-solve foreach, an element is an element at an index expression, and a
// reduction over it a dv-solve reduction. Within a 'foreach' over it, its
// size() is a state value (IEEE 1800-2023 18.5.8.1); read anywhere else, its
// size is random, and dv-solve solves it, with the constraints that read no
// element, before the elements. An array whose size is not constrained is not
// resized (18.4). A random one is passed by reference; any other is copied
// into a local before the call.
// A random one of unpacked structs is a problem array per rand member, all of
// its size: 'q[i].m' is element i of member m's, and 'solve before' of it
// orders that whole array. Each is passed as a view of the queue
// (vlDvsField), whose accessor is a StructSel so V3Name renames the member.
// One that is not random, of unpacked structs or of class handles, is copied
// the same way, a STATE array per integral member (of class handles, per
// member its constraints read, through a MemberRef).
// A 'dist' with constant values and weights, and no guard, is a dv-solve dist
// as is. Under a guard (the conditions of 'if' constraints and the enable of
// its block), or reading values or weights before the call, it is a record
// dv-solve evaluates on each call: the first added whose guard holds is used.
// Its values and weights may also read random variables other than its own:
// dv-solve solves those first, in a solve-order stage before the target's, and
// refuses a 'dist' it cannot order so (reported when the problem is validated).
// Its values are also a hard constraint, guarded; with all weights 0 neither
// applies (as the SMT back-end). An implication ending in a 'dist' ('c -> x dist
// {...}') is a 'dist' under its conditions.
// A 'dist' of an expression (a bit select, a member of a packed struct, an
// import, a conditional...), or under a condition that depends on a random
// variable, which dv-solve does not draw, is drawn through a new variable that
// selects one of its items: the variable has a dv-solve dist over the indices of
// the items, with their weights (a ':=' range's times its size); the target is
// in the values of the item selected, a hard constraint under the guards; and
// the variable is solved first (stage 1 of the solve order, the 'solve before'
// stages after it), so it is chosen among the items that leave the constraints
// satisfiable (IEEE 1800-2023 18.5.3); its values and weights are read before
// the call, as a random variable read is not solved before that stage. In a
// 'foreach' over a dynamic array, where there is no such variable per element,
// only a 'dist' with one item of a positive weight is supported: its values, as
// a hard constraint.
//
// An associative array is a problem array of its elements in key order, and a
// STATE one of their keys; it is not resized. In a 'foreach' over it the loop
// variable is the key, and 'a[i]' the element; 'a[k]' with any other key is
// an OR over the elements of each one's value if its key is k, 0 if none.
//
// A nested array (dynamic arrays, queues and fixed-size unpacked arrays of
// them, one dimension dynamic at least) is a problem array of its leaves in
// row-major order, a descending fixed-size dimension from the end of its storage
// so that this is the order of a 'foreach' (one per rand member of unpacked
// structs), and STATE ones of
// each leaf's index in each dimension and of the size of each row (Nested). A
// 'foreach' over all its dimensions is a dv-solve foreach over the leaves,
// each loop variable the leaf's index; over its first, one over the rows (the
// loop variable the last index less the loop index, if that descends). The
// leaf at the loop's indices is the leaf of the loop; at any other indices, an
// OR over the leaves of each one's value if its indices are those, 0 if none.
// Its size() outside a 'foreach' over it is the size of a RAND array of its
// outer size, from which the call sizes the others after the size phase. The
// size of a row is a state value, as the SMT back-end reads it (V3SolverDvs).
//
// The part of a class (DvsSite::part) is the problem of its own constraint
// blocks, for a solve across objects (IEEE 1800-2023 18.5.8):
//  * Its slots are its rand class-handle members, an array of them one per
//    element (dvsSlots). An element is selected by a constant or a 'foreach'
//    index, so a path names one slot. A dynamic array or queue of them is one
//    slot, a dv-solve slot array: a 'foreach' over it is instantiated by
//    dv-solve once per element of the call, an import through its element
//    names the element by a constant or the loop level, 'q[i] != null' is the
//    element's bit, and its size() a size (random outside a 'foreach' over it).
//    A site part iterates the object's array through a mirror, a slot array of
//    its own passed the same queue. An associative array of handles, or an array
//    of arrays of them with a dynamic dimension, is one slot array of its leaves
//    (vlDvsHandles), not resized; the constraints read its objects through the
//    hidden slots V3SolverDvs adds (handles and queues of them, set before the
//    part is registered: V3SolverDvs hideHandles()).
//  * A randc variable of the part is RAND: as one handle of the class solves the
//    parts of all its objects, each object keeps the values of its cycle
//    (VlDvsRandcHist), a STATE array the variable is not in (addRandcHists()).
//  * Its exports are its random variables (each element of an unpacked
//    array), in the class's layout: the base class's layout, then the class's
//    own members in declaration order, so the layout of a class is a prefix
//    of that of a class derived from it. Dynamic arrays, and variables the
//    builder cannot solve, are not in the layout.
//  * A random variable of an object reached through rand handles ('s.t.x')
//    is an import: a problem variable bound to the slot path and to the index
//    of the variable in the layout of the declared class of the last handle.
//  * Its array exports are the dynamic arrays and queues of scalars of the
//    class that another object's constraints read (V3SolverDvs finds them
//    before lowering), in its array layout: the base class's, then the class's
//    own in declaration order, so again a prefix. Such an array of an object
//    reached through rand handles ('s.q'), or in a site part of the object
//    randomized, is an import array: a problem array bound to the slot path and
//    to the array's index in that layout, passed no argument. Its size() read
//    outside a 'foreach' over it makes the exporter's size random; dv-solve
//    resizes the exporter's array. An exporter's rand_mode() off holds its size.
//  * Its STATE values are evaluated into members of the class rather than
//    locals, as the part is registered by its __Vdvs_part method and solved
//    after it returns (VL_DVS_PART, verilated_solver_dvs.h). A comparison of
//    handles ('s != null') is a STATE value, so a guard of a read through a
//    null handle is one dv-solve sees.
//
// The problem is emitted in dv-solve's text form (dvs_problem_write_text), a
// string literal the runtime parses on the first solve of the site. Besides
// the problem it holds the names of the variables and arrays, the site's
// files, and the location and source text of each of the user's constraints,
// which the runtime reports an unsatisfied problem with. The text is parsed
// back here, and must give a problem that validates and prints the same text.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#ifdef HAVE_DV_SOLVE

#include "V3Const.h"
#include "V3File.h"
#include "V3SolverBackend.h"
#include "V3SolverDvs.h"
#include "V3SolverDvsBuild.h"
#include "V3Stats.h"

#include <limits>
#include <map>
#include <set>

#include <dv_solve/dv_solve.h>  // DVS_HAS_*
#include <dv_solve/dvs_writer.h>

#if !defined(DVS_HAS_REF_WORDS) || !defined(DVS_HAS_DIST_RAND_READS) \
    || !defined(DVS_TEXT_VERSION) || !defined(DVS_HAS_HANDLE_VAR)
#error "dv-solve is too old: Verilator needs the DVS_HAS_* above and DVS_TEXT_VERSION"
#endif

namespace {

#ifndef DVS_HAS_MANY_SOFTS
// Most soft constraints an older dv-solve solves: its active set was a 64-bit mask
static constexpr size_t DVS_MAX_SOFTS = 64;
#endif
// Priority of the first soft constraint; each later one takes the next lower number, so
// is more important (IEEE 1800-2023 18.5.13; dv-solve's priority 0 is the highest)
static constexpr uint32_t DVS_FIRST_SOFT = 0xFFFFFFFF;
#ifndef DVS_HAS_SOLVE_BEFORE
// Most solve-before stages, set_var_order() takes a uint8_t
static constexpr uint32_t DVS_MAX_STAGE = 255;
#endif
// Most slots of a part: their states are passed as a 64-bit mask
static constexpr size_t DVS_MAX_SLOTS = 64;
// Variable and array information: the width, and these flags
static constexpr uint32_t DVS_INFO_SIGNED = 1U << 31;
static constexpr uint32_t DVS_INFO_IMPORT = 1U << 30;  // An import: no argument
static constexpr uint32_t DVS_INFO_WIDTH = DVS_INFO_IMPORT - 1;

// A problem array: a dynamic array or queue, or an associative array (its elements in key
// order, and their keys)
bool isDynArray(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    return VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, QueueDType)
           || VN_IS(dtypep, AssocArrayDType);
}
// Whether varp is in the layout of the part of its class (exported)
bool isLayoutVar(const AstVar* varp) {
    return varp->rand().isRandomizable() && !isDynArray(varp->dtypep())
           && !dvsNestedDims(varp->dtypep()) && !dvsUnpackedStructp(varp->dtypep())
           && dvsRandVarUnsupported(varp, true).empty();
}

// Whether the constraints of the site read a value wider than 64 bits other than through
// bit selects of a random variable (or a member of one): a wide operand or expression, or a
// dynamic array of wide elements ('solve before' reads none)
bool readsWide(const DvsSite& site) {
    for (const DvsSite::Block& block : site.blocks) {
        for (AstNode* itemp = block.itemsp; itemp; itemp = itemp->nextp()) {
            if (VN_IS(itemp, ConstraintBefore)) continue;
            std::set<const AstNode*> selected;  // Values read through bit selects
            itemp->foreach([&](const AstSel* selp) {
                for (const AstNode* fromp = selp->fromp();;) {
                    if (const AstArraySel* const arraySelp = VN_CAST(fromp, ArraySel)) {
                        selected.insert(fromp);
                        fromp = arraySelp->fromp();
                    } else if (const AstStructSel* const structSelp = VN_CAST(fromp, StructSel)) {
                        selected.insert(fromp);
                        fromp = structSelp->fromp();
                    } else {
                        if (VN_IS(fromp, VarRef) || VN_IS(fromp, MemberRef))
                            selected.insert(fromp);
                        break;
                    }
                }
            });
            if (itemp->exists([&](const AstNodeExpr* nodep) {
                    if (!nodep->dtypep() || selected.count(nodep)) return false;
                    const AstNodeDType* dtypep = nodep->dtypep()->skipRefp();
                    if (isDynArray(dtypep)) dtypep = dtypep->subDTypep()->skipRefp();
                    return dtypep->isIntegralOrPacked() && dtypep->width() > VL_QUADSIZE;
                })) {
                return true;
            }
        }
    }
    return false;
}

//######################################################################
// The dv-solve problem of one randomize site

class DvsProblemBuilder final {
    // TYPES
    struct Value final {  // An expression built
        dvs_expr_t expr;  // The expression
        uint32_t width;  // Its width
        bool isSigned;  // dv-solve reads it as signed
        bool isBool;  // dv-solve takes it as a condition as is
        int8_t known = -1;  // A constant: whether it is non-zero (0 or 1); else -1
    };
    struct Arg final {  // A variable passed to the solver: one problem variable per element
        AstVar* varp;  // The variable
        bool local;  // varp is a local of the function, else a member of the class
        // A member of the elements of varp, a dynamic array or queue of unpacked structs, or
        // nullptr
        // or of class handles (an AstVar of their class); or nullptr
        const AstNode* memberp = nullptr;
        // A member of varp, a value of unpacked structs (or arrays of them): the selects, of
        // a member or of an element, that reach it from varp
        struct Step final {
            const AstMemberDType* memberp;  // The member, or nullptr for an element
            uint32_t index;  // The index of the element, in storage order
            bool operator<(const Step& rhs) const {
                return memberp != rhs.memberp
                           ? std::less<const AstMemberDType*>{}(memberp, rhs.memberp)
                           : index < rhs.index;
            }
            bool operator==(const Step& rhs) const {
                return memberp == rhs.memberp && index == rhs.index;
            }
        };
        std::vector<Step> path{};
        // Of memberp, a member of fixed-size unpacked arrays: the element, in storage order
        // (its problem array is that element of each element of varp), else -1
        int32_t elem = -1;
        // varp is an associative array of leaves (dvsAssocLeaves): the problem array of its
        // leaves, or of memberp of them (VlDvsLeaves); or if ordinals, of their ordinals
        bool leaves = false;
        bool ordinals = false;
        // varp is a nested array (dvsNestedDims): which problem array of it (Nested)
        enum class Nest : uint8_t { NONE, LEAVES, INDEX, ROWS, OUTER };
        Nest nest = Nest::NONE;
        uint32_t dim = 0;  // Of Nest::INDEX, the dimension
        DvsNestVias vias{};  // Of a nested array, the members its dimensions are reached through
        bool fixed = false;  // varp is one of m_fixeds: the problem array of its leaves
    };
    // The problem arrays of a nested array (dvsNestedDims), passed through views of it
    // (VlDvsNest in verilated_solver_dvs.h). Its leaves in row-major order, as a dynamic array
    // of them is; each leaf's index in each dimension, the size of each row ('q[i].size()'),
    // STATE; and once its size() is constrained, a RAND array of its outer size, whose
    // elements are not read. The others are sized from it after the size phase: rows dropped
    // at the back, new ones as a resize makes them.
    struct Nested final {
        uint32_t rowsId;  // Of the size of each row, sized as the outer dimension
        int64_t outerId = -1;  // Of the outer size, if constrained, else -1
        std::vector<uint32_t> leafIds;  // Of the leaves, one per member of unpacked structs
        std::vector<const AstMemberDType*> members;  // Of each of leafIds, or nullptr
        std::vector<uint32_t> indexIds;  // Of each leaf's index in each dimension
        Arg arg;  // The variable passed
        bool held = false;  // A STATE copy (addNestedHold)
    };
    // A random dynamic array, queue, associative array or nested array: its variable, and
    // the path to it through members of unpacked structs and elements of fixed-size arrays
    // of them (Arg::path; empty if the variable itself, 's.q' or 'sa[1].q' else)
    using ArrayKey = std::pair<const AstVar*, std::vector<Arg::Step>>;
    // A problem array of the members of the elements of an array of unpacked structs or class
    // handles (arrayFields())
    struct Field final {
        const AstNode* memberp;  // The member: an AstMemberDType, or a member AstVar of a class
        int32_t elem;  // Of a member of fixed-size unpacked arrays, its element (Arg::elem)
    };

    // MEMBERS
    const DvsSite& m_site;  // Site being built
    AstNodeFTask* const m_funcp;  // Function the call is in
    bool m_ownVars;  // Mark random variables as owned by the solver
    dvs_builder_t* const m_builderp;  // dv-solve problem builder
    std::vector<Arg> m_args;  // Variables passed, in problem variable order
    std::vector<uint32_t> m_varInfos;  // Width and signedness of each problem variable, by id
    std::map<const AstVar*, uint32_t> m_varIds;  // First problem variable of a variable read
    // First problem variable of an import, by slot path and variable
    std::map<std::pair<std::vector<uint32_t>, const AstVar*>, uint32_t> m_importIds;
    std::map<const AstClass*, std::vector<AstVar*>> m_slots;  // Slots of each class seen
    // Export index of each variable in the layout of each class seen
    std::map<const AstClass*, std::map<const AstVar*, uint32_t>> m_layouts;
    // Export index of each array in the array layout of each class seen (arrayLayout())
    std::map<const AstClass*, std::map<const AstVar*, uint32_t>> m_arrayLayouts;
    // Problem array of an import array, by slot path and variable (importArrayId())
    std::map<std::pair<std::vector<uint32_t>, const AstVar*>, uint32_t> m_importArrayIds;
    std::set<uint32_t> m_exportedArrays;  // Class part: the arrays it exports
    std::map<const AstVar*, int64_t> m_loopValues;  // Value of each foreach loop variable
    std::map<ArrayKey, uint32_t> m_arrayIds;  // Problem array of a dynamic array read
    // Of each nested array read, or its copy, by its variable (and path) and the members
    // through which its dimensions are reached
    std::map<std::pair<ArrayKey, DvsNestVias>, Nested> m_nesteds;
    // Key array of an associative array, by its first problem array (newKeyArray)
    std::map<uint32_t, uint32_t> m_keyIds;
    std::vector<uint32_t> m_arrayInfos;  // Element width and signedness of each array, by id
    std::map<const AstVar*, uint32_t> m_loopKeys;  // Key array of each loop variable of a
                                                   // 'foreach' over an associative array
    std::map<const AstVar*, uint32_t> m_loopLevels;  // Level of each loop variable of a
                                                     // 'foreach' over a dynamic array
    std::set<const AstVar*> m_slotLoopVars;  // Those of a 'foreach' over an array of handles
    // The loop variable of a 'foreach' over the rows of a nested array whose outer dimension
    // is fixed-size and descends: its last index (the rows from it, dvsNestedDescMask)
    std::map<const AstVar*, uint32_t> m_rowsLast;
    std::vector<AstVar*> m_mirrors;  // Site part: the object's arrays of handles iterated
    struct HiddenSlot final {  // A handle selected by a state index (hiddenSlot)
        AstNodeExpr* exprp;  // The selection, foreach loop variables bound; owned
        AstVar* varp;  // The member the part's method sets to the handle
        AstVar* arrayp;  // The array of handles, whose rand_mode() is the slot's
    };
    std::vector<HiddenSlot> m_hiddenSlots;  // Class part: after the class's slots
    uint32_t m_levels = 0;  // Loop levels bound
    std::set<uint32_t> m_foreachArrays;  // Arrays of the 'foreach' over dynamic arrays around
    std::set<uint32_t> m_sizedArrays;  // Random arrays whose size() is constrained
    // Random fixed-size unpacked arrays that are a problem array of their leaves, of a constant
    // size, not a variable per leaf (FixedScan)
    std::set<const AstVar*> m_fixeds;
    struct FixedLoop final {  // A loop variable of a 'foreach' over one of m_fixeds
        const AstVar* arrayp;  // The array
        uint32_t dim;  // The dimension it iterates
        uint32_t level;  // The loop level, over the array's leaves
    };
    std::map<const AstVar*, FixedLoop> m_fixedLoops;
    // The node in m_befores of each leaf of m_fixeds that 'solve before' orders, by its array
    // and leaf (beforeKeys)
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> m_beforeLeafKeys;
    struct EnumVar final {  // A variable, or the elements of an array, of an enum type
        Value value;  // The variable, or the element at loop level 0
        const AstEnumDType* enump;  // Its type
        FileLine* flp;  // Its declaration
        int64_t arrayId;  // The array, or -1
    };
    std::vector<EnumVar> m_enumVars;  // Constrained to their values after all items
    std::vector<AstVar*> m_modeVars;  // Random variables with a rand_mode() bit, held after
                                      // all items
    bool m_soft = false;  // In a 'soft foreach': expressions are soft
    const Value* m_itemp = nullptr;  // 'item' of the 'with' expression being built
    int64_t m_itemIndex = 0;  // 'item.index' of the 'with' expression being built
    int64_t m_itemLevel = -1;  // Level of 'item.index' in a reduction over a dynamic array
    // In a reduction over one of m_fixeds: 'item.index' has its own signedness, as the
    // constant of the unrolled form has
    bool m_itemFixed = false;
    // In a reduction over one of m_fixeds that descends: its last offset from the low index, as
    // the leaves are from its end (fixedDescMask); m_itemLo is added after
    int64_t m_itemFixedLast = -1;
    // Low index of the range of the fixed-size array a reduction is over: 'item.index' is the
    // element's index, not its offset in storage (IEEE 1800-2023 7.12.4)
    int32_t m_itemLo = 0;
    // What the text form holds besides the problem (dvs_text_meta_t)
    std::vector<std::string> m_files;  // The site's files, its own first
    std::map<std::string, uint32_t> m_fileIds;  // Index of each of m_files
    struct ConsMeta final {  // Location and source of a constraint
        dvs_expr_t spec;  // The constraint, as the builder returned it
        uint32_t file;  // Index in m_files
        uint32_t line;
        std::string source;  // Trimmed source text, or empty
    };
    std::vector<ConsMeta> m_consMetas;  // Of the user's hard and soft constraints
    std::vector<std::string> m_varNames;  // Name of each problem variable, by id; or empty
    std::vector<std::string> m_arrayNames;  // Name of each problem array, by id; or empty
    size_t m_nSofts = 0;  // Soft constraints added
    struct DisableSoft final {  // A 'disable soft'
        const AstNodeExpr* targetp;  // The variable whose soft constraints it disables
        bool always;  // Unconditional, else when guard holds
        Value guard;  // Its conditions, and the enable of its block
    };
    std::vector<DisableSoft> m_disables;  // In the order of the items
    size_t m_nDisables = 0;  // Those of the items added
    std::vector<std::pair<uint32_t, uint32_t>> m_befores;  // 'solve first before second'
    // The variables and arrays (DVS_ARRAY_MEMBER) of the ends of 'solve before' edges
    std::set<uint32_t> m_beforeEnds;
    // Members of unpacked structs that the constraints read of a random variable
    std::set<const AstMemberDType*> m_readMembers;
    bool m_failed = false;  // An unsupported construct was reported
    bool m_randc = false;  // A random variable is randc: the object keeps its cycles
    // The randc variables of the part of a class, each with its problem variable
    std::vector<std::pair<AstVar*, uint32_t>> m_partRandcs;
    bool m_randGuard = false;  // Under a condition that depends on a random variable
    // A value wider than 64 bits is one problem variable (or array element), not its words
    const bool m_wide;
    std::vector<uint32_t> m_distSels;  // Variables selecting an item of a 'dist', solved first
    dvs_expr_t m_true{};  // The condition known to hold (boolValue), if m_trueSet
    bool m_trueSet = false;

    // METHODS
    void unsupported(AstNode* nodep, const std::string& what) {
        if (m_failed) return;
        m_failed = true;
        nodep->v3error("Unsupported: " << what << dvsUnsupportedWith());
    }
    // Index of the file of flp in the site's file table
    uint32_t fileId(FileLine* flp) {
        const std::string filename = VIdProtect::protect(flp->filename());
        const auto pair = m_fileIds.emplace(filename, m_files.size());
        if (pair.second) m_files.push_back(filename);
        return pair.first->second;
    }
    // Record the location and source of spec, a constraint of the user's, for the text form
    void addConsMeta(dvs_expr_t spec, FileLine* flp) {
        std::string source;
        if (!v3Global.opt.protectIds()) {
            source = flp->prettySource();
            source.erase(0, source.find_first_not_of(" \t"));
        }
        m_consMetas.push_back({spec, fileId(flp), static_cast<uint32_t>(flp->lineno()), source});
    }

    // Names of problem variables and arrays, for the text form only
    // The name of varp: a temporary's without its prefix
    static std::string varName(const AstVar* varp) {
        std::string name = varp->name();
        for (const std::string prefix : {"__Vdvs_part_", "__Vdvs_"}) {
            if (VString::startsWith(name, prefix)) {
                name.erase(0, prefix.size());
                break;
            }
        }
        return AstNode::prettyName(name);
    }
    // The name of the value arg passes: its variable, and the members and elements it selects
    static std::string argName(const Arg& arg) {
        return arg.varp ? varName(arg.varp) + argSuffix(arg) : "";
    }
    static std::string argSuffix(const Arg& arg) {
        std::string name;
        for (const Arg::Step& step : arg.path) {
            name += step.memberp ? "." + step.memberp->prettyName()
                                 : "[" + std::to_string(step.index) + "]";
        }
        if (arg.memberp) name += "." + arg.memberp->prettyName();
        if (arg.elem >= 0) name += "[" + std::to_string(arg.elem) + "]";
        return name;
    }
    // The name of nodep, a variable, or a member or constant-index element of one; or empty
    static std::string exprName(const AstNodeExpr* nodep) {
        if (const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef)) {
            return varName(refp->varp());
        }
        if (const AstMemberRef* const selp = VN_CAST(nodep, MemberRef)) {
            const std::string from = exprName(selp->fromp());
            return from.empty() ? "" : from + "." + selp->varp()->prettyName();
        }
        if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            const std::string from = exprName(selp->fromp());
            return from.empty() ? "" : from + "." + AstNode::prettyName(selp->name());
        }
        if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            const AstConst* const indexp = VN_CAST(selp->bitp(), Const);
            const std::string from = exprName(selp->fromp());
            if (from.empty() || !indexp) return "";
            return from + "[" + std::to_string(indexp->toSInt()) + "]";
        }
        return "";
    }
    // Name the problem variables from firstId on, those of one value: one, or one per word
    void nameVars(uint32_t firstId, const std::string& name) {
        if (name.empty() || v3Global.opt.protectIds()) return;
        m_varNames.resize(m_varInfos.size());
        if (m_varInfos.size() - firstId == 1) {
            m_varNames[firstId] = name;
            return;
        }
        uint32_t lsb = 0;
        for (uint32_t id = firstId; id < m_varInfos.size(); ++id) {
            const uint32_t width = m_varInfos[id] & DVS_INFO_WIDTH;
            m_varNames[id]
                = name + "[" + std::to_string(lsb + width - 1) + ":" + std::to_string(lsb) + "]";
            lsb += width;
        }
    }
    void nameArray(uint32_t id, const std::string& name) {
        if (name.empty() || v3Global.opt.protectIds()) return;
        m_arrayNames.resize(m_arrayInfos.size());
        m_arrayNames[id] = name;
    }

    // Problem variables
    uint32_t newVar(uint32_t width, bool isSigned, bool state) {
        const uint32_t id = m_varInfos.size();
        m_varInfos.push_back(width | (isSigned ? DVS_INFO_SIGNED : 0));
        // Full range of the type: a STATE value outside its bounds would be UNSAT. dv-solve
        // does not bound a variable wider than 64 bits, but takes these.
        int64_t lo = 0;
        int64_t hi = -1;  // All ones: 64-bit unsigned
        if (width > VL_QUADSIZE) {
            hi = std::numeric_limits<int64_t>::max();
            if (isSigned) lo = std::numeric_limits<int64_t>::min();
        } else if (isSigned) {
            // VL_MASK_Q(0) is all ones
            hi = width == 1 ? 0 : static_cast<int64_t>(VL_MASK_Q(width - 1));
            lo = -hi - 1;
        } else if (width < VL_QUADSIZE) {
            hi = static_cast<int64_t>(VL_MASK_Q(width));
        }
        dvs_builder_add_var(m_builderp, id, width, isSigned, lo, hi);
        if (state) dvs_builder_set_var_kind(m_builderp, id, DVS_VAR_STATE);
        return id;
    }
    // First of the problem variables of an element of elemDTypep: one, or unless m_wide one
    // per 32-bit word of a value wider than 64 bits, as VlWide stores it
    uint32_t newElemVars(const AstNodeDType* elemDTypep, bool state) {
        const uint32_t width = elemDTypep->width();
        if (width <= VL_QUADSIZE || m_wide) return newVar(width, elemDTypep->isSigned(), state);
        const uint32_t id = m_varInfos.size();
        for (uint32_t lsb = 0; lsb < width; lsb += VL_EDATASIZE) {
            newVar(std::min<uint32_t>(VL_EDATASIZE, width - lsb), false, state);
        }
        return id;
    }
    // First problem variable of random variable varp
    uint32_t randVarId(AstVar* varp) {
        UASSERT_OBJ(!m_fixeds.count(varp), varp, "Problem array read as variables");
        const auto pair = m_varIds.emplace(varp, m_varInfos.size());
        if (!pair.second) return pair.first->second;
        if (m_ownVars) varp->user3(true);
        addVars({varp, false}, varp->dtypep(), true, m_site.checkOnly, true);
        // Of the part of a class, its object keeps the cycle (addRandcHists())
        if (varp->isRandC() && !m_site.checkOnly && m_site.part && !m_site.inlinePart) {
            m_partRandcs.emplace_back(varp, pair.first->second);
        } else if (varp->isRandC() && !m_site.checkOnly) {
            // dv-solve keeps the cycle of each element of a randc variable (IEEE 1800-2023
            // 18.4.2), which is at most 64 bits wide (dvsRandVarUnsupported)
            for (uint32_t id = pair.first->second; id < m_varInfos.size(); ++id) {
                dvs_builder_set_var_kind(m_builderp, id, DVS_VAR_RANDC);
            }
            m_randc = true;
        }
        const RandomizeMode mode = {.asUQuad = varp->user1()};
        if (mode.usesMode && !m_site.checkOnly) {
            // addHold() keeps its problem variables, not the arrays of its members
            if (hasMemberArrays(varp->dtypep())) {
                unsupported(varp, "rand_mode() of an unpacked struct with a dynamic array,"
                                  " queue or associative array member");
            }
            m_modeVars.push_back(varp);
        }
        return pair.first->second;
    }
    // Whether a value of dtypep, of unpacked structs, has a member, at any depth, that is
    // problem arrays (isMemberArray)
    static bool hasMemberArrays(const AstNodeDType* dtypep) {
        const AstStructDType* const structp = dvsUnpackedStructp(dtypep);
        if (!structp) return false;
        for (const AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (isMemberArray(memberp) || hasMemberArrays(memberp->subDTypep())) return true;
        }
        return false;
    }
    // The problem variables of arg, a value of dtypep whose members are in a random context
    // if rand (structMembers()): an argument and its variables per leaf, an element of an
    // unpacked array of unpacked structs or a member of an unpacked struct being expanded;
    // their values are those of an enum type if enums
    void addVars(const Arg& arg, const AstNodeDType* dtypep, bool rand, bool state, bool enums) {
        const AstNodeDType* const skipp = dtypep->skipRefToEnump();
        if (const AstUnpackArrayDType* const adtypep = VN_CAST(skipp, UnpackArrayDType)) {
            if (dvsUnpackedStructp(adtypep)) {
                for (uint32_t i = 0; i < static_cast<uint32_t>(adtypep->elementsConst()); ++i) {
                    Arg elemArg = arg;
                    elemArg.path.push_back({nullptr, i});
                    addVars(elemArg, adtypep->subDTypep(), rand, state, enums);
                }
                return;
            }
        }
        if (const AstStructDType* const structp = dvsUnpackedStructp(skipp)) {
            for (const std::pair<const AstMemberDType*, bool>& member :
                 structMembers(structp, rand)) {
                Arg memberArg = arg;
                memberArg.path.push_back({member.first, 0});
                addVars(memberArg, member.first->subDTypep(), member.second, state, enums);
            }
            // Its rand members that are dynamic arrays, queues, associative or nested arrays:
            // problem arrays of their own, solved with the variable (arrayId(), nested())
            if (!rand) return;
            for (const AstMemberDType* memberp = structp->membersp(); memberp;
                 memberp = VN_AS(memberp->nextp(), MemberDType)) {
                if (!memberp->rand().isRandomizable() || !isMemberArray(memberp)) continue;
                Arg memberArg = arg;
                memberArg.path.push_back({memberp, 0});
                AstNodeExpr* const pathp = newPathp(arg.varp->fileline(), memberArg);
                if (dvsNestedDims(memberp->subDTypep())) {
                    nested(pathp);
                } else {
                    arrayId(pathp);
                }
                VL_DO_DANGLING(pathp->deleteTree(), pathp);
            }
            return;
        }
        m_args.push_back(arg);
        const AstNodeDType* elemDTypep = skipp;
        uint32_t count = 1;
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(elemDTypep, UnpackArrayDType)) {
            count *= adtypep->elementsConst();
            elemDTypep = adtypep->subDTypep()->skipRefToEnump();
        }
        const std::string name = argName(arg);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t firstId = newElemVars(elemDTypep, state);
            nameVars(firstId, count == 1 ? name : name + "[" + std::to_string(i) + "]");
            const Value var = varValue(firstId);
            // Its values are constrained once all items are added, outside any foreach
            const AstEnumDType* const enump = VN_CAST(elemDTypep, EnumDType);
            if (enums && enump) m_enumVars.push_back({var, enump, arg.varp->fileline(), -1});
        }
    }
    // The member that selp, a select of a member of an unpacked struct, selects
    static const AstMemberDType* selMemberp(const AstStructSel* selp) {
        const AstStructDType* const structp = dvsUnpackedStructp(selp->fromp()->dtypep());
        UASSERT_OBJ(structp, selp, "Member of a value that is not an unpacked struct");
        for (const AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (memberp->name() == selp->name()) return memberp;
        }
        selp->v3fatalSrc("Unknown member of a struct");
        return nullptr;  // LCOV_EXCL_LINE
    }
    // Whether the members of nodep, a random variable or a part of one, are in a random
    // context: reached through rand members only (IEEE 1800-2023 18.4)
    static bool isRandPath(const AstNodeExpr* nodep) {
        while (true) {
            if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                if (!selMemberp(selp)->rand().isRandomizable()) return false;
                nodep = selp->fromp();
            } else if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                nodep = selp->fromp();
            } else {
                return true;
            }
        }
    }
    // Whether memberp, a member of an unpacked struct, is a dynamic array, queue, associative
    // or nested array: problem arrays, no problem variables
    static bool isMemberArray(const AstMemberDType* memberp) {
        return isDynArray(memberp->subDTypep()) || dvsNestedDims(memberp->subDTypep());
    }
    // The members of structp, an unpacked struct, with problem variables, in order: in a
    // random context (rand), its rand members, but those of type real; and the members that
    // the constraints read. Each with whether its own members are in a random context.
    std::vector<std::pair<const AstMemberDType*, bool>>
    structMembers(const AstStructDType* structp, bool rand) const {
        std::vector<std::pair<const AstMemberDType*, bool>> members;
        for (const AstMemberDType* memberp = structp->membersp(); memberp;
             memberp = VN_AS(memberp->nextp(), MemberDType)) {
            if (isMemberArray(memberp)) continue;  // Problem arrays (addVars)
            const bool randMember = rand && memberp->rand().isRandomizable();
            const AstNodeDType* leafDTypep = memberp->subDTypep()->skipRefp();
            while (const AstUnpackArrayDType* const adtypep
                   = VN_CAST(leafDTypep, UnpackArrayDType)) {
                leafDTypep = adtypep->subDTypep()->skipRefp();
            }
            // Others are reported (dvsRandVarUnsupported, V3SolverDvsCheck)
            const bool solvable
                = leafDTypep->isIntegralOrPacked() || dvsUnpackedStructp(leafDTypep);
            if (m_readMembers.count(memberp) || (randMember && solvable)) {
                members.emplace_back(memberp, randMember);
            }
        }
        return members;
    }
    // Problem variables of a value of dtypep whose members are in a random context if rand:
    // as elementCount(), each element of unpacked structs those of its structMembers()
    uint32_t varCount(const AstNodeDType* dtypep, bool rand) const {
        uint32_t count = 1;
        for (dtypep = dtypep->skipRefp();
             const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
             dtypep = adtypep->subDTypep()->skipRefp()) {
            count *= adtypep->elementsConst();
        }
        const AstStructDType* const structp = dvsUnpackedStructp(dtypep);
        if (!structp) return elementCount(dtypep) * count;
        uint32_t members = 0;
        for (const std::pair<const AstMemberDType*, bool>& member : structMembers(structp, rand)) {
            members += varCount(member.first->subDTypep(), member.second);
        }
        return members * count;
    }
    // Problem variables of nodep, a random variable or a part of one
    uint32_t varCount(const AstNodeExpr* nodep) const {
        return varCount(nodep->dtypep(), isRandPath(nodep));
    }
    // Offset of the problem variables of the member selp selects among those of its struct
    uint32_t memberOffset(const AstStructSel* selp) const {
        const AstMemberDType* const memberp = selMemberp(selp);
        uint32_t offset = 0;
        for (const std::pair<const AstMemberDType*, bool>& member : structMembers(
                 dvsUnpackedStructp(selp->fromp()->dtypep()), isRandPath(selp->fromp()))) {
            if (member.first == memberp) return offset;
            offset += varCount(member.first->subDTypep(), member.second);
        }
        selp->v3fatalSrc("Member of a struct without problem variables");
        return 0;  // LCOV_EXCL_LINE
    }
    // While its rand_mode() bit is off, random variable varp keeps its value (IEEE 1800-2023
    // 18.8): each element is constrained to its value before the call
    // of a static variable in the static rand_mode() array of its class. A dynamic array,
    // queue or associative array keeps its size and each element.
    void addHold(AstVar* varp) {
        FileLine* const flp = varp->fileline();
        const RandomizeMode mode = {.asUQuad = varp->user1()};
        AstVar* const modeVarp = varp->lifetime().isStatic()
                                     ? m_site.staticRandModeVarp
                                     : RandModeVars::randModeVarp(m_site.classp);
        UASSERT_OBJ(modeVarp, varp, "No rand_mode() array of a variable with a rand_mode()");
        AstCMethodHard* const atp = new AstCMethodHard{
            flp,
            new AstVarRef{flp, VN_AS(modeVarp->user2p(), NodeModule), modeVarp, VAccess::READ},
            VCMethod::ARRAY_AT, new AstConst{flp, mode.index}};
        atp->dtypeSetUInt32();
        const Value on = asBool(stateValue(atp));
        VL_DO_DANGLING(atp->deleteTree(), atp);  // stateValue cloned it
        // Not stateValue(): that of varp is varp itself
        AstVarRef* const refp
            = new AstVarRef{flp, VN_AS(varp->user2p(), NodeModule), varp, VAccess::READ};
        if (dvsNestedDims(varp->dtypep())) {
            addNestedHold(varp, refp, on);
            VL_DO_DANGLING(refp->deleteTree(), refp);
            return;
        }
        if (isDynArray(varp->dtypep())) {
            addArrayHold(varp, refp, on);
            VL_DO_DANGLING(refp->deleteTree(), refp);
            return;
        }
        const Arg heldArg
            = newTempp(refp, "held" + std::to_string(m_varInfos.size()), varp->dtypep(), false);
        VL_DO_DANGLING(refp->deleteTree(), refp);
        const uint32_t id = m_varIds.at(varp);
        // A STATE copy, of the same problem variables
        const uint32_t heldId = m_varInfos.size();
        addVars(heldArg, varp->dtypep(), true, true, false);
        for (uint32_t i = 0; i < varCount(varp->dtypep(), true); ++i) {
            const Value same = binary(DVS_BIN_EQ, varValue(id + i), varValue(heldId + i), true);
            // No location (addConsMeta): UNSATCONSTR lists the user's constraints only
            dvs_builder_add_constraint(m_builderp, binary(DVS_BIN_OR, on, same, true).expr);
        }
    }
    // While 'on' is off, the problem arrays of varp, a random dynamic array, queue or
    // associative array, keep the elements of a STATE copy of them, refp's value before the
    // call (and if its size is solved, its size)
    void addArrayHold(AstVar* varp, AstVarRef* refp, const Value& on) {
        const uint32_t id = m_arrayIds.at({varp, {}});
        const uint32_t heldId = stateArrayId(refp);
        const size_t members = std::max<size_t>(1, arrayFields(refp).size());
        for (uint32_t i = 0; i < members; ++i) {
            dvs_builder_foreach_begin(m_builderp, id + i, 0);
            const Value same = binary(DVS_BIN_EQ, elemValue(id + i, loopIndex(0)),
                                      elemValue(heldId + i, loopIndex(0)), true);
            dvs_builder_add_constraint(m_builderp, binary(DVS_BIN_OR, on, same, true).expr);
            dvs_builder_foreach_end(m_builderp);
        }
        // An array export's size may be random in an importer's part
        if (!m_sizedArrays.count(id) && !m_exportedArrays.count(id)) return;
        const Value size{dvs_builder_expr_array_size(m_builderp, id), 32, true, false};
        const Value heldSize{dvs_builder_expr_array_size(m_builderp, heldId), 32, true, false};
        const Value same = binary(DVS_BIN_EQ, size, heldSize, true);
        dvs_builder_add_constraint(m_builderp, binary(DVS_BIN_OR, on, same, true).expr);
    }
    // While 'on' is off, the leaves of varp, a random nested array, keep those of a STATE copy
    // of them, refp's value before the call (and if its outer size is solved, its outer size)
    void addNestedHold(AstVar* varp, AstVarRef* refp, const Value& on) {
        // Not invalidated by the copies added
        std::vector<std::pair<const Nested*, DvsNestVias>> groups;
        for (const auto& it : m_nesteds) {
            const ArrayKey& key = it.first.first;
            if (key.first == varp && key.second.empty() && !it.second.held) {
                groups.emplace_back(&it.second, it.first.second);
            }
        }
        for (const auto& group : groups) addNestedHold(*group.first, refp, on, group.second);
    }
    void addNestedHold(const Nested& group, AstVarRef* refp, const Value& on,
                       const DvsNestVias& vias) {
        const Nested& held = nested(refp, &group, vias);
        for (size_t i = 0; i < group.leafIds.size(); ++i) {
            dvs_builder_foreach_begin(m_builderp, group.leafIds[i], 0);
            const Value same = binary(DVS_BIN_EQ, elemValue(group.leafIds[i], loopIndex(0)),
                                      elemValue(held.leafIds[i], loopIndex(0)), true);
            dvs_builder_add_constraint(m_builderp, binary(DVS_BIN_OR, on, same, true).expr);
            dvs_builder_foreach_end(m_builderp);
        }
        if (group.outerId < 0 || !m_sizedArrays.count(group.outerId)) return;
        const Value size{dvs_builder_expr_array_size(m_builderp, group.outerId), 32, true, false};
        const Value heldSize{dvs_builder_expr_array_size(m_builderp, held.rowsId), 32, true,
                             false};
        const Value same = binary(DVS_BIN_EQ, size, heldSize, true);
        dvs_builder_add_constraint(m_builderp, binary(DVS_BIN_OR, on, same, true).expr);
    }
    // 'var' holds one of the values of enump
    Value enumMember(const Value& var, const AstEnumDType* enump) {
        Value member = falseValue();
        for (const AstEnumItem* itemp = enump->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), EnumItem)) {
            const Value value
                = constant(VN_AS(itemp->valuep(), Const)->num(), var.width, var.isSigned);
            member = binary(DVS_BIN_OR, member, binary(DVS_BIN_EQ, var, value, true), true);
        }
        return member;
    }
    // The elements of arrayp, a dynamic array, queue or associative array (its leaves, if
    // dvsAssocLeaves)
    static const AstNodeDType* elemDTypep(const AstNodeExpr* arrayp) {
        if (dvsAssocLeaves(arrayp->dtypep())) return dvsAssocLeafDTypep(arrayp->dtypep());
        return arrayp->dtypep()->skipRefp()->subDTypep()->skipRefToEnump();
    }
    // A new problem array of elements of elemDTypep, named name in the text form
    uint32_t newArray(const AstNodeDType* elemDTypep, bool rand, const std::string& name) {
        const uint32_t id = m_arrayInfos.size();
        m_arrayInfos.push_back(elemDTypep->width()
                               | (elemDTypep->isSigned() ? DVS_INFO_SIGNED : 0));
        dvs_builder_add_array(m_builderp, id, elemDTypep->width(), elemDTypep->isSigned(),
                              rand && !m_site.checkOnly ? DVS_VAR_RAND : DVS_VAR_STATE);
        nameArray(id, name);
        return id;
    }
    // After the elements of an associative array of dtypep, first problem array firstId, a
    // STATE array of their keys (their ordinals if dvsAssocOrdinalKeys), passed with it; or
    // with an associative array of leaves (dvsAssocLeaves), of arg, an argument of its own
    void newKeyArray(const AstNodeDType* dtypep, uint32_t firstId, const Arg& arg) {
        const AstAssocArrayDType* const adtypep = VN_CAST(dtypep->skipRefp(), AssocArrayDType);
        if (!adtypep) return;
        m_keyIds[firstId]
            = newArray(dvsAssocOrdinalKeys(dtypep) ? m_funcp->findUInt32DType()
                                                   : adtypep->keyDTypep()->skipRefToEnump(),
                       false, argName(arg) + "$keys");
        if (!dvsAssocLeaves(dtypep)) return;
        Arg keysArg{arg.varp, arg.local};
        keysArg.path = arg.path;
        keysArg.ordinals = true;
        m_args.push_back(keysArg);
    }
    // The key array of an associative array of first problem array firstId (newKeyArray)
    uint32_t keyArrayId(uint32_t firstId) const { return m_keyIds.at(firstId); }
    // Problem array of random dynamic array, queue or associative array varp
    uint32_t randArrayId(AstVar* varp) { return randArrayId(Arg{varp, false}, varp->dtypep()); }
    // Of varArg, its variable or a rand member of it (ArrayKey), of dtypep
    uint32_t randArrayId(const Arg& varArg, const AstNodeDType* arrayDTypep) {
        AstVar* const varp = varArg.varp;
        const auto it = m_arrayIds.find({varp, varArg.path});
        if (it != m_arrayIds.end()) return it->second;
        // Of an associative array of leaves, a problem array of them (dvsAssocLeaves)
        const bool leaves = dvsAssocLeaves(arrayDTypep);
        const AstNodeDType* const elemDTypep
            = leaves ? dvsAssocLeafDTypep(arrayDTypep)
                     : arrayDTypep->skipRefp()->subDTypep()->skipRefToEnump();
        // Of unpacked structs: a problem array per rand member (or element of one), in order,
        // sized alike
        std::vector<Field> fields = structFields(elemDTypep, true);
        if (fields.empty()) fields.push_back({nullptr, -1});
        const uint32_t firstId = m_arrayInfos.size();
        m_arrayIds.emplace(ArrayKey{varp, varArg.path}, firstId);
        if (m_ownVars) varp->user3(true);
        Arg arg = varArg;
        arg.leaves = leaves;
        for (const Field& field : fields) {
            const AstNodeDType* const dtypep = field.memberp ? fieldDTypep(field) : elemDTypep;
            arg.memberp = field.memberp;
            arg.elem = field.elem;
            const uint32_t id = newArray(dtypep, true, argName(arg));
            m_args.push_back(arg);
            if (const AstEnumDType* const enump = VN_CAST(dtypep, EnumDType)) {
                m_enumVars.push_back({elemValue(id, loopIndex(0)), enump, varp->fileline(), id});
            }
        }
        arg.memberp = nullptr;
        arg.elem = -1;
        newKeyArray(arrayDTypep, firstId, arg);
        // A member's rand_mode() is its variable's (randVarId)
        const RandomizeMode mode = {.asUQuad = varp->user1()};
        if (mode.usesMode && !m_site.checkOnly && varArg.path.empty()) {
            m_modeVars.push_back(varp);
        }
        return firstId;
    }
    // Fixed-size unpacked arrays that are problem arrays (m_fixeds, FixedScan)
    // The unpacked dimensions of dtypep, outermost first
    static std::vector<const AstUnpackArrayDType*> unpackedDims(const AstNodeDType* dtypep) {
        std::vector<const AstUnpackArrayDType*> dims;
        for (dtypep = dtypep->skipRefp();
             const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
             dtypep = adtypep->subDTypep()->skipRefp()) {
            dims.push_back(adtypep);
        }
        return dims;
    }
    // The descending dimensions of dtypep, a fixed-size unpacked array ('[3:0]'): bit d of
    // dimension d, the outermost 0 (vlDvsFixed). A 'foreach' goes from the left index to the
    // right one, the leftmost dimension outermost (IEEE 1800-2023 12.7.3), and so do its
    // leaves in the problem array: from the end of the storage of a descending dimension.
    static uint64_t fixedDescMask(const AstNodeDType* dtypep) {
        uint64_t mask = 0;
        const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(dtypep);
        for (size_t d = 0; d < dims.size(); ++d) {
            if (dvsDescends(dims[d])) mask |= uint64_t{1} << d;
        }
        return mask;
    }
    // Of index, an index from the low one in dimp (in range), its place in the order of the
    // problem array (fixedDescMask)
    static uint64_t fixedPlace(const AstUnpackArrayDType* dimp, uint64_t index) {
        return dvsDescends(dimp) ? dimp->elementsConst() - 1 - index : index;
    }
    // Of index, an unsigned index from the low one in dimp, its place in the order of the
    // problem array: of a descending dimension, the last index less it, at 32 bits or more,
    // so an index out of range is still out of range
    Value fixedPlace(const AstUnpackArrayDType* dimp, Value index) {
        if (!dvsDescends(dimp)) return index;
        if (index.width < 32) {
            index = {dvs_builder_expr_extend(m_builderp, index.expr, index.width, 32, 0), 32,
                     false, false};
        }
        return binary(DVS_BIN_SUB, constant(dimp->elementsConst() - 1, index.width, false), index,
                      false);
    }
    // The leaves of an element of dimension dim of dims
    static uint32_t leafStride(const std::vector<const AstUnpackArrayDType*>& dims, size_t dim) {
        uint32_t stride = 1;
        for (size_t d = dim + 1; d < dims.size(); ++d) stride *= dims[d]->elementsConst();
        return stride;
    }
    // If indexp, the index of an element select in dimension adtypep, is a loop variable read
    // as is ('a[i]': V3Width's i[w-1:0], less the low index of the range): the variable
    static const AstVar* plainLoopIndex(const AstNodeExpr* indexp,
                                        const AstUnpackArrayDType* adtypep) {
        if (const AstSel* const selp = VN_CAST(indexp, Sel)) {
            const AstConst* const lsbp = VN_CAST(selp->lsbp(), Const);
            const uint64_t elements = adtypep->elementsConst();
            if (!lsbp || lsbp->toUInt() != 0
                || (selp->widthConst() < 32 && (uint64_t{1} << selp->widthConst()) < elements)) {
                return nullptr;
            }
            indexp = selp->fromp();
        }
        if (const int lo = adtypep->declRange().lo()) {
            const AstSub* const subp = VN_CAST(indexp, Sub);
            const AstConst* const constp = subp ? VN_CAST(subp->rhsp(), Const) : nullptr;
            if (!constp || constp->toSInt() != lo) return nullptr;
            indexp = subp->lhsp();
        }
        const AstVarRef* const refp = VN_CAST(indexp, VarRef);
        return refp && refp->width() == 32 ? refp->varp() : nullptr;
    }
    // Whether varp may be one of m_fixeds: a random fixed-size unpacked array of integral
    // leaves of at most 64 bits, not randc, without a rand_mode() bit
    static bool fixedCandidate(const AstVar* varp) {
        if (!varp->rand().isRandomizable() || varp->isRandC()) return false;
        const RandomizeMode mode = {.asUQuad = varp->user1()};
        if (mode.usesMode) return false;
        const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(varp->dtypep());
        if (dims.empty() || dims.size() > 64) return false;  // 64: fixedDescMask
        const AstNodeDType* const leafp = dims.back()->subDTypep()->skipRefToEnump();
        return leafp->isIntegralOrPacked() && !dvsUnpackedStructp(leafp)
               && leafp->width() <= VL_QUADSIZE && dvsRandVarUnsupported(varp, false).empty();
    }
    // The variable of nodep, a read of one of m_fixeds as a whole; else nullptr
    AstVar* fixedRef(const AstNodeExpr* nodep) const {
        const AstVarRef* const refp = VN_CAST(nodep, VarRef);
        return refp && m_fixeds.count(refp->varp()) ? refp->varp() : nullptr;
    }
    // The variable of nodep, a select of a leaf of one of m_fixeds; else nullptr
    AstVar* fixedElemBase(const AstNodeExpr* nodep) const {
        if (!VN_IS(nodep, ArraySel)) return nullptr;
        while (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) nodep = selp->fromp();
        return fixedRef(nodep);
    }
    // Problem array of varp, one of m_fixeds: its leaves in the order of a 'foreach' over it
    // (fixedDescMask), of the size of the array, passed as a view of the variable (vlDvsFixed)
    uint32_t fixedArrayId(AstVar* varp) {
        const auto it = m_arrayIds.find({varp, {}});
        if (it != m_arrayIds.end()) return it->second;
        if (m_ownVars) varp->user3(true);
        const AstNodeDType* const leafp = innerElemDTypep(varp->dtypep());
        Arg arg{varp, false};
        arg.fixed = true;
        const uint32_t id = newArray(leafp, true, argName(arg));
        m_arrayIds.emplace(ArrayKey{varp, {}}, id);
        m_args.push_back(arg);
        if (const AstEnumDType* const enump = VN_CAST(leafp, EnumDType)) {
            m_enumVars.push_back({elemValue(id, loopIndex(0)), enump, varp->fileline(), id});
        }
        return id;
    }
    // The value of a loop variable of a 'foreach' over one of m_fixeds: its leaf's index in
    // its dimension, from the low index of the dimension's range
    Value fixedLoopValue(const FixedLoop& loop) {
        const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(loop.arrayp->dtypep());
        Value value = loopIndex(loop.level);
        const uint32_t stride = leafStride(dims, loop.dim);
        if (stride > 1) value = binary(DVS_BIN_DIV, value, constant(stride, 32, true), false);
        if (loop.dim) {
            value = binary(DVS_BIN_MOD, value, constant(dims[loop.dim]->elementsConst(), 32, true),
                           false);
        }
        // From the left index (fixedDescMask)
        if (dvsDescends(dims[loop.dim])) {
            const int left = dims[loop.dim]->declRange().left();
            return binary(DVS_BIN_SUB, constant(static_cast<uint32_t>(left), 32, true), value,
                          false);
        }
        if (const int lo = dims[loop.dim]->declRange().lo()) {
            value
                = binary(DVS_BIN_ADD, value, constant(static_cast<uint32_t>(lo), 32, true), false);
        }
        return value;
    }
    // The indices of nodep, a select of a leaf of varp (one of m_fixeds), outermost first
    static std::vector<AstNodeExpr*> fixedIndices(AstNodeExpr* nodep, const AstVar* varp) {
        std::vector<AstNodeExpr*> indices(unpackedDims(varp->dtypep()).size());
        for (size_t d = indices.size(); d--;) {
            AstArraySel* const selp = VN_AS(nodep, ArraySel);
            indices[d] = selp->bitp();
            nodep = selp->fromp();
        }
        return indices;
    }
    // Of nodep, a select of a leaf of varp (one of m_fixeds) at constant indices: the leaf's
    // index in the problem array (fixedDescMask); -1 if an index is out of range, or -2 if one
    // is not a constant
    int64_t fixedLeaf(AstNodeExpr* nodep, const AstVar* varp) {
        const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(varp->dtypep());
        const std::vector<AstNodeExpr*> indices = fixedIndices(nodep, varp);
        int64_t leaf = 0;
        bool inRange = true;
        for (size_t d = 0; d < dims.size(); ++d) {
            AstConst* const indexp = newBoundConstp(indices[d]);
            if (!indexp) return -2;
            const uint64_t index = indexp->num().toUQuad();
            VL_DO_DANGLING(indexp->deleteTree(), indexp);
            if (index >= static_cast<uint64_t>(dims[d]->elementsConst())) {
                inRange = false;
                continue;
            }
            leaf += static_cast<int64_t>(fixedPlace(dims[d], index) * leafStride(dims, d));
        }
        return inRange ? leaf : -1;
    }
    // nodep, a select of a leaf of varp, one of m_fixeds: at the loop variables of a 'foreach'
    // over varp, the leaf of the loop; else the leaf at the indices, 0 if one is out of range
    // (IEEE 1800-2023 7.4.6). Of several dimensions, each index is a constant or the loop
    // variable of its dimension (FixedScan).
    Value fixedElem(AstArraySel* nodep, AstVar* varp) {
        const uint32_t id = fixedArrayId(varp);
        const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(varp->dtypep());
        const std::vector<AstNodeExpr*> indices = fixedIndices(nodep, varp);
        const Value zero
            = constant(0, m_arrayInfos[id] & DVS_INFO_WIDTH, (m_arrayInfos[id] >> 31) != 0);
        // Of each dimension, the loop variable that is its index, of a 'foreach' over varp
        std::vector<const FixedLoop*> loops(dims.size(), nullptr);
        bool plain = true;  // Each dimension's, all of one 'foreach'
        for (size_t d = 0; d < dims.size(); ++d) {
            const auto it = m_fixedLoops.find(plainLoopIndex(indices[d], dims[d]));
            if (it != m_fixedLoops.end() && it->second.arrayp == varp && it->second.dim == d) {
                loops[d] = &it->second;
            }
            plain = plain && loops[d] && loops[d]->level == loops[0]->level;
        }
        if (plain) return elemValue(id, loopIndex(loops[0]->level));
        if (dims.size() == 1) {
            AstConst* const indexp = newBoundConstp(indices[0]);
            // A choice over the elements, at their sizes (dv-solve)
            if (!indexp) return elemValue(id, fixedPlace(dims[0], asUnsigned(expr(indices[0]))));
            const uint64_t index = indexp->num().toUQuad();
            VL_DO_DANGLING(indexp->deleteTree(), indexp);
            if (index >= static_cast<uint64_t>(dims[0]->elementsConst())) return zero;
            return elemValue(id, constant(fixedPlace(dims[0], index), 32, true));
        }
        uint64_t leaf = 0;  // Of the constant indices
        Value sum{};  // Of the loop variables: their leaf's places in the problem array
        bool summed = false;
        for (size_t d = 0; d < dims.size(); ++d) {
            const uint32_t stride = leafStride(dims, d);
            if (loops[d]) {
                Value term = loopIndex(loops[d]->level);
                const Value strideValue = constant(stride, 32, true);
                if (stride > 1) term = binary(DVS_BIN_DIV, term, strideValue, false);
                if (d) {
                    term = binary(DVS_BIN_MOD, term, constant(dims[d]->elementsConst(), 32, true),
                                  false);
                }
                if (stride > 1) term = binary(DVS_BIN_MUL, term, strideValue, false);
                sum = summed ? binary(DVS_BIN_ADD, sum, term, false) : term;
                summed = true;
                continue;
            }
            AstConst* const indexp = newBoundConstp(indices[d]);
            UASSERT_OBJ(indexp, nodep, "Index of a fixed-size array not a constant (FixedScan)");
            const uint64_t index = indexp->num().toUQuad();
            VL_DO_DANGLING(indexp->deleteTree(), indexp);
            if (index >= static_cast<uint64_t>(dims[d]->elementsConst())) return zero;
            leaf += fixedPlace(dims[d], index) * stride;
        }
        const Value base = constant(leaf, 32, true);
        if (!summed) return elemValue(id, base);
        return elemValue(id, leaf ? binary(DVS_BIN_ADD, sum, base, false) : sum);
    }
    // The problem arrays of the elements of dtypep, unpacked structs, of their members
    // dvsStructFields(dtypep, rand): one per member, or per element of a member of fixed-size
    // unpacked arrays
    static std::vector<Field> structFields(const AstNodeDType* dtypep, bool rand) {
        std::vector<Field> fields;
        for (const AstMemberDType* const memberp : dvsStructFields(dtypep, rand)) {
            const AstNodeDType* const memberDTypep = memberp->subDTypep()->skipRefp();
            if (!VN_IS(memberDTypep, UnpackArrayDType)) {
                fields.push_back({memberp, -1});
                continue;
            }
            uint32_t count = 1;
            for (const AstNodeDType* subp = memberDTypep;
                 const AstUnpackArrayDType* const adtypep = VN_CAST(subp, UnpackArrayDType);
                 subp = adtypep->subDTypep()->skipRefp()) {
                count *= adtypep->elementsConst();
            }
            for (uint32_t elem = 0; elem < count; ++elem) {
                fields.push_back({memberp, static_cast<int32_t>(elem)});
            }
        }
        return fields;
    }
    // Type of the elements of the problem array of field
    static const AstNodeDType* fieldDTypep(const Field& field) {
        if (field.elem < 0) return memberDTypep(field.memberp);
        return innerElemDTypep(memberDTypep(field.memberp));
    }
    // Problem array of varp, a dynamic array or queue of class handles of this object: a slot
    // array, at its slot; in a site part, a mirror of the object's, at a slot of its own
    uint32_t slotArrayId(AstVar* varp) {
        const auto it = m_arrayIds.find({varp, {}});
        if (it != m_arrayIds.end()) return it->second;
        const uint32_t id = m_arrayInfos.size();
        m_arrayInfos.push_back(1);
        if (m_site.inlinePart) m_mirrors.push_back(varp);
        dvs_builder_add_slot_array(
            m_builderp, id, m_site.inlinePart ? m_mirrors.size() : slotIndex(m_site.classp, varp));
        nameArray(id, varName(varp));
        m_arrayIds.emplace(ArrayKey{varp, {}}, id);
        return id;
    }
    // In an import path, the word selecting an element of a slot array at indexp: a constant
    // index, or that of a 'foreach' over an array of handles; false if neither
    bool slotSelector(AstNodeExpr* indexp, uint32_t& word) {
        const AstVarRef* const refp = VN_CAST(indexp, VarRef);
        if (refp && m_slotLoopVars.count(refp->varp())) {
            word = DVS_PATH_LOOP(m_loopLevels.at(refp->varp()));
            return true;
        }
        AstConst* const constp = newBoundConstp(indexp);
        if (!constp) {
            unsupported(indexp, "index of an array of class handles that is not a constant or a"
                                " 'foreach' index");
            return false;
        }
        // An index out of range, negative included, selects a null handle
        word = std::min<uint64_t>(constp->num().toUQuad(), DVS_PATH_LOOP(0) - 1);
        VL_DO_DANGLING(constp->deleteTree(), constp);
        return true;
    }
    // Whether handlep, a class handle, is an element of an array of handles selected by an
    // index that is neither a constant nor that of a 'foreach' over an array of handles
    bool selectsByState(AstNodeExpr* handlep) {
        while (true) {
            AstNodeExpr* indexp;
            AstCMethodHard* const atp = VN_CAST(handlep, CMethodHard);
            if (AstArraySel* const selp = VN_CAST(handlep, ArraySel)) {
                indexp = selp->bitp();
                handlep = selp->fromp();
            } else if (atp && atp->method() == VCMethod::ARRAY_AT) {
                indexp = atp->pinsp();
                handlep = atp->fromp();
            } else {
                return false;
            }
            const AstVarRef* const refp = VN_CAST(indexp, VarRef);
            if (refp && m_slotLoopVars.count(refp->varp())) continue;
            AstConst* const constp = newBoundConstp(indexp);
            if (!constp) return true;
            VL_DO_DANGLING(constp->deleteTree(), constp);
        }
    }
    // Slot of the hidden slot of handlep, an element of an array of rand handles of this
    // object selected by an index read before the call ('q[pick]', selectsByState): a member
    // that the part's method sets to the handle before registering the part, null if an index
    // is out of range; or -1 if not supported
    int64_t hiddenSlot(AstNodeExpr* handlep) {
        AstNodeExpr* rootp = handlep;
        bool readsRand = false;
        while (true) {
            AstNodeExpr* indexp = nullptr;
            AstCMethodHard* const atp = VN_CAST(rootp, CMethodHard);
            if (AstArraySel* const selp = VN_CAST(rootp, ArraySel)) {
                indexp = selp->bitp();
                rootp = selp->fromp();
            } else if (atp && atp->method() == VCMethod::ARRAY_AT) {
                indexp = atp->pinsp();
                rootp = atp->fromp();
            } else {
                break;
            }
            readsRand = readsRand || indexp->user1() || readsLoopIndex(indexp);
        }
        AstVarRef* const refp = VN_CAST(rootp, VarRef);
        if (!refp) {
            unsupported(handlep, "index of an array of class handles of another object that is"
                                 " not a constant or a 'foreach' index");
            return -1;
        }
        if (readsRand) {
            unsupported(handlep, "index of an array of class handles that is not a constant, a"
                                 " 'foreach' index, or a state value");
            return -1;
        }
        if (!m_site.part || m_site.inlinePart) {
            unsupported(handlep, "index of an array of class handles that is not a constant or"
                                 " a 'foreach' index, in a randomize() with {...}");
            return -1;
        }
        AstNodeExpr* const boundp = newBoundp(handlep);
        const uint32_t first = slotCount(m_site.classp);
        for (size_t i = 0; i < m_hiddenSlots.size(); ++i) {
            if (m_hiddenSlots[i].exprp->sameTree(boundp)) {
                VL_DO_DANGLING(boundp->deleteTree(), boundp);
                return first + i;
            }
        }
        const Arg arg = newTempp(boundp, "slot" + std::to_string(m_hiddenSlots.size()),
                                 handlep->dtypep(), false);
        m_hiddenSlots.push_back({boundp, arg.varp, refp->varp()});
        return first + m_hiddenSlots.size() - 1;
    }
    // Number of slots of the part of the site: its class's, then the hidden ones
    uint32_t siteSlotCount() { return slotCount(m_site.classp) + m_hiddenSlots.size(); }
    // Problem array of arrayp, a dynamic array or queue: a random variable of the site, or
    // any other value, copied into a local before the call
    uint32_t arrayId(AstNodeExpr* arrayp) {
        AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        if (AstVar* const fixedp = fixedRef(arrayp)) return fixedArrayId(fixedp);
        if (refp && dvsIsSlotVar(refp->varp()) && dvsIsSlotArray(refp->dtypep())) {
            return slotArrayId(refp->varp());
        }
        // Of another object, or in a site part of the object randomized
        if (isImportArray(arrayp)) return importArrayId(arrayp);
        if (refp && refp->varp()->rand().isRandomizable()) return randArrayId(refp->varp());
        if (refp) {
            const auto it = m_arrayIds.find({refp->varp(), {}});
            if (it != m_arrayIds.end()) return it->second;
        }
        // A rand member of a random variable: registered with the variable (addVars), unless
        // this is its registration
        ArrayKey key;
        if (memberArrayKey(arrayp, key)) {
            randVarId(const_cast<AstVar*>(key.first));
            const auto it = m_arrayIds.find(key);
            if (it != m_arrayIds.end()) return it->second;
            Arg arg{const_cast<AstVar*>(key.first), false};
            arg.path = key.second;
            return randArrayId(arg, arrayp->dtypep());
        }
        if (refp) m_arrayIds.emplace(ArrayKey{refp->varp(), {}}, m_arrayInfos.size());
        return stateArrayId(arrayp);
    }
    // If arrayp is a rand member of a random variable of this object, through rand members of
    // unpacked structs and elements of fixed-size arrays of them at constant indices ('s.q',
    // 'sa[1].q', a 'foreach' index bound; dvsRandPathBase()): its key in keyr. Else false, an
    // index out of range reported.
    bool memberArrayKey(AstNodeExpr* arrayp, ArrayKey& keyr) {
        AstVarRef* const refp = dvsRandPathBase(arrayp);
        if (!refp) return false;
        keyr = {refp->varp(), {}};
        for (AstNodeExpr* nodep = arrayp; nodep != refp;) {
            if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                keyr.second.insert(keyr.second.begin(), {selMemberp(selp), 0});
                nodep = selp->fromp();
                continue;
            }
            AstArraySel* const selp = VN_AS(nodep, ArraySel);
            const uint64_t elements
                = VN_AS(selp->fromp()->dtypep()->skipRefp(), UnpackArrayDType)->elementsConst();
            AstConst* const indexp = newBoundConstp(selp->bitp());
            const uint64_t index = indexp ? indexp->num().toUQuad() : elements;
            if (indexp) VL_DO_DANGLING(indexp->deleteTree(), indexp);
            if (index >= elements) {
                unsupported(selp, "index of an array of unpacked structs, selecting a"
                                  " dynamic array, queue or associative array member, that is"
                                  " out of range or not a constant or a 'foreach' index");
                return false;
            }
            keyr.second.insert(keyr.second.begin(), {nullptr, static_cast<uint32_t>(index)});
            nodep = selp->fromp();
        }
        return true;
    }
    // Type of the array of key
    static const AstNodeDType* keyDTypep(const ArrayKey& key) {
        const AstNodeDType* dtypep = key.first->dtypep();
        for (const Arg::Step& step : key.second) {
            dtypep = step.memberp ? step.memberp->subDTypep()
                                  : VN_AS(dtypep->skipRefp(), UnpackArrayDType)->subDTypep();
        }
        return dtypep;
    }
    // STATE problem arrays of a copy of arrayp, a dynamic array, queue or associative array,
    // made before the call; returns the first
    uint32_t stateArrayId(AstNodeExpr* arrayp) {
        const uint32_t id = m_arrayInfos.size();
        newTempp(arrayp, "array" + std::to_string(id), arrayp->dtypep());
        // Of unpacked structs: a problem array per member, as for a random one
        Arg arg = m_args.back();
        m_args.pop_back();
        arg.leaves = dvsAssocLeaves(arrayp->dtypep());
        std::vector<Field> fields = arrayFields(arrayp);
        if (fields.empty()) fields.push_back({nullptr, -1});
        std::string name = exprName(arrayp);
        if (name.empty()) name = argName(arg);
        for (const Field& field : fields) {
            arg.memberp = field.memberp;
            arg.elem = field.elem;
            newArray(field.memberp ? fieldDTypep(field) : elemDTypep(arrayp), false,
                     name + argSuffix({nullptr, false, field.memberp, {}, field.elem}));
            m_args.push_back(arg);
        }
        arg.memberp = nullptr;
        arg.elem = -1;
        newKeyArray(arrayp->dtypep(), id, arg);
        return id;
    }
    // The members of the elements of arrayp, a dynamic array or queue, with a problem array
    // each: of unpacked structs, structFields(); of class handles (not random), the
    // members of the elements its constraints read
    std::vector<Field> arrayFields(AstNodeExpr* arrayp) {
        const AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        if (!VN_IS(elemDTypep(arrayp), ClassRefDType)) {
            return structFields(elemDTypep(arrayp), (refp && refp->varp()->rand().isRandomizable())
                                                        || dvsRandPathBase(arrayp));
        }
        std::vector<Field> fields;
        for (const DvsSite::Block& block : m_site.blocks) {
            for (AstNode* itemp = block.itemsp; itemp; itemp = itemp->nextp()) {
                itemp->foreach([&](const AstMemberRef* selp) {
                    const AstCMethodHard* const atp = VN_CAST(selp->fromp(), CMethodHard);
                    const AstVarRef* const fromRefp
                        = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
                    if (fromRefp && fromRefp->varp() == refp->varp()
                        && std::find_if(fields.begin(), fields.end(), [&](const Field& field) {
                               return field.memberp == selp->varp();
                           }) == fields.end()) {
                        fields.push_back({selp->varp(), -1});
                    }
                });
            }
        }
        return fields;
    }
    // Type of memberp, a member of arrayFields()
    static AstNodeDType* memberDTypep(const AstNode* memberp) {
        if (const AstVar* const varp = VN_CAST(memberp, Var))
            return varp->dtypep()->skipRefToEnump();
        return VN_AS(memberp, MemberDType)->subDTypep()->skipRefToEnump();
    }
    // Index among fields of the member named name (and its element elem, or -1), or -1
    static int64_t fieldIndex(const std::vector<Field>& fields, const AstNode* memberp,
                              const std::string& name, int32_t elem) {
        for (size_t i = 0; i < fields.size(); ++i) {
            const bool same = memberp ? fields[i].memberp == memberp
                                      : fields[i].memberp && fields[i].memberp->name() == name;
            if (same && fields[i].elem == elem) return i;
        }
        return -1;
    }
    // Problem array of selp, a member of the elements of a dynamic array or queue of unpacked
    // structs or of class handles ('q[i].m'): a StructSel or a MemberRef; of a member of
    // fixed-size unpacked arrays, its element elem ('q[i].m[2]', fieldElem())
    uint32_t fieldArrayId(AstNodeExpr* selp, int32_t elem = -1) {
        AstCMethodHard* const atp = VN_AS(selp->op1p(), CMethodHard);
        const AstMemberRef* const memberSelp = VN_CAST(selp, MemberRef);
        const int64_t index
            = fieldIndex(arrayFields(atp->fromp()), memberSelp ? memberSelp->varp() : nullptr,
                         selp->name(), elem);
        UASSERT_OBJ(index >= 0, selp, "Not a member with a problem array");
        return arrayId(atp->fromp()) + index;
    }
    // If nodep is an element of a member of fixed-size unpacked arrays of the elements of a
    // dynamic array, queue or associative array of unpacked structs ('q[i].m[2]'), at
    // constant indices (a 'foreach' index bound): the member select, and in elemr its element
    // in storage order (Field); else nullptr. An index out of range or not a constant is
    // reported.
    AstStructSel* fieldElem(AstNodeExpr* nodep, int32_t& elemr) {
        std::vector<AstArraySel*> sels;  // Innermost first
        while (AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            sels.push_back(selp);
            nodep = selp->fromp();
        }
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        if (sels.empty() || !memberSelp) return nullptr;
        const AstCMethodHard* const atp = VN_CAST(memberSelp->fromp(), CMethodHard);
        if (!(atp && atp->method() == VCMethod::ARRAY_AT) && !assocPath(memberSelp->fromp())) {
            return nullptr;
        }
        const AstNodeDType* dtypep = memberSelp->dtypep()->skipRefp();
        uint64_t elem = 0;
        for (size_t n = sels.size(); n--;) {
            const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
            if (!adtypep) return nullptr;
            const uint64_t elements = adtypep->elementsConst();
            AstConst* const constp = newBoundConstp(sels[n]->bitp());
            const uint64_t index = constp ? constp->num().toUQuad() : elements;
            if (constp) VL_DO_DANGLING(constp->deleteTree(), constp);
            if (index >= elements) {
                unsupported(sels[n], "index of a member of fixed-size unpacked arrays of the"
                                     " elements of a dynamic array, queue or associative array"
                                     " that is out of range or not a constant or a 'foreach'"
                                     " index");
                elemr = 0;  // Not built (m_failed)
                return memberSelp;
            }
            elem = elem * elements + index;
            dtypep = adtypep->subDTypep()->skipRefp();
        }
        if (VN_IS(dtypep, UnpackArrayDType)) return nullptr;  // A row (V3SolverDvsCheck)
        elemr = static_cast<int32_t>(elem);
        return memberSelp;
    }
    // The problem arrays of arrayp, a nested array (Nested): a random variable of the site;
    // or any other value, copied into a local before the call, or if heldp, a copy of it, of
    // the members of heldp
    Nested& nested(AstNodeExpr* arrayp, const Nested* heldp = nullptr,
                   const DvsNestVias& vias = {}) {
        AstVarRef* refp = VN_CAST(arrayp, VarRef);
        // A rand member of a random variable, registered with it (addVars), unless this is
        // its registration
        ArrayKey key{refp ? refp->varp() : nullptr, {}};
        if (!refp && !heldp && memberArrayKey(arrayp, key)) {
            refp = dvsRandPathBase(arrayp);
            randVarId(refp->varp());
        }
        const bool rand = refp && refp->varp()->rand().isRandomizable() && !heldp;
        if (refp && !heldp) {
            const auto it = m_nesteds.find({key, vias});
            if (it != m_nesteds.end()) return it->second;
        }
        Arg arg{refp ? refp->varp() : nullptr, false};
        arg.path = key.second;
        if (!rand) {
            arg = newTempp(arrayp, "nested" + std::to_string(m_arrayInfos.size()),
                           arrayp->dtypep(), false);
        } else if (m_ownVars) {
            refp->varp()->user3(true);
        }
        arg.vias = vias;
        // A variable is copied once
        Nested& group = m_nesteds[{refp && !heldp ? key : ArrayKey{arg.varp, {}}, vias}];
        group.arg = arg;
        group.held = heldp;
        const AstNodeDType* const leafDTypep = dvsNestedLeafDTypep(arrayp->dtypep(), vias);
        if (heldp) {
            group.members = heldp->members;
        } else if (!vias.empty()) {
            // Through members of unpacked structs that are not random: the members of the
            // leaves that the constraints name, as the SMT back-end
            group.members = namedLeafMembers(refp ? refp->varp() : nullptr, vias,
                                             dvsStructFields(leafDTypep, rand));
        } else {
            group.members = dvsStructFields(leafDTypep, rand);
        }
        // Of unpacked structs, none of whose members the constraints name: a STATE array of
        // one, for the shape
        bool leavesRand = rand;
        if (group.members.empty() && dvsUnpackedStructp(leafDTypep->skipRefp())) {
            const std::vector<const AstMemberDType*> fields = dvsStructFields(leafDTypep, false);
            if (!fields.empty()) group.members.push_back(fields[0]);
            leavesRand = false;
        }
        if (group.members.empty()) group.members.push_back(nullptr);
        const std::string name = argName(arg);
        group.rowsId = newArray(m_funcp->findUInt32DType(), false, name + "$rows");
        arg.nest = Arg::Nest::ROWS;
        m_args.push_back(arg);
        for (const AstMemberDType* const memberp : group.members) {
            const AstNodeDType* const dtypep
                = memberp ? memberp->subDTypep()->skipRefToEnump() : leafDTypep;
            arg.nest = Arg::Nest::LEAVES;
            arg.memberp = memberp;
            const uint32_t id = newArray(dtypep, leavesRand, argName(arg));
            group.leafIds.push_back(id);
            m_args.push_back(arg);
            const AstEnumDType* const enump = VN_CAST(dtypep, EnumDType);
            if (leavesRand && enump) {
                m_enumVars.push_back(
                    {elemValue(id, loopIndex(0)), enump, refp->varp()->fileline(), id});
            }
        }
        arg.memberp = nullptr;
        for (uint32_t dim = 0; dim < dvsNestedDims(arrayp->dtypep(), vias); ++dim) {
            group.indexIds.push_back(
                newArray(m_funcp->findIntDType(), false, name + "$index" + std::to_string(dim)));
            arg.nest = Arg::Nest::INDEX;
            arg.dim = dim;
            m_args.push_back(arg);
        }
        if (rand && key.second.empty()) {  // A member's rand_mode() is its variable's
            const RandomizeMode mode = {.asUQuad = refp->varp()->user1()};
            if (mode.usesMode && !m_site.checkOnly) m_modeVars.push_back(refp->varp());
        }
        return group;
    }
    // Of fields, the members of the leaves of a nested array of varp through vias (or of any
    // value, if varp is nullptr) that the constraints of the site read, in order
    std::vector<const AstMemberDType*>
    namedLeafMembers(const AstVar* varp, const DvsNestVias& vias,
                     const std::vector<const AstMemberDType*>& fields) {
        std::set<std::string> names;
        for (const DvsSite::Block& block : m_site.blocks) {
            if (!block.itemsp) continue;
            block.itemsp->foreachAndNext([&](AstStructSel* selp) {
                DvsNestVias selVias;
                std::vector<AstNodeExpr*> indices;
                AstNodeExpr* const basep = dvsNestedPath(selp->fromp(), &indices, &selVias);
                const AstVarRef* const refp = VN_CAST(basep, VarRef);
                if (!basep || selVias != vias
                    || indices.size() != dvsNestedDims(basep->dtypep(), vias))
                    return;
                if (varp && (!refp || refp->varp() != varp)) return;
                names.insert(selp->name());
            });
        }
        std::vector<const AstMemberDType*> members;
        for (const AstMemberDType* const memberp : fields) {
            if (names.count(memberp->name())) members.push_back(memberp);
        }
        return members;
    }
    // The problem array of the outer size of group, a random nested array whose size() is
    // constrained, made on first use
    uint32_t nestedOuterId(Nested& group) {
        if (group.outerId < 0) {
            group.outerId = newArray(m_funcp->findBitDType(), true, argName(group.arg) + "$size");
            Arg arg = group.arg;
            arg.nest = Arg::Nest::OUTER;
            m_args.push_back(arg);
        }
        return group.outerId;
    }
    // Whether nodep is a leaf of a nested array, or a member of one of unpacked structs
    static bool isNestedLeaf(AstNodeExpr* nodep) {
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        std::vector<AstNodeExpr*> indices;
        DvsNestVias vias;
        AstNodeExpr* const basep
            = dvsNestedPath(memberSelp ? memberSelp->fromp() : nodep, &indices, &vias);
        return basep && indices.size() == dvsNestedDims(basep->dtypep(), vias);
    }
    // The problem array of nodep, a leaf of a nested array or a member of one (isNestedLeaf)
    uint32_t nestedLeafId(AstNodeExpr* nodep) {
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        DvsNestVias vias;
        AstNodeExpr* const basep
            = dvsNestedPath(memberSelp ? memberSelp->fromp() : nodep, nullptr, &vias);
        const Nested& group = nested(basep, nullptr, vias);
        if (!memberSelp) return group.leafIds[0];
        const auto it = std::find_if(
            group.members.begin(), group.members.end(),
            [&](const AstMemberDType* mp) { return mp && mp->name() == memberSelp->name(); });
        UASSERT_OBJ(it != group.members.end(), nodep, "Not a member with a problem array");
        return group.leafIds[it - group.members.begin()];
    }
    // nodep, a leaf of a nested array or a member of one (isNestedLeaf). At the indices of a
    // 'foreach' over all its dimensions, the leaf of the loop; else the leaf at the indices,
    // 0 if none (IEEE 1800-2023 7.4.6): an OR over the leaves of each one's value if its
    // indices are those
    Value nestedElem(AstNodeExpr* nodep) {
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        std::vector<AstNodeExpr*> indices;
        DvsNestVias vias;
        AstNodeExpr* const basep
            = dvsNestedPath(memberSelp ? memberSelp->fromp() : nodep, &indices, &vias);
        const Nested& group = nested(basep, nullptr, vias);
        const uint32_t id = nestedLeafId(nodep);
        // The loop variables, in order: a fixed-size dimension's index is a select of one
        int64_t level = -1;
        for (size_t dim = 0; dim < indices.size(); ++dim) {
            const AstNodeExpr* indexp = indices[dim];
            const AstSel* const selp = VN_CAST(indexp, Sel);
            if (selp && VN_IS(selp->lsbp(), Const) && VN_AS(selp->lsbp(), Const)->isZero()) {
                indexp = selp->fromp();
            }
            const AstVarRef* const refp = VN_CAST(indexp, VarRef);
            const auto it = refp ? m_loopKeys.find(refp->varp()) : m_loopKeys.end();
            if (it == m_loopKeys.end() || it->second != group.indexIds[dim]
                || (dim && level != m_loopLevels.at(refp->varp()))) {
                level = -1;
                break;
            }
            level = m_loopLevels.at(refp->varp());
        }
        if (level >= 0) return elemValue(id, loopIndex(level));
        std::vector<Value> keys;
        for (AstNodeExpr* const indexp : indices) {
            // Of a fixed-size dimension, a storage index, unsigned at any width
            const Value key = expr(indexp);
            keys.push_back(VN_IS(indexp->backp(), ArraySel) ? asUnsigned(key) : key);
        }
        const uint32_t reduceLevel = m_levels++;
        Value match = logNot(falseValue());
        for (size_t dim = 0; dim < keys.size(); ++dim) {
            match = binary(
                DVS_BIN_AND, match,
                indexMatch(elemValue(group.indexIds[dim], loopIndex(reduceLevel)), keys[dim]),
                true);
        }
        const Value item = elemValue(id, loopIndex(reduceLevel));
        const dvs_expr_t bodyExpr = dvs_builder_expr_ite(
            m_builderp, match.expr, item.expr, constant(0, item.width, item.isSigned).expr);
        --m_levels;
        return {dvs_builder_expr_reduce(m_builderp, DVS_BIN_BOR, id, reduceLevel, bodyExpr),
                item.width, item.isSigned, false};
    }
    // Whether index, a leaf's index in a dimension of a nested array (an int, not negative),
    // is key, an index read of any width: compared as unsigned at 32 bits or more, the key
    // extended by its signedness, so a negative key is none
    Value indexMatch(Value index, Value key) {
        if (key.width < 32) {
            key = {dvs_builder_expr_extend(m_builderp, key.expr, key.width, 32, key.isSigned), 32,
                   key.isSigned, false};
        }
        index = asUnsigned(index);
        if (key.width > 32) {
            index = {dvs_builder_expr_extend(m_builderp, index.expr, 32, key.width, 0), key.width,
                     false, false};
        }
        return binary(DVS_BIN_EQ, index, asUnsigned(key), true);
    }
    Value loopIndex(uint32_t level) {
        return {dvs_builder_expr_loop_index(m_builderp, level), 32, true, false};
    }
    // Element of a problem array
    Value elemValue(uint32_t id, const Value& index) {
        return {dvs_builder_expr_elem(m_builderp, id, index.expr),
                m_arrayInfos[id] & DVS_INFO_WIDTH, (m_arrayInfos[id] >> 31) != 0, false};
    }
    // Whether nodep reads the index of a loop over a dynamic array (its loop variable, or
    // 'item.index' of a reduction over one), so cannot be read before the call
    bool readsLoopIndex(AstNodeExpr* nodep) const {
        return nodep->exists([&](const AstNode* np) {
            if (const AstVarRef* const refp = VN_CAST(np, VarRef)) {
                return m_loopLevels.count(refp->varp()) != 0;
            }
            const AstLambdaArgRef* const argp = VN_CAST(np, LambdaArgRef);
            return argp && argp->index() && m_itemLevel >= 0;
        });
    }
    // Problem variables of a value of dtypep: the product of its unpacked dimensions, times
    // the words of an element wider than 64 bits (newElemVars)
    uint32_t elementCount(const AstNodeDType* dtypep) const {
        uint32_t count = 1;
        for (dtypep = dtypep->skipRefp();
             const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
             dtypep = adtypep->subDTypep()->skipRefp()) {
            count *= adtypep->elementsConst();
        }
        return dtypep->width() > VL_QUADSIZE && !m_wide ? count * dtypep->widthWords() : count;
    }
    // Slots of the part of classp
    const std::vector<AstVar*>& slots(const AstClass* classp) {
        const auto pair = m_slots.emplace(classp, std::vector<AstVar*>{});
        if (pair.second) pair.first->second = dvsSlots(classp);
        return pair.first->second;
    }
    // Number of slots of the part of classp: an array of handles has one per element
    uint32_t slotCount(const AstClass* classp) {
        uint32_t count = 0;
        for (const AstVar* const slotp : slots(classp)) count += elementCount(slotp->dtypep());
        return count;
    }
    // First slot of slotp, a slot member of classp
    uint32_t slotIndex(const AstClass* classp, const AstVar* slotp) {
        const std::vector<AstVar*>& classSlots = slots(classp);
        const auto it = std::find(classSlots.begin(), classSlots.end(), slotp);
        UASSERT_OBJ(it != classSlots.end(), slotp, "Not a slot");
        uint32_t index = 0;
        for (auto prevIt = classSlots.begin(); prevIt != it; ++prevIt) {
            index += elementCount((*prevIt)->dtypep());
        }
        return index;
    }
    // Export index of each variable in the layout of classp
    const std::map<const AstVar*, uint32_t>& layout(AstClass* classp) {
        const auto pair = m_layouts.emplace(classp, std::map<const AstVar*, uint32_t>{});
        if (pair.second) {
            uint32_t index = 0;
            classp->foreachMember([&](AstClass*, AstVar* varp) {
                if (!isLayoutVar(varp)) return;
                pair.first->second.emplace(varp, index);
                index += elementCount(varp->dtypep());
            });
        }
        return pair.first->second;
    }
    // Export index of each array in the array layout of classp: the arrays that the part of
    // classp exports (DvsSite::arrayExportsp), the base class's first, then the class's own in
    // declaration order, so the layout of a class is a prefix of that of a class derived
    // from it
    const std::map<const AstVar*, uint32_t>& arrayLayout(AstClass* classp) {
        const auto pair = m_arrayLayouts.emplace(classp, std::map<const AstVar*, uint32_t>{});
        if (pair.second && m_site.arrayExportsp) {
            uint32_t index = 0;
            classp->foreachMember([&](AstClass*, AstVar* varp) {
                if (m_site.arrayExportsp->count(varp)) pair.first->second.emplace(varp, index++);
            });
        }
        return pair.first->second;
    }
    // The slot path of the object of fromp, a slot path of this object (dvsIsSlotPath), or
    // nullptr for this object; in a site part, from the object randomized (slot 0). False if
    // it selects an element of an array of handles out of range, or is not supported
    bool slotPath(AstNodeExpr* fromp, std::vector<uint32_t>& path) {
        while (fromp) {
            // An element selected by a state index: the whole prefix is a hidden slot
            if (selectsByState(fromp)) {
                const int64_t slot = hiddenSlot(fromp);
                if (slot < 0) return false;
                path.insert(path.begin(), slot);
                break;
            }
            // An element of a slot array: the word selecting it follows the array's slot
            if (AstCMethodHard* const atp = VN_CAST(fromp, CMethodHard)) {
                uint32_t word = 0;
                if (!slotSelector(atp->pinsp(), word)) return false;
                path.insert(path.begin(), word);
                fromp = atp->fromp();
            }
            // An element of an array of handles: its index among the array's slots
            uint32_t element = 0;
            uint32_t stride = 1;
            while (AstArraySel* const arraySelp = VN_CAST(fromp, ArraySel)) {
                const uint32_t elements
                    = VN_AS(arraySelp->fromp()->dtypep()->skipRefp(), UnpackArrayDType)
                          ->elementsConst();
                AstConst* const indexp = newBoundConstp(arraySelp->bitp());
                if (!indexp) {
                    unsupported(arraySelp, "index of an array of class handles that is not a"
                                           " constant or a 'foreach' index");
                    return false;
                }
                const uint64_t index = indexp->num().toUQuad();
                VL_DO_DANGLING(indexp->deleteTree(), indexp);
                if (index >= elements) return false;
                element += index * stride;
                stride *= elements;
                fromp = arraySelp->fromp();
            }
            if (AstMemberRef* const fromSelp = VN_CAST(fromp, MemberRef)) {
                path.insert(path.begin(), slotIndex(dvsHandleClassp(fromSelp->fromp()->dtypep()),
                                                    fromSelp->varp())
                                              + element);
                fromp = fromSelp->fromp();
            } else {
                path.insert(path.begin(),
                            slotIndex(m_site.classp, VN_AS(fromp, VarRef)->varp()) + element);
                fromp = nullptr;
            }
        }
        if (m_site.inlinePart) path.insert(path.begin(), 0);
        return true;
    }
    // First problem variable of the import of nodep: a random variable of an object reached
    // through a slot path (dvsIsSlotPath), or in a site part, one of the object randomized; or
    // -1 if the path selects an element of an array of handles out of range
    int64_t importVarId(AstNodeExpr* nodep) {
        AstMemberRef* const selp = VN_CAST(nodep, MemberRef);
        AstVar* const varp = selp ? selp->varp() : VN_AS(nodep, VarRef)->varp();
        std::vector<uint32_t> path;
        if (!slotPath(selp ? selp->fromp() : nullptr, path)) return -1;
        const std::map<const AstVar*, uint32_t>& exports
            = layout(selp ? dvsHandleClassp(selp->fromp()->dtypep()) : m_site.classp);
        const auto exportIt = exports.find(varp);
        if (exportIt == exports.end()) {
            // Not exported by the object's part: a static rand member reached through a handle
            unsupported(nodep, "static rand member of another object");
            return -1;
        }
        const auto pair = m_importIds.emplace(std::make_pair(path, varp), m_varInfos.size());
        if (!pair.second) return pair.first->second;
        const uint32_t exportIndex = exportIt->second;
        const AstNodeDType* elemDTypep = varp->dtypep()->skipRefToEnump();
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(elemDTypep, UnpackArrayDType)) {
            elemDTypep = adtypep->subDTypep()->skipRefToEnump();
        }
        // The values of an enum are constrained in the part exporting it
        const uint32_t firstId = m_varInfos.size();
        const std::string name = exprName(nodep);
        for (uint32_t i = 0; m_varInfos.size() - firstId < elementCount(varp->dtypep()); ++i) {
            const uint32_t elemId = newElemVars(elemDTypep, false);
            const bool one = elementCount(varp->dtypep()) == m_varInfos.size() - firstId;
            nameVars(elemId, one && !i ? name : name + "[" + std::to_string(i) + "]");
        }
        for (uint32_t id = firstId; id < m_varInfos.size(); ++id) {
            m_varInfos[id] |= DVS_INFO_IMPORT;
            dvs_builder_add_import(m_builderp, id, path.size(), path.data(),
                                   exportIndex + id - firstId);
        }
        return pair.first->second;
    }
    // Whether arrayp is an import array: a random dynamic array or queue of an object reached
    // through a slot path ('s.q'), or in a site part, one of the object randomized
    bool isImportArray(const AstNodeExpr* arrayp) const {
        if (!m_site.part) return false;
        const AstMemberRef* const selp = VN_CAST(arrayp, MemberRef);
        const AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        const AstVar* const varp = selp ? selp->varp() : refp ? refp->varp() : nullptr;
        if (!varp || !varp->rand().isRandomizable() || dvsIsSlotArray(varp->dtypep())) {
            return false;
        }
        return selp ? dvsIsSlotPath(selp->fromp())
                    : m_site.inlinePart && isDynArray(varp->dtypep());
    }
    // Problem array of the import of arrayp (isImportArray): array export k of the part of
    // the object at the end of its slot path, k its index in the array layout of the declared
    // class of the last handle (arrayLayout). It is passed no argument (DVS_INFO_IMPORT).
    uint32_t importArrayId(AstNodeExpr* arrayp) {
        AstMemberRef* const selp = VN_CAST(arrayp, MemberRef);
        AstVar* const varp = selp ? selp->varp() : VN_AS(arrayp, VarRef)->varp();
        std::vector<uint32_t> path;
        const bool inRange = slotPath(selp ? selp->fromp() : nullptr, path);
        const auto it = m_importArrayIds.find(std::make_pair(path, varp));
        if (inRange && it != m_importArrayIds.end()) return it->second;
        // A placeholder if not supported: the problem is not built
        const uint32_t id = newArray(elemDTypep(arrayp), true, exprName(arrayp));
        m_arrayInfos[id] |= DVS_INFO_IMPORT;
        if (!inRange) {
            unsupported(arrayp, "dynamic array or queue of an object in an array of class"
                                " handles at an index out of range");
            return id;
        }
#ifdef DVS_HAS_ARRAY_IMPORTS
        const std::map<const AstVar*, uint32_t>& layout
            = arrayLayout(selp ? dvsHandleClassp(selp->fromp()->dtypep()) : m_site.classp);
        const auto exportIt = layout.find(varp);
        if (exportIt == layout.end()) {
            // V3SolverDvs exports those another object's constraints read before lowering
            unsupported(arrayp, "dynamic array or queue of another object read where it is not"
                                " exported, in a constraint");
            return id;
        }
        m_importArrayIds.emplace(std::make_pair(path, varp), id);
        dvs_builder_add_array_import(m_builderp, id, path.size(), path.data(), exportIt->second);
#else
        unsupported(arrayp, "dynamic array or queue of another object in a constraint (dv-solve"
                            " without array imports)");
#endif
        return id;
    }
    // Problem variable of nodep, a random variable or an element of a random array, or -1 if
    // an index is out of range
    int64_t randRefId(AstNodeExpr* nodep) {
        if (AstVarRef* const refp = VN_CAST(nodep, VarRef)) return varRefId(refp);
        if (AstMemberRef* const selp = VN_CAST(nodep, MemberRef)) return importVarId(selp);
        if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            const int64_t structId = randRefId(selp->fromp());
            return structId < 0 ? -1 : structId + memberOffset(selp);
        }
        AstArraySel* const selp = VN_AS(nodep, ArraySel);
        const int64_t arrayId = randRefId(selp->fromp());
        const AstUnpackArrayDType* const adtypep
            = VN_AS(selp->fromp()->dtypep()->skipRefp(), UnpackArrayDType);
        AstConst* const indexp = newBoundConstp(selp->bitp());
        if (!indexp) {
            unsupported(selp, "array index that is not a constant or a 'foreach' index"
                              " in 'unique' or 'solve before'");
            return -1;
        }
        const uint64_t index = indexp->num().toUQuad();
        VL_DO_DANGLING(indexp->deleteTree(), indexp);
        if (arrayId < 0 || index >= static_cast<uint64_t>(adtypep->elementsConst())) return -1;
        return arrayId + index * varCount(selp);
    }
    // Problem variables of nodep, a random variable, an element of a random array, or an
    // unpacked array of them; refused if an index is out of range
    std::vector<uint32_t> randRefIds(AstNodeExpr* nodep) {
        const int64_t id = randRefId(nodep);
        if (id < 0) {
            unsupported(nodep, "array index out of range");
            return {newVar(1, false, true)};  // A placeholder: the problem is not built
        }
        std::vector<uint32_t> ids;  // An unpacked array's elements are consecutive
        for (uint32_t i = 0; i < varCount(nodep); ++i) ids.push_back(id + i);
        return ids;
    }
    // Problem variable of refp, a random variable: of this object, or in a site part an import
    uint32_t varRefId(AstVarRef* refp) {
        return m_site.inlinePart ? importVarId(refp) : randVarId(refp->varp());
    }
    Value varValue(uint32_t id) {
        return {dvs_builder_expr_var(m_builderp, id), m_varInfos[id] & DVS_INFO_WIDTH,
                (m_varInfos[id] >> 31) != 0, false};
    }
    // A variable of dtypep passed to the call, assigned exprp before it: a local of the
    // function, or for a part a member of the class (it is read after the function returns)
    // Its argument, also passed as a whole if whole
    Arg newTempp(AstNodeExpr* exprp, const std::string& suffix, AstNodeDType* dtypep,
                 bool whole = true) {
        FileLine* const flp = exprp->fileline();
        // A site part is solved before its function returns
        const bool local = !m_site.part || m_site.inlinePart;
        AstVar* varp;
        if (!local) {
            varp = new AstVar{flp, VVarType::MEMBER, "__Vdvs_part_" + suffix, dtypep};
            varp->user2p(m_site.classp);
            m_site.classp->addMembersp(varp);
        } else {
            varp = new AstVar{flp, VVarType::BLOCKTEMP, "__Vdvs_" + suffix, dtypep};
            varp->funcLocal(true);
            m_funcp->addDeclsp(varp);
        }
        const Arg arg{varp, local};
        m_funcp->addStmtsp(
            new AstAssign{flp, newArgRefp(flp, arg, VAccess::WRITE), exprp->cloneTree(false)});
        if (whole) m_args.push_back(arg);
        return arg;
    }
    // The argument of the call for arg: a member of the elements of an array of structs is
    // passed as a view of the array (vlDvsField) that reads and writes it
    static AstNodeExpr* newArgp(FileLine* flp, const Arg& arg) {
        // A member of unpacked structs, as its own argument
        AstNodeExpr* refp = newPathp(flp, arg, VAccess::READWRITE);
        if (arg.fixed) {
            const uint64_t desc = fixedDescMask(arg.varp->dtypep());
            AstCExpr* const cexprp = new AstCExpr{
                flp, desc ? "vlDvsFixed<" + std::to_string(desc) + "ULL>(" : "vlDvsFixed("};
            cexprp->add(refp);
            cexprp->add(")");
            return cexprp;
        }
        // A nested array through members of unpacked structs, or with a descending dimension:
        // a view with their accessors, in the order of a 'foreach' (dvsNestedDescMask)
        const uint64_t nestDesc
            = arg.nest != Arg::Nest::NONE ? dvsNestedDescMask(refp->dtypep(), arg.vias) : 0;
        if (arg.nest != Arg::Nest::NONE && (!arg.vias.empty() || nestDesc)) {
            const std::vector<const AstNodeDType*> elems
                = dvsNestedElemDTypes(arg.varp->dtypep(), arg.vias);
            AstCExpr* const viap
                = new AstCExpr{flp, nestDesc ? "vlDvsNestVia<" + std::to_string(nestDesc) + "ULL>("
                                             : "vlDvsNestVia("};
            viap->add(refp);
            for (size_t dim = 0; dim < arg.vias.size(); ++dim) {
                const AstMemberDType* const memberp = arg.vias[dim];
                if (!memberp) {
                    viap->add(", VlDvsNoVia{}");
                    continue;
                }
                AstCExpr* const elemp = new AstCExpr{flp, AstCExpr::Pure{}, "vlElem"};
                elemp->dtypep(const_cast<AstNodeDType*>(elems[dim]));
                AstStructSel* const selp
                    = new AstStructSel{flp, elemp, const_cast<AstMemberDType*>(memberp)};
                selp->dtypep(memberp->subDTypep());
                viap->add(", [](auto& vlElem) -> auto& { return ");
                viap->add(selp);
                viap->add("; }");
            }
            viap->add(")");
            refp = viap;
        }
        if (arg.nest != Arg::Nest::NONE && arg.nest != Arg::Nest::LEAVES) {
            std::string view = "vlDvsNestIndex<" + std::to_string(arg.dim) + ">(";
            if (arg.nest == Arg::Nest::ROWS) view = "vlDvsNestRows(";
            if (arg.nest == Arg::Nest::OUTER) view = "vlDvsNestOuter(";
            AstCExpr* const cexprp = new AstCExpr{flp, view};
            cexprp->add(refp);
            cexprp->add(")");
            return cexprp;
        }
        if (arg.nest == Arg::Nest::LEAVES && !arg.memberp) {
            AstCExpr* const cexprp = new AstCExpr{flp, "vlDvsNested("};
            cexprp->add(refp);
            cexprp->add(", [](auto& vlElem) -> auto& { return vlElem; })");
            return cexprp;
        }
        if (arg.ordinals) {
            AstCExpr* const cexprp = new AstCExpr{flp, "vlDvsOrdinals("};
            cexprp->add(refp);
            cexprp->add(")");
            return cexprp;
        }
        if (arg.leaves && !arg.memberp) {
            AstCExpr* const cexprp = new AstCExpr{flp, "vlDvsLeaves("};
            cexprp->add(refp);
            cexprp->add(", [](auto& vlElem) -> auto& { return vlElem; })");
            return cexprp;
        }
        if (!arg.memberp) return refp;
        // A StructSel, which V3Name renames with the member, or a MemberRef
        AstCExpr* const elemp = new AstCExpr{flp, AstCExpr::Pure{}, "vlElem"};
        const bool nest = arg.nest == Arg::Nest::LEAVES;
        const AstNodeDType* elemDTypep = arg.varp->dtypep()->skipRefp()->subDTypep();
        if (arg.leaves) elemDTypep = dvsAssocLeafDTypep(arg.varp->dtypep());
        if (nest) elemDTypep = dvsNestedLeafDTypep(arg.varp->dtypep(), arg.vias);
        elemp->dtypep(const_cast<AstNodeDType*>(elemDTypep));
        AstNodeExpr* selp;
        if (AstVar* const memberVarp = const_cast<AstVar*>(VN_CAST(arg.memberp, Var))) {
            selp = new AstMemberRef{flp, elemp, memberVarp};
        } else {
            selp = new AstStructSel{flp, elemp,
                                    const_cast<AstMemberDType*>(VN_AS(arg.memberp, MemberDType))};
        }
        selp->dtypep(memberDTypep(arg.memberp));
        if (arg.elem >= 0) {
            // An element of a member of fixed-size unpacked arrays: its index in each
            // dimension, outermost first, of its storage index
            std::vector<const AstUnpackArrayDType*> dims;
            for (const AstNodeDType* dtypep = selp->dtypep()->skipRefp();
                 const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
                 dtypep = adtypep->subDTypep()->skipRefp()) {
                dims.push_back(adtypep);
            }
            std::vector<int> indices(dims.size());
            int elem = arg.elem;
            for (size_t n = dims.size(); n--;) {
                indices[n] = elem % dims[n]->elementsConst();
                elem /= dims[n]->elementsConst();
            }
            for (const int index : indices) selp = new AstArraySel{flp, selp, index};
        }
        AstCExpr* const cexprp = new AstCExpr{flp, arg.leaves ? "vlDvsLeaves("
                                                   : nest     ? "vlDvsNested("
                                                              : "vlDvsField("};
        cexprp->add(refp);
        cexprp->add(", [](auto& vlElem) -> auto& { return ");
        cexprp->add(selp);
        cexprp->add("; })");
        return cexprp;
    }
    // The value arg's variable and path select: the variable, or a member of unpacked structs
    static AstNodeExpr* newPathp(FileLine* flp, const Arg& arg, VAccess access = VAccess::READ) {
        AstNodeExpr* refp = newArgRefp(flp, arg, access);
        for (const Arg::Step& step : arg.path) {
            if (step.memberp) {
                refp = new AstStructSel{flp, refp, const_cast<AstMemberDType*>(step.memberp)};
                refp->dtypep(step.memberp->subDTypep());
            } else {
                refp = new AstArraySel{flp, refp, static_cast<int>(step.index)};
            }
        }
        return refp;
    }
    static AstVarRef* newArgRefp(FileLine* flp, const Arg& arg, VAccess access) {
        if (arg.local) return new AstVarRef{flp, arg.varp, access};
        return new AstVarRef{flp, VN_AS(arg.varp->user2p(), NodeModule), arg.varp, access};
    }
    // The value of the problem variables from id of an element of elemDTypep (newElemVars):
    // the variable, or the concatenation of its words
    Value elemVarsValue(uint32_t id, const AstNodeDType* elemDTypep) {
        if (elemDTypep->width() <= VL_QUADSIZE || m_wide) return stateVarValue(id);
        std::vector<Value> words;
        for (int word = 0; word < elemDTypep->widthWords(); ++word) {
            words.push_back(varValue(id + word));
        }
        return wordsValue(words, elemDTypep->isSigned());
    }
    // The value of words, the 32-bit words of a value of isSigned, least significant first
    Value wordsValue(const std::vector<Value>& words, bool isSigned) {
        Value result = words.back();
        for (size_t i = words.size() - 1; i-- > 0;) result = concat(result, words[i]);
        return isSigned ? asSigned(result) : result;
    }
    // STATE variable holding the value of exprp, evaluated before the call (unless m_wide,
    // one per 32-bit word of a value wider than 64 bits)
    Value stateValue(AstNodeExpr* exprp) {
        const AstNodeVarRef* const refp = VN_CAST(exprp, NodeVarRef);
        const uint32_t width = exprp->width();
        const bool isSigned = exprp->isSigned();
        AstNodeDType* const dtypep
            = exprp->findBitDType(width, width, VSigning::fromBool(isSigned));
        if (refp) {
            const auto it = m_varIds.find(refp->varp());
            if (it != m_varIds.end()) return elemVarsValue(it->second, dtypep);
        }
        const Arg arg = newTempp(exprp, "state" + std::to_string(m_varInfos.size()), dtypep);
        const uint32_t id = newElemVars(dtypep, true);
        const std::string name = exprName(exprp);
        nameVars(id, name.empty() ? argName(arg) : name);
        if (refp) m_varIds.emplace(refp->varp(), id);
        return elemVarsValue(id, dtypep);
    }
    // STATE variables holding the elements of arrayp, a fixed-size unpacked array evaluated
    // before the call, in storage order: the value of each element
    std::vector<Value> stateValues(AstNodeExpr* arrayp) {
        AstNodeExpr* const boundp = newBoundp(arrayp);
        const Arg arg
            = newTempp(boundp, "state" + std::to_string(m_varInfos.size()), arrayp->dtypep());
        VL_DO_DANGLING(boundp->deleteTree(), boundp);
        const AstNodeDType* const elemp = innerElemDTypep(arrayp->dtypep());
        std::vector<Value> result;
        const uint32_t words = elemp->width() > VL_QUADSIZE && !m_wide ? elemp->widthWords() : 1;
        std::string name = exprName(arrayp);
        if (name.empty()) name = argName(arg);
        for (uint32_t i = 0; i < elementCount(arrayp->dtypep()) / words; ++i) {
            const uint32_t id = newElemVars(elemp, true);
            nameVars(id, name + "[" + std::to_string(i) + "]");
            result.push_back(elemVarsValue(id, elemp));
        }
        return result;
    }
    // The element type of the innermost unpacked dimension of dtypep
    static const AstNodeDType* innerElemDTypep(const AstNodeDType* dtypep) {
        dtypep = dtypep->skipRefToEnump();
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType)) {
            dtypep = adtypep->subDTypep()->skipRefToEnump();
        }
        return dtypep;
    }
    // A STATE bit is a condition as is, so dv-solve knows it before solving, as it must know
    // a guard of a read through a null handle ('h != null')
    Value stateVarValue(uint32_t id) {
        Value value = varValue(id);
        value.isBool = value.width == 1;
        return value;
    }

    // A copy of nodep, with each foreach loop variable and 'item.index' replaced by its value
    // ('item' itself depends on a random variable, so is not in nodep)
    AstNodeExpr* newBoundp(AstNodeExpr* nodep) {
        AstNodeExpr* clonep = nodep->cloneTree(false);
        std::vector<std::pair<AstNodeExpr*, int64_t>> binds;
        clonep->foreach([&](AstVarRef* refp) {
            const auto it = m_loopValues.find(refp->varp());
            if (it != m_loopValues.end()) binds.emplace_back(refp, it->second);
        });
        if (m_itemp) {
            std::set<const AstLambdaArgRef*> nested;  // Of a 'with' in nodep
            clonep->foreach([&](AstWith* withp) {
                withp->foreach([&](const AstLambdaArgRef* refp) { nested.insert(refp); });
            });
            clonep->foreach([&](AstLambdaArgRef* refp) {
                if (!nested.count(refp)) binds.emplace_back(refp, m_itemIndex);
            });
        }
        for (const auto& bind : binds) {
            AstNodeExpr* const refp = bind.first;
            V3Number num{refp, refp->width()};
            num.setQuad(bind.second);
            num.isSigned(refp->isSigned());
            AstConst* const constp = new AstConst{refp->fileline(), num};
            if (refp == clonep) {
                clonep = constp;
            } else {
                refp->replaceWith(constp);
            }
            VL_DO_DANGLING(refp->deleteTree(), refp);
        }
        return clonep;
    }
    // The value of nodep with the foreach loop variables replaced, if it is a constant, as a
    // new node; else nullptr
    AstConst* newBoundConstp(AstNodeExpr* nodep) {
        AstNodeExpr* const boundp = newBoundp(nodep);
        AstConst* const constp = dvsNewConstp(boundp);
        VL_DO_DANGLING(boundp->deleteTree(), boundp);
        return constp;
    }

    // Expressions
    // A constant of num's bits, zero-extended to width
    Value constant(const V3Number& num, uint32_t width, bool isSigned) {
        if (width <= VL_QUADSIZE) return constant(num.toUQuad(), width, isSigned);
        std::vector<uint64_t> limbs((width + VL_QUADSIZE - 1) / VL_QUADSIZE);  // LSB first
        for (int word = 0; word < VL_WORDS_I(std::min<int>(num.width(), width)); ++word) {
            limbs[word / 2] |= static_cast<uint64_t>(num.edataWord(word))
                               << (VL_EDATASIZE * (word % 2));
        }
        const bool nonZero
            = std::any_of(limbs.begin(), limbs.end(), [](uint64_t limb) { return limb != 0; });
        return {
            dvs_builder_expr_const_wide(m_builderp, limbs.size(), limbs.data(), width, isSigned),
            width, isSigned, false, nonZero};
    }
    // A constant of value, zero-extended to width
    Value constant(uint64_t value, uint32_t width, bool isSigned) {
        if (width > VL_QUADSIZE) {
            std::vector<uint64_t> limbs((width + VL_QUADSIZE - 1) / VL_QUADSIZE);  // LSB first
            limbs[0] = value;
            return {dvs_builder_expr_const_wide(m_builderp, limbs.size(), limbs.data(), width,
                                                isSigned),
                    width, isSigned, false, value != 0};
        }
        const bool nonZero = (value & VL_MASK_Q(width)) != 0;
        return {
            dvs_builder_expr_const_sized(m_builderp, static_cast<int64_t>(value), isSigned, width),
            width, isSigned, false, nonZero};
    }
    // All ones (-1 if isSigned) of width
    Value allOnes(AstNode* nodep, uint32_t width, bool isSigned) {
        V3Number num{nodep, static_cast<int>(width)};
        num.setAllBits1();
        return constant(num, width, isSigned);
    }
    Value falseValue() { return boolValue(false); }
    // A condition known to hold, or not. That known to hold is one node: addHard() leaves out
    // a constraint of it.
    Value boolValue(bool value) {
        if (value && m_trueSet) return {m_true, 1, false, true, 1};
        const dvs_expr_t expr = dvs_builder_expr_const_sized(m_builderp, value, 0, 1);
        if (value) {
            m_true = expr;
            m_trueSet = true;
        }
        return {expr, 1, false, true, value};
    }
    Value binary(dvs_binop_t op, const Value& lhs, const Value& rhs, bool isBool) {
        // A condition with a known operand, as unrolling a foreach leaves 'i > 0 -> ...'
        if (isBool && (op == DVS_BIN_AND || op == DVS_BIN_OR)
            && (lhs.known >= 0 || rhs.known >= 0)) {
            // The value of 'a || b' if a is true, of 'a && b' if a is false
            const bool decides = op == DVS_BIN_OR;
            if (lhs.known == decides || rhs.known == decides) return boolValue(decides);
            return asBool(lhs.known >= 0 ? rhs : lhs);
        }
        return {dvs_builder_expr_binary(m_builderp, op, lhs.expr, rhs.expr),
                isBool ? 1 : lhs.width, !isBool && lhs.isSigned, isBool};
    }
    Value asUnsigned(const Value& value) {
        if (!value.isSigned) return value;
        return {dvs_builder_expr_extract(m_builderp, value.expr, value.width - 1, 0), value.width,
                false, false};
    }
    Value asSigned(const Value& value) {
        if (value.isSigned) return value;
        return {dvs_builder_expr_sv_cast(m_builderp, value.expr, value.width, value.width, 0, 1),
                value.width, true, false};
    }
    Value asBool(const Value& value) {
        if (value.known >= 0) return boolValue(value.known);
        if (value.isBool) return value;
        return binary(DVS_BIN_NEQ, value, constant(0, value.width, value.isSigned), true);
    }
    Value logNot(const Value& value) {
        if (value.known >= 0) return boolValue(!value.known);
        return {dvs_builder_expr_unary(m_builderp, DVS_UN_NOT, asBool(value).expr), 1, false,
                true};
    }
    // Operator op on operands of the same signedness
    Value sameSign(dvs_binop_t op, Value lhs, Value rhs, bool isBool) {
        if (lhs.isSigned != rhs.isSigned) {
            lhs = asUnsigned(lhs);
            rhs = asUnsigned(rhs);
        }
        return binary(op, lhs, rhs, isBool);
    }
    // Comparison, signed if both operands are signed (IEEE 1800-2023 11.8.1)
    Value compare(dvs_binop_t op, const Value& lhs, const Value& rhs) {
        if (lhs.isSigned && rhs.isSigned) return binary(op, lhs, rhs, true);
        return binary(op, asUnsigned(lhs), asUnsigned(rhs), true);
    }
    // Operator op on signed or unsigned operands
    Value signedOp(dvs_binop_t op, AstNodeBiop* nodep, bool isSigned, bool isBool) {
        const Value lhs = expr(nodep->lhsp());
        const Value rhs = expr(nodep->rhsp());
        if (isSigned) return binary(op, asSigned(lhs), asSigned(rhs), isBool);
        return binary(op, asUnsigned(lhs), asUnsigned(rhs), isBool);
    }
    Value shift(dvs_binop_t op, AstNodeBiop* nodep, const Value& lhs) {
        return binary(op, lhs, asUnsigned(expr(nodep->rhsp())), false);
    }
    Value logic(dvs_binop_t op, AstNodeBiop* nodep) {
        return binary(op, asBool(expr(nodep->lhsp())), asBool(expr(nodep->rhsp())), true);
    }
    Value bitwise(dvs_binop_t op, AstNodeBiop* nodep) {
        const Value lhs = expr(nodep->lhsp());
        const Value rhs = expr(nodep->rhsp());
        Value result = sameSign(op, lhs, rhs, false);
        result.isBool = lhs.isBool && rhs.isBool;
        return result;
    }
    Value concat(const Value& hi, const Value& lo) {
        return {dvs_builder_expr_concat(m_builderp, asUnsigned(hi).expr, asUnsigned(lo).expr,
                                        lo.width),
                hi.width + lo.width, false, false};
    }
    // A new random variable of the problem only, which a constraint defines, and the call
    // passes a temporary for
    Value newAuxVar(AstNodeExpr* nodep, uint32_t width, bool isSigned) {
        AstConst* const zerop = new AstConst{nodep->fileline(), AstConst::WidthedValue{},
                                             static_cast<int>(width), 0};
        const Arg arg = newTempp(zerop, "aux" + std::to_string(m_varInfos.size()),
                                 nodep->findBitDType(width, width, VSigning::fromBool(isSigned)));
        VL_DO_DANGLING(zerop->deleteTree(), zerop);
        const uint32_t id = newVar(width, isSigned, false);
        nameVars(id, argName(arg));
        return varValue(id);
    }
    // $countones(argp) or $clog2(argp) of nodep, as a new variable of the width and
    // signedness: dv-solve defines a variable by one of a variable (EXPR_COUNTONES,
    // EXPR_CLOG2), which V3SolverDvsCheck allows outside loops over dynamic arrays only
    Value bitFunction(AstNodeExpr* nodep, AstNodeExpr* argp, bool clog2, uint32_t width,
                      bool isSigned) {
        if (m_levels) {
            unsupported(nodep, nodep->prettyOperatorName()
                                   + " in a 'foreach' or reduction over a dynamic array");
            return constant(0, width, isSigned);
        }
        // A variable read as is, else a new one equal to argp
        Value operand = expr(argp);
        if (!VN_IS(argp, VarRef)) {
            const Value arg = asUnsigned(operand);
            operand = newAuxVar(argp, arg.width, false);
            addHard(binary(DVS_BIN_EQ, operand, arg, true).expr, nodep->fileline());
        }
        const Value result = newAuxVar(nodep, width, isSigned);
        addHard(clog2 ? dvs_builder_expr_clog2(m_builderp, result.expr, operand.expr)
                      : dvs_builder_expr_countones(m_builderp, result.expr, operand.expr),
                nodep->fileline());
        return result;
    }
    // $countbits(x, control...): the ones, the zeros (the width less the ones), or both, of
    // the constant controls (IEEE 1800-2023 20.9); 2-state, so 'x and 'z count nothing
    Value countBits(AstCountBits* nodep) {
        bool ones = false;
        bool zeros = false;
        for (AstNodeExpr* const ctrlp : {nodep->rhsp(), nodep->thsp(), nodep->fhsp()}) {
            const V3Number& num = VN_AS(ctrlp, Const)->num();
            ones = ones || num.bitIs1(0);
            zeros = zeros || num.bitIs0(0);
        }
        const uint32_t width = nodep->width();
        const uint32_t argWidth = nodep->lhsp()->width();
        if (ones && zeros) return constant(argWidth, width, nodep->isSigned());
        if (!ones && !zeros) return constant(0, width, nodep->isSigned());
        const Value count = bitFunction(nodep, nodep->lhsp(), false, width, nodep->isSigned());
        if (ones) return count;
        return binary(DVS_BIN_SUB, constant(argWidth, width, count.isSigned), count, false);
    }
    // base ** exponent (IEEE 1800-2023 11.4.3) of a constant exponent, or of a base of 2;
    // operands of the signedness of the operator, the base of the result's width
    Value power(AstNodeBiop* nodep) {
        const bool baseSigned = VN_IS(nodep, PowSS) || VN_IS(nodep, PowSU);
        const bool expSigned = VN_IS(nodep, PowSS) || VN_IS(nodep, PowUS);
        const uint32_t width = nodep->width();
        UASSERT_OBJ(nodep->lhsp()->width() == width, nodep, "Base not of the result's width");
        AstConst* const expp = nodep->rhsp()->user1() ? nullptr : newBoundConstp(nodep->rhsp());
        if (expp) {
            const Value base
                = baseSigned ? asSigned(expr(nodep->lhsp())) : asUnsigned(expr(nodep->lhsp()));
            const V3Number num = expp->num();
            VL_DO_DANGLING(expp->deleteTree(), expp);
            if (expSigned && num.bitIs1(num.width() - 1)) {
                // 1 of a base of 1, -1 or 1 of a signed base of -1 by the exponent's parity,
                // else 0 (also of a base of 0, which is X, as the simulator gives)
                Value result = constant(0, width, baseSigned);
                if (baseSigned) {
                    const Value minusOne = allOnes(nodep, width, true);
                    const Value odd = num.bitIs1(0) ? minusOne : constant(1, width, true);
                    result = {dvs_builder_expr_ite(m_builderp,
                                                   binary(DVS_BIN_EQ, base, minusOne, true).expr,
                                                   odd.expr, result.expr),
                              width, true, false};
                }
                const Value one = constant(1, width, baseSigned);
                return {dvs_builder_expr_ite(m_builderp, binary(DVS_BIN_EQ, base, one, true).expr,
                                             one.expr, result.expr),
                        width, baseSigned, false};
            }
            // Square and multiply, wrapping to the width; 1 for an exponent of 0
            Value result = constant(1, width, baseSigned);
            Value square = base;
            bool first = true;
            for (uint64_t k = num.toUQuad(); k; k >>= 1) {
                if (k & 1) {
                    result = first ? square : binary(DVS_BIN_MUL, result, square, false);
                    first = false;
                }
                if (k > 1) square = binary(DVS_BIN_MUL, square, square, false);
            }
            return result;
        }
        // 2 ** n: 1 << n, which is 0 once n reaches the width, and 0 for a negative n
        const Value n = expr(nodep->rhsp());
        const Value shifted
            = binary(DVS_BIN_LSHIFT, constant(1, width, baseSigned), asUnsigned(n), false);
        if (!expSigned) return shifted;
        const Value negative = binary(DVS_BIN_LT, asSigned(n), constant(0, n.width, true), true);
        return {dvs_builder_expr_ite(m_builderp, negative.expr,
                                     constant(0, width, baseSigned).expr, shifted.expr),
                width, baseSigned, false};
    }
    // Values of nodep, a random variable, an element of a random array, or an unpacked array
    // of them, one per element in storage order
    std::vector<Value> values(AstNodeExpr* nodep) {
        if (AstStructSel* const memberSelp = VN_CAST(nodep, StructSel)) {
            // Those of the member, among those of its struct
            const std::vector<Value> from = values(memberSelp->fromp());
            const auto firstIt = from.begin() + memberOffset(memberSelp);
            return {firstIt, firstIt + varCount(nodep)};
        }
        AstArraySel* const selp = VN_CAST(nodep, ArraySel);
        if (!selp) {
            std::vector<Value> result;
            for (const uint32_t id : randRefIds(nodep)) result.push_back(varValue(id));
            return result;
        }
        const std::vector<Value> from = values(selp->fromp());
        const uint32_t stride = varCount(nodep);
        const uint32_t elements = from.size() / stride;
        std::vector<Value> result(stride, constant(0, from[0].width, from[0].isSigned));
        AstConst* const indexp = newBoundConstp(selp->bitp());
        if (indexp) {
            const uint64_t index = indexp->num().toUQuad();
            VL_DO_DANGLING(indexp->deleteTree(), indexp);
            if (index < elements) {
                std::copy_n(from.begin() + index * stride, stride, result.begin());
            }
            return result;
        }
        // A choice over the elements
        const Value index = asUnsigned(expr(selp->bitp()));
        for (uint32_t i = elements; i-- > 0;) {
            const Value cond = binary(DVS_BIN_EQ, index, constant(i, index.width, false), true);
            for (uint32_t j = 0; j < stride; ++j) {
                result[j].expr = dvs_builder_expr_ite(m_builderp, cond.expr,
                                                      from[i * stride + j].expr, result[j].expr);
                result[j].known = -1;
            }
        }
        return result;
    }
    // values() of nodep, with the words of each element wider than 64 bits (unless m_wide)
    // as one value
    std::vector<Value> elementValues(AstNodeExpr* nodep) {
        std::vector<Value> result = values(nodep);
        const AstNodeDType* const elemp = innerElemDTypep(nodep->dtypep());
        if (elemp->width() <= VL_QUADSIZE || m_wide || dvsUnpackedStructp(elemp)) return result;
        const uint32_t words = elemp->widthWords();
        std::vector<Value> joined;
        for (size_t i = 0; i + words <= result.size(); i += words) {
            joined.push_back(
                wordsValue({result.begin() + i, result.begin() + i + words}, elemp->isSigned()));
        }
        return joined;
    }
    // The value of nodep, a random variable or an element or member of one
    Value readValue(AstNodeExpr* nodep) { return elementValues(nodep).front(); }
    // The index of the first element, in storage order, of nodep, an array reduced: the low
    // index of a fixed-size array's range, 0 of a dynamic array or queue
    static int32_t itemLo(const AstNodeExpr* nodep) {
        const AstUnpackArrayDType* const adtypep
            = VN_CAST(nodep->dtypep()->skipRefp(), UnpackArrayDType);
        return adtypep ? adtypep->declRange().lo() : 0;
    }
    Value reduction(AstCMethodHard* nodep) {
        dvs_binop_t op;
        switch (nodep->method()) {
        case VCMethod::ARRAY_R_AND: op = DVS_BIN_BAND; break;
        case VCMethod::ARRAY_R_OR: op = DVS_BIN_BOR; break;
        case VCMethod::ARRAY_R_PRODUCT: op = DVS_BIN_MUL; break;
        case VCMethod::ARRAY_R_SUM: op = DVS_BIN_ADD; break;
        case VCMethod::ARRAY_R_XOR: op = DVS_BIN_BXOR; break;
        default: nodep->v3fatalSrc("Method not accepted by dvsIsMappable");
        }
        AstWith* const withp = nodep->withp();
        if (isDynArray(nodep->fromp()->dtypep()) || fixedRef(nodep->fromp())) {
            // One 'with' expression over a loop index, folded by dv-solve
            const uint32_t id = arrayId(nodep->fromp());
            const uint32_t level = m_levels++;
            VL_RESTORER(m_itemp);
            VL_RESTORER(m_itemLevel);
            const Value item = elemValue(id, loopIndex(level));
            m_itemp = &item;
            m_itemLevel = level;
            VL_RESTORER(m_itemFixed);
            VL_RESTORER(m_itemFixedLast);
            VL_RESTORER(m_itemLo);
            m_itemFixed = fixedRef(nodep->fromp()) != nullptr;
            m_itemFixedLast = -1;
            if (m_itemFixed) {
                const AstUnpackArrayDType* const dimp
                    = unpackedDims(fixedRef(nodep->fromp())->dtypep())[0];
                if (dvsDescends(dimp)) m_itemFixedLast = dimp->elementsConst() - 1;
            }
            m_itemLo = itemLo(nodep->fromp());
            const Value body = withp ? expr(VN_AS(withp->exprp(), NodeExpr)) : item;
            --m_levels;
            return {dvs_builder_expr_reduce(m_builderp, op, id, level, body.expr), body.width,
                    body.isSigned, false};
        }
        const std::vector<Value> items = elementValues(nodep->fromp());
        VL_RESTORER(m_itemp);
        VL_RESTORER(m_itemIndex);
        VL_RESTORER(m_itemLevel);
        m_itemLevel = -1;  // 'item.index' is bound by newBoundp
        const int32_t lo = itemLo(nodep->fromp());
        Value result = items[0];
        for (size_t i = 0; i < items.size(); ++i) {
            m_itemp = &items[i];
            m_itemIndex = lo + static_cast<int64_t>(i);
            const Value term = withp ? expr(VN_AS(withp->exprp(), NodeExpr)) : items[i];
            result = i ? binary(op, result, term, false) : term;
        }
        return result;
    }
    // If nodep selects an element of an associative array, or a member or element of one
    // (through array and member selects): that associative array select, nearest nodep
    static AstAssocSel* assocPath(AstNodeExpr* nodep) {
        while (true) {
            if (AstAssocSel* const selp = VN_CAST(nodep, AssocSel)) return selp;
            if (AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                nodep = selp->fromp();
            } else if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                nodep = selp->fromp();
            } else {
                return nullptr;
            }
        }
    }
    // nodep, an element of an associative array (assocPath), or a member of one of unpacked
    // structs; or of an associative array of leaves (dvsAssocLeaves), a leaf, or a member of
    // one, through all the keys and indices that select it. At the key of a 'foreach' over
    // the array, the element of the loop; else the element with the keys, 0 if none (IEEE
    // 1800-2023 7.8.6): an OR over the elements of each one's value if its key is the key,
    // the key read before the call (its ordinal, if dvsAssocOrdinalKeys)
    Value assocElem(AstNodeExpr* nodep, int32_t elem = -1) {
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        std::vector<AstNodeExpr*> keys;  // Keys and indices, the array's first
        AstNodeExpr* arrayp = memberSelp ? memberSelp->fromp() : nodep;
        while (true) {
            if (AstAssocSel* const selp = VN_CAST(arrayp, AssocSel)) {
                keys.insert(keys.begin(), selp->bitp());
                arrayp = selp->fromp();
            } else if (AstArraySel* const selp = VN_CAST(arrayp, ArraySel)) {
                keys.insert(keys.begin(), selp->bitp());
                arrayp = selp->fromp();
            } else {
                break;
            }
        }
        const uint32_t firstId = arrayId(arrayp);
        const uint32_t keyId = keyArrayId(firstId);
        uint32_t id = firstId;
        if (memberSelp) {
            // Of a member of fixed-size unpacked arrays, its element elem (fieldElem())
            const int64_t index
                = fieldIndex(arrayFields(arrayp), nullptr, memberSelp->name(), elem);
            UASSERT_OBJ(index >= 0, nodep, "Not a member with a problem array");
            id += index;
        }
        // The key of a 'foreach' over the array: the element of the loop
        const AstVarRef* const keyRefp = keys.size() == 1 ? VN_CAST(keys[0], VarRef) : nullptr;
        const auto keyIt = keyRefp ? m_loopKeys.find(keyRefp->varp()) : m_loopKeys.end();
        if (keyIt != m_loopKeys.end() && keyIt->second == keyId) {
            return elemValue(id, loopIndex(m_loopLevels.at(keyRefp->varp())));
        }
        Value key;
        if (dvsAssocOrdinalKeys(arrayp->dtypep())) {
            FileLine* const flp = nodep->fileline();
            AstCExpr* const cexprp = new AstCExpr{flp, "vlDvsOrdinal("};
            cexprp->add(arrayp->cloneTree(false));
            for (AstNodeExpr* const keyp : keys) {
                cexprp->add(", ");
                cexprp->add(keyp->cloneTree(false));
            }
            cexprp->add(")");
            cexprp->dtypeSetUInt32();
            AstNodeExpr* const boundp = newBoundp(cexprp);
            key = stateValue(boundp);
            VL_DO_DANGLING(boundp->deleteTree(), boundp);
            VL_DO_DANGLING(cexprp->deleteTree(), cexprp);
        } else {
            key = expr(keys[0]);
        }
        const uint32_t level = m_levels++;
        const Value item = elemValue(id, loopIndex(level));
        const Value match = sameSign(DVS_BIN_EQ, elemValue(keyId, loopIndex(level)), key, true);
        const dvs_expr_t bodyExpr = dvs_builder_expr_ite(
            m_builderp, match.expr, item.expr, constant(0, item.width, item.isSigned).expr);
        --m_levels;
        return {dvs_builder_expr_reduce(m_builderp, DVS_BIN_BOR, id, level, bodyExpr), item.width,
                item.isSigned, false};
    }
    static bool isUnpackedArray(const AstNodeExpr* nodep) {
        return VN_IS(nodep->dtypep()->skipRefp(), UnpackArrayDType);
    }
    // 'a == b' of fixed-size unpacked arrays: each pair of elements equal (IEEE 1800-2023
    // 7.4.6); of a random one its elements, at a random index a choice (values()), else
    // the elements read before the call
    Value arrayEqual(AstNodeBiop* nodep) {
        const auto elements = [&](AstNodeExpr* sidep) {
            return sidep->user1() ? elementValues(sidep) : stateValues(sidep);
        };
        const std::vector<Value> lhs = elements(nodep->lhsp());
        const std::vector<Value> rhs = elements(nodep->rhsp());
        UASSERT_OBJ(lhs.size() == rhs.size(), nodep, "Unpacked array compare of other sizes");
        Value result = logNot(falseValue());
        for (size_t i = 0; i < lhs.size(); ++i) {
            result = binary(DVS_BIN_AND, result, sameSign(DVS_BIN_EQ, lhs[i], rhs[i], true), true);
        }
        return result;
    }
    // 'x inside {arr}': arr.or() with (item == x) (IEEE 1800-2023 11.4.13), false if empty
    Value inside(AstCMethodHard* nodep) {
        const Value value = expr(nodep->pinsp());
        AstNodeExpr* const fromp = nodep->fromp();
        if (isDynArray(fromp->dtypep()) || fixedRef(fromp)) {
            // Folded by dv-solve over the elements of the call
            AstNodeExpr* const boundp = newBoundp(fromp);
            const uint32_t id = arrayId(boundp);
            VL_DO_DANGLING(boundp->deleteTree(), boundp);
            const uint32_t level = m_levels++;
            const Value body = sameSign(DVS_BIN_EQ, elemValue(id, loopIndex(level)), value, true);
            --m_levels;
            return {dvs_builder_expr_reduce(m_builderp, DVS_BIN_BOR, id, level, body.expr), 1,
                    false, true};
        }
        Value result = falseValue();
        for (const Value& item : fromp->user1() ? elementValues(fromp) : stateValues(fromp)) {
            result = binary(DVS_BIN_OR, result, sameSign(DVS_BIN_EQ, item, value, true), true);
        }
        return result;
    }
    Value expr(AstNodeExpr* nodep) {
        // The size of an associative array is not random: read before the call
        const AstCMethodHard* const sizep = VN_CAST(nodep, CMethodHard);
        const bool stateSize = sizep && sizep->method() == VCMethod::ASSOC_SIZE;
        if ((!nodep->user1() || stateSize) && !readsLoopIndex(nodep)) {
            // A constant expression is a constant, anything else is read before the call
            AstNodeExpr* const boundp = newBoundp(nodep);
            AstConst* const constp = dvsNewConstp(boundp);
            const Value value = constp
                                    ? constant(constp->num(), constp->width(), constp->isSigned())
                                    : stateValue(boundp);
            if (constp) VL_DO_DANGLING(constp->deleteTree(), constp);
            VL_DO_DANGLING(boundp->deleteTree(), boundp);
            return value;
        }
        AstCMethodHard* const nullAtp = dvsSlotNullComparep(nodep);
        if (nullAtp && selectsByState(nullAtp) && !nullAtp->pinsp()->user1()
            && !readsLoopIndex(nullAtp->pinsp())) {
            // An element selected by a state index (a hidden slot): read before the call
            AstNodeExpr* const boundp = newBoundp(nodep);
            const Value value = stateValue(boundp);
            VL_DO_DANGLING(boundp->deleteTree(), boundp);
            return value;
        }
        if (AstCMethodHard* const atp = nullAtp) {
            // Whether a handle is null is known when the parts are assembled, so is a guard
            uint32_t word;
            slotSelector(atp->pinsp(), word);
            Value bit = elemValue(arrayId(atp->fromp()), expr(atp->pinsp()));
            bit.isBool = true;
            return VN_IS(nodep, Eq) ? logNot(bit) : bit;
        }
        AstNodeBiop* const biopp = VN_CAST(nodep, NodeBiop);
        const uint32_t width = nodep->width();
        switch (nodep->type()) {
        case VNType::VarRef: {
            AstVar* const varp = VN_AS(nodep, VarRef)->varp();
            const auto it = m_loopLevels.find(varp);
            if (it == m_loopLevels.end()) {
                // Unless m_wide, the words of one wider than 64 bits
                if (width > VL_QUADSIZE && !m_wide) return readValue(nodep);
                return varValue(varRefId(VN_AS(nodep, VarRef)));
            }
            const auto fixedIt = m_fixedLoops.find(varp);
            if (fixedIt != m_fixedLoops.end()) return fixedLoopValue(fixedIt->second);
            const auto keyIt = m_loopKeys.find(varp);
            if (keyIt != m_loopKeys.end()) return elemValue(keyIt->second, loopIndex(it->second));
            const auto rowsIt = m_rowsLast.find(varp);
            if (rowsIt != m_rowsLast.end()) {
                return binary(DVS_BIN_SUB, constant(rowsIt->second, 32, true),
                              loopIndex(it->second), false);
            }
            // The index of a 'foreach' over a dynamic array, an int
            UASSERT_OBJ(nodep->width() == 32, nodep, "Loop variable not an int");
            return loopIndex(it->second);
        }
        case VNType::ArraySel: {
            if (AstVar* const fixedp = fixedElemBase(nodep)) {
                return fixedElem(VN_AS(nodep, ArraySel), fixedp);
            }
            if (isNestedLeaf(nodep)) return nestedElem(nodep);
            // An element of a member of the elements of an array of unpacked structs
            int32_t elem = -1;
            if (AstStructSel* const memberSelp = fieldElem(nodep, elem)) {
                if (assocPath(memberSelp)) return assocElem(memberSelp, elem);
                AstCMethodHard* const atp = VN_AS(memberSelp->fromp(), CMethodHard);
                return elemValue(fieldArrayId(memberSelp, elem), expr(atp->pinsp()));
            }
            return assocPath(nodep) ? assocElem(nodep) : readValue(nodep);
        }
        case VNType::MemberRef: {
            // A member of an element of an array of class handles that is not random, at an
            // index; else an import
            AstCMethodHard* const atp = VN_CAST(VN_AS(nodep, MemberRef)->fromp(), CMethodHard);
            const AstVarRef* const refp = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
            if (refp && !dvsIsSlotVar(refp->varp())) {
                return elemValue(fieldArrayId(nodep), expr(atp->pinsp()));
            }
            return readValue(nodep);
        }
        case VNType::AssocSel: return assocElem(nodep);
        case VNType::StructSel: {
            // A member of the elements of a dynamic array or queue; else of a random variable
            if (isNestedLeaf(nodep)) return nestedElem(nodep);
            if (assocPath(nodep)) return assocElem(nodep);
            AstCMethodHard* const atp = VN_CAST(VN_AS(nodep, StructSel)->fromp(), CMethodHard);
            if (!atp) return readValue(nodep);
            return elemValue(fieldArrayId(VN_AS(nodep, StructSel)), expr(atp->pinsp()));
        }
        case VNType::CMethodHard: {
            AstCMethodHard* const callp = VN_AS(nodep, CMethodHard);
            if (callp->method() == VCMethod::ARRAY_AT) {
                if (isNestedLeaf(nodep)) return nestedElem(nodep);
                const uint32_t id = arrayId(callp->fromp());
                return elemValue(id, expr(callp->pinsp()));
            }
            std::vector<AstNodeExpr*> indices;
            DvsNestVias vias;
            AstNodeExpr* const rowsOfp = callp->method() == VCMethod::DYN_SIZE
                                             ? dvsNestedPath(callp->fromp(), &indices, &vias)
                                             : nullptr;
            if (rowsOfp) {
                // The size of a row of a nested array, a state value (V3SolverDvs, as the SMT
                // back-end); the rows of a descending outer dimension from its end
                const uint32_t rowsId = nested(rowsOfp, nullptr, vias).rowsId;
                const AstUnpackArrayDType* const outerp
                    = VN_CAST(rowsOfp->dtypep()->skipRefp(), UnpackArrayDType);
                if (outerp && dvsDescends(outerp)) {
                    return elemValue(rowsId, fixedPlace(outerp, asUnsigned(expr(indices[0]))));
                }
                return elemValue(rowsId, expr(indices[0]));
            }
            if (callp->method() == VCMethod::DYN_SIZE && dvsNestedDims(callp->fromp()->dtypep())) {
                Nested& group = nested(callp->fromp());
                // Outside a 'foreach' over it, a constraint on its outer size
                if (!m_foreachArrays.count(group.rowsId) && callp->fromp()->user1()) {
                    const uint32_t id = nestedOuterId(group);
                    m_sizedArrays.insert(id);
                    return {dvs_builder_expr_array_size(m_builderp, id), 32, true, false};
                }
                return {dvs_builder_expr_array_size(m_builderp, group.rowsId), 32, true, false};
            }
            if (callp->method() == VCMethod::DYN_SIZE) {
                const uint32_t id = arrayId(callp->fromp());
                // Outside a 'foreach' over the array, a constraint on its size
                if (!m_foreachArrays.count(id) && callp->fromp()->user1()) {
                    if (m_site.inlinePart && dvsIsSlotArray(callp->fromp()->dtypep())) {
                        unsupported(callp, "size of an array of class handles in randomize()"
                                           " with {...}");
                    }
                    m_sizedArrays.insert(id);
                }
                return {dvs_builder_expr_array_size(m_builderp, id), 32, true, false};
            }
            if (callp->method() == VCMethod::ARRAY_INSIDE) return inside(callp);
            return reduction(callp);
        }
        case VNType::LambdaArgRef:
            if (VN_AS(nodep, LambdaArgRef)->index()) {
                Value index = loopIndex(m_itemLevel);
                if (m_itemFixed && m_itemFixedLast >= 0) {
                    index = binary(DVS_BIN_SUB, constant(m_itemFixedLast, 32, true), index, false);
                }
                if (m_itemLo) {
                    index = binary(DVS_BIN_ADD, index,
                                   constant(static_cast<uint32_t>(m_itemLo), 32, true), false);
                }
                return m_itemFixed && !nodep->isSigned() ? asUnsigned(index) : index;
            }
            return *m_itemp;
        case VNType::Extend: {
            const Value lhs = asUnsigned(expr(VN_AS(nodep, Extend)->lhsp()));
            return {dvs_builder_expr_extend(m_builderp, lhs.expr, lhs.width, width, 0), width,
                    false, false};
        }
        case VNType::ExtendS: {
            const Value lhs = asSigned(expr(VN_AS(nodep, ExtendS)->lhsp()));
            return {dvs_builder_expr_extend(m_builderp, lhs.expr, lhs.width, width, 1), width,
                    true, false};
        }
        case VNType::Add:
            return sameSign(DVS_BIN_ADD, expr(biopp->lhsp()), expr(biopp->rhsp()), false);
        case VNType::Sub:
            return sameSign(DVS_BIN_SUB, expr(biopp->lhsp()), expr(biopp->rhsp()), false);
        case VNType::Mul:  // FALLTHRU
        case VNType::MulS:
            return sameSign(DVS_BIN_MUL, expr(biopp->lhsp()), expr(biopp->rhsp()), false);
        case VNType::Div: return signedOp(DVS_BIN_DIV, biopp, false, false);
        case VNType::DivS: return signedOp(DVS_BIN_DIV, biopp, true, false);
        case VNType::ModDiv: return signedOp(DVS_BIN_MOD, biopp, false, false);
        case VNType::ModDivS: return signedOp(DVS_BIN_MOD, biopp, true, false);
        case VNType::And: return bitwise(DVS_BIN_BAND, biopp);
        case VNType::Or: return bitwise(DVS_BIN_BOR, biopp);
        case VNType::Xor: return bitwise(DVS_BIN_BXOR, biopp);
        case VNType::ShiftL: return shift(DVS_BIN_LSHIFT, biopp, expr(biopp->lhsp()));
        case VNType::ShiftR: return shift(DVS_BIN_RSHIFT, biopp, asUnsigned(expr(biopp->lhsp())));
        case VNType::ShiftRS: return shift(DVS_BIN_ASHR, biopp, asSigned(expr(biopp->lhsp())));
        case VNType::Eq:  // FALLTHRU
        case VNType::EqCase:  // FALLTHRU
        case VNType::EqWild:  // Constants with X or Z bits are refused
            if (isUnpackedArray(biopp->lhsp())) return arrayEqual(biopp);
            return sameSign(DVS_BIN_EQ, expr(biopp->lhsp()), expr(biopp->rhsp()), true);
        case VNType::Neq:  // FALLTHRU
        case VNType::NeqCase:  // FALLTHRU
        case VNType::NeqWild:
            if (isUnpackedArray(biopp->lhsp())) return logNot(arrayEqual(biopp));
            return sameSign(DVS_BIN_NEQ, expr(biopp->lhsp()), expr(biopp->rhsp()), true);
        case VNType::Lt: return signedOp(DVS_BIN_LT, biopp, false, true);
        case VNType::Lte: return signedOp(DVS_BIN_LTE, biopp, false, true);
        case VNType::Gt: return signedOp(DVS_BIN_GT, biopp, false, true);
        case VNType::Gte: return signedOp(DVS_BIN_GTE, biopp, false, true);
        case VNType::LtS: return signedOp(DVS_BIN_LT, biopp, true, true);
        case VNType::LteS: return signedOp(DVS_BIN_LTE, biopp, true, true);
        case VNType::GtS: return signedOp(DVS_BIN_GT, biopp, true, true);
        case VNType::GteS: return signedOp(DVS_BIN_GTE, biopp, true, true);
        case VNType::LogAnd: return logic(DVS_BIN_AND, biopp);
        case VNType::LogOr: return logic(DVS_BIN_OR, biopp);
        case VNType::LogEq: return logic(DVS_BIN_EQ, biopp);
        case VNType::LogIf:
            return binary(DVS_BIN_OR, logNot(expr(biopp->lhsp())), asBool(expr(biopp->rhsp())),
                          true);
        case VNType::LogNot: return logNot(expr(VN_AS(nodep, LogNot)->lhsp()));
        case VNType::Not: {
            const Value lhs = expr(VN_AS(nodep, Not)->lhsp());
            if (lhs.isBool) return logNot(lhs);
            return {dvs_builder_expr_unary(m_builderp, DVS_UN_INVERT, lhs.expr), width,
                    lhs.isSigned, false};
        }
        case VNType::Negate: {
            // As 0 - x, which wraps like the SystemVerilog operator
            const Value lhs = expr(VN_AS(nodep, Negate)->lhsp());
            return binary(DVS_BIN_SUB, constant(0, width, lhs.isSigned), lhs, false);
        }
        case VNType::RedOr: return asBool(asUnsigned(expr(VN_AS(nodep, RedOr)->lhsp())));
        case VNType::RedAnd: {
            const Value lhs = asUnsigned(expr(VN_AS(nodep, RedAnd)->lhsp()));
            return binary(DVS_BIN_EQ, lhs, allOnes(nodep, lhs.width, false), true);
        }
        case VNType::Sel: {
            AstSel* const selp = VN_AS(nodep, Sel);
            AstConst* const lsbp = newBoundConstp(selp->lsbp());
            if (!lsbp) {
                unsupported(nodep, "bit select at a non-constant position of a random value");
                return falseValue();
            }
            const uint32_t lsb = lsbp->toUInt();
            VL_DO_DANGLING(lsbp->deleteTree(), lsbp);
            // A random variable wider than 64 bits is its 32-bit words, least significant first,
            // unless m_wide
            AstNodeExpr* const fromp = selp->fromp();
            const uint32_t fromWidth = fromp->width();
            const AstStructSel* const memberSelp = VN_CAST(fromp, StructSel);
            const bool wide
                = fromWidth > VL_QUADSIZE && !m_wide && fromp->user1()
                  && (VN_IS(fromp, VarRef) || VN_IS(fromp, ArraySel) || VN_IS(fromp, MemberRef)
                      || (memberSelp && !VN_IS(memberSelp->fromp(), CMethodHard)));
            const std::vector<Value> words
                = wide ? values(selp->fromp()) : std::vector<Value>{expr(selp->fromp())};
            const uint32_t wordWidth = wide ? VL_EDATASIZE : fromWidth;
            // Bits past the value read as 0, a 2-state read out of range (IEEE 1800-2023
            // 11.5.1), as at a 'foreach' index near the end of a vector
            const uint32_t inWidth = lsb < fromWidth ? std::min(width, fromWidth - lsb) : 0;
            if (!inWidth) return constant(0, width, false);
            Value bits = falseValue();
            for (uint32_t lo = lsb; lo < lsb + inWidth;) {
                const uint32_t word = lo / wordWidth;
                const uint32_t hi = std::min(lsb + inWidth, (word + 1) * wordWidth) - 1;
                const Value part{dvs_builder_expr_extract(m_builderp, words[word].expr,
                                                          hi - word * wordWidth,
                                                          lo - word * wordWidth),
                                 hi - lo + 1, false, false};
                bits = lo == lsb ? part : concat(part, bits);
                lo = hi + 1;
            }
            if (inWidth == width) return bits;
            return concat(constant(0, width - inWidth, false), bits);
        }
        case VNType::RedXor: {
            // The XOR of the bits
            const Value lhs = asUnsigned(expr(VN_AS(nodep, RedXor)->lhsp()));
            Value result{dvs_builder_expr_extract(m_builderp, lhs.expr, 0, 0), 1, false, false};
            for (uint32_t i = 1; i < lhs.width; ++i) {
                const Value bit{dvs_builder_expr_extract(m_builderp, lhs.expr, i, i), 1, false,
                                false};
                result = binary(DVS_BIN_BXOR, result, bit, false);
            }
            return result;
        }
        case VNType::CountOnes:
            return bitFunction(nodep, VN_AS(nodep, CountOnes)->lhsp(), false, width,
                               nodep->isSigned());
        case VNType::CLog2:
            return bitFunction(nodep, VN_AS(nodep, CLog2)->lhsp(), true, width, nodep->isSigned());
        case VNType::CountBits: return countBits(VN_AS(nodep, CountBits));
        case VNType::OneHot:  // FALLTHRU
        case VNType::OneHot0: {
            // One bit set, or at most one
            const Value count
                = bitFunction(nodep, VN_AS(nodep, NodeUniop)->lhsp(), false, 32, false);
            return binary(VN_IS(nodep, OneHot) ? DVS_BIN_EQ : DVS_BIN_LTE, count,
                          constant(1, 32, false), true);
        }
        case VNType::Pow:  // FALLTHRU
        case VNType::PowSS:  // FALLTHRU
        case VNType::PowSU:  // FALLTHRU
        case VNType::PowUS: return power(biopp);
        case VNType::Concat: return concat(expr(biopp->lhsp()), expr(biopp->rhsp()));
        case VNType::Replicate: {
            AstReplicate* const repp = VN_AS(nodep, Replicate);
            const Value src = expr(repp->srcp());
            Value result = src;
            for (uint32_t i = 1; i < VN_AS(repp->countp(), Const)->toUInt(); ++i) {
                result = concat(result, src);
            }
            return result;
        }
        case VNType::Cond: {
            AstCond* const condp = VN_AS(nodep, Cond);
            const Value cond = asBool(expr(condp->condp()));
            Value thenv = expr(condp->thenp());
            Value elsev = expr(condp->elsep());
            if (thenv.isSigned != elsev.isSigned) {
                thenv = asUnsigned(thenv);
                elsev = asUnsigned(elsev);
            }
            return {dvs_builder_expr_ite(m_builderp, cond.expr, thenv.expr, elsev.expr), width,
                    thenv.isSigned, thenv.isBool && elsev.isBool};
        }
        default: nodep->v3fatalSrc("Constraint operator not accepted by V3SolverDvsCheck");
        }
    }

    // Constraints
    // A hard constraint of the user's, at flp
    void addHard(dvs_expr_t root, FileLine* flp) {
        if (m_trueSet && root == m_true) return;  // Holds: its guard is known false
        addConsMeta(dvs_builder_add_constraint(m_builderp, root), flp);
    }
    // 'guards -> value', a constraint
    dvs_expr_t guarded(const std::vector<Value>& guards, const Value& value) {
        Value result = asBool(value);
        for (const Value& guard : guards) {
            result = binary(DVS_BIN_OR, logNot(guard), result, true);
        }
        return result.expr;
    }
    // The target of distp, without the extension to the width of its items
    static AstNodeExpr* distTargetp(AstDist* distp) {
        AstNodeExpr* const targetp = distp->exprp();
        if (VN_IS(targetp, Extend) || VN_IS(targetp, ExtendS)) {
            return VN_AS(targetp, NodeUniop)->lhsp();
        }
        return targetp;
    }
    // Whether nodep is a random variable of this object, or an element or a member of one at
    // constant indices (once the foreach loop variables are bound)
    bool isRandElement(AstNodeExpr* nodep) {
        while (true) {
            if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                nodep = selp->fromp();
            } else if (AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                AstConst* const indexp = newBoundConstp(selp->bitp());
                if (!indexp) return false;
                VL_DO_DANGLING(indexp->deleteTree(), indexp);
                nodep = selp->fromp();
            } else {
                break;
            }
        }
        const AstVarRef* const refp = VN_CAST(nodep, VarRef);
        return refp && refp->varp()->rand().isRandomizable();
    }
    // Whether dv-solve draws the target of distp by its weights itself: a random variable, or
    // an element of one at a constant index, or an element of a dynamic array in a 'foreach'
    // over a dynamic array, under conditions that read no random variable (V3SolverDvsCheck)
    bool isNativeDist(AstDist* distp) {
        if (m_randGuard) return false;
        AstNodeExpr* const targetp = distTargetp(distp);
        const AstCMethodHard* const atp = VN_CAST(targetp, CMethodHard);
        if (atp && atp->method() == VCMethod::ARRAY_AT && atp->fromp()->user1()) {
            return m_levels;
        }
        return !m_levels && isRandElement(targetp);
    }
    void addDist(AstDist* distp, const std::vector<Value>& guards) {
        if (!isNativeDist(distp)) {
            addSelectedDist(distp, guards);
            return;
        }
        // Under a guard, or with a value or weight read before the call: evaluated by dv-solve
        // on each call
        bool dynamic = !guards.empty();
        for (AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
            for (AstNodeExpr* const operandp :
                 {itemp->weightp(), rangep ? rangep->lhsp() : itemp->rangep(),
                  rangep ? rangep->rhsp() : itemp->rangep()}) {
                AstConst* const constp = newBoundConstp(operandp);
                if (!constp) dynamic = true;
                if (constp) VL_DO_DANGLING(constp->deleteTree(), constp);
            }
        }
        if (dynamic) {
            addDynamicDist(distp, guards);
            return;
        }
        AstNodeExpr* const targetp = distTargetp(distp);
        // An element of a dynamic array, in a 'foreach' over it; else a variable
        AstCMethodHard* const atp = VN_CAST(targetp, CMethodHard);
        uint32_t id = 0;
        Value index{};
        if (atp) {
            id = arrayId(atp->fromp());
            index = expr(atp->pinsp());
        } else {
            id = randRefIds(targetp).front();
        }
        const Value var = atp ? elemValue(id, index) : varValue(id);
        const bool isSigned = var.isSigned;
        const uint32_t width = var.width;
        // VL_MASK_Q(0) is all ones
        const uint64_t varHi
            = isSigned ? (width == 1 ? 0 : VL_MASK_Q(width - 1)) : VL_MASK_Q(width);
        const int64_t varLo = isSigned ? -static_cast<int64_t>(varHi) - 1 : 0;
        const auto inVar = [&](AstNodeExpr* nodep) {  // Value, as the variable reads it
            AstConst* const constp = newBoundConstp(nodep);
            const int64_t value = isSigned ? constp->num().toSQuad()
                                           : static_cast<int64_t>(constp->num().toUQuad());
            VL_DO_DANGLING(constp->deleteTree(), constp);
            return value;
        };
        // Weights select among the values. The values the variable may take are also a hard
        // constraint, since dv-solve does not enforce them on every engine; it compares the
        // variable at its own type, which dv-solve's CDCL engine compiles
        std::vector<dvs_dist_entry_t> entries;
        Value member = falseValue();
        for (AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            const uint32_t weight = static_cast<uint32_t>(inVar(itemp->weightp()));
            if (!weight) continue;
            AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
            // The entry, clipped to the values of the variable
            int64_t entryLo = inVar(rangep ? rangep->lhsp() : itemp->rangep());
            int64_t entryHi = inVar(rangep ? rangep->rhsp() : itemp->rangep());
            if (isSigned) {
                entryLo = std::max(entryLo, varLo);
                entryHi = std::min(entryHi, static_cast<int64_t>(varHi));
                if (entryLo > entryHi) continue;
            } else {
                if (static_cast<uint64_t>(entryLo) > varHi) continue;
                if (static_cast<uint64_t>(entryHi) > varHi) entryHi = static_cast<int64_t>(varHi);
                if (static_cast<uint64_t>(entryLo) > static_cast<uint64_t>(entryHi)) continue;
            }
            const Value lo = constant(entryLo, width, isSigned);
            const Value hi = constant(entryHi, width, isSigned);
            member = binary(DVS_BIN_OR, member,
                            binary(DVS_BIN_AND, binary(DVS_BIN_GTE, var, lo, true),
                                   binary(DVS_BIN_LTE, var, hi, true), true),
                            true);
            dvs_dist_entry_t entry{};
            entry.lo = entryLo;
            entry.hi = entryHi;
            entry.weight = weight;
            entry.is_per_value = !itemp->isWhole();
            entries.push_back(entry);
        }
        // All weights 0: no distribution, and no constraint, as the SMT back-end
        if (entries.empty()) return;
        addHard(member.expr, distp->fileline());
        if (atp) {
            dvs_builder_add_dist_elem(m_builderp, id, index.expr, entries.size(), entries.data());
        } else {
            dvs_builder_add_dist(m_builderp, id, entries.size(), entries.data());
        }
    }
    // The dist of distp when guarded, or reading values before the call: a record dv-solve
    // applies on a call when its guard holds, the first added if several do
    void addDynamicDist(AstDist* distp, const std::vector<Value>& guards) {
        AstNodeExpr* const targetp = distTargetp(distp);
        AstCMethodHard* const atp = VN_CAST(targetp, CMethodHard);
        const uint32_t id = atp ? arrayId(atp->fromp()) : randRefIds(targetp).front();
        // The variable at the width of the items
        const Value target = expr(distp->exprp());
        std::vector<dvs_dist_entry_ex_t> entries;
        Value member = falseValue();
        Value weighted = falseValue();  // Some weight is positive
        for (AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
            const Value weight = expr(itemp->weightp());
            const Value lo = expr(rangep ? rangep->lhsp() : itemp->rangep());
            const Value hi = rangep ? expr(rangep->rhsp()) : lo;
            // dv-solve reads a negative weight as 0
            const Value positive
                = compare(DVS_BIN_GT, weight, constant(0, weight.width, weight.isSigned));
            const Value in = binary(DVS_BIN_AND, compare(DVS_BIN_GTE, target, lo),
                                    compare(DVS_BIN_LTE, target, hi), true);
            member = binary(DVS_BIN_OR, member, binary(DVS_BIN_AND, positive, in, true), true);
            weighted = binary(DVS_BIN_OR, weighted, positive, true);
            dvs_dist_entry_ex_t entry{};
            entry.lo = lo.expr;
            entry.hi = hi.expr;
            entry.weight = weight.expr;
            entry.is_per_value = !itemp->isWhole();
            entries.push_back(entry);
        }
        // All weights 0: no constraint, as for constant weights
        addHard(guarded(guards, binary(DVS_BIN_OR, logNot(weighted), member, true)),
                distp->fileline());
        dvs_expr_t guard = DVS_EXPR_NULL;
        for (const Value& cond : guards) {
            guard = guard == DVS_EXPR_NULL
                        ? asBool(cond).expr
                        : binary(DVS_BIN_AND, {guard, 1, false, true}, asBool(cond), true).expr;
        }
        if (atp) {
            dvs_builder_add_dist_elem_ex(m_builderp, id, expr(atp->pinsp()).expr, guard,
                                         entries.size(), entries.data());
        } else {
            dvs_builder_add_dist_ex(m_builderp, id, guard, entries.size(), entries.data());
        }
    }
    // The 'dist' that exprp, a chain of implications ('a -> b -> x dist {...}'), ends in;
    // else nullptr
    static AstDist* impliedDistp(AstNodeExpr* exprp) {
        if (!VN_IS(exprp, LogIf)) return nullptr;
        while (AstLogIf* const ifp = VN_CAST(exprp, LogIf)) exprp = ifp->rhsp();
        return VN_CAST(exprp, Dist);
    }
    // Whether target is in the values of itemp, an item of a 'dist'
    Value inItem(const Value& target, AstDistItem* itemp) {
        AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
        if (!rangep) return compare(DVS_BIN_EQ, target, expr(itemp->rangep()));
        return binary(DVS_BIN_AND, compare(DVS_BIN_GTE, target, expr(rangep->lhsp())),
                      compare(DVS_BIN_LTE, target, expr(rangep->rhsp())), true);
    }
    // A value as a 64-bit one, extended by its signedness
    Value extend64(const Value& value) {
        if (value.width >= VL_QUADSIZE) return value;
        return {dvs_builder_expr_extend(m_builderp, value.expr, value.width, VL_QUADSIZE,
                                        value.isSigned),
                VL_QUADSIZE, value.isSigned, false};
    }
    // The dist of distp on an expression, or under a condition that depends on a random
    // variable, which dv-solve does not draw (it draws variables, under conditions of STATE
    // values): a new variable selects an item by the weights of the items (a ':=' range's
    // weight times its size), the target is in the values of the item selected, and the
    // variable is solved before all others, among the items that leave the constraints
    // satisfiable (IEEE 1800-2023 18.5.3). In a 'foreach' over a dynamic array, only an
    // item with a positive weight, its values a hard constraint (V3SolverDvsCheck).
    void addSelectedDist(AstDist* distp, const std::vector<Value>& guards) {
        FileLine* const flp = distp->fileline();
        const Value target = expr(distp->exprp());
        // Weights and bounds that are constants: the items with a positive weight
        bool fixed = true;
        struct Item final {
            AstDistItem* itemp;
            uint64_t weight;  // Its weight, a ':=' range's times its size
        };
        std::vector<Item> items;
        for (AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
            // Read before the call: the selecting variable is solved before any other, so
            // before a random variable a value or weight would read (V3SolverDvsCheck refuses
            // most, but not an element of a random array at an index that is not a constant)
            for (AstNodeExpr* const operandp :
                 {itemp->weightp(), rangep ? rangep->lhsp() : itemp->rangep(),
                  rangep ? rangep->rhsp() : nullptr}) {
                if (operandp && operandp->user1()) {
                    unsupported(operandp, "'dist' of an expression, or under a condition that"
                                          " depends on a random variable, with a value or weight"
                                          " that depends on a random variable");
                    return;
                }
            }
            AstConst* const weightp = newBoundConstp(itemp->weightp());
            AstConst* const lop = newBoundConstp(rangep ? rangep->lhsp() : itemp->rangep());
            AstConst* const hip = rangep ? newBoundConstp(rangep->rhsp()) : nullptr;
            if (!weightp || !lop || (rangep && !hip)) {
                fixed = false;
            } else if (!weightp->num().isNegative() && !weightp->num().isEqZero()) {
                uint64_t weight = weightp->num().toUQuad();
                uint64_t size = 1;
                if (rangep) {
                    const bool isSigned = rangep->lhsp()->isSigned() && rangep->rhsp()->isSigned();
                    const bool empty = isSigned ? hip->num().toSQuad() < lop->num().toSQuad()
                                                : hip->num().toUQuad() < lop->num().toUQuad();
                    // The full 64-bit range wraps to 0
                    size = empty ? 0 : hip->num().toUQuad() - lop->num().toUQuad() + 1;
                    if (!empty && !size) size = ~0ULL;
                }
                if (rangep && !itemp->isWhole()) {
                    weight = size && weight > ~0ULL / size ? ~0ULL : weight * size;
                }
                if (size) items.push_back({itemp, weight});
            }
            for (AstConst* const constp : {weightp, lop, hip}) {
                if (constp) VL_DO_DANGLING(constp->deleteTree(), constp);
            }
        }
        // All weights 0: no constraint, as for a variable. One item: its values.
        if (fixed && items.empty()) return;
        if (fixed && items.size() == 1) {
            addHard(guarded(guards, inItem(target, items.front().itemp)), flp);
            return;
        }
        if (m_levels) {
            unsupported(distp, "'dist' of an expression, or under a condition that depends on a"
                               " random variable, with more than one item of a positive constant"
                               " weight in a 'foreach' over a dynamic array");
            return;
        }
        const uint32_t selId = m_varInfos.size();
        const Value sel = newAuxVar(distp, VL_IDATASIZE, false);
        m_distSels.push_back(selId);
        Value member = falseValue();
        uint32_t nItems = 0;
        if (fixed) {
            // dv-solve takes 32-bit weights: larger ones are scaled down
            uint64_t most = 0;
            for (const Item& item : items) most = std::max(most, item.weight);
            const uint64_t divisor = most / 0xFFFFFFFFULL + 1;
            std::vector<dvs_dist_entry_t> entries;
            for (const Item& item : items) {
                dvs_dist_entry_t entry{};
                entry.lo = entry.hi = nItems;
                entry.weight = static_cast<uint32_t>(std::max<uint64_t>(1, item.weight / divisor));
                entry.is_per_value = 1;
                entries.push_back(entry);
                const Value selected
                    = binary(DVS_BIN_EQ, sel, constant(nItems++, VL_IDATASIZE, false), true);
                member = binary(DVS_BIN_OR, member,
                                binary(DVS_BIN_AND, selected, inItem(target, item.itemp), true),
                                true);
            }
            addHard(guarded(guards, member), flp);
            dvs_builder_add_dist(m_builderp, selId, entries.size(), entries.data());
        } else {
            // Weights and bounds read before the call: a record dv-solve evaluates on each call
            Value weighted = falseValue();  // Some weight is positive
            std::vector<dvs_dist_entry_ex_t> entries;
            for (AstDistItem* itemp = distp->itemsp(); itemp;
                 itemp = VN_AS(itemp->nextp(), DistItem)) {
                AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
                const Value weight = expr(itemp->weightp());
                Value positive
                    = compare(DVS_BIN_GT, weight, constant(0, weight.width, weight.isSigned));
                Value effective = extend64(weight);
                if (rangep && !itemp->isWhole()) {
                    // Each value of a ':=' range has the weight; an empty range has none
                    const Value lo = extend64(expr(rangep->lhsp()));
                    const Value hi = extend64(expr(rangep->rhsp()));
                    positive = binary(DVS_BIN_AND, positive, compare(DVS_BIN_GTE, hi, lo), true);
                    const Value size
                        = binary(DVS_BIN_ADD, asUnsigned(binary(DVS_BIN_SUB, hi, lo, false)),
                                 constant(1, VL_QUADSIZE, false), false);
                    effective = binary(DVS_BIN_MUL, asUnsigned(effective), size, false);
                }
                effective
                    = {dvs_builder_expr_ite(m_builderp, positive.expr, effective.expr,
                                            constant(0, effective.width, effective.isSigned).expr),
                       effective.width, effective.isSigned, false};
                const Value index = constant(nItems, VL_IDATASIZE, false);
                dvs_dist_entry_ex_t entry{};
                entry.lo = entry.hi = index.expr;
                entry.weight = effective.expr;
                entry.is_per_value = 1;
                entries.push_back(entry);
                ++nItems;
                const Value selected = binary(DVS_BIN_EQ, sel, index, true);
                member = binary(DVS_BIN_OR, member,
                                binary(DVS_BIN_AND, binary(DVS_BIN_AND, selected, positive, true),
                                       inItem(target, itemp), true),
                                true);
                weighted = binary(DVS_BIN_OR, weighted, positive, true);
            }
            // All weights 0: no constraint
            addHard(guarded(guards, binary(DVS_BIN_OR, logNot(weighted), member, true)), flp);
            dvs_builder_add_dist_ex(m_builderp, selId, DVS_EXPR_NULL, entries.size(),
                                    entries.data());
        }
        // The values the variable may take, which dv-solve does not enforce on every engine
        addHard(compare(DVS_BIN_LT, sel, constant(nItems, VL_IDATASIZE, false)).expr, flp);
    }
    // The 'disable soft' items of itemsp (not in a 'foreach', V3SolverDvsCheck), in order,
    // under guards
    void addDisables(AstNode* itemsp, const std::vector<Value>& guards) {
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            if (const AstConstraintExpr* const cexprp = VN_CAST(itemp, ConstraintExpr)) {
                if (!cexprp->isDisableSoft()) continue;
                Value guard = guards.empty() ? Value{} : asBool(guards.front());
                for (size_t i = 1; i < guards.size(); ++i) {
                    guard = binary(DVS_BIN_AND, guard, asBool(guards[i]), true);
                }
                m_disables.push_back({cexprp->exprp(), guards.empty(), guard});
            } else if (AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf)) {
                if (!ifp->existsAndNext(
                        [](const AstConstraintExpr* cexprp) { return cexprp->isDisableSoft(); })) {
                    continue;
                }
                const Value cond = asBool(expr(ifp->condp()));
                std::vector<Value> inner = guards;
                inner.push_back(cond);
                addDisables(ifp->thensp(), inner);
                inner.back() = logNot(cond);
                addDisables(ifp->elsesp(), inner);
            }
        }
    }
    // Whether exprp reads targetp, the variable of a 'disable soft'
    static bool readsTarget(const AstNodeExpr* exprp, const AstNodeExpr* targetp) {
        if (const AstMemberRef* const selp = VN_CAST(targetp, MemberRef)) {
            return exprp->exists([&](const AstMemberRef* readp) {
                return readp->varp() == selp->varp() && readp->fromp()->sameTree(selp->fromp());
            });
        }
        const AstVar* const varp = VN_AS(targetp, NodeVarRef)->varp();
        return exprp->exists([&](const AstNodeVarRef* refp) { return refp->varp() == varp; });
    }
    // Soft constraint exprp, whose value is value, as the 'disable soft' items after it leave
    // it: those of a variable it reads disable it (IEEE 1800-2023 18.5.13.2), when their
    // guards hold. False if one always does.
    bool undisabled(const AstNodeExpr* exprp, Value& value) {
        for (size_t i = m_nDisables; i < m_disables.size(); ++i) {
            const DisableSoft& disable = m_disables[i];
            if (!readsTarget(exprp, disable.targetp)) continue;
            if (disable.always) return false;
            value = binary(DVS_BIN_OR, disable.guard, asBool(value), true);
        }
        return true;
    }
    void addItems(AstNode* itemsp, const std::vector<Value>& guards) {
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            if (AstConstraintExpr* const cexprp = VN_CAST(itemp, ConstraintExpr)) {
                if (cexprp->isDisableSoft()) {
                    ++m_nDisables;  // Applied to the soft constraints before it
                } else if (AstDist* const distp = VN_CAST(cexprp->exprp(), Dist)) {
                    addDist(distp, guards);
                } else if (AstDist* const distp = impliedDistp(cexprp->exprp())) {
                    // 'c -> x dist {...}', also chained: a 'dist' under the conditions
                    VL_RESTORER(m_randGuard);
                    std::vector<Value> inner = guards;
                    for (AstLogIf* ifp = VN_AS(cexprp->exprp(), LogIf); ifp;
                         ifp = VN_CAST(ifp->rhsp(), LogIf)) {
                        inner.push_back(asBool(expr(ifp->lhsp())));
                        m_randGuard = m_randGuard || ifp->lhsp()->user1();
                    }
                    addDist(distp, inner);
                } else if (cexprp->isSoft() || m_soft) {
                    // Added now, as it may be in the body of a dv-solve foreach
                    Value value = expr(cexprp->exprp());
                    if (!undisabled(cexprp->exprp(), value)) continue;
#ifdef DVS_HAS_SOFT_ITER
                    // In one, each instance has a priority of its own, in iteration order, so
                    // as numbered here (later more important) it is the 'foreach' unrolled
                    if (m_levels) dvs_builder_set_soft_iter(m_builderp);
#endif
                    addConsMeta(dvs_builder_add_soft_constraint(m_builderp, guarded(guards, value),
                                                                DVS_FIRST_SOFT - m_nSofts++),
                                cexprp->fileline());
                } else {
                    addHard(guarded(guards, expr(cexprp->exprp())), cexprp->fileline());
                }
            } else if (AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf)) {
                // A condition that is constant at this instance of the 'foreach' loops
                // unrolled here: build only the arm it takes. The other arm may select out
                // of range ('if (i > 0) a[i - 1].x'), which reads the Table 7-1 default
                // (IEEE 1800-2023 7.4.5), here a null handle
                if (AstConst* const constp = newBoundConstp(ifp->condp())) {
                    const bool taken = constp->num().isNeqZero();
                    VL_DO_DANGLING(constp->deleteTree(), constp);
                    addItems(taken ? ifp->thensp() : ifp->elsesp(), guards);
                    continue;
                }
                const Value cond = asBool(expr(ifp->condp()));
                std::vector<Value> inner = guards;
                inner.push_back(cond);
                VL_RESTORER(m_randGuard);
                m_randGuard = m_randGuard || ifp->condp()->user1();
                addItems(ifp->thensp(), inner);
                inner.back() = logNot(cond);
                addItems(ifp->elsesp(), inner);
            } else if (AstConstraintForeach* const foreachp = VN_CAST(itemp, ConstraintForeach)) {
                VL_RESTORER(m_soft);
                m_soft = m_soft || foreachp->isSoft();
                AstForeachHeader* const headerp = foreachp->headerp();
                if (dvsNestedDims(headerp->fromp()->dtypep()) || dvsNestedRowsForeach(foreachp)) {
                    addNestedForeach(foreachp, guards);
                } else if (isDynArray(headerp->fromp()->dtypep())) {
                    addDynForeach(foreachp, guards);
                } else if (fixedRef(headerp->fromp())) {
                    addFixedForeach(foreachp, guards);
                } else {
                    addForeach(foreachp, headerp->fromp()->dtypep(), headerp->elementsp(), guards);
                }
            } else if (AstConstraintUnique* const uniquep = VN_CAST(itemp, ConstraintUnique)) {
                std::vector<uint32_t> ids;
                bool arrays = false;  // Of dynamic arrays
                bool wide = false;  // Of variables wider than 32 bits
                for (AstNode* refp = uniquep->rangesp(); refp; refp = refp->nextp()) {
                    AstNodeExpr* const exprp = VN_AS(refp, NodeExpr);
                    if (isDynArray(exprp->dtypep())) {
                        ids.push_back(DVS_ARRAY_MEMBER(arrayId(exprp)));
                        arrays = true;
                        continue;
                    }
                    // Its leaves, of 32 bits or less, unguarded (FixedScan)
                    if (fixedRef(exprp)) {
                        ids.push_back(DVS_ARRAY_MEMBER(arrayId(exprp)));
                        continue;
                    }
                    for (const uint32_t id : randRefIds(exprp)) {
                        ids.push_back(id);
                        wide = wide || (m_varInfos[id] & DVS_INFO_WIDTH) > VL_IDATASIZE;
                    }
                }
                if (guards.empty() && (arrays || !wide)) {
                    dvs_builder_add_all_different(m_builderp, ids.size(), ids.data());
                    continue;
                }
                // all_different takes no guard, nor variables wider than 32 bits: each pair
                // differs, when the guards hold (of variables, not dynamic arrays,
                // V3SolverDvsCheck)
                for (size_t i = 0; i < ids.size(); ++i) {
                    for (size_t j = i + 1; j < ids.size(); ++j) {
                        const Value neq
                            = binary(DVS_BIN_NEQ, varValue(ids[i]), varValue(ids[j]), true);
                        addHard(guarded(guards, neq), uniquep->fileline());
                    }
                }
            } else {
#ifdef DVS_HAS_SOLVE_BEFORE
                addBefore(VN_AS(itemp, ConstraintBefore));
                continue;
#endif
                AstConstraintBefore* const beforep = VN_AS(itemp, ConstraintBefore);
                // Each with whether it is a member of a packed value
                std::vector<std::pair<uint32_t, bool>> rhsIds;
                for (AstNode* rhsp = beforep->rhssp(); rhsp; rhsp = rhsp->nextp()) {
                    for (const uint32_t id : beforeIds(VN_AS(rhsp, NodeExpr))) {
                        rhsIds.emplace_back(id, VN_IS(rhsp, Sel));
                    }
                }
                for (AstNode* lhsp = beforep->lhssp(); lhsp; lhsp = lhsp->nextp()) {
                    for (const uint32_t lhsId : beforeIds(VN_AS(lhsp, NodeExpr))) {
                        for (const std::pair<uint32_t, bool>& rhs : rhsIds) {
                            // Members of the same packed value are solved together ('solve
                            // s.a before s.b'), not in a circle
                            if (lhsId == rhs.first && (rhs.second || VN_IS(lhsp, Sel))) continue;
                            m_befores.emplace_back(lhsId, rhs.first);
                        }
                    }
                }
            }
        }
    }
    // Items of nodep for each index of the dimensions of dtypep that loop variables from elemp
    // on iterate (AstEmpty: a dimension not iterated)
    void addForeach(AstConstraintForeach* nodep, AstNodeDType* dtypep, AstNode* elemp,
                    const std::vector<Value>& guards) {
        if (!elemp) {
            addItems(nodep->bodyp(), guards);
            return;
        }
        // A fixed-size array, or a vector (the last dimension)
        const AstNodeArrayDType* const adtypep = VN_CAST(dtypep->skipRefp(), NodeArrayDType);
        AstNodeDType* const subp = adtypep ? adtypep->subDTypep() : nullptr;
        const VNumRange range
            = adtypep ? adtypep->declRange() : VN_AS(dtypep->skipRefp(), BasicDType)->declRange();
        AstVar* const varp = VN_CAST(elemp, Var);
        if (!varp) {
            addForeach(nodep, subp, elemp->nextp(), guards);
            return;
        }
        // From the left index to the right one (IEEE 1800-2023 12.7.3), the order that gives
        // the soft constraints of later iterations a higher priority (18.5.13.1)
        const int step = range.left() <= range.right() ? 1 : -1;
        for (int index = range.left();; index += step) {
            m_loopValues[varp] = index;
            addForeach(nodep, subp, elemp->nextp(), guards);
            if (index == range.right()) break;
        }
        m_loopValues.erase(varp);
    }
    // Items of nodep, a 'foreach' over a dynamic array: a dv-solve foreach, its loop
    // variable the loop index
    void addDynForeach(AstConstraintForeach* nodep, const std::vector<Value>& guards) {
        AstForeachHeader* const headerp = nodep->headerp();
        AstVar* const varp = VN_AS(headerp->elementsp(), Var);
        const uint32_t id = arrayId(headerp->fromp());
        const uint32_t level = m_levels++;
        const bool outer = m_foreachArrays.insert(id).second;
        m_loopLevels[varp] = level;
        // Over an associative array, the loop variable is the key
        if (VN_IS(headerp->fromp()->dtypep()->skipRefp(), AssocArrayDType)) {
            m_loopKeys[varp] = keyArrayId(id);
        }
        // A slot array; not a variable of handles that is not random (arrayId)
        const AstVarRef* const fromRefp = VN_CAST(headerp->fromp(), VarRef);
        if (dvsIsSlotArray(headerp->fromp()->dtypep())
            && !(fromRefp && !dvsIsSlotVar(fromRefp->varp()))) {
            m_slotLoopVars.insert(varp);
        }
        dvs_builder_foreach_begin(m_builderp, id, level);
        addItems(nodep->bodyp(), guards);
        dvs_builder_foreach_end(m_builderp);
        m_loopLevels.erase(varp);
        m_loopKeys.erase(varp);
        m_slotLoopVars.erase(varp);
        if (outer) m_foreachArrays.erase(id);
        --m_levels;
    }
    // Items of nodep, a 'foreach' over all the dimensions of one of m_fixeds: a dv-solve
    // foreach over its leaves, each loop variable the leaf's index in its dimension
    // (fixedLoopValue)
    void addFixedForeach(AstConstraintForeach* nodep, const std::vector<Value>& guards) {
        AstForeachHeader* const headerp = nodep->headerp();
        AstVar* const arrayp = fixedRef(headerp->fromp());
        const uint32_t id = fixedArrayId(arrayp);
        const uint32_t level = m_levels++;
        std::vector<AstVar*> varps;
        for (AstNode* elemp = headerp->elementsp(); elemp; elemp = elemp->nextp()) {
            AstVar* const varp = VN_AS(elemp, Var);
            m_loopLevels[varp] = level;
            m_fixedLoops[varp] = {arrayp, static_cast<uint32_t>(varps.size()), level};
            varps.push_back(varp);
        }
        dvs_builder_foreach_begin(m_builderp, id, level);
        addItems(nodep->bodyp(), guards);
        dvs_builder_foreach_end(m_builderp);
        for (AstVar* const varp : varps) {
            m_loopLevels.erase(varp);
            m_fixedLoops.erase(varp);
        }
        --m_levels;
    }
    // Items of nodep, a 'foreach' over a nested array (Nested): over its outer dimension, a
    // dv-solve foreach over its rows, the loop variable the loop index; over all of them, one
    // over its leaves, each loop variable the leaf's index in its dimension
    void addNestedForeach(AstConstraintForeach* nodep, const std::vector<Value>& guards) {
        AstForeachHeader* const headerp = nodep->headerp();
        // Over a dynamic array whose elements' members are the next dimension: of the first
        // nested array the body reads through them
        DvsNestVias vias;
        if (AstNodeExpr* const readp = dvsNestedRowsForeach(nodep)) {
            dvsNestedPath(readp, nullptr, &vias);
        }
        const Nested& group = nested(headerp->fromp(), nullptr, vias);
        std::vector<AstVar*> varps;
        for (AstNode* elemp = headerp->elementsp(); elemp; elemp = elemp->nextp()) {
            varps.push_back(VN_AS(elemp, Var));
        }
        const uint32_t level = m_levels++;
        const bool outer = m_foreachArrays.insert(group.rowsId).second;
        for (size_t dim = 0; dim < varps.size(); ++dim) {
            m_loopLevels[varps[dim]] = level;
            if (varps.size() > 1) m_loopKeys[varps[dim]] = group.indexIds[dim];
        }
        const AstUnpackArrayDType* const outerp
            = VN_CAST(headerp->fromp()->dtypep()->skipRefp(), UnpackArrayDType);
        if (varps.size() == 1 && outerp && dvsDescends(outerp)) {
            m_rowsLast[varps[0]] = outerp->elementsConst() - 1;
        }
        dvs_builder_foreach_begin(m_builderp, varps.size() > 1 ? group.leafIds[0] : group.rowsId,
                                  level);
        addItems(nodep->bodyp(), guards);
        dvs_builder_foreach_end(m_builderp);
        for (AstVar* const varp : varps) {
            m_loopLevels.erase(varp);
            m_loopKeys.erase(varp);
            m_rowsLast.erase(varp);
        }
        if (outer) m_foreachArrays.erase(group.rowsId);
        --m_levels;
    }
    // The enable of a constraint block: its constraint_mode() bit
    Value enable(const DvsSite::Block& block) {
        FileLine* const flp = block.itemsp->fileline();
        AstNodeModule* const modp = VN_AS(block.modeVarp->user2p(), NodeModule);
        AstCMethodHard* const atp
            = new AstCMethodHard{flp, new AstVarRef{flp, modp, block.modeVarp, VAccess::READ},
                                 VCMethod::ARRAY_AT, new AstConst{flp, block.modeIndex}};
        atp->dtypeSetUInt32();
        const Value value = stateValue(atp);
        VL_DO_DANGLING(atp->deleteTree(), atp);  // stateValue cloned it
        return value;
    }
    // Solve-before stages: each variable after the variables it is solved after, from stage 1
    // Problem variables of an item of 'solve before': a dynamic array or queue is its
    // elements, as a fixed-size array is (its size is solved first anyway, IEEE 1800-2023
    // 18.5.8.1)
    std::vector<uint32_t> beforeIds(AstNodeExpr* exprp) {
        // A member of a packed value: the value
        while (AstSel* const selp = VN_CAST(exprp, Sel)) exprp = selp->fromp();
        if (dvsNestedDims(exprp->dtypep())) {
            // Of a nested array: its leaves
            std::vector<uint32_t> ids;
            for (const uint32_t id : nested(exprp).leafIds) ids.push_back(DVS_ARRAY_MEMBER(id));
            return ids;
        }
        if (isNestedLeaf(exprp)) {
            // A leaf of a nested array (of a member of them): all of them, as their order in
            // the leaves is not known before the call
            return {DVS_ARRAY_MEMBER(nestedLeafId(exprp))};
        }
        if (isDynArray(exprp->dtypep())) {
            // Of unpacked structs: the problem array of each member
            const uint32_t id = arrayId(exprp);
            std::vector<uint32_t> ids{DVS_ARRAY_MEMBER(id)};
            for (size_t i = 1; i < arrayFields(exprp).size(); ++i) {
                ids.push_back(DVS_ARRAY_MEMBER(id + i));
            }
            return ids;
        }
        // A member of the elements of an array of structs: all its elements
        if (VN_IS(exprp, StructSel) && VN_IS(VN_AS(exprp, StructSel)->fromp(), CMethodHard)) {
            return {DVS_ARRAY_MEMBER(fieldArrayId(exprp))};
        }
        // An element of a dynamic array or queue: all its elements
        if (AstCMethodHard* const atp = beforeElemp(exprp)) {
            std::vector<uint32_t> ids;
            const uint32_t id = arrayId(atp->fromp());
            const size_t n = std::max<size_t>(1, arrayFields(atp->fromp()).size());
            for (size_t i = 0; i < n; ++i) ids.push_back(DVS_ARRAY_MEMBER(id + i));
            return ids;
        }
        return randRefIds(exprp);
    }
    // exprp, an item of 'solve before', if an element of a dynamic array or queue ('a[i]')
    static AstCMethodHard* beforeElemp(AstNodeExpr* exprp) {
        AstCMethodHard* const atp = VN_CAST(exprp, CMethodHard);
        if (!atp || atp->method() != VCMethod::ARRAY_AT || !isDynArray(atp->fromp()->dtypep())) {
            return nullptr;
        }
        return atp;
    }
#ifdef DVS_HAS_SOLVE_BEFORE
    // An end of a 'solve before' edge (dvs_builder_add_before)
    struct BeforeEnd final {
        uint32_t end;  // An EXPR_VAR or EXPR_ELEM, or DVS_ARRAY_MEMBER of an array
        uint32_t id;  // Its variable, or DVS_ARRAY_MEMBER of its array
        bool elem;  // An element at an index, not all of id
        // Of one of m_fixeds: the leaf at constant indices, if elem; else its leaves
        int64_t leaf = -1;
        uint32_t leaves = 0;
    };
    // The ends of an item of 'solve before': an element of a dynamic array or queue (of a
    // member of its unpacked structs) is that element at its index, which dv-solve folds per
    // instance of a 'foreach'; a whole array is all its elements
    std::vector<BeforeEnd> beforeEnds(AstNodeExpr* exprp) {
        while (AstSel* const selp = VN_CAST(exprp, Sel)) exprp = selp->fromp();
        std::vector<BeforeEnd> ends;
        // Of one of m_fixeds: all its leaves, or a leaf at constant indices (FixedScan)
        if (AstVar* const fixedp = fixedRef(exprp)) {
            const uint32_t id = DVS_ARRAY_MEMBER(fixedArrayId(fixedp));
            ends.push_back({id, id, false, -1, elementCount(fixedp->dtypep())});
            return ends;
        }
        if (AstVar* const fixedp = fixedElemBase(exprp)) {
            const uint32_t id = fixedArrayId(fixedp);
            const int64_t leaf = fixedLeaf(exprp, fixedp);
            UASSERT_OBJ(leaf != -2, exprp, "Index not a constant (FixedScan)");
            if (leaf < 0) {
                unsupported(exprp, "array index out of range");  // As randRefIds()
                return ends;
            }
            const Value elem = elemValue(id, constant(leaf, 32, true));
            ends.push_back({elem.expr, DVS_ARRAY_MEMBER(id), true, leaf});
            return ends;
        }
        AstStructSel* const fieldp = VN_CAST(exprp, StructSel);
        AstCMethodHard* const atp
            = fieldp ? VN_CAST(fieldp->fromp(), CMethodHard) : beforeElemp(exprp);
        if (atp && !dvsNestedDims(exprp->dtypep()) && !isNestedLeaf(exprp)) {
            const Value index = expr(atp->pinsp());
            if (fieldp) {
                const uint32_t id = fieldArrayId(fieldp);
                ends.push_back({elemValue(id, index).expr, DVS_ARRAY_MEMBER(id), true});
                return ends;
            }
            const uint32_t id = arrayId(atp->fromp());
            const size_t n = std::max<size_t>(1, arrayFields(atp->fromp()).size());
            for (size_t i = 0; i < n; ++i) {
                ends.push_back({elemValue(id + i, index).expr, DVS_ARRAY_MEMBER(id + i), true});
            }
            return ends;
        }
        for (const uint32_t id : beforeIds(exprp)) {
            const uint32_t end
                = (id & DVS_ARRAY_MEMBER(0)) ? id : dvs_builder_expr_var(m_builderp, id);
            ends.push_back({end, id, false});
        }
        return ends;
    }
    // The nodes in m_befores of end: its variable or array, if whole; or of one of m_fixeds,
    // a node per leaf, as for the variable per leaf of the unrolled form; else none
    std::vector<uint32_t> beforeKeys(const BeforeEnd& end) {
        const auto leafKey = [&](uint32_t leaf) {
            const auto pair = m_beforeLeafKeys.emplace(
                std::make_pair(end.id, leaf), DVS_ARRAY_MEMBER(0) - 1 - m_beforeLeafKeys.size());
            return pair.first->second;
        };
        if (end.leaf >= 0) return {leafKey(static_cast<uint32_t>(end.leaf))};
        if (end.elem) return {};
        if (!end.leaves) return {end.id};
        std::vector<uint32_t> keys;
        for (uint32_t leaf = 0; leaf < end.leaves; ++leaf) keys.push_back(leafKey(leaf));
        return keys;
    }
    // 'solve lhs before rhs' as edges of the problem, at this point (in the body of a
    // dv-solve foreach, per element); dv-solve computes the stages
    void addBefore(AstConstraintBefore* beforep) {
        // Each with whether it is a member of a packed value
        std::vector<std::pair<BeforeEnd, bool>> rhsEnds;
        for (AstNode* rhsp = beforep->rhssp(); rhsp; rhsp = rhsp->nextp()) {
            for (const BeforeEnd& end : beforeEnds(VN_AS(rhsp, NodeExpr))) {
                rhsEnds.emplace_back(end, VN_IS(rhsp, Sel));
            }
        }
        for (AstNode* lhsp = beforep->lhssp(); lhsp; lhsp = lhsp->nextp()) {
            for (const BeforeEnd& lhs : beforeEnds(VN_AS(lhsp, NodeExpr))) {
                for (const std::pair<BeforeEnd, bool>& rhs : rhsEnds) {
                    // Members of the same packed value are solved together ('solve s.a
                    // before s.b'), not in a circle
                    if (lhs.id == rhs.first.id && (rhs.second || VN_IS(lhsp, Sel))) continue;
                    dvs_builder_add_before(m_builderp, lhs.end, rhs.first.end);
                    m_beforeEnds.insert(lhs.id);
                    m_beforeEnds.insert(rhs.first.id);
                    // Between whole variables, a cycle is certain (addSolveOrder)
                    for (const uint32_t from : beforeKeys(lhs)) {
                        for (const uint32_t to : beforeKeys(rhs.first)) {
                            m_befores.emplace_back(from, to);
                        }
                    }
                }
            }
        }
    }
    // Refuse a cycle of 'solve before' between whole variables: one between elements is
    // known only at the call, which fails (dv-solve DVS_RANDOMIZE_ORDER_CYCLE). The variables
    // selecting an item of a 'dist' of an expression are first
    void addSolveOrder(AstNode* nodep) {
        std::map<uint32_t, uint32_t> stages;
        for (const std::pair<uint32_t, uint32_t>& before : m_befores) {
            stages[before.first] = 1;
            stages[before.second] = 1;
        }
        // Each pass lengthens the longest chain found by one; a chain longer than the
        // number of variables is a cycle
        bool changed = true;
        for (size_t pass = 0; changed && pass <= stages.size(); ++pass) {
            changed = false;
            for (const std::pair<uint32_t, uint32_t>& before : m_befores) {
                if (stages[before.second] <= stages[before.first]) {
                    stages[before.second] = stages[before.first] + 1;
                    changed = true;
                }
            }
        }
        if (changed) {
            unsupported(nodep, "circular 'solve before' ordering");
            return;
        }
        if (m_distSels.empty()) return;
        // The ordered variables after the selectors: a lower bound of their stages
        for (const uint32_t id : m_beforeEnds) {
            if (id & DVS_ARRAY_MEMBER(0)) {
                dvs_builder_set_array_order(m_builderp, id & ~DVS_ARRAY_MEMBER(0), 2);
            } else {
                dvs_builder_set_var_order(m_builderp, id, 2);
            }
        }
        for (const uint32_t id : m_distSels) dvs_builder_set_var_order(m_builderp, id, 1);
    }
#endif
#ifndef DVS_HAS_SOLVE_BEFORE
    void addSolveOrder(AstNode* nodep) {
        std::map<uint32_t, uint32_t> stages;
        for (const std::pair<uint32_t, uint32_t>& before : m_befores) {
            stages[before.first] = 1;
            stages[before.second] = 1;
        }
        // Each pass lengthens the longest chain found by one; a chain longer than the
        // number of variables is a cycle
        for (size_t pass = 0; pass <= stages.size(); ++pass) {
            bool changed = false;
            for (const std::pair<uint32_t, uint32_t>& before : m_befores) {
                if (stages[before.second] <= stages[before.first]) {
                    stages[before.second] = stages[before.first] + 1;
                    changed = true;
                }
            }
            if (!changed) {
                // The variables selecting an item of a 'dist' of an expression are first
                const uint32_t first = m_distSels.empty() ? 0 : 1;
                for (const std::pair<const uint32_t, uint32_t>& stage : stages) {
                    if (stage.second + first > DVS_MAX_STAGE) {
                        unsupported(nodep, "more than " + std::to_string(DVS_MAX_STAGE)
                                               + " stages of 'solve before' ordering");
                        return;
                    }
                }
                for (const std::pair<const uint32_t, uint32_t>& stage : stages) {
                    if (stage.first & DVS_ARRAY_MEMBER(0)) {
                        dvs_builder_set_array_order(m_builderp, stage.first & ~DVS_ARRAY_MEMBER(0),
                                                    stage.second + first);
                    } else {
                        dvs_builder_set_var_order(m_builderp, stage.first, stage.second + first);
                    }
                }
                for (const uint32_t id : m_distSels) dvs_builder_set_var_order(m_builderp, id, 1);
                return;
            }
        }
        unsupported(nodep, "circular 'solve before' ordering");
    }
#endif

public:
    // CONSTRUCTORS
    DvsProblemBuilder(const DvsSite& site, AstNodeFTask* funcp, bool ownVars)
        : m_site{site}
        , m_funcp{funcp}
        , m_ownVars{ownVars}
        , m_builderp{dvs_builder_create(0, nullptr)}
        , m_wide{dvsWideSite(site) && readsWide(site)} {
        UASSERT(m_builderp, "dv-solve builder out of memory");
        dvs_builder_set_explicit(m_builderp);
        fileId(site.flp);  // The site's file is file 0
        // The members of unpacked structs of random variables read, which have problem
        // variables (structMembers())
        for (const DvsSite::Block& block : site.blocks) {
            if (!block.itemsp) continue;
            block.itemsp->foreachAndNext([&](const AstStructSel* selp) {
                const AstNode* basep = selp->fromp();
                while (VN_IS(basep, StructSel) || VN_IS(basep, ArraySel)) {
                    basep = VN_IS(basep, StructSel) ? VN_AS(basep, StructSel)->fromp()
                                                    : VN_AS(basep, ArraySel)->fromp();
                }
                const AstVarRef* const refp = VN_CAST(basep, VarRef);
                if (refp && refp->varp()->rand().isRandomizable()
                    && dvsUnpackedStructp(selp->fromp()->dtypep())) {
                    m_readMembers.insert(selMemberp(selp));
                }
            });
        }
    }
    ~DvsProblemBuilder() {
        dvs_builder_destroy(m_builderp);
        for (HiddenSlot& hidden : m_hiddenSlots) {
            VL_DO_DANGLING(hidden.exprp->deleteTree(), hidden.exprp);
        }
    }

    // METHODS
    // The text form of the problem of the site; empty if there is nothing to solve, or
    // (m_failed) if it is not supported
    // Of the candidates (fixedCandidate()) a site reads, those the folded form does not
    // express as the unrolled one does (see the file comment): a read of one other than a
    // leaf, a 'foreach' over all its dimensions, a reduction or 'inside' set over one of one
    // dimension, an unguarded 'unique' of it whole, or a 'solve before' of it whole or of a
    // leaf at constant indices. A leaf of one of several dimensions is at constant indices,
    // or each the loop variable of its dimension of a 'foreach' over it. The body of a
    // 'foreach' over one has no 'dist', 'unique', 'solve before' or function of bits, and
    // reads its loop variables only through operators and leaf indices.
    class FixedScan final {
        const std::set<const AstVar*>& m_cands;  // The candidates
        std::set<const AstVar*> m_outs;  // Those found not expressed
        // The candidate and dimension of each loop variable of a 'foreach' over one, around
        std::map<const AstVar*, std::pair<const AstVar*, size_t>> m_loops;
        std::set<const AstVar*> m_constVars;  // Loop variables of unrolled 'foreach'es around
        std::vector<const AstVar*> m_arrays;  // Candidates of the 'foreach'es around
        uint32_t m_foreachs = 0;  // 'foreach'es around
        bool m_soft = false;  // In a 'soft foreach'
        bool m_guarded = false;  // Under a condition, or the enable of a block

        const AstVar* cand(const AstNode* nodep) const {
            const AstVarRef* const refp = VN_CAST(nodep, VarRef);
            return refp && m_cands.count(refp->varp()) ? refp->varp() : nullptr;
        }
        void outAround() { m_outs.insert(m_arrays.begin(), m_arrays.end()); }
        // At a soft constraint: the arrays around, unless dv-solve gives each instance a
        // priority of its own (soft-iter), in the order of the 'foreach' (fixedDescMask)
        void outSoftAround() {
#ifndef DVS_HAS_SOFT_ITER
            outAround();
#endif
        }
        // The candidates nodep reads, and those of the loop variables it reads
        void outAll(AstNode* nodep) {
            nodep->foreach([&](const AstVarRef* refp) {
                if (m_cands.count(refp->varp())) m_outs.insert(refp->varp());
                const auto it = m_loops.find(refp->varp());
                if (it != m_loops.end()) m_outs.insert(it->second.first);
            });
        }
        static bool isBitFunction(const AstNode* nodep) {
            return VN_IS(nodep, CountOnes) || VN_IS(nodep, CLog2) || VN_IS(nodep, CountBits)
                   || VN_IS(nodep, OneHot) || VN_IS(nodep, OneHot0);
        }
        // An operator that expr() builds from expr() of its operands
        static bool isOperator(const AstNode* nodep) {
            switch (nodep->type()) {
            case VNType::Const:
            case VNType::Extend:
            case VNType::ExtendS:
            case VNType::Add:
            case VNType::Sub:
            case VNType::Mul:
            case VNType::MulS:
            case VNType::Div:
            case VNType::DivS:
            case VNType::ModDiv:
            case VNType::ModDivS:
            case VNType::And:
            case VNType::Or:
            case VNType::Xor:
            case VNType::ShiftL:
            case VNType::ShiftR:
            case VNType::ShiftRS:
            case VNType::Eq:
            case VNType::EqCase:
            case VNType::EqWild:
            case VNType::Neq:
            case VNType::NeqCase:
            case VNType::NeqWild:
            case VNType::Lt:
            case VNType::Lte:
            case VNType::Gt:
            case VNType::Gte:
            case VNType::LtS:
            case VNType::LteS:
            case VNType::GtS:
            case VNType::GteS:
            case VNType::LogAnd:
            case VNType::LogOr:
            case VNType::LogEq:
            case VNType::LogIf:
            case VNType::LogNot:
            case VNType::Not:
            case VNType::Negate:
            case VNType::RedOr:
            case VNType::RedAnd:
            case VNType::RedXor:
            case VNType::Concat:
            case VNType::Cond: return true;
            default: return false;
            }
        }
        static bool isReduction(const AstCMethodHard* callp) {
            switch (callp->method()) {
            case VCMethod::ARRAY_R_AND:
            case VCMethod::ARRAY_R_OR:
            case VCMethod::ARRAY_R_PRODUCT:
            case VCMethod::ARRAY_R_SUM:
            case VCMethod::ARRAY_R_XOR:
            case VCMethod::ARRAY_INSIDE: return true;
            default: return false;
            }
        }
        // Whether indexp is a constant once the loop variables of unrolled 'foreach'es are
        // bound
        bool constIndex(AstNode* indexp) const {
            return !indexp->exists([&](const AstNode* np) {
                if (const AstVarRef* const refp = VN_CAST(np, VarRef)) {
                    return !m_constVars.count(refp->varp());
                }
                return VN_IS(np, LambdaArgRef) || VN_IS(np, NodeFTaskRef)
                       || (VN_IS(np, NodeExpr) && np->user1());
            });
        }
        // nodep, an expression; if unsafe, where a loop variable is read other than by
        // expr() (a constant bit position, or an index of an array that is not a candidate)
        void expr(AstNode* nodep, bool unsafe) {
            if (!nodep) return;
            if (isBitFunction(nodep)) outAround();  // Refused at a loop level (bitFunction())
            if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
                if (cand(refp)) m_outs.insert(refp->varp());  // Read whole
                const auto it = m_loops.find(refp->varp());
                if (unsafe && it != m_loops.end()) m_outs.insert(it->second.first);
                return;
            }
            if (AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                std::vector<AstNodeExpr*> indices;
                AstNodeExpr* fromp = selp;
                while (AstArraySel* const fromSelp = VN_CAST(fromp, ArraySel)) {
                    indices.insert(indices.begin(), fromSelp->bitp());
                    fromp = fromSelp->fromp();
                }
                if (const AstVar* const varp = cand(fromp)) {
                    leaf(varp, indices);
                    return;
                }
                expr(selp->fromp(), unsafe);
                expr(selp->bitp(), true);
                return;
            }
            if (AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard)) {
                const AstVar* const varp = cand(callp->fromp());
                const bool folded
                    = varp && isReduction(callp) && unpackedDims(varp->dtypep()).size() == 1;
                if (!folded) expr(callp->fromp(), true);
                // A 'with' is built at a loop level, where 'item.index' is not read before the
                // call (readsLoopIndex()), nor a function of bits (bitFunction()); so one with
                // a method of its own, as a reduction with an 'item' of its own, is not
                if (folded && callp->withp()
                    && callp->withp()->exprp()->exists([](const AstNode* np) {
                           return isBitFunction(np) || VN_IS(np, CMethodHard) || VN_IS(np, With);
                       })) {
                    m_outs.insert(varp);
                }
                for (AstNode* pinp = callp->pinsp(); pinp; pinp = pinp->nextp()) {
                    expr(pinp, unsafe || !folded);
                }
                if (callp->withp()) expr(callp->withp()->exprp(), unsafe || !folded);
                return;
            }
            if (AstSel* const selp = VN_CAST(nodep, Sel)) {
                expr(selp->fromp(), unsafe);
                expr(selp->lsbp(), true);
                return;
            }
            const bool opsUnsafe = unsafe || !isOperator(nodep);
            for (AstNode* const opp :
                 {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
                for (AstNode* np = opp; np; np = np->nextp()) expr(np, opsUnsafe);
            }
        }
        // A select of a leaf of varp, a candidate, at indices
        void leaf(const AstVar* varp, const std::vector<AstNodeExpr*>& indices) {
            const std::vector<const AstUnpackArrayDType*> dims = unpackedDims(varp->dtypep());
            if (indices.size() != dims.size()) {  // A sub-array
                m_outs.insert(varp);
                for (AstNodeExpr* const indexp : indices) expr(indexp, true);
                return;
            }
            if (dims.size() == 1) {
                if (indices[0]->width() > VL_QUADSIZE) m_outs.insert(varp);  // dv-solve's limit
                expr(indices[0], false);
                return;
            }
            for (size_t d = 0; d < dims.size(); ++d) {
                if (constIndex(indices[d])) continue;
                const auto it = m_loops.find(plainLoopIndex(indices[d], dims[d]));
                if (it != m_loops.end() && it->second == std::make_pair(varp, d)) continue;
                m_outs.insert(varp);
                expr(indices[d], true);
            }
        }
        // An item of 'solve before'
        void before(AstNode* nodep) {
#ifdef DVS_HAS_SOLVE_BEFORE
            if (cand(nodep)) return;  // Whole
            AstNode* fromp = nodep;
            size_t nIndices = 0;
            bool constant = true;
            while (AstArraySel* const selp = VN_CAST(fromp, ArraySel)) {
                constant = constant && constIndex(selp->bitp());
                ++nIndices;
                fromp = selp->fromp();
            }
            if (const AstVar* const varp = nIndices ? cand(fromp) : nullptr) {
                if (!constant || nIndices != unpackedDims(varp->dtypep()).size()) {
                    m_outs.insert(varp);
                }
                return;
            }
#endif
            outAll(nodep);
        }
        void foreach(AstConstraintForeach* nodep) {
            AstForeachHeader* const headerp = nodep->headerp();
            AstNodeExpr* const fromp = headerp->fromp();
            VL_RESTORER(m_soft);
            m_soft = m_soft || nodep->isSoft();
            ++m_foreachs;
            std::vector<AstVar*> varps;
            bool all = true;  // Every dimension iterated
            for (AstNode* elemp = headerp->elementsp(); elemp; elemp = elemp->nextp()) {
                if (AstVar* const varp = VN_CAST(elemp, Var)) {
                    varps.push_back(varp);
                } else {
                    all = false;
                }
            }
            const AstVar* arrayp = cand(fromp);
            if (!arrayp) expr(fromp, true);
            if (arrayp
                && (
#ifndef DVS_HAS_SOFT_ITER
                    m_soft ||
#endif
                    !all || varps.size() != unpackedDims(arrayp->dtypep()).size())) {
                m_outs.insert(arrayp);
                arrayp = nullptr;
            }
            if (dvsNestedDims(fromp->dtypep()) || dvsNestedRowsForeach(nodep)
                || isDynArray(fromp->dtypep())) {
                items(nodep->bodyp());
            } else if (arrayp) {
                m_arrays.push_back(arrayp);
                for (size_t d = 0; d < varps.size(); ++d) m_loops[varps[d]] = {arrayp, d};
                items(nodep->bodyp());
                for (AstVar* const varp : varps) m_loops.erase(varp);
                m_arrays.pop_back();
            } else {
                m_constVars.insert(varps.begin(), varps.end());
                items(nodep->bodyp());
                for (AstVar* const varp : varps) m_constVars.erase(varp);
            }
            --m_foreachs;
        }
        void items(AstNode* itemsp) {
            for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
                if (AstConstraintExpr* const cexprp = VN_CAST(itemp, ConstraintExpr)) {
                    // 'disable soft' of a whole array: a soft constraint is disabled when it
                    // reads the variable (undisabled), folded or not
                    if (cexprp->isDisableSoft() && VN_IS(cexprp->exprp(), VarRef)) continue;
                    if (cexprp->isDisableSoft()
                        || cexprp->exprp()->exists([](const AstDist*) { return true; })) {
                        outAround();
                        outAll(cexprp->exprp());
                        continue;
                    }
                    // A soft constraint per element has a priority of its own: dv-solve
                    // gives each instance one in iteration order (soft-iter)
                    if (cexprp->isSoft() || m_soft) outSoftAround();
                    expr(cexprp->exprp(), false);
                } else if (AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf)) {
                    expr(ifp->condp(), false);
                    VL_RESTORER(m_guarded);
                    m_guarded = true;
                    items(ifp->thensp());
                    items(ifp->elsesp());
                } else if (AstConstraintForeach* const foreachp
                           = VN_CAST(itemp, ConstraintForeach)) {
                    foreach(foreachp);
                } else if (AstConstraintUnique* const uniquep = VN_CAST(itemp, ConstraintUnique)) {
                    outAround();
                    // all_different() as the unrolled form, of no variable over 32 bits
                    bool whole = !m_guarded && !m_foreachs;
                    for (AstNode* np = uniquep->rangesp(); np; np = np->nextp()) {
                        const AstNodeDType* const dtypep = VN_AS(np, NodeExpr)->dtypep();
                        whole = whole
                                && (isDynArray(dtypep)
                                    || innerElemDTypep(dtypep)->width() <= VL_IDATASIZE);
                    }
                    for (AstNode* np = uniquep->rangesp(); np; np = np->nextp()) {
                        if (const AstVar* const varp = cand(np)) {
                            if (!whole) m_outs.insert(varp);
                        } else {
                            outAll(np);
                        }
                    }
                } else if (AstConstraintBefore* const beforep = VN_CAST(itemp, ConstraintBefore)) {
                    outAround();
                    for (AstNode* np = beforep->lhssp(); np; np = np->nextp()) before(np);
                    for (AstNode* np = beforep->rhssp(); np; np = np->nextp()) before(np);
                } else {
                    outAround();
                    outAll(itemp);
                }
            }
        }

    public:
        explicit FixedScan(const std::set<const AstVar*>& cands)
            : m_cands{cands} {}
        std::set<const AstVar*> outs(const DvsSite& site) {
            for (const DvsSite::Block& block : site.blocks) {
                m_guarded = block.modeVarp;
                items(block.itemsp);
            }
            return m_outs;
        }
    };
    // The fixed-size unpacked arrays that are problem arrays (m_fixeds): the candidates the
    // constraints read, less those FixedScan finds not expressed, until none is; in the order
    // first read, while their leaves total at most FIXED_MAX_LEAVES (dv-solve expands at most
    // 65536 elements of all arrays at once). Not in the part of a class, whose layout exports
    // each leaf, nor in a randomize(null) or a site solved on the bit-blast engine.
    void findFixeds() {
        if (m_site.part || m_site.checkOnly || m_wide) return;
        static constexpr uint32_t FIXED_MAX_LEAVES = 16384;
        std::vector<const AstVar*> order;
        std::set<const AstVar*> cands;
        for (const DvsSite::Block& block : m_site.blocks) {
            if (!block.itemsp) continue;
            block.itemsp->foreachAndNext([&](const AstVarRef* refp) {
                if (fixedCandidate(refp->varp()) && cands.insert(refp->varp()).second) {
                    order.push_back(refp->varp());
                }
            });
        }
        for (bool changed = true; changed;) {
            changed = false;
            while (!cands.empty()) {
                const std::set<const AstVar*> outs = FixedScan{cands}.outs(m_site);
                if (outs.empty()) break;
                for (const AstVar* const varp : outs) cands.erase(varp);
            }
            uint32_t leaves = 0;
            for (const AstVar* const varp : order) {
                if (!cands.count(varp)) continue;
                leaves += elementCount(varp->dtypep());
                if (leaves <= FIXED_MAX_LEAVES) continue;
                cands.erase(varp);
                changed = true;
                break;
            }
        }
        m_fixeds = cands;
    }
    std::string newText() {
        AstClass* const classp = m_site.classp;
        findFixeds();
        // Where to report the site as a whole: its class, or the first inline constraint of
        // a std::randomize() with {...}
        AstNode* const sitep = classp ? classp : m_site.blocks.front().itemsp;
        if (m_site.part && !m_site.inlinePart) {
            // Every slot array, used or not: an import through a slot reads it
            for (AstVar* const slotp : slots(classp)) {
                if (dvsIsSlotArray(slotp->dtypep())) slotArrayId(slotp);
            }
        }
        // The 'disable soft' items first, as they apply to the soft constraints before them
        for (const DvsSite::Block& block : m_site.blocks) {
            if (!block.itemsp || !block.itemsp->existsAndNext([](const AstConstraintExpr* cexprp) {
                    return cexprp->isDisableSoft();
                })) {
                continue;
            }
            std::vector<Value> guards;
            if (block.modeVarp) guards.push_back(enable(block));
            addDisables(block.itemsp, guards);
        }
        for (const DvsSite::Block& block : m_site.blocks) {
            if (!block.itemsp) continue;
            std::vector<Value> guards;
            if (block.modeVarp) guards.push_back(enable(block));
            addItems(block.itemsp, guards);
        }
        // A site part: the object, then the mirrors
        if (m_site.inlinePart) dvs_builder_set_n_slots(m_builderp, 1 + m_mirrors.size());
        // A class part: the class's slots, then the hidden ones its constraints select
        if (m_site.part && !m_site.inlinePart) {
            if (siteSlotCount() > DVS_MAX_SLOTS) {
                unsupported(classp, "more than " + std::to_string(DVS_MAX_SLOTS)
                                        + " rand class handles in a class");
            }
            dvs_builder_set_n_slots(m_builderp, siteSlotCount());
        }
#ifndef DVS_HAS_MANY_SOFTS
        if (m_nSofts > DVS_MAX_SOFTS) {
            unsupported(sitep, "more than " + std::to_string(DVS_MAX_SOFTS)
                                   + " soft constraints in one randomize() call");
        }
#endif
        if (!m_befores.empty() || !m_beforeEnds.empty() || !m_distSels.empty()) {
            addSolveOrder(sitep);
        }
        // A variable that the constraints of another class named (a derived class, or
        // the class of the site, randomized before) is owned by a solver, so
        // __VBasicRand skips it: it is solved here too, unconstrained if nothing here names
        // it. (A variable that cannot be solved was reported where it was named.) A site part
        // solves none of the object's variables.
        if (classp && !m_site.checkOnly && !m_site.inlinePart) {
            classp->foreachMember([&](AstClass*, AstVar* varp) {
                if (!varp->user3() || !dvsRandVarUnsupported(varp, m_site.part).empty()) return;
                if (dvsNestedDims(varp->dtypep())) {
                    AstVarRef* const refp = new AstVarRef{
                        varp->fileline(), VN_AS(varp->user2p(), NodeModule), varp, VAccess::READ};
                    nested(refp);
                    VL_DO_DANGLING(refp->deleteTree(), refp);
                } else if (isDynArray(varp->dtypep())) {
                    randArrayId(varp);
                } else if (m_fixeds.count(varp)) {
                    fixedArrayId(varp);
                } else {
                    randVarId(varp);
                }
            });
        }
        if (m_site.part && !m_site.inlinePart) {
            // The exports, in layout order; only the variables the constraints name are owned
            m_ownVars = false;
            int expected = 0;
            classp->foreachMember([&](AstClass*, AstVar* varp) {
                if (!isLayoutVar(varp)) return;
                const uint32_t id = randVarId(varp);
                for (uint32_t i = 0; i < elementCount(varp->dtypep()); ++i) {
                    const int index = dvs_builder_add_export(m_builderp, id + i);
                    UASSERT_OBJ(index == expected++, varp, "Export out of layout order");
                }
            });
            addRandcHists();
#ifdef DVS_HAS_ARRAY_IMPORTS
            // The array exports, in array layout order, read or not here
            const std::map<const AstVar*, uint32_t>& layout = arrayLayout(classp);
            classp->foreachMember([&](AstClass*, AstVar* varp) {
                const auto it = layout.find(varp);
                if (it == layout.end()) return;
                const uint32_t id = randArrayId(varp);
                m_exportedArrays.insert(id);
                const int index = dvs_builder_add_array_export(m_builderp, id);
                UASSERT_OBJ(index == static_cast<int>(it->second), varp,
                            "Array export out of layout order");
            });
#endif
        }
        // Random sizes, at most the bound of a bounded queue (IEEE 1800-2023 7.10)
        if (!m_site.checkOnly) {
            for (const auto& it : m_arrayIds) {
                if (!m_sizedArrays.count(it.second)) continue;
                dvs_builder_set_array_size_random(m_builderp, it.second);
                // The other problem arrays of an array of structs have its size
                const Value size{dvs_builder_expr_array_size(m_builderp, it.second), 32, true,
                                 false};
                const AstNodeDType* const arrayDTypep = keyDTypep(it.first);
                const size_t nFields
                    = structFields(arrayDTypep->skipRefp()->subDTypep(), true).size();
                for (uint32_t id = it.second + 1; id < it.second + nFields; ++id) {
                    dvs_builder_set_array_size_random(m_builderp, id);
                    const Value fieldSize{dvs_builder_expr_array_size(m_builderp, id), 32, true,
                                          false};
                    addHard(binary(DVS_BIN_EQ, fieldSize, size, true).expr,
                            it.first.first->fileline());
                }
                const AstQueueDType* const qdtypep = VN_CAST(arrayDTypep->skipRefp(), QueueDType);
                if (!qdtypep || !qdtypep->boundp()) continue;
                addHard(
                    binary(DVS_BIN_LTE, size, constant(qdtypep->boundConst() + 1, 32, true), true)
                        .expr,
                    it.first.first->fileline());
            }
            // Of import arrays: the exporter's size is random if any part's is
            for (const auto& it : m_importArrayIds) {
                if (!m_sizedArrays.count(it.second)) continue;
                dvs_builder_set_array_size_random(m_builderp, it.second);
                const AstQueueDType* const qdtypep
                    = VN_CAST(it.first.second->dtypep()->skipRefp(), QueueDType);
                if (!qdtypep || !qdtypep->boundp()) continue;
                const Value size{dvs_builder_expr_array_size(m_builderp, it.second), 32, true,
                                 false};
                addHard(
                    binary(DVS_BIN_LTE, size, constant(qdtypep->boundConst() + 1, 32, true), true)
                        .expr,
                    it.first.second->fileline());
            }
            // Of nested arrays, the outer size
            for (const auto& it : m_nesteds) {
                if (it.second.outerId < 0) continue;
                const uint32_t id = static_cast<uint32_t>(it.second.outerId);
                dvs_builder_set_array_size_random(m_builderp, id);
                const AstQueueDType* const qdtypep
                    = VN_CAST(keyDTypep(it.first.first)->skipRefp(), QueueDType);
                if (!qdtypep || !qdtypep->boundp()) continue;
                const Value size{dvs_builder_expr_array_size(m_builderp, id), 32, true, false};
                addHard(
                    binary(DVS_BIN_LTE, size, constant(qdtypep->boundConst() + 1, 32, true), true)
                        .expr,
                    it.first.first.first->fileline());
            }
        }
        // The values of enum variables, and of the elements of arrays of enums
        for (const EnumVar& var : m_enumVars) {
            if (var.arrayId >= 0) dvs_builder_foreach_begin(m_builderp, var.arrayId, 0);
            addHard(enumMember(var.value, var.enump).expr, var.flp);
            if (var.arrayId >= 0) dvs_builder_foreach_end(m_builderp);
        }
        for (AstVar* const varp : m_modeVars) addHold(varp);
        if (m_varInfos.empty() && m_arrayInfos.empty() && !m_site.hasItems() && !m_site.part) {
            return {};
        }
        if (m_varInfos.empty() || m_args.empty()) {
            // Only arrays, only imports, or constraints of constants only: a STATE
            // placeholder, as the call passes one variable at least
            AstConst* const zerop = new AstConst{m_site.flp, AstConst::BitFalse{}};
            stateValue(zerop);
            VL_DO_DANGLING(zerop->deleteTree(), zerop);
        }
        if (m_failed) return {};

        size_t size = 0;
        dvs_problem_t* const problemp = dvs_builder_finalize(m_builderp, &size);
        UASSERT_OBJ(problemp, sitep, "dv-solve builder out of memory");
        char why[256];
        if (dvs_problem_validate(problemp, why, sizeof(why))) {
            dvs_builder_free_problem(m_builderp, problemp, size);
            unsupported(sitep, "constraints dv-solve cannot solve ("s + why + ")");
            return {};
        }
        const std::string text = printText(sitep, problemp, size);
        dvs_builder_free_problem(m_builderp, problemp, size);
        V3Stats::addStatSum("Randomize, dv-solve problems", 1);
        V3Stats::addStatSum("Randomize, dv-solve problem text bytes", text.size());
        return text;
    }
    // The text of problemp, of size bytes, with the names, files and locations of the site
    std::string printText(AstNode* sitep, const dvs_problem_t* problemp, size_t size) {
        std::vector<const char*> varNames;
        for (const std::string& name : m_varNames) varNames.push_back(name.c_str());
        std::vector<const char*> arrayNames;
        for (const std::string& name : m_arrayNames) arrayNames.push_back(name.c_str());
        std::vector<const char*> files;
        for (const std::string& file : m_files) files.push_back(file.c_str());
        std::vector<dvs_text_cons_t> cons;
        for (const ConsMeta& meta : m_consMetas) {
            dvs_text_cons_t con{};
            con.spec = meta.spec;
            con.file = meta.file;
            con.line = meta.line;
            con.source = meta.source.empty() ? nullptr : meta.source.c_str();
            cons.push_back(con);
        }
        dvs_text_meta_t meta{};
        meta.var_names = varNames.data();
        meta.n_var_names = varNames.size();
        meta.array_names = arrayNames.data();
        meta.n_array_names = arrayNames.size();
        meta.files = files.data();
        meta.n_files = files.size();
        meta.line = m_site.flp->lineno();
        meta.cons = cons.data();
        meta.n_cons = cons.size();
        const std::string text = writeText(sitep, problemp, size, &meta);
        // The runtime builds the problem from the text: check that it builds one that passes
        // as this one did, and that says the same
        dvs_builder_t* const builderp = dvs_builder_create(0, nullptr);
        UASSERT_OBJ(builderp, sitep, "dv-solve builder out of memory");
        size_t parsedSize = 0;
        dvs_text_meta_t* parsedMetap = nullptr;
        char why[256];
        dvs_problem_t* const parsedp = dvs_problem_parse_text(
            builderp, text.data(), text.size(), &parsedSize, &parsedMetap, why, sizeof(why));
        if (!parsedp) sitep->v3fatalSrc("dv-solve cannot parse its text form: " << why);
        if (dvs_problem_validate(parsedp, why, sizeof(why))) {
            sitep->v3fatalSrc("dv-solve problem parsed from its text form fails: " << why);
        }
        const std::string reprinted = writeText(sitep, parsedp, parsedSize, parsedMetap);
        if (reprinted != text) {
            sitep->v3fatalSrc("dv-solve text form does not round trip:\n"
                              << text << "\nreprinted:\n"
                              << reprinted);
        }
        dvs_text_meta_free(parsedMetap);
        dvs_builder_free_problem(builderp, parsedp, parsedSize);
        dvs_builder_destroy(builderp);
        return text;
    }
    static std::string writeText(AstNode* sitep, const dvs_problem_t* problemp, size_t size,
                                 const dvs_text_meta_t* metap) {
        size_t len = 0;
        char why[256];
        if (dvs_problem_write_text(problemp, size, metap, nullptr, 0, &len, why, sizeof(why))) {
            sitep->v3fatalSrc("dv-solve cannot print the problem: " << why);
        }
        std::string text(len + 1, '\0');
        if (dvs_problem_write_text(problemp, size, metap, &text[0], text.size(), &len, why,
                                   sizeof(why))) {
            sitep->v3fatalSrc("dv-solve cannot print the problem: " << why);
        }
        text.resize(len);
        return text;
    }
    // The C++ string literal of text: one per line of it, adjacent
    static AstCExpr* newTextp(FileLine* flp, const std::string& text) {
        std::string lit;
        size_t begin = 0;
        while (begin < text.size()) {
            size_t end = text.find('\n', begin);
            end = end == std::string::npos ? text.size() : end + 1;
            lit += "\n\"";
            char prev = '\0';
            for (size_t i = begin; i < end; ++i) {
                const unsigned char c = text[i];
                if (c == '\n') {
                    lit += "\\n";
                } else if (c == '"' || c == '\\' || (c == '?' && prev == '?')) {
                    // ?? escaped: no trigraphs
                    lit += '\\';
                    lit += c;
                } else if (c < 0x20 || c >= 0x7f) {
                    char buf[8];
                    VL_SNPRINTF(buf, sizeof(buf), "\\%03o", c);
                    lit += buf;
                } else {
                    lit += c;
                }
                prev = c;
            }
            lit += '"';
            begin = end;
        }
        AstCExpr* const exprp = new AstCExpr{flp, lit + "\n"};
        exprp->dtypeSetUInt64();  // A pointer; its type is not emitted
        return exprp;
    }
    // The randc variables of the part of a class: dv-solve solves the parts of the objects
    // together, on one handle of the class of the first (the problem of each walk), so their
    // cycles (IEEE 1800-2023 18.4.2) are kept by the objects. Each has a history
    // (VlDvsRandcHist), a member of the class declaring it, of the values of its cycle: a
    // STATE array the variable is not in, while its rand_mode() is on. VlDvsParts adds the
    // value solved, and starts new cycles when no value is left (the call is unsatisfied).
    void addRandcHists() {
        FileLine* const flp = m_site.flp;
        for (const auto& it : m_partRandcs) {
            AstVar* const varp = it.first;
            AstClass* const ownerp = VN_AS(varp->user2p(), Class);
            const std::string name = "__Vdvs_hist_" + varp->name();
            AstVar* histp = nullptr;
            for (AstNode* itemp = ownerp->membersp(); itemp; itemp = itemp->nextp()) {
                AstVar* const memberp = VN_CAST(itemp, Var);
                if (memberp && memberp->name() == name) histp = memberp;
            }
            const int width = varp->width();
            if (!histp) {
                const char* const ctype = width <= 8    ? "CData"
                                          : width <= 16 ? "SData"
                                          : width <= 32 ? "IData"
                                                        : "QData";
                AstCDType* const dtypep
                    = new AstCDType{flp, std::string{"VlDvsRandcHist<"} + ctype + ">"};
                v3Global.rootp()->typeTablep()->addTypesp(dtypep);
                histp = new AstVar{varp->fileline(), VVarType::MEMBER, name, dtypep};
                histp->isInternal(true);
                histp->user2p(ownerp);
                ownerp->addMembersp(histp);
            }
            // Bound to the variable before the part is added, and whether it is solved
            AstCStmt* const bindp = new AstCStmt{flp};
            bindp->add(newArgRefp(flp, {histp, false}, VAccess::READWRITE));
            bindp->add(".bind(");
            bindp->add(newArgRefp(flp, {varp, false}, VAccess::READWRITE));
            bindp->add(", ");
            const RandomizeMode mode = {.asUQuad = varp->user1()};
            if (mode.usesMode) {
                AstNodeExpr* const offp = newModeBitsp(flp, m_site.classp, mode, 1);
                bindp->add(new AstEq{flp, offp, new AstConst{flp, AstConst::Unsized64{}, 0}});
            } else {
                bindp->add("true");
            }
            bindp->add(");\n");
            m_funcp->addStmtsp(bindp);
            // Its array, and the constraint that the variable is not in it
            const uint32_t histId = newArray(varp->dtypep(), false, varName(varp) + "$cycle");
            m_args.push_back({histp, false});
            const uint32_t level = m_levels++;
            const Value isIn = sameSign(DVS_BIN_EQ, elemValue(histId, loopIndex(level)),
                                        varValue(it.second), true);
            --m_levels;
            const Value inside{
                dvs_builder_expr_reduce(m_builderp, DVS_BIN_BOR, histId, level, isIn.expr), 1,
                false, true};
            addHard(logNot(inside).expr, varp->fileline());
        }
    }
    // The randc cycles of the object (VlDvsRandc), a member of the base-most class of the
    // site's, made on first use
    AstVar* randcVarp() {
        static const char* const name = "__Vdvs_randc";
        AstClass* const classp = m_site.classp->baseMostClassp();
        for (AstNode* itemp = classp->membersp(); itemp; itemp = itemp->nextp()) {
            AstVar* const varp = VN_CAST(itemp, Var);
            if (varp && varp->name() == name) return varp;
        }
        FileLine* const flp = classp->fileline();
        AstCDType* const dtypep = new AstCDType{flp, "VlDvsRandc"};
        v3Global.rootp()->typeTablep()->addTypesp(dtypep);
        AstVar* const varp = new AstVar{flp, VVarType::MEMBER, name, dtypep};
        varp->isInternal(true);
        varp->user2p(classp);
        classp->addMembersp(varp);
        return varp;
    }
    // The solver call of the site, or nullptr if it is not supported
    AstNodeExpr* newSolveCallp() {
        const std::string text = newText();
        if (m_failed) return nullptr;
        if (text.empty()) return new AstConst{m_site.flp, AstConst::WidthedValue{}, 32, 1};
        FileLine* const flp = m_site.flp;
        AstCFuncHard* callp;
        if (m_site.stdrandp) {
            // VL_DVS_SOLVE_STD draws its seed from the std::randomize() generator
            callp = new AstCFuncHard{flp, VCFunction::DVS_SOLVE_STD,
                                     new AstVarRef{flp, m_site.stdrandp, VAccess::READWRITE}};
        } else if (m_randc) {
            // VL_DVS_SOLVE_RANDC solves on the object's handle, which keeps its randc cycles
            callp = new AstCFuncHard{flp, VCFunction::DVS_SOLVE_RANDC,
                                     newArgRefp(flp, {randcVarp(), false}, VAccess::READWRITE)};
            m_site.classp->baseMostClassp()->needRNG(true);
        } else {
            // VL_DVS_SOLVE draws its seed from the object's RNG
            callp = new AstCFuncHard{flp, VCFunction::DVS_SOLVE};
            m_site.classp->baseMostClassp()->needRNG(true);
        }
        callp->addPinsp(newTextp(flp, text));
        for (const Arg& arg : m_args) callp->addPinsp(newArgp(flp, arg));
        callp->dtypeSetBit();
        return callp;
    }
    // bits if the rand_mode() of mode's variable, a member of classp, is off, else 0
    static AstNodeExpr* newModeBitsp(FileLine* flp, AstClass* classp, const RandomizeMode& mode,
                                     uint64_t bits) {
        AstVar* const modeVarp = RandModeVars::randModeVarp(classp);
        AstCMethodHard* const atp = new AstCMethodHard{
            flp,
            new AstVarRef{flp, VN_AS(modeVarp->user2p(), NodeModule), modeVarp, VAccess::READ},
            VCMethod::ARRAY_AT, new AstConst{flp, mode.index}};
        atp->dtypeSetUInt32();
        AstCond* const condp = new AstCond{
            flp, new AstEq{flp, atp, new AstConst{flp, AstConst::WidthedValue{}, 32, 0}},
            new AstConst{flp, AstConst::Unsized64{}, bits},
            new AstConst{flp, AstConst::Unsized64{}, 0}};
        condp->dtypeSetUInt64();
        return condp;
    }
    // The call registering the part of the site's class, or nullptr if it is not supported
    AstNodeExpr* newPartCallp() {
        const std::string text = newText();
        if (m_failed) return nullptr;
        AstClass* const classp = m_site.classp;
        FileLine* const flp = m_site.flp;
        AstCFuncHard* const callp = new AstCFuncHard{
            flp, m_site.inlinePart ? VCFunction::DVS_SITE_PART : VCFunction::DVS_PART,
            newTextp(flp, text)};
        AstClassRefDType* const refDTypep = new AstClassRefDType{flp, classp, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(refDTypep);
        // This object: that of the part, or for a site part the object randomized
        callp->addPinsp(new AstThisRef{flp, refDTypep});
        if (m_site.inlinePart) {
            for (const Arg& arg : m_args) callp->addPinsp(newArgp(flp, arg));
            for (AstVar* const mirrorp : m_mirrors) {
                callp->addPinsp(newArgRefp(flp, {mirrorp, false}, VAccess::READWRITE));
            }
            callp->dtypeSetVoid();
            return callp;
        }
        // Bit k set: slot k is inactive, its handle's rand_mode() off (an array's, for each
        // element)
        AstNodeExpr* inactivep = new AstConst{flp, AstConst::Unsized64{}, 0};
        for (AstVar* const slotp : slots(classp)) {
            const RandomizeMode mode = {.asUQuad = slotp->user1()};
            if (!mode.usesMode) continue;
            const uint64_t bits = ((2ULL << (elementCount(slotp->dtypep()) - 1)) - 1)
                                  << slotIndex(classp, slotp);
            inactivep = new AstOr{flp, inactivep, newModeBitsp(flp, classp, mode, bits)};
            inactivep->dtypeSetUInt64();
        }
        // A hidden slot: its array's
        for (size_t i = 0; i < m_hiddenSlots.size(); ++i) {
            const RandomizeMode mode = {.asUQuad = m_hiddenSlots[i].arrayp->user1()};
            if (!mode.usesMode) continue;
            inactivep = new AstOr{
                flp, inactivep, newModeBitsp(flp, classp, mode, 1ULL << (slotCount(classp) + i))};
            inactivep->dtypeSetUInt64();
        }
        callp->addPinsp(inactivep);
        for (const Arg& arg : m_args) callp->addPinsp(newArgp(flp, arg));
        for (AstVar* const slotp : slots(classp)) {
            AstNodeExpr* const refp = newArgRefp(flp, {slotp, false}, VAccess::READWRITE);
            if (!dvsIsLeafSlotArray(slotp->dtypep())) {
                callp->addPinsp(refp);
                continue;
            }
            // A view of its leaves
            AstCExpr* const cexprp = new AstCExpr{flp, "vlDvsHandles("};
            cexprp->add(refp);
            cexprp->add(")");
            cexprp->dtypeFrom(refp);
            callp->addPinsp(cexprp);
        }
        for (const HiddenSlot& hidden : m_hiddenSlots) {
            callp->addPinsp(newArgRefp(flp, {hidden.varp, false}, VAccess::READWRITE));
        }
        callp->dtypeSetBit();
        return callp;
    }
};

}  // namespace

//######################################################################
// Interface

AstConst* dvsNewConstp(AstNodeExpr* nodep) {
    AstNodeExpr* const foldedp = V3Const::constifyEdit(nodep->cloneTree(false));
    if (AstConst* const constp = VN_CAST(foldedp, Const)) return constp;
    VL_DO_DANGLING(foldedp->deleteTree(), foldedp);
    return nullptr;
}

AstNodeExpr* dvsNewSolveCallp(const DvsSite& site, AstNodeFTask* funcp, bool ownVars) {
    if (!dvsSiteSupported(site)) return nullptr;
    return DvsProblemBuilder{site, funcp, ownVars}.newSolveCallp();
}

AstNodeExpr* dvsNewPartCallp(const DvsSite& site, AstNodeFTask* funcp, bool ownVars) {
    if (!dvsSiteSupported(site)) return nullptr;
    return DvsProblemBuilder{site, funcp, ownVars}.newPartCallp();
}

AstClass* dvsHandleClassp(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    // A dynamic array, queue or associative array: through any dimensions after it
    const bool dynamic = isDynArray(dtypep);
    if (dynamic) dtypep = dtypep->subDTypep()->skipRefp();
    while (VN_IS(dtypep, UnpackArrayDType) || (dynamic && isDynArray(dtypep))) {
        dtypep = dtypep->subDTypep()->skipRefp();
    }
    const AstClassRefDType* const refp = VN_CAST(dtypep, ClassRefDType);
    return refp ? refp->classp() : nullptr;
}

// The members V3SolverDvs adds as hidden slots (dvsAddHiddenSlot)
static std::set<const AstVar*> s_hiddenSlots;

void dvsAddHiddenSlot(const AstVar* varp) { s_hiddenSlots.insert(varp); }

bool dvsIsHiddenSlot(const AstVar* varp) { return s_hiddenSlots.count(varp) != 0; }

bool dvsIsSlotVar(const AstVar* varp) {
    if (dvsIsHiddenSlot(varp)) return true;
    return varp->rand().isRandomizable() && !varp->lifetime().isStatic()
           && dvsHandleClassp(varp->dtypep());
}

bool dvsIsLeafSlotArray(const AstNodeDType* dtypep) {
    return dvsIsSlotArray(dtypep)
           && (VN_IS(dtypep->skipRefp(), AssocArrayDType)
               || !VN_IS(dtypep->skipRefp()->subDTypep()->skipRefp(), ClassRefDType));
}

bool dvsArrayImports() {
#ifdef DVS_HAS_ARRAY_IMPORTS
    return true;
#else
    return false;
#endif
}

bool dvsIsArrayExport(const AstVar* varp) {
    const AstNodeDType* const dtypep = varp->dtypep()->skipRefp();
    if (!varp->rand().isRandomizable() || varp->lifetime().isStatic()
        || !(VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, QueueDType)) || dvsNestedDims(dtypep)) {
        return false;
    }
    const AstNodeDType* const elemDTypep = dtypep->subDTypep()->skipRefp();
    return elemDTypep->isIntegralOrPacked() && elemDTypep->width() <= VL_QUADSIZE
           && dvsRandVarUnsupported(varp, true).empty();
}

bool dvsIsSlotArray(const AstNodeDType* dtypep) {
    return isDynArray(dtypep) && dvsHandleClassp(dtypep);
}

AstCMethodHard* dvsSlotNullComparep(const AstNodeExpr* nodep) {
    const AstNodeBiop* const biopp = VN_CAST(nodep, NodeBiop);
    if (!VN_IS(nodep, Eq) && !VN_IS(nodep, Neq)) return nullptr;
    for (AstNodeExpr* const opp : {biopp->lhsp(), biopp->rhsp()}) {
        AstCMethodHard* const atp = VN_CAST(opp, CMethodHard);
        const AstConst* const otherp
            = VN_CAST(opp == biopp->lhsp() ? biopp->rhsp() : biopp->lhsp(), Const);
        if (atp && atp->method() == VCMethod::ARRAY_AT && dvsIsSlotArray(atp->fromp()->dtypep())
            && otherp && otherp->num().isNull()) {
            return atp;
        }
    }
    return nullptr;
}

std::vector<AstVar*> dvsSlots(const AstClass* classp) {
    std::vector<AstVar*> slots;
    const_cast<AstClass*>(classp)->foreachMember([&](AstClass*, AstVar* varp) {
        if (dvsIsSlotVar(varp)) slots.push_back(varp);
    });
    return slots;
}

bool dvsIsSlotPath(const AstNodeExpr* nodep) {
    while (true) {
        const AstCMethodHard* const atp = VN_CAST(nodep, CMethodHard);
        if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            nodep = selp->fromp();
        } else if (atp && atp->method() == VCMethod::ARRAY_AT) {
            nodep = atp->fromp();
        } else {
            break;
        }
    }
    const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef);
    const AstMemberRef* const selp = VN_CAST(nodep, MemberRef);
    const AstVar* const varp = refp ? refp->varp() : selp ? selp->varp() : nullptr;
    if (!varp || !dvsIsSlotVar(varp)) return false;
    return refp ? varp->isClassMember() : dvsIsSlotPath(selp->fromp());
}

// Why the builder cannot solve the rand members of dtypep, an unpacked struct, or "" if it
// can: of integral types, unpacked structs, or unpacked arrays of them, as a random variable
// (a rand member of type real keeps its value)
static std::string structUnsupported(const AstNodeDType* dtypep) {
    for (const AstMemberDType* memberp = dvsUnpackedStructp(dtypep)->membersp(); memberp;
         memberp = VN_AS(memberp->nextp(), MemberDType)) {
        if (!memberp->rand().isRandomizable()) continue;
        // A dynamic array, queue, associative or nested array: problem arrays of its own
        if (isDynArray(memberp->subDTypep()) || dvsNestedDims(memberp->subDTypep())) {
            if (memberp->rand().isRandC()) {
                return "randc dynamic array, queue or associative array";
            }
            const std::string why = dvsMemberArrayUnsupported(memberp->subDTypep());
            if (!why.empty()) return why;
            continue;
        }
        const AstNodeDType* leafDTypep = memberp->subDTypep()->skipRefp();
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(leafDTypep, UnpackArrayDType)) {
            leafDTypep = adtypep->subDTypep()->skipRefp();
        }
        if (dvsUnpackedStructp(leafDTypep)) {
            const std::string why = structUnsupported(leafDTypep);
            if (!why.empty()) return why;
            continue;
        }
        const AstBasicDType* const basicp = VN_CAST(leafDTypep, BasicDType);
        if (!leafDTypep->isIntegralOrPacked() && !(basicp && basicp->isDouble())) {
            return "random member of type " + memberp->subDTypep()->skipRefp()->prettyDTypeNameQ()
                   + " of a struct";
        }
    }
    return "";
}

// Why the builder cannot solve dtypep, the elements of a dynamic array or queue or the leaves
// of an associative array (or of a nested array, unless elems), which are unpacked structs:
// the problem arrays of their rand members (dvsStructFields), of integral values of at most
// 64 bits, or if elems of fixed-size unpacked arrays of them (one per element); or "" if it
// can
static std::string fieldsUnsupported(const AstNodeDType* dtypep, bool elems) {
    const std::vector<const AstMemberDType*> fields = dvsStructFields(dtypep, true);
    if (fields.empty()) return "random variable of type " + dtypep->prettyDTypeNameQ();
    for (const AstMemberDType* const memberp : fields) {
        const AstNodeDType* const memberDTypep = memberp->subDTypep()->skipRefp();
        const AstNodeDType* leafDTypep = memberDTypep;
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(leafDTypep, UnpackArrayDType)) {
            if (!elems) break;
            leafDTypep = adtypep->subDTypep()->skipRefp();
        }
        if (isDynArray(leafDTypep) || dvsNestedDims(leafDTypep)) {
            // Would be a problem array per element
            return "random member of type " + memberDTypep->prettyDTypeNameQ()
                   + " of a struct that is an element of an array other than a fixed-size one";
        }
        if (!leafDTypep->isIntegralOrPacked() || leafDTypep->width() > VL_QUADSIZE) {
            return "random member of type " + memberDTypep->prettyDTypeNameQ() + " of a struct";
        }
    }
    return "";
}

AstVarRef* dvsRandPathBase(const AstNodeExpr* nodep) {
    bool member = false;
    while (true) {
        if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            const AstMemberDType* const memberp = dvsStructSelMemberp(selp);
            if (!memberp || !memberp->rand().isRandomizable()) return nullptr;
            member = true;
            nodep = selp->fromp();
        } else if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            if (!VN_IS(selp->fromp()->dtypep()->skipRefp(), UnpackArrayDType)) return nullptr;
            nodep = selp->fromp();
        } else {
            break;
        }
    }
    AstVarRef* const refp = VN_CAST(const_cast<AstNodeExpr*>(nodep), VarRef);
    return member && refp && refp->varp()->rand().isRandomizable() ? refp : nullptr;
}

std::string dvsMemberArrayUnsupported(const AstNodeDType* dtypep) {
    const std::string what
        = "random member of type " + dtypep->skipRefp()->prettyDTypeNameQ() + " of a struct, ";
    if (dvsNestedDims(dtypep)) {
        const std::string why = dvsNestedUnsupported(dtypep, true);
        if (!why.empty()) return why;
        const AstNodeDType* const leafp = dvsNestedLeafDTypep(dtypep)->skipRefp();
        if (!leafp->isIntegralOrPacked()) return what + "a nested array of unpacked structs";
        return "";
    }
    const AstNodeDType* const skipp = dtypep->skipRefp();
    if (const AstAssocArrayDType* const adtypep = VN_CAST(skipp, AssocArrayDType)) {
        const AstNodeDType* const keyDTypep = adtypep->keyDTypep()->skipRefp();
        const AstBasicDType* const basicp = VN_CAST(keyDTypep, BasicDType);
        if (!keyDTypep->isIntegralOrPacked() && !(basicp && basicp->isString())) {
            return "associative array with keys of type " + keyDTypep->prettyDTypeNameQ();
        }
    }
    const AstNodeDType* const elemDTypep = skipp->subDTypep()->skipRefp();
    if (!elemDTypep->isIntegralOrPacked()) {
        return what + "an array of class handles, unpacked structs or arrays";
    }
    if (elemDTypep->width() > VL_QUADSIZE) return what + "an array of values wider than 64 bits";
    return "";
}

std::string dvsRandVarUnsupported(const AstVar* varp, bool part) {
    // A nested array is solved as problem arrays of its leaves
    if (dvsNestedDims(varp->dtypep())) {
        const std::string why = dvsNestedUnsupported(varp->dtypep(), true);
        if (!why.empty()) return why;
        if (varp->isRandC()) {
            return part ? "randc variable in a constraint across objects"
                        : "randc dynamic array, queue or associative array";
        }
        return "";
    }
    // An unpacked array is solved element by element, a dynamic array or queue as an array
    const AstNodeDType* dtypep = varp->dtypep()->skipRefp();
    std::string fieldsWhy;  // Of unpacked structs, in problem arrays: fieldsUnsupported()
    bool fields = false;
    if (VN_IS(dtypep, AssocArrayDType)) {
        // Keys of every associative dimension integral or strings (VlDvsKey)
        for (const AstNodeDType* layerp = dtypep; true;) {
            if (const AstAssocArrayDType* const adtypep = VN_CAST(layerp, AssocArrayDType)) {
                const AstNodeDType* const keyDTypep = adtypep->keyDTypep()->skipRefp();
                const AstBasicDType* const basicp = VN_CAST(keyDTypep, BasicDType);
                if (!keyDTypep->isIntegralOrPacked() && !(basicp && basicp->isString())) {
                    return "associative array with keys of type " + keyDTypep->prettyDTypeNameQ();
                }
                layerp = adtypep->subDTypep()->skipRefp();
            } else if (const AstUnpackArrayDType* const adtypep
                       = VN_CAST(layerp, UnpackArrayDType)) {
                layerp = adtypep->subDTypep()->skipRefp();
            } else {
                break;
            }
        }
        dtypep = dvsAssocLeafDTypep(dtypep)->skipRefp();  // Of scalars, or unpacked structs
        if (dvsAssocLeaves(varp->dtypep())) {
            if (VN_IS(dtypep, ClassRefDType) || isDynArray(dtypep)) {
                return "random variable of type " + varp->dtypep()->prettyDTypeNameQ();
            }
            if (dvsUnpackedStructp(dtypep)) {
                fields = true;
                fieldsWhy = fieldsUnsupported(dtypep, true);
            } else if (dtypep->isIntegralOrPacked() && dtypep->width() > VL_QUADSIZE) {
                return "associative array of arrays of values wider than 64 bits";
            }
        }
    } else if (VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, QueueDType)) {
        dtypep = dtypep->subDTypep()->skipRefp();  // Of scalars, or of unpacked structs
        if (VN_IS(dtypep, ClassRefDType)) return "dynamic array or queue of class handles";
        // Of unpacked structs: a problem array per rand member (its elements' members)
        if (!dvsStructFields(dtypep, true).empty()) {
            fields = true;
            fieldsWhy = fieldsUnsupported(dtypep, true);
        }
    } else {
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType)) {
            dtypep = adtypep->subDTypep()->skipRefp();
        }
    }
    if (!fieldsWhy.empty()) return fieldsWhy;
    if (varp->isRandC()) {
        // Across objects, a randc variable keeps its cycle in its object (VlDvsRandcHist)
        if (part
            && (isDynArray(varp->dtypep()) || !dtypep->isIntegralOrPacked()
                || VN_IS(varp->dtypep()->skipRefp(), UnpackArrayDType))) {
            return "randc array in a constraint across objects";
        }
        if (isDynArray(varp->dtypep())) return "randc dynamic array, queue or associative array";
        if (dtypep->width() > VL_QUADSIZE) return "randc variable wider than 64 bits";
    }
    if (fields) return "";
    // Of unpacked structs: a problem variable per element of each member (or 32-bit word)
    if (!isDynArray(varp->dtypep()) && dvsUnpackedStructp(dtypep)) {
        return structUnsupported(dtypep);
    }
    if (!dtypep->isIntegralOrPacked()) {
        return "random variable of type " + dtypep->prettyDTypeNameQ();
    }
    // A value may be wider than 64 bits: its words, or one variable or element if the site
    // solves wide values whole (V3SolverDvsCheck)
    return "";
}

const AstNodeDType* dvsAssocLeafDTypep(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefToEnump();
    while (true) {
        if (const AstAssocArrayDType* const adtypep = VN_CAST(dtypep, AssocArrayDType)) {
            dtypep = adtypep->subDTypep()->skipRefToEnump();
        } else if (const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType)) {
            dtypep = adtypep->subDTypep()->skipRefToEnump();
        } else {
            return dtypep;
        }
    }
}

bool dvsAssocLeaves(const AstNodeDType* dtypep) {
    const AstAssocArrayDType* const adtypep = VN_CAST(dtypep->skipRefp(), AssocArrayDType);
    if (!adtypep) return false;
    const AstNodeDType* const subp = adtypep->subDTypep()->skipRefp();
    return VN_IS(subp, AssocArrayDType) || VN_IS(subp, UnpackArrayDType)
           || dvsUnpackedStructp(subp);
}

bool dvsAssocOrdinalKeys(const AstNodeDType* dtypep) {
    const AstAssocArrayDType* const adtypep = VN_CAST(dtypep->skipRefp(), AssocArrayDType);
    if (!adtypep) return false;
    const AstNodeDType* const keyDTypep = adtypep->keyDTypep()->skipRefp();
    return dvsAssocLeaves(dtypep) || !keyDTypep->isIntegralOrPacked()
           || keyDTypep->width() > VL_QUADSIZE;
}

// The dimensions of dtypep, a nested array through vias (dvsNestedDims), or 0; if elemsp, the
// elements of each dimension, the last the leaves (not skipped)
static uint32_t nestedWalk(const AstNodeDType* dtypep, const DvsNestVias& vias,
                           std::vector<const AstNodeDType*>* elemsp = nullptr) {
    uint32_t dims = 0;
    bool dyn = false;
    for (const AstNodeDType* skipp = dtypep->skipRefp();; skipp = dtypep->skipRefp()) {
        if (VN_IS(skipp, DynArrayDType) || VN_IS(skipp, QueueDType)) {
            dyn = true;
        } else if (!VN_IS(skipp, UnpackArrayDType)) {
            break;
        }
        dtypep = skipp->subDTypep();
        ++dims;
        if (elemsp) elemsp->push_back(dtypep);
        if (dims > vias.size() || !vias[dims - 1]) continue;
        // A member of the elements, an unpacked struct, that is the next dimension. Not a
        // rand one: of a fixed-size array of structs at constant indices, that member is an
        // array of its own ('sa[1].q', ArrayKey); of a dynamic one, its elements' problem
        // arrays ('q[i].m[2]', Field), or not supported.
        const AstMemberDType* const memberp = vias[dims - 1];
        if (memberp->rand().isRandomizable()) return 0;
        const AstStructDType* const structp = VN_CAST(dtypep->skipRefp(), StructDType);
        if (!structp || structp->packed()) return 0;
        bool found = false;
        for (const AstMemberDType* mp = structp->membersp(); mp;
             mp = VN_AS(mp->nextp(), MemberDType)) {
            found = found || mp == memberp;
        }
        if (!found) return 0;
        dtypep = memberp->subDTypep();
        const AstNodeDType* const nextp = dtypep->skipRefp();
        if (!VN_IS(nextp, DynArrayDType) && !VN_IS(nextp, QueueDType)
            && !VN_IS(nextp, UnpackArrayDType)) {
            return 0;
        }
    }
    if (vias.size() >= dims && !vias.empty()) return 0;  // A member of the leaves
    return dims >= 2 && dyn && !VN_IS(dtypep->skipRefp(), AssocArrayDType) ? dims : 0;
}

uint32_t dvsNestedDims(const AstNodeDType* dtypep, const DvsNestVias& vias) {
    return nestedWalk(dtypep, vias);
}

std::vector<const AstNodeDType*> dvsNestedElemDTypes(const AstNodeDType* dtypep,
                                                     const DvsNestVias& vias) {
    std::vector<const AstNodeDType*> elems;
    nestedWalk(dtypep, vias, &elems);
    return elems;
}

const AstNodeDType* dvsNestedLeafDTypep(const AstNodeDType* dtypep, const DvsNestVias& vias) {
    const std::vector<const AstNodeDType*> elems = dvsNestedElemDTypes(dtypep, vias);
    return elems.back()->skipRefToEnump();
}

bool dvsDescends(const AstUnpackArrayDType* dtypep) {
    return dtypep->declRange().left() > dtypep->declRange().right();
}

uint64_t dvsNestedDescMask(const AstNodeDType* dtypep, const DvsNestVias& vias) {
    uint64_t mask = 0;
    const AstNodeDType* dimp = dtypep->skipRefp();
    const std::vector<const AstNodeDType*> elems = dvsNestedElemDTypes(dtypep, vias);
    for (size_t dim = 0; dim < elems.size(); ++dim) {
        const AstUnpackArrayDType* const adtypep = VN_CAST(dimp, UnpackArrayDType);
        if (adtypep && dvsDescends(adtypep)) mask |= uint64_t{1} << dim;
        const AstMemberDType* const viap = dim < vias.size() ? vias[dim] : nullptr;
        dimp = (viap ? viap->subDTypep() : elems[dim])->skipRefp();
    }
    return mask;
}

std::string dvsNestedUnsupported(const AstNodeDType* dtypep, bool rand, const DvsNestVias& vias) {
    // Each leaf's index in a fixed-size dimension is its storage index
    const AstNodeDType* dimp = dtypep->skipRefp();
    const std::vector<const AstNodeDType*> elems = dvsNestedElemDTypes(dtypep, vias);
    if (elems.size() > 64) return "nested array of more than 64 dimensions";  // VlDvsNest
    for (size_t dim = 0; dim < elems.size(); ++dim) {
        const AstUnpackArrayDType* const adtypep = VN_CAST(dimp, UnpackArrayDType);
        if (adtypep && adtypep->declRange().lo() != 0) {
            return "nested array with a fixed-size dimension whose indices do not start at 0";
        }
        // Not through a rand member (nestedWalk())
        const AstMemberDType* const viap = dim < vias.size() ? vias[dim] : nullptr;
        dimp = (viap ? viap->subDTypep() : elems[dim])->skipRefp();
    }
    const AstNodeDType* const leafp = dvsNestedLeafDTypep(dtypep, vias)->skipRefp();
    if (dvsUnpackedStructp(leafp)) {
        if (rand) return fieldsUnsupported(leafp, false);
        if (!dvsStructFields(leafp, false).empty()) return "";
    } else if (leafp->isIntegralOrPacked()) {
        if (leafp->width() <= VL_QUADSIZE) return "";
        return "nested array of values wider than 64 bits";
    }
    return "random variable of type " + dtypep->prettyDTypeNameQ();
}

const AstMemberDType* dvsStructSelMemberp(const AstStructSel* selp) {
    const AstStructDType* const structp
        = VN_CAST(selp->fromp()->dtypep()->skipRefp(), StructDType);
    if (!structp) return nullptr;
    for (const AstMemberDType* memberp = structp->membersp(); memberp;
         memberp = VN_AS(memberp->nextp(), MemberDType)) {
        if (memberp->name() == selp->name()) return memberp;
    }
    return nullptr;
}

AstNodeExpr* dvsNestedPath(AstNodeExpr* nodep, std::vector<AstNodeExpr*>* indicesp,
                           DvsNestVias* viasp) {
    // The selects from nodep down: of an element (its index), or of a member of an element
    struct Step final {
        AstNodeExpr* indexp;  // Of an element, else nullptr
        const AstMemberDType* memberp;  // Of a member, else nullptr
    };
    std::vector<Step> steps;
    std::vector<AstNodeExpr*> bases;  // Below each step
    const auto isElem = [](AstNodeExpr* exprp) -> AstNodeExpr* {
        AstCMethodHard* const atp = VN_CAST(exprp, CMethodHard);
        // An element whose method is called is 'atWrite'
        if (atp
            && (atp->method() == VCMethod::ARRAY_AT
                || atp->method() == VCMethod::ARRAY_AT_WRITE)) {
            return atp->fromp();
        }
        if (AstArraySel* const selp = VN_CAST(exprp, ArraySel)) return selp->fromp();
        return nullptr;
    };
    while (true) {
        if (AstNodeExpr* const fromp = isElem(nodep)) {
            AstCMethodHard* const atp = VN_CAST(nodep, CMethodHard);
            steps.push_back({atp ? atp->pinsp() : VN_AS(nodep, ArraySel)->bitp(), nullptr});
            nodep = fromp;
        } else if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            const AstMemberDType* const memberp = dvsStructSelMemberp(selp);
            if (!memberp || !isElem(selp->fromp())) break;
            steps.push_back({nullptr, memberp});
            nodep = selp->fromp();
        } else {
            break;
        }
        bases.push_back(nodep);
    }
    // The outermost base that is a nested array
    for (size_t n = steps.size(); n; --n) {
        if (steps[n - 1].memberp) continue;  // A base is an array, its element selected
        std::vector<AstNodeExpr*> indices;
        DvsNestVias vias;
        for (size_t i = n; i-- > 0;) {
            if (steps[i].indexp) {
                indices.push_back(steps[i].indexp);
                vias.push_back(nullptr);
            } else {
                vias.back() = steps[i].memberp;
            }
        }
        while (!vias.empty() && !vias.back()) vias.pop_back();
        // A member of the leaves, or of elements that are not a dimension, is not one; a row
        // through a member ('q[i].m') is
        if (!dvsNestedDims(bases[n - 1]->dtypep(), vias)) continue;
        if (indicesp) *indicesp = indices;
        if (viasp) *viasp = vias;
        return bases[n - 1];
    }
    return nullptr;
}

AstNodeExpr* dvsNestedRowsForeach(const AstConstraintForeach* nodep) {
    const AstForeachHeader* const headerp = nodep->headerp();
    const AstVarRef* const refp = VN_CAST(headerp->fromp(), VarRef);
    const AstNodeDType* const dtypep = headerp->fromp()->dtypep()->skipRefp();
    if (!refp || (!VN_IS(dtypep, DynArrayDType) && !VN_IS(dtypep, QueueDType))
        || !headerp->elementsp() || headerp->elementsp()->nextp() || !nodep->bodyp()) {
        return nullptr;
    }
    const AstNodeDType* const elemDTypep = dtypep->subDTypep();
    if (!dvsUnpackedStructp(elemDTypep->skipRefp())
        || !dvsStructFields(elemDTypep, refp->varp()->rand().isRandomizable()).empty()) {
        return nullptr;
    }
    AstNodeExpr* foundp = nullptr;
    nodep->bodyp()->foreachAndNext([&](AstNodeExpr* exprp) {
        if (foundp) return;
        DvsNestVias vias;
        AstNodeExpr* const basep = dvsNestedPath(exprp, nullptr, &vias);
        const AstVarRef* const baseRefp = VN_CAST(basep, VarRef);
        if (baseRefp && baseRefp->varp() == refp->varp() && !vias.empty()) foundp = exprp;
    });
    return foundp;
}

bool dvsWideSite(const DvsSite& site) {
    // The part of a class: its layout is fixed, its words
    if (site.part) return false;
    for (const DvsSite::Block& block : site.blocks) {
        if (block.itemsp && block.itemsp->existsAndNext([](const AstNode* nodep) {
                const AstConstraintExpr* const cexprp = VN_CAST(nodep, ConstraintExpr);
                const AstConstraintForeach* const foreachp = VN_CAST(nodep, ConstraintForeach);
                return VN_IS(nodep, Dist) || (cexprp && cexprp->isSoft())
                       || (foreachp && foreachp->isSoft());
            })) {
            return false;
        }
    }
    bool randc = false;
    if (site.classp) {
        site.classp->foreachMember(
            [&](AstClass*, AstVar* varp) { randc = randc || varp->isRandC(); });
    }
    return !randc;
}

const AstStructDType* dvsUnpackedStructp(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    while (const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType)) {
        dtypep = adtypep->subDTypep()->skipRefp();
    }
    const AstStructDType* const structp = VN_CAST(dtypep, StructDType);
    return structp && !structp->packed() ? structp : nullptr;
}

std::vector<const AstMemberDType*> dvsStructFields(const AstNodeDType* dtypep, bool rand) {
    std::vector<const AstMemberDType*> fields;
    const AstStructDType* const structp = VN_CAST(dtypep->skipRefp(), StructDType);
    if (!structp || structp->packed()) return fields;
    for (const AstMemberDType* memberp = structp->membersp(); memberp;
         memberp = VN_AS(memberp->nextp(), MemberDType)) {
        const AstNodeDType* const memberDTypep = memberp->subDTypep()->skipRefp();
        if (rand ? memberp->rand().isRandomizable()
                 : memberDTypep->isIntegralOrPacked() && memberDTypep->width() <= VL_QUADSIZE) {
            fields.push_back(memberp);
        }
    }
    return fields;
}

bool dvsIsMappable(const AstNodeExpr* nodep) {
    if (const AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard)) {
        const AstNodeDType* const fromDTypep = callp->fromp()->dtypep()->skipRefp();
        if (callp->method() == VCMethod::ARRAY_AT || callp->method() == VCMethod::DYN_SIZE) {
            return VN_IS(fromDTypep, DynArrayDType) || VN_IS(fromDTypep, QueueDType);
        }
        return callp->method() == VCMethod::ARRAY_INSIDE
               || callp->method() == VCMethod::ARRAY_R_AND
               || callp->method() == VCMethod::ARRAY_R_OR
               || callp->method() == VCMethod::ARRAY_R_PRODUCT
               || callp->method() == VCMethod::ARRAY_R_SUM
               || callp->method() == VCMethod::ARRAY_R_XOR;
    }
    switch (nodep->type()) {
    case VNType::Add:
    case VNType::And:
    case VNType::ArraySel:
    case VNType::CLog2:
    case VNType::Concat:
    case VNType::Cond:
    case VNType::Const:
    case VNType::CountBits:
    case VNType::CountOnes:
    case VNType::Div:
    case VNType::DivS:
    case VNType::Eq:
    case VNType::EqCase:
    case VNType::EqWild:
    case VNType::Extend:
    case VNType::ExtendS:
    case VNType::Gt:
    case VNType::GtS:
    case VNType::Gte:
    case VNType::GteS:
    case VNType::LambdaArgRef:
    case VNType::LogAnd:
    case VNType::LogEq:
    case VNType::LogIf:
    case VNType::LogNot:
    case VNType::LogOr:
    case VNType::Lt:
    case VNType::LtS:
    case VNType::Lte:
    case VNType::LteS:
    case VNType::ModDiv:
    case VNType::ModDivS:
    case VNType::Mul:
    case VNType::MulS:
    case VNType::Negate:
    case VNType::Neq:
    case VNType::NeqCase:
    case VNType::NeqWild:
    case VNType::Not:
    case VNType::OneHot:
    case VNType::OneHot0:
    case VNType::Or:
    case VNType::Pow:
    case VNType::PowSS:
    case VNType::PowSU:
    case VNType::PowUS:
    case VNType::RedAnd:
    case VNType::RedOr:
    case VNType::RedXor:
    case VNType::Replicate:
    case VNType::Sel:
    case VNType::ShiftL:
    case VNType::ShiftR:
    case VNType::ShiftRS:
    case VNType::Sub:
    case VNType::VarRef:
    case VNType::Xor: return true;
    default: return false;
    }
}

#endif  // HAVE_DV_SOLVE
