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
// Internal interface of the dv-solve back-end (V3SolverDvs*.cpp). Only
// included when Verilator is configured --with-dv-solve.
//
//*************************************************************************

#ifndef VERILATOR_V3SOLVERDVSBUILD_H_
#define VERILATOR_V3SOLVERDVSBUILD_H_

#include "config_build.h"
#include "verilatedos.h"

#include "V3Ast.h"

#include <set>
#include <vector>

//######################################################################
// The constraints of one randomize site

struct DvsSite final {
    // A block of constraint items, enabled by a constraint_mode() bit if modeVarp is set
    struct Block final {
        AstNode* itemsp;  // First constraint item (not owned)
        AstVar* modeVarp;  // constraint_mode() array, or nullptr if always enabled
        uint32_t modeIndex;  // Index of the block's bit in modeVarp
    };
    AstClass* classp;  // Class randomized
    FileLine* flp;  // Location of the site, for UNSATCONSTR
    std::vector<Block> blocks;  // Class constraint blocks, base class first, then inline items
    bool checkOnly;  // randomize(null): check the current values, solve nothing
    bool part = false;  // The part of the class, see V3SolverDvs.cpp: exports, slots, imports
    // With part, the site part of a randomize() with {...}: only imports, through slot 0, the
    // object randomized, of class classp; no exports
    bool inlinePart = false;
    // A std::randomize() with {...} site, of no class (classp is nullptr): the module's
    // generator, which seeds the solve. Its random variables are the arguments.
    AstVar* stdrandp = nullptr;
    // The static rand_mode() array of classp (RandModeVars::staticRandModeVarp), if any
    AstVar* staticRandModeVarp = nullptr;
    // With part: the arrays that the parts of classes export (dvsIsArrayExport), those that
    // another object's constraints read, from V3SolverDvs; nullptr if none
    const std::set<const AstVar*>* arrayExportsp = nullptr;

    bool hasItems() const {
        for (const Block& block : blocks) {
            if (block.itemsp) return true;
        }
        return false;
    }
};

// The value of nodep, if it is a constant expression, as a new node; else nullptr
AstConst* dvsNewConstp(AstNodeExpr* nodep) VL_MT_DISABLED;

// Why the builder cannot solve random variable varp, or "" if it can; if part, in the part of
// a class (DvsSite::part)
std::string dvsRandVarUnsupported(const AstVar* varp, bool part) VL_MT_DISABLED;

// Whether the site may solve values wider than 64 bits whole, as one variable each, on
// dv-solve's bit-blast engine: unless it has soft constraints, 'dist' or randc variables, which
// that engine does not solve, or is the part of a class. Elsewhere they are their 32-bit
// words, and a whole read is their concatenation, which dv-solve narrows
bool dvsWideSite(const DvsSite& site) VL_MT_DISABLED;

// The unpacked struct that dtypep is, or is an unpacked array of; else nullptr
const AstStructDType* dvsUnpackedStructp(const AstNodeDType* dtypep) VL_MT_DISABLED;

// The members of unpacked struct dtypep that the elements of a dynamic array or queue of it
// have a problem array for, in order: the rand members of a random one, else the integral
// members of at most 64 bits; empty if not an unpacked struct
std::vector<const AstMemberDType*> dvsStructFields(const AstNodeDType* dtypep,
                                                   bool rand) VL_MT_DISABLED;

// The leaves of dtypep, an associative array: its elements, or theirs through associative
// and fixed-size unpacked arrays (VlDvsFlat in verilated_solver_dvs.h)
const AstNodeDType* dvsAssocLeafDTypep(const AstNodeDType* dtypep) VL_MT_DISABLED;

// True if dtypep is an associative array of associative arrays, fixed-size unpacked arrays or
// unpacked structs: a problem array of its leaves per rand member (VlDvsLeaves), and one of
// their ordinals (VlDvsOrdinals); an element is selected by all its keys and indices
bool dvsAssocLeaves(const AstNodeDType* dtypep) VL_MT_DISABLED;

// True if dtypep is an associative array whose keys the solver reads as their ordinals: of
// leaves (dvsAssocLeaves), or of keys that are strings or wider than 64 bits (VlDvsKey); a
// key is read only to select an element, not as a value
bool dvsAssocOrdinalKeys(const AstNodeDType* dtypep) VL_MT_DISABLED;

// The members of unpacked structs through which the dimensions of a nested array are reached
// ('q[i].m[j]'): per dimension but the last, the member of its elements that is the next
// dimension, or nullptr if the elements are; no trailing nullptr (none for a nested array of
// dimensions only)
using DvsNestVias = std::vector<const AstMemberDType*>;

// The dimensions of dtypep if it is a nested array, through vias: dynamic arrays, queues and
// fixed-size unpacked arrays of them, at least two dimensions and one of them dynamic, of leaves
// that are not arrays (VlDvsNest in verilated_solver_dvs.h); else 0
uint32_t dvsNestedDims(const AstNodeDType* dtypep, const DvsNestVias& vias = {}) VL_MT_DISABLED;

// The leaves of dtypep, a nested array (dvsNestedDims) through vias
const AstNodeDType* dvsNestedLeafDTypep(const AstNodeDType* dtypep,
                                        const DvsNestVias& vias = {}) VL_MT_DISABLED;

// The elements of each dimension of dtypep, a nested array (dvsNestedDims) through vias, the
// last the leaves
std::vector<const AstNodeDType*> dvsNestedElemDTypes(const AstNodeDType* dtypep,
                                                     const DvsNestVias& vias) VL_MT_DISABLED;

// Whether dtypep, a fixed-size unpacked dimension, descends ('[3:0]': a 'foreach' goes from
// its left index, IEEE 1800-2023 12.7.3)
bool dvsDescends(const AstUnpackArrayDType* dtypep) VL_MT_DISABLED;

// The descending fixed-size dimensions of dtypep, a nested array (dvsNestedDims) through vias:
// bit d of dimension d, the outermost 0. Its leaves, and its rows, are in the order of a
// 'foreach' (VlDvsNest in verilated_solver_dvs.h), from the end of such a dimension.
uint64_t dvsNestedDescMask(const AstNodeDType* dtypep, const DvsNestVias& vias) VL_MT_DISABLED;

// Why the builder cannot solve a nested array of dtypep (dvsNestedDims) through vias, its
// leaves random if rand, or "" if it can
std::string dvsNestedUnsupported(const AstNodeDType* dtypep, bool rand,
                                 const DvsNestVias& vias = {}) VL_MT_DISABLED;

// If nodep selects an element of a nested array (dvsNestedDims), at any depth, through
// selects of its dimensions and members of unpacked structs that are dimensions: the nested
// array (the outermost one), and if indicesp, its indices outermost first, and if viasp, the
// members; else nullptr
AstNodeExpr* dvsNestedPath(AstNodeExpr* nodep, std::vector<AstNodeExpr*>* indicesp = nullptr,
                           DvsNestVias* viasp = nullptr) VL_MT_DISABLED;

// The member of unpacked structs that a StructSel selects, or nullptr if not one
const AstMemberDType* dvsStructSelMemberp(const AstStructSel* selp) VL_MT_DISABLED;

// If nodep is a member of a random variable of unpacked structs, through rand members and
// elements of fixed-size unpacked arrays of them ('s.q', 'sa[i].q'): the variable's VarRef,
// else nullptr. Its indices are not checked.
AstVarRef* dvsRandPathBase(const AstNodeExpr* nodep) VL_MT_DISABLED;

// Why the builder cannot solve dtypep, a rand member of an unpacked struct that is a dynamic
// array, queue, associative or nested array (problem arrays of its own), or "" if it can
std::string dvsMemberArrayUnsupported(const AstNodeDType* dtypep) VL_MT_DISABLED;

// If nodep, a 'foreach', iterates a dynamic array or queue variable of unpacked structs with no
// members of their own to solve, whose body reads a nested array through a member of its
// elements (dvsNestedPath): the first such read, its base the variable; else nullptr. It is a
// 'foreach' over the rows of that nested array (V3SolverDvsBuild addNestedForeach()).
AstNodeExpr* dvsNestedRowsForeach(const AstConstraintForeach* nodep) VL_MT_DISABLED;

// True if the builder can map nodep, a constraint expression, to a dv-solve operator
bool dvsIsMappable(const AstNodeExpr* nodep) VL_MT_DISABLED;

// Report the first construct of the site the builder does not support, and return false; or
// return true if all are supported (V3SolverDvsCheck.cpp)
bool dvsSiteSupported(const DvsSite& site) VL_MT_DISABLED;

// The class of a class handle of dtypep, or of the elements of a fixed-size unpacked array of
// them, or of the leaves of a dynamic array, queue or associative array of them (through any
// dimensions); else nullptr
AstClass* dvsHandleClassp(const AstNodeDType* dtypep) VL_MT_DISABLED;

// True if dv-solve imports arrays across objects (DVS_HAS_ARRAY_IMPORTS)
bool dvsArrayImports() VL_MT_DISABLED;

// Whether varp may be an array export of the part of its class: a rand dynamic array or queue
// of integral scalars of at most 64 bits, that the builder solves in a part. Those that
// another object's constraints read are exported (DvsSite::arrayExportsp).
bool dvsIsArrayExport(const AstVar* varp) VL_MT_DISABLED;

// True if dtypep is a dynamic array, queue or associative array of class handles, or of
// arrays of them: a slot array (of its leaves)
bool dvsIsSlotArray(const AstNodeDType* dtypep) VL_MT_DISABLED;

// True if dtypep is a slot array other than a dynamic array or queue of class handles: an
// associative array of them, or an array of arrays of them. It is passed as a view of its
// leaves (vlDvsHandles); constraints read its objects through the hidden slots V3SolverDvs
// adds, not through it.
bool dvsIsLeafSlotArray(const AstNodeDType* dtypep) VL_MT_DISABLED;

// Mark varp, a member V3SolverDvs adds to a class, as a hidden slot of its part: a class handle
// or a queue of them, set before the part is registered, through which the constraints read
// objects that an associative array of class handles, or an array of arrays of them, holds
void dvsAddHiddenSlot(const AstVar* varp) VL_MT_DISABLED;

// True if varp is a hidden slot (dvsAddHiddenSlot)
bool dvsIsHiddenSlot(const AstVar* varp) VL_MT_DISABLED;

// True if varp is a slot member of its class: a rand class handle of an object, or an array of
// them, or a hidden slot
bool dvsIsSlotVar(const AstVar* varp) VL_MT_DISABLED;

// The element of a slot array that nodep compares with null ('a[i] != null', 'a[i] == null'),
// or nullptr
AstCMethodHard* dvsSlotNullComparep(const AstNodeExpr* nodep) VL_MT_DISABLED;

// The slots of the part of classp: its rand class-handle members, each element of its rand
// fixed-size unpacked arrays of them (in storage order), each of its rand dynamic arrays,
// queues and associative arrays of them (a slot array), and its hidden slots, base class
// first, in declaration order. Returns the members.
std::vector<AstVar*> dvsSlots(const AstClass* classp) VL_MT_DISABLED;

// True if nodep is a rand class handle of this object, or a rand class-handle member of one
// ('s', 's.t'), or an element of such an array ('a[1].t', 'q[i].t'): a slot path of the part
// of this object's class
bool dvsIsSlotPath(const AstNodeExpr* nodep) VL_MT_DISABLED;

// Build the dv-solve problem of the site, adding the statements it needs to funcp, and
// return the solver call; or report an unsupported construct and return nullptr.
// If ownVars, mark the random variables solved as owned by the solver (AstVar::user3()).
AstNodeExpr* dvsNewSolveCallp(const DvsSite& site, AstNodeFTask* funcp,
                              bool ownVars) VL_MT_DISABLED;

// Build the part of the site's class (site.part), adding the statements that evaluate its
// state values to funcp (its __Vdvs_part method, or for a site part the randomize() with
// {...} function), and return the call that registers it; or report an unsupported construct
// and return nullptr. If ownVars, as dvsNewSolveCallp, for the variables its constraints
// name.
AstNodeExpr* dvsNewPartCallp(const DvsSite& site, AstNodeFTask* funcp,
                             bool ownVars) VL_MT_DISABLED;

#endif  // Guard
