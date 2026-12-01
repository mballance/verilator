// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: dv-solve constraint solver back-end: support check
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
// V3SolverDvsCheck's Transformations:
//
// Checks that the constraints of a randomize site are within what
// V3SolverDvsBuild maps to a dv-solve problem, before it builds one, and
// reports each construct that is not as 'Unsupported: ... with
// --solver-dvs'. There is no fallback to another solver (design D2).
//
// Supported: random variables of this object (or its base classes) that are
// integral scalars (including enums and packed structs) of 1 to 64 bits, or
// wider ones read through bit selects at constant positions (packed struct
// members) and in 'solve before', and read any way where the site may solve
// them whole (dvsWideSite: no soft constraints, 'dist' or randc variables, not
// the part of a class), as also dynamic arrays of such values there; in other
// sites but the part of a class, read whole as their 32-bit words, and operands
// and expressions wider than 64 bits, which dv-solve narrows
// (dvs_problem_validate refuses one it cannot), but not in 'dist' or 'unique';
// or fixed-size unpacked arrays of them read
// element by element, at any index, or reduced (sum etc., with or without
// 'with', and as 'inside' set members); unpacked structs whose rand members
// are such values or unpacked structs (a real one keeps its value), and
// fixed-size arrays of them, read member by member ('s.m', 'a[i].m', a member
// read being solved even if not rand), and as a whole in 'solve before' (where
// a bit select, a member of a packed value, is the value), not in a site part
// nor as imports; dynamic arrays and queues of them, or
// of unpacked structs whose rand members are such scalars (read as 'q[i].m',
// and in 'solve before'), and associative arrays of them with integral keys
// (read 'a[k]' at a key read before the call), read the same ways or as a
// whole in 'unique' and 'solve before', with size() a state value in a
// 'foreach' over them, and their size() (solved before the elements when read
// outside a 'foreach' over them); 'foreach' over fixed-size arrays and vectors
// and over one dimension of a dynamic array or queue; operands that do not
// depend on a random variable, whatever they are, when they are integral and
// at most 64 bits, and arrays of them as 'inside' set members; in a 'foreach'
// over one, the integral members of the elements of a dynamic array or queue
// of unpacked structs or class handles that is not random ('q[i].m'); the
// operators of dvsIsMappable(), $countones and the like outside loops over
// dynamic arrays, '**' of a constant exponent or of a base of 2; calls of
// functions returning an expression of their input ports, which V3SolverDvs
// inlines (other calls are read before the call, as state); 'if'
// constraints and implications; soft constraints, and 'disable soft' outside
// 'foreach' and site parts; 'dist' (also at the end of an implication), with
// values and weights read before the call, of any expression and under any
// condition, but in a 'foreach' over a dynamic array (there, of an expression or
// under a condition that reads a random variable, with one item of a positive
// constant weight only); the values and weights of a 'dist' of a random variable
// (or an element) under conditions that read none may also read random variables,
// but it and the elements and sizes of dynamic arrays; 'unique', of dynamic
// arrays outside conditions and constraint_mode() blocks; 'solve before'. In the
// part of a class, also random variables of other objects reached through rand
// class handles of this object ('s.x', 's.t.x', and elements of their fixed-size
// arrays), read as operands, also of 'dist' (not in 'unique', 'solve before' or
// reductions); and their dynamic arrays and queues of scalars (import arrays,
// which dv-solve binds to the array exports of the object's part), read as this
// object's are, but not in 'solve before', nor through an element of a dynamic
// array or queue of class handles ('q[i].a'); not their associative arrays,
// nested arrays, or dynamic arrays and queues of unpacked structs. A dynamic
// array or queue of rand class handles of this object is iterated by 'foreach'
// ('q[i].x', 'q[i] != null'), and its size() read. In a site part, the random
// variables of the object randomized are imports, its dynamic arrays and queues
// of scalars import arrays (not its other arrays), not in 'solve before'.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#ifdef HAVE_DV_SOLVE

#include "V3SolverDvs.h"
#include "V3SolverDvsBuild.h"

#include <map>
#include <set>
#include <vector>

namespace {

// Most loop levels one dv-solve expression binds (DVS_MAX_LOOP_LEVELS)
static constexpr uint32_t DVS_MAX_LEVELS = 8;

// A problem array: a dynamic array or queue, or an associative array (its elements in key
// order, and their keys)
bool isDynArray(const AstNodeDType* dtypep) {
    dtypep = dtypep->skipRefp();
    return VN_IS(dtypep, DynArrayDType) || VN_IS(dtypep, QueueDType)
           || VN_IS(dtypep, AssocArrayDType);
}

class DvsCheckVisitor final : public VNVisitorConst {
    // NODE STATE
    //  AstNodeExpr::user1()   -> bool. Depends on a random variable (RandomizeMarkVisitor),
    //                                  or on the 'item' of a reduction (markItem())

    // STATE
    const bool m_part;  // Checking the part of a class: imports are supported
    const bool m_inlinePart;  // Checking a site part: this object's variables are imports
    const bool m_wideSite;  // Values wider than 64 bits may be solved whole (dvsWideSite)
    bool m_supported = true;  // No unsupported construct found
    bool m_conditional = false;  // In a conditional constraint or a constraint_mode() block
    bool m_randCondition = false;  // In a constraint whose condition depends on a random variable
    bool m_soft = false;  // In a 'soft foreach'
    bool m_foreach = false;  // In a 'foreach'
    std::set<const AstVar*> m_loopVars;  // Loop variables of 'foreach' over dynamic arrays
    // The array each loop variable iterates
    std::map<const AstVar*, const AstNodeExpr*> m_loopFroms;
    // Loop variables that are keys the solver reads as ordinals (dvsAssocOrdinalKeys)
    std::set<const AstVar*> m_ordinalKeys;
    uint32_t m_levels = 0;  // Loop levels over dynamic arrays bound
    bool m_slotForeach = false;  // In a 'foreach' over an array of class handles
    bool m_dynItem = false;  // In the 'with' of a reduction over a dynamic array

    // METHODS
    void unsupported(const AstNode* nodep, const std::string& what) {
        m_supported = false;
        nodep->v3error("Unsupported: " << what << dvsUnsupportedWith());
    }
    void checkRandVar(const AstNode* refp, const AstVar* varp) {
        if (m_inlinePart && VN_IS(refp, VarRef)
            && (isDynArray(varp->dtypep()) || dvsNestedDims(varp->dtypep()))) {
            // Of the object randomized, an import
            if (importArrayVarp(refp)) {
                checkImportArray(refp, VN_AS(refp, VarRef));
            } else {
                unsupported(refp, "nested array in randomize() with {...} on a class with rand"
                                  " class handles, or extended with constraints");
            }
            return;
        }
        checkRandType(refp, varp);
    }
    // varp, a random variable read by refp: of a type the builder solves
    void checkRandType(const AstNode* refp, const AstVar* varp) {
        const std::string why = dvsRandVarUnsupported(varp, m_part);
        if (!why.empty()) {
            unsupported(refp, why);
        } else if (isDynArray(varp->dtypep())
                   && varp->dtypep()->skipRefp()->subDTypep()->skipRefp()->isIntegralOrPacked()
                   && elementWidth(refp) > VL_QUADSIZE) {
            unsupportedWide(refp, "dynamic array or queue of values wider than 64 bits");
        }
    }
    // A value wider than 64 bits that is one variable or array element (a random variable
    // in 'dist' or 'unique', an element of a dynamic array or queue), which is not
    // supported in all sites
    void unsupportedWide(const AstNode* nodep, const std::string& what) {
        if (m_wideSite) return;
        unsupported(nodep, what
                               + (m_part ? " in a solve across objects"
                                         : " in a randomize() call with soft constraints,"
                                           " 'dist' or randc variables"));
    }
    // A value wider than 64 bits read whole, other than through bit selects of a random
    // variable: elsewhere than in the part of a class, of a wide site (dvsWideSite) or of
    // its 32-bit words, which dv-solve narrows (dvs_problem_validate refuses what it cannot);
    // whether it is reported
    bool unsupportedWideRead(const AstNode* nodep, const std::string& what) {
        if (!m_part) return false;
        unsupported(nodep, what + " in a solve across objects");
        return true;
    }
    // The value nodep selects an element or a member of an unpacked struct of: the value
    // through those selects (not of the elements of a dynamic array or queue)
    static const AstNode* selBasep(const AstNode* nodep) {
        while (true) {
            if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                nodep = selp->fromp();
            } else if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                nodep = selp->fromp();
            } else {
                return nodep;
            }
        }
    }
    // A random variable, or an element or member of one (of unpacked structs): its variable,
    // else nullptr
    static const AstVarRef* randRefp(const AstNode* nodep) {
        nodep = selBasep(nodep);
        const AstVarRef* const refp = VN_CAST(nodep, VarRef);
        return refp && refp->varp()->rand().isRandomizable() ? refp : nullptr;
    }
    // If nodep is a dynamic array, queue or associative array of another object, random:
    // reached through a slot path ('s.q'), or in a site part, of the object randomized
    // (V3SolverDvsBuild isImportArray()); its variable, else nullptr
    const AstVar* importArrayVarp(const AstNode* nodep) const {
        if (!m_part || !nodep->dtypep() || !isDynArray(nodep->dtypep())) return nullptr;
        const AstMemberRef* const selp = VN_CAST(nodep, MemberRef);
        const AstVarRef* const refp = VN_CAST(nodep, VarRef);
        const AstVar* const varp = selp ? selp->varp() : refp ? refp->varp() : nullptr;
        if (!varp || !varp->rand().isRandomizable()) return nullptr;
        if (selp) return dvsIsSlotPath(selp->fromp()) ? varp : nullptr;
        return m_inlinePart && !dvsIsSlotArray(varp->dtypep()) ? varp : nullptr;
    }
    // arrayp, a dynamic array, queue or associative array of another object
    // (importArrayVarp()), read by nodep: an import array if a dynamic array or queue of
    // scalars, not of an object in a dynamic array or queue of class handles ('q[i].a');
    // whether it is supported
    bool checkImportArray(const AstNode* nodep, const AstNodeExpr* arrayp) {
        const AstVar* const varp = importArrayVarp(arrayp);
        if (!varp) {  // Not random
            unsupported(nodep, "dynamic array or queue of another object in a constraint");
            return false;
        }
        const AstMemberRef* const selp = VN_CAST(arrayp, MemberRef);
        const std::string where = selp ? " of another object in a constraint"
                                       : " in randomize() with {...} on a class with rand"
                                         " class handles, or extended with constraints";
        const AstNodeDType* const dtypep = varp->dtypep()->skipRefp();
        std::string what;
        if (VN_IS(dtypep, AssocArrayDType)) {
            what = "associative array";
        } else if (dvsNestedDims(dtypep)) {
            what = "nested array";
        } else if (dvsUnpackedStructp(dtypep->subDTypep())) {
            what = "dynamic array or queue of unpacked structs";
        } else if (dvsIsSlotArray(dtypep)) {
            what = "dynamic array or queue of class handles";
        } else if (!dvsArrayImports()) {
            what = "dynamic array or queue";  // dv-solve has no array imports
        }
        if (!what.empty()) {
            unsupported(nodep, what + where);
            return false;
        }
        if (selp && selp->fromp()->exists([](const AstCMethodHard* atp) {
                return atp->method() == VCMethod::ARRAY_AT;
            })) {
            unsupported(nodep, "dynamic array or queue of an object in a dynamic array or queue"
                               " of class handles, in a constraint");
            return false;
        }
        checkRandType(arrayp, varp);
        return true;
    }
    // Why selp, a random variable of another object, is not an import
    static std::string otherObject(const AstMemberRef* selp) {
        const AstNodeExpr* const fromp = selp->fromp();
        if (VN_IS(fromp, ArraySel) || VN_IS(fromp, AssocSel) || VN_IS(fromp, CMethodHard)) {
            return "random variable of an object in an array of class handles in a constraint";
        }
        return "random variable of another object in a constraint";
    }
    // nodep, a random variable or an element of a random array, read in a constraint; an
    // unpacked array if whole; wider than 64 bits if words (of its 32-bit words)
    // (or an unpacked struct, in 'solve before')
    void checkRandElement(const AstNodeExpr* nodep, bool whole = false, bool words = false) {
        const AstNode* const basep = selBasep(nodep);
        const AstMemberRef* const importp = VN_CAST(basep, MemberRef);
        const bool isImport = importp && m_part && dvsIsSlotPath(importp->fromp());
        if (importp && !isImport) {
            unsupported(nodep, otherObject(importp));
            return;
        }
        bool member = false;  // Of an unpacked struct
        for (const AstNode* selp = nodep; selp != basep;) {
            member = member || VN_IS(selp, StructSel);
            selp = VN_IS(selp, StructSel) ? VN_AS(selp, StructSel)->fromp()
                                          : VN_AS(selp, ArraySel)->fromp();
        }
        if (member && (isImport || m_inlinePart)) {
            // Not in the layout of the part of a class (V3SolverDvsBuild isLayoutVar())
            unsupported(nodep, isImport ? "member of an unpacked struct of another object in a"
                                          " constraint"
                                        : "member of an unpacked struct in randomize() with"
                                          " {...} on a class with rand class handles, or"
                                          " extended with constraints");
            return;
        }
        if (dvsUnpackedStructp(nodep->dtypep()) && !words) {
            unsupported(nodep, "unpacked struct as a whole in a constraint");
            return;
        }
        if (member && !words && !dvsUnpackedStructp(nodep->dtypep())
            && !nodep->dtypep()->skipRefp()->isIntegralOrPacked()
            && !VN_IS(nodep->dtypep()->skipRefp(), UnpackArrayDType)) {
            unsupported(nodep, "member of a struct of type "
                                   + nodep->dtypep()->skipRefp()->prettyDTypeNameQ()
                                   + (isDynArray(nodep->dtypep()) ? " as a whole" : "")
                                   + " in a constraint");
            return;
        }
        if (isImport && isDynArray(importp->dtypep()) && !checkImportArray(nodep, importp)) {
            return;
        }
        if (!whole && VN_IS(nodep->dtypep()->skipRefp(), UnpackArrayDType)) {
            unsupported(nodep, "unpacked array as a whole in a constraint");
        }
        if (!whole && isDynArray(nodep->dtypep())) {
            unsupported(nodep, "dynamic array or queue as a whole in a constraint");
        }
        if (whole && !words && dvsAssocLeaves(nodep->dtypep())) {
            unsupported(nodep, "associative array of arrays or unpacked structs as a whole");
        }
        if (!words && elementWidth(nodep) > VL_QUADSIZE) {
            unsupportedWideRead(nodep, "random variable wider than 64 bits");
        }
        if (isImport) {
            // An import array was checked (checkImportArray())
            if (!isDynArray(importp->dtypep())) checkRandVar(importp, importp->varp());
            return;
        }
        const AstVarRef* const refp = randRefp(nodep);
        if (!refp) {
            unsupported(nodep, "array select of an array that is not a random variable of this"
                               " object");
            return;
        }
        checkRandVar(refp, refp->varp());
    }
    // The key of a 'foreach' over an associative array whose keys the solver reads as their
    // ordinals (dvsAssocOrdinalKeys), read other than to select the element of the loop
    void unsupportedOrdinalKey(const AstVarRef* refp) {
        unsupported(refp, "key of a 'foreach' over an associative array of arrays or unpacked"
                          " structs, or with keys that are strings or wider than 64 bits, other"
                          " than to select the element of the loop");
    }
    // If nodep selects an element of an associative array, or a member or element of one
    // (V3SolverDvsBuild assocPath()): that associative array select
    static const AstAssocSel* assocPath(const AstNode* nodep) {
        while (true) {
            if (const AstAssocSel* const selp = VN_CAST(nodep, AssocSel)) return selp;
            if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                nodep = selp->fromp();
            } else if (const AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                nodep = selp->fromp();
            } else {
                return nullptr;
            }
        }
    }
    // nodep, an element of an associative array (assocPath), or a member of one of unpacked
    // structs, or a leaf of one of leaves (dvsAssocLeaves), or a member of one: of a variable
    // of this object, random (or not, in a 'foreach' over it), at keys and indices read
    // before the call, or at the key of a 'foreach' over it (V3SolverDvsBuild assocElem())
    void checkAssocPath(const AstNodeExpr* nodep) {
        // An element of a member of fixed-size unpacked arrays: the member, its indices
        // constants or those of a 'foreach' over a fixed-size array (V3SolverDvsBuild
        // fieldElem())
        std::vector<const AstArraySel*> elemSels;
        const AstNodeExpr* fieldp = nodep;
        while (const AstArraySel* const selp = VN_CAST(fieldp, ArraySel)) {
            elemSels.push_back(selp);
            fieldp = selp->fromp();
        }
        const AstStructSel* memberSelp = VN_CAST(fieldp, StructSel);
        if (memberSelp && !elemSels.empty() && assocPath(memberSelp->fromp())) {
            if (!checkElemSels(elemSels, memberSelp)) return;
        } else {
            memberSelp = VN_CAST(nodep, StructSel);
            elemSels.clear();
        }
        const AstNodeExpr* const selectedp = memberSelp ? memberSelp->fromp() : nodep;
        std::vector<const AstNodeExpr*> keys;  // Keys and indices, the array's first
        const AstNodeExpr* arrayp = selectedp;
        while (true) {
            if (const AstAssocSel* const selp = VN_CAST(arrayp, AssocSel)) {
                keys.insert(keys.begin(), selp->bitp());
                arrayp = selp->fromp();
            } else if (const AstArraySel* const selp = VN_CAST(arrayp, ArraySel)) {
                keys.insert(keys.begin(), selp->bitp());
                arrayp = selp->fromp();
            } else {
                break;
            }
        }
        if (VN_IS(arrayp, MemberRef) && importArrayVarp(arrayp)) {
            checkImportArray(nodep, arrayp);  // Reported
            return;
        }
        const AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        // A rand member of a random variable of unpacked structs ('s.aa["k"]')
        const bool member = !refp && dvsRandPathBase(arrayp);
        const bool rand = member || (refp && refp->varp()->rand().isRandomizable());
        if ((!refp && !member) || !VN_IS(arrayp->dtypep()->skipRefp(), AssocArrayDType)) {
            unsupported(nodep, "associative array that is not a random variable of this"
                               " object, or a rand member of one of unpacked structs");
            return;
        }
        const AstNodeDType* const selectedDTypep = selectedp->dtypep()->skipRefp();
        if (VN_IS(selectedDTypep, AssocArrayDType) || VN_IS(selectedDTypep, UnpackArrayDType)
            || (!memberSelp && dvsUnpackedStructp(selectedDTypep))) {
            unsupported(nodep, "element of an associative array of arrays or unpacked structs"
                               " as a whole");
            return;
        }
        if (memberSelp) {
            bool isField = false;
            for (const AstMemberDType* const memberp : dvsStructFields(selectedDTypep, rand)) {
                isField = isField || memberp->name() == memberSelp->name();
            }
            if (!isField) {
                unsupported(nodep, "member of an element of an associative array of unpacked"
                                   " structs other than a rand one, or an integral one if not"
                                   " random");
                return;
            }
            if (elemSels.empty() && VN_IS(memberSelp->dtypep()->skipRefp(), UnpackArrayDType)) {
                unsupported(nodep, "member of fixed-size unpacked arrays of the elements of an"
                                   " array of unpacked structs, as a whole");
                return;
            }
        }
        const bool ordinal = dvsAssocOrdinalKeys(arrayp->dtypep());
        for (size_t i = 0; i < keys.size(); ++i) {
            const AstNodeExpr* const keyp = keys[i];
            const AstVarRef* const keyRefp = VN_CAST(keyp, VarRef);
            if (keyRefp && keys.size() == 1 && m_loopVars.count(keyRefp->varp())
                && isLoopFrom(keyRefp->varp(), arrayp)) {
                continue;  // The key of a 'foreach' over the array: the element of the loop
            }
            if (keyp->user1()) {
                unsupported(keyp, "associative array key that depends on a random variable");
                return;
            }
            if (ordinal && readsLoopIndex(keyp)) {
                unsupported(keyp, "key or index of an associative array of arrays or unpacked"
                                  " structs, or with keys that are strings or wider than 64"
                                  " bits, at the index of a 'foreach' over another array");
                return;
            }
            // Of ordinal keys, read only to select an element (vlDvsOrdinal)
            if (!ordinal) iterateConst(const_cast<AstNodeExpr*>(keyp));
        }
        if (member) {
            checkMemberArray(nodep, arrayp);
        } else if (rand) {
            checkRandVar(refp, refp->varp());
        }
    }
    // Whether loop variable varp is that of a 'foreach' over arrayp
    bool isLoopFrom(const AstVar* varp, const AstNodeExpr* arrayp) {
        const AstNodeExpr* const fromp = m_loopFroms[varp];
        const AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        if (refp) return VN_IS(fromp, VarRef) && VN_AS(fromp, VarRef)->varp() == refp->varp();
        return fromp && fromp->sameTree(arrayp);
    }
    // elemSels, the selects of an element of memberSelp, a member of fixed-size unpacked
    // arrays of the elements of an array of unpacked structs ('q[i].m[2]'), innermost first:
    // of all its dimensions, at constants or indices of a 'foreach' over a fixed-size array
    // (V3SolverDvsBuild fieldElem()); whether so
    bool checkElemSels(const std::vector<const AstArraySel*>& elemSels,
                       const AstStructSel* memberSelp) {
        const AstNodeDType* dtypep = memberSelp->dtypep()->skipRefp();
        for (size_t n = elemSels.size(); n--;) {
            const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType);
            if (!adtypep) break;
            const AstNodeExpr* const indexp = elemSels[n]->bitp();
            if (indexp->user1() || readsLoopIndex(indexp)) {
                unsupported(indexp, "index of a member of fixed-size unpacked arrays of the"
                                    " elements of a dynamic array, queue or associative array"
                                    " that is not a constant or a 'foreach' index");
                return false;
            }
            dtypep = adtypep->subDTypep()->skipRefp();
        }
        if (VN_IS(dtypep, UnpackArrayDType)) {
            unsupported(elemSels.front(), "member of fixed-size unpacked arrays of the elements"
                                          " of an array of unpacked structs, as a whole");
            return false;
        }
        return true;
    }
    // arrayp, a rand member of a random variable of unpacked structs that is a dynamic array,
    // queue, associative or nested array (dvsRandPathBase()), read by nodep: through elements
    // of fixed-size arrays at constants or indices of a 'foreach' over one, in this object's
    // constraints (V3SolverDvsBuild memberArrayKey())
    void checkMemberArray(const AstNode* nodep, const AstNodeExpr* arrayp) {
        if (m_inlinePart) {
            unsupported(nodep, "member of an unpacked struct in randomize() with {...} on a"
                               " class with rand class handles, or extended with constraints");
            return;
        }
        for (const AstNodeExpr* selp = arrayp; !VN_IS(selp, VarRef);) {
            if (const AstArraySel* const arraySelp = VN_CAST(selp, ArraySel)) {
                const AstNodeExpr* const indexp = arraySelp->bitp();
                if (indexp->user1() || readsLoopIndex(indexp)) {
                    unsupported(indexp, "index of an array of unpacked structs, selecting a"
                                        " dynamic array, queue or associative array member,"
                                        " that is not a constant or a 'foreach' index");
                    return;
                }
                selp = arraySelp->fromp();
            } else {
                selp = VN_AS(selp, StructSel)->fromp();
            }
        }
        const AstVarRef* const refp = dvsRandPathBase(arrayp);
        checkRandVar(refp, refp->varp());
    }
    // '==' or '!=' of fixed-size unpacked arrays (V3SolverDvsBuild arrayEqual())
    static bool isArrayCompare(const AstNode* nodep) {
        return (VN_IS(nodep, Eq) || VN_IS(nodep, EqCase) || VN_IS(nodep, Neq)
                || VN_IS(nodep, NeqCase))
               && VN_IS(VN_AS(nodep, NodeBiop)->lhsp()->dtypep()->skipRefp(), UnpackArrayDType);
    }
    // Each operand, an unpacked array of integral elements: random, or read before the call
    void checkArrayCompare(const AstNodeBiop* nodep) {
        for (const AstNodeExpr* sidep : {nodep->lhsp(), nodep->rhsp()}) {
            const AstNodeDType* elemp = sidep->dtypep()->skipRefp();
            while (const AstUnpackArrayDType* const adtypep = VN_CAST(elemp, UnpackArrayDType)) {
                elemp = adtypep->subDTypep()->skipRefp();
            }
            if (!elemp->isIntegralOrPacked()) {
                unsupported(sidep,
                            "comparison of unpacked arrays of " + elemp->prettyDTypeNameQ());
                return;
            }
            if (sidep->user1()) {
                checkRandVarRef(sidep, "unpacked array comparison", true);
            } else if (readsLoopIndex(sidep)) {
                unsupported(sidep, "unpacked array that is not random at the index of a"
                                   " 'foreach' over a dynamic array");
            }
        }
    }
    // A random variable or an element of a random array, alone; or an unpacked array of them
    // if whole
    void checkRandVarRef(const AstNode* nodep, const std::string& what, bool whole = false,
                         bool words = false) {
        if (!randRefp(nodep) && !importArrayVarp(nodep)) {
            unsupported(nodep, what + " of an expression");
            return;
        }
        checkRandElement(VN_AS(nodep, NodeExpr), whole, words);
    }
    static int elementWidth(const AstNode* nodep) {
        const AstNodeDType* dtypep = nodep->dtypep()->skipRefp();
        if (isDynArray(dtypep)) return dtypep->subDTypep()->width();
        while (const AstUnpackArrayDType* const adtypep = VN_CAST(dtypep, UnpackArrayDType)) {
            dtypep = adtypep->subDTypep()->skipRefp();
        }
        return dtypep->width();
    }
    // Marks the nodes of a reduction's 'with' expression that depend on its 'item', which is
    // an element of a random array; returns if nodep does
    static bool markItem(AstNodeExpr* nodep) {
        const AstLambdaArgRef* const refp = VN_CAST(nodep, LambdaArgRef);
        bool dependent = nodep->user1() || (refp && !refp->index());
        for (AstNode* const opp : {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            AstNodeExpr* const exprp = VN_CAST(opp, NodeExpr);
            if (exprp && markItem(exprp)) dependent = true;
        }
        nodep->user1(dependent);
        return dependent;
    }
    void checkReduction(AstCMethodHard* nodep) {
        const AstNodeDType* const dtypep = nodep->fromp()->dtypep()->skipRefp();
        const bool dyn = isDynArray(dtypep);
        // Of one that is not random, a row is read before the call
        if (nodep->fromp()->user1() && isNested(nodep->fromp())) {
            unsupported(nodep, "array reduction over a random nested array, or an element of one");
            return;
        }
        if (!VN_IS(dtypep, UnpackArrayDType) && !dyn) {
            unsupported(nodep, "array reduction over " + dtypep->prettyDTypeNameQ());
            return;
        }
        if (!nodep->fromp()->user1() && VN_IS(nodep->fromp(), VarRef)) {
            // Not unrolled (V3SolverDvs unrollReductions())
            unsupported(nodep, "array reduction or locator method over an array that is not"
                               " random, other than a fixed-size one indexed from 0, whose"
                               " 'with' expression reads a random variable or a loop index");
            return;
        }
        checkRandVarRef(nodep->fromp(), "array reduction", true);
        if (dyn && !checkLevel(nodep)) return;
        VL_RESTORER(m_levels);
        VL_RESTORER(m_dynItem);
        if (dyn) {
            ++m_levels;
            m_dynItem = true;
        }
        if (AstWith* const withp = nodep->withp()) {
            markItem(VN_AS(withp->exprp(), NodeExpr));
            iterateConst(withp->exprp());
        }
    }
    // 'x inside {arr}', folded over the elements of arr (V3SolverDvsBuild inside())
    void checkInside(AstCMethodHard* nodep) {
        AstNodeExpr* const fromp = nodep->fromp();
        if (fromp->user1() && isNested(fromp)) {
            unsupported(nodep, "'inside' over a random nested array, or an element of one");
            return;
        }
        const AstNodeDType* const elemDTypep = fromp->dtypep()->skipRefp()->subDTypep();
        if (!elemDTypep->skipRefp()->isIntegralOrPacked()) {
            unsupported(nodep, "'inside' over " + fromp->dtypep()->skipRefp()->prettyDTypeNameQ());
            return;
        }
        if (fromp->user1()) {
            checkRandVarRef(fromp, "'inside' set member", true);
        } else if (readsLoopIndex(fromp)) {
            unsupported(fromp, "'inside' array at the index of a 'foreach' over a dynamic array");
            return;
        }
        if (isDynArray(fromp->dtypep()) && !checkLevel(nodep)) return;
        iterateConst(nodep->pinsp());
    }
    bool checkLevel(const AstNode* nodep) {
        if (m_levels < DVS_MAX_LEVELS) return true;
        unsupported(nodep, "more than " + std::to_string(DVS_MAX_LEVELS)
                               + " nested loops over dynamic arrays");
        return false;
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
    // Whether nodep is a nested array (dvsNestedDims), or an element of one at any depth
    static bool isNested(AstNode* nodep) {
        AstNodeExpr* const exprp = VN_CAST(nodep, NodeExpr);
        return exprp && (dvsNestedDims(exprp->dtypep()) || dvsNestedPath(exprp));
    }
    // nodep, a nested array (dvsNestedDims) iterated or read: random, of this object, or read
    // before the call
    void checkNestedArray(const AstNode* nodep, AstNodeExpr* arrayp,
                          const DvsNestVias& vias = {}) {
        const AstVarRef* const refp = VN_CAST(arrayp, VarRef);
        if (!refp && dvsRandPathBase(arrayp)) {
            // A rand member of a random variable ('s.m[i][j]'), not through members
            if (!vias.empty()) {
                unsupported(nodep, "nested array through members of unpacked structs, as a"
                                   " member of a random struct");
                return;
            }
            checkMemberArray(nodep, arrayp);
            return;
        }
        if (refp && refp->varp()->rand().isRandomizable() && !vias.empty()) {
            // Through members of unpacked structs: the variable is not solved, its leaves are
            if (m_inlinePart) {
                unsupported(refp, "dynamic array or queue in randomize() with {...} on a class"
                                  " with rand class handles, or extended with constraints");
                return;
            }
            const std::string why = dvsNestedUnsupported(refp->varp()->dtypep(), true, vias);
            if (!why.empty()) {
                unsupported(nodep, why);
            } else if (refp->varp()->isRandC()) {
                unsupported(nodep, m_part ? "randc variable in a constraint across objects"
                                          : "randc dynamic array, queue or associative array");
            }
            return;
        }
        if (refp && refp->varp()->rand().isRandomizable()) {
            checkRandVar(refp, refp->varp());
            return;
        }
        const AstMemberRef* const importp = VN_CAST(arrayp, MemberRef);
        if (importp && importp->varp()->rand().isRandomizable()
            && dvsIsSlotPath(importp->fromp())) {
            unsupported(nodep, "nested array of another object in a constraint");
            return;
        }
        if (arrayp->user1()) {
            unsupported(nodep, "random variable of another object in a constraint");
            return;
        }
        const std::string why = dvsNestedUnsupported(arrayp->dtypep(), false, vias);
        if (!why.empty()) unsupported(nodep, why);
    }
    // If nodep reads a nested array (V3SolverDvsBuild nestedElem(), expr()), check it and
    // return true: a leaf, or a member of one of unpacked structs, at indices of any value;
    // its size; or the size of a row, a state value (V3SolverDvs)
    bool checkNested(AstNodeExpr* nodep) {
        AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard);
        if (callp && callp->method() == VCMethod::DYN_SIZE
            && dvsNestedDims(callp->fromp()->dtypep())) {
            checkNestedArray(nodep, callp->fromp());
            return true;
        }
        std::vector<AstNodeExpr*> indices;
        DvsNestVias vias;
        if (callp && callp->method() == VCMethod::DYN_SIZE
            && dvsNestedPath(callp->fromp(), &indices, &vias)) {
            if (indices.size() > 1) {
                unsupported(nodep, "size of an element of a nested array other than a row, at"
                                   " the index of a 'foreach' over a dynamic array");
                return true;
            }
            checkNestedArray(nodep, dvsNestedPath(callp->fromp()), vias);
            iterateConst(indices[0]);
            return true;
        }
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        AstNodeExpr* const basep
            = dvsNestedPath(memberSelp ? memberSelp->fromp() : nodep, &indices, &vias);
        if (!basep || (memberSelp && indices.size() != dvsNestedDims(basep->dtypep(), vias))) {
            return false;
        }
        if (indices.size() != dvsNestedDims(basep->dtypep(), vias)) {
            unsupported(nodep, "row of a nested array as a whole in a constraint");
            return true;
        }
        const AstNodeDType* const leafDTypep = dvsNestedLeafDTypep(basep->dtypep(), vias);
        const AstVarRef* const refp = VN_CAST(basep, VarRef);
        const bool rand = refp && refp->varp()->rand().isRandomizable();
        if (memberSelp) {
            bool isField = false;
            for (const AstMemberDType* const memberp : dvsStructFields(leafDTypep, rand)) {
                isField = isField || memberp->name() == memberSelp->name();
            }
            if (!isField) {
                unsupported(nodep, "member of a leaf of a nested array of unpacked structs other"
                                   " than a rand one, or an integral one if not random");
                return true;
            }
        } else if (dvsUnpackedStructp(leafDTypep)) {
            unsupported(nodep, "unpacked struct as a whole in a constraint");
            return true;
        }
        checkNestedArray(nodep, basep, vias);
        for (AstNodeExpr* const indexp : indices) iterateConst(indexp);
        return true;
    }
    // An element of a dynamic array or queue: random, of this object, or read before the call
    void checkElement(AstCMethodHard* nodep) {
        AstNodeExpr* const fromp = nodep->fromp();
        const AstVarRef* const refp = VN_CAST(fromp, VarRef);
        if (refp && refp->varp()->rand().isRandomizable()) {
            checkRandVar(refp, refp->varp());
        } else if (!refp && dvsRandPathBase(fromp)) {
            checkMemberArray(nodep, fromp);  // A rand member of a random variable ('s.q[i]')
        } else if (VN_IS(fromp, StructSel) && readsLoopIndex(fromp)) {
            unsupportedElemMemberArray(nodep);
        } else if (importArrayVarp(fromp)) {
            checkImportArray(nodep, fromp);  // 's.q[i]'
        } else if (fromp->user1()) {
            iterateConst(fromp);  // E.g. an element of a random array of arrays
        }
        iterateConst(nodep->pinsp());
    }
    // A dynamic array, queue or associative array member of the elements of one, at the
    // index of a 'foreach' over it ('q[i].m'), read by nodep: one per element (V3SolverDvsBuild
    // arrayId() copies one before the call)
    void unsupportedElemMemberArray(const AstNode* nodep) {
        unsupported(nodep, "dynamic array, queue or associative array member of the elements of"
                           " a dynamic array, queue or associative array");
    }
    // A member of a struct, read in a constraint: a rand member of the elements of a random
    // dynamic array or queue of unpacked structs ('q[i].m'), or an integral member of one that
    // is not random, at the index of a 'foreach' over a dynamic array
    void checkField(AstStructSel* nodep, bool elem = false) {
        AstCMethodHard* const atp = VN_CAST(nodep->fromp(), CMethodHard);
        if (atp && VN_IS(atp->fromp(), MemberRef) && importArrayVarp(atp->fromp())) {
            checkImportArray(nodep, atp->fromp());  // Of unpacked structs, reported
            return;
        }
        const AstVarRef* const refp = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
        bool isField = false;
        if (refp && atp->method() == VCMethod::ARRAY_AT && isDynArray(refp->dtypep())) {
            for (const AstMemberDType* const memberp :
                 dvsStructFields(refp->dtypep()->skipRefp()->subDTypep(),
                                 refp->varp()->rand().isRandomizable())) {
                isField = isField || memberp->name() == nodep->name();
            }
        }
        if (!isField) {
            unsupported(nodep, "member of a struct other than a rand member of an element of a"
                               " random dynamic array or queue, or an integral one of a"
                               " dynamic array or queue that is not random");
            return;
        }
        // Of fixed-size unpacked arrays: a problem array per element (checkElemSels())
        if (!elem && VN_IS(nodep->dtypep()->skipRefp(), UnpackArrayDType)) {
            unsupported(nodep, "member of fixed-size unpacked arrays of the elements of an"
                               " array of unpacked structs, as a whole");
            return;
        }
        checkElement(atp);
    }
    // If nodep is an element of a member of fixed-size unpacked arrays of the elements of a
    // dynamic array or queue of unpacked structs ('q[i].m[2]'), check it and return true
    bool checkFieldElem(AstNodeExpr* nodep) {
        std::vector<const AstArraySel*> elemSels;
        while (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            elemSels.push_back(selp);
            nodep = selp->fromp();
        }
        AstStructSel* const memberSelp = VN_CAST(nodep, StructSel);
        if (elemSels.empty() || !memberSelp || !VN_IS(memberSelp->fromp(), CMethodHard)) {
            return false;
        }
        if (checkElemSels(elemSels, memberSelp)) checkField(memberSelp, true);
        return true;
    }
    // A member of an object, at the index of a 'foreach' over a dynamic array: an integral
    // member of an element of a dynamic array or queue of class handles that is not random
    // ('q[i].m')
    void checkHandleMember(AstMemberRef* nodep) {
        AstCMethodHard* const atp = VN_CAST(nodep->fromp(), CMethodHard);
        const AstVarRef* const refp = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
        const AstNodeDType* const dtypep = nodep->dtypep()->skipRefp();
        if (!refp || atp->method() != VCMethod::ARRAY_AT || !isDynArray(refp->dtypep())
            || !dtypep->isIntegralOrPacked() || dtypep->width() > VL_QUADSIZE) {
            unsupported(nodep, "member of an object other than an integral one of an element of"
                               " a dynamic array or queue of class handles");
            return;
        }
        checkElement(atp);
    }
    // Whether nodep reads the index of a loop over a dynamic array, so is built over it
    bool readsLoopIndex(const AstNodeExpr* nodep) const {
        return nodep->exists([&](const AstNode* np) {
            if (const AstVarRef* const refp = VN_CAST(np, VarRef)) {
                return m_loopVars.count(refp->varp()) != 0;
            }
            const AstLambdaArgRef* const argp = VN_CAST(np, LambdaArgRef);
            return argp && argp->index() && m_dynItem;
        });
    }
    // An operator of dvsIsMappable() that V3SolverDvsBuild maps in some cases only: whether
    // nodep is one of them (reported if not)
    bool checkOperator(const AstNodeExpr* nodep) {
        if (VN_IS(nodep, CountOnes) || VN_IS(nodep, CountBits) || VN_IS(nodep, CLog2)
            || VN_IS(nodep, OneHot) || VN_IS(nodep, OneHot0)) {
            // Built as a new variable of the problem, which a constraint defines
            if (m_levels) {
                unsupported(nodep, nodep->prettyOperatorName()
                                       + " in a 'foreach' or reduction over a dynamic array");
                return false;
            }
        }
        if (const AstCountBits* const countp = VN_CAST(nodep, CountBits)) {
            for (const AstNodeExpr* const ctrlp :
                 {countp->rhsp(), countp->thsp(), countp->fhsp()}) {
                if (!VN_IS(ctrlp, Const)) {
                    unsupported(ctrlp, "'$countbits' control that is not a constant");
                    return false;
                }
            }
        }
        if (VN_IS(nodep, Pow) || VN_IS(nodep, PowSS) || VN_IS(nodep, PowSU)
            || VN_IS(nodep, PowUS)) {
            // A constant exponent, or 2 ** n
            const AstNodeBiop* const powp = VN_AS(nodep, NodeBiop);
            if (!powp->rhsp()->user1()) {
                if (AstConst* const expp = dvsNewConstp(powp->rhsp())) {
                    VL_DO_DANGLING(expp->deleteTree(), expp);
                    return true;
                }
            }
            const AstConst* const basep = VN_CAST(powp->lhsp(), Const);
            if (!basep || basep->num().isFourState() || basep->width() > VL_QUADSIZE
                || basep->toUQuad() != 2) {
                unsupported(nodep, "'**' with an exponent that is not a constant, other than"
                                   " of a base of 2");
                return false;
            }
        }
        return true;
    }
    // Whether distp has one item of a positive constant weight, the others of weight 0
    static bool oneItem(const AstDist* distp) {
        size_t items = 0;
        for (const AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            AstConst* const weightp = dvsNewConstp(itemp->weightp());
            if (!weightp) return false;
            if (!weightp->num().isNegative() && !weightp->num().isEqZero()) ++items;
            VL_DO_DANGLING(weightp->deleteTree(), weightp);
        }
        return items == 1;
    }
    // The 'dist' that exprp, a chain of implications ('a -> b -> x dist {...}'), ends in;
    // else nullptr
    static AstDist* impliedDistp(AstNodeExpr* exprp) {
        if (!VN_IS(exprp, LogIf)) return nullptr;
        while (AstLogIf* const ifp = VN_CAST(exprp, LogIf)) exprp = ifp->rhsp();
        return VN_CAST(exprp, Dist);
    }
    void checkDist(AstDist* distp) {
        if (m_slotForeach) {
            unsupported(distp, "'dist' in a 'foreach' over an array of class handles");
            return;
        }
        if (m_soft) {
            unsupported(distp, "'dist' in a 'soft foreach'");
            return;
        }
        const AstNode* targetp = distp->exprp();
        if (VN_IS(targetp, Extend) || VN_IS(targetp, ExtendS)) {
            targetp = VN_AS(targetp, NodeUniop)->lhsp();
        }
        const AstStructSel* const memberSelp = VN_CAST(targetp, StructSel);
        if (isNested(const_cast<AstNode*>(memberSelp ? memberSelp->fromp() : targetp))) {
            unsupported(distp, "'dist' of an element of a nested array");
            return;
        }
        AstCMethodHard* const atp = VN_CAST(const_cast<AstNode*>(targetp), CMethodHard);
        const bool element = atp && atp->method() == VCMethod::ARRAY_AT && atp->fromp()->user1();
        // dv-solve draws a variable, or an element of an array in a foreach over it, under
        // conditions that read no random variable. Else a variable selects an item by the
        // weights (V3SolverDvsBuild addSelectedDist()), but not per element of a dynamic
        // array: there, the values of a single item only.
        const AstVar* ownVarp = nullptr;  // The variable dv-solve draws, if it does
        if (!m_randCondition && element && m_levels) {
            checkElement(atp);
            if (const AstVarRef* const refp = VN_CAST(atp->fromp(), VarRef)) {
                ownVarp = refp->varp();
            }
        } else if (!m_randCondition && !element && !m_levels && randRefp(targetp)) {
            checkRandVarRef(targetp, "'dist'");
            // dv-solve draws one variable, not words
            if (!m_part && elementWidth(targetp) > VL_QUADSIZE) {
                unsupportedWide(targetp, "random variable wider than 64 bits");
            }
            ownVarp = randRefp(targetp)->varp();
        } else if (m_levels && !oneItem(distp)) {
            unsupported(distp, "'dist' of an expression, or under a condition that depends on a"
                               " random variable, with more than one item of a positive constant"
                               " weight in a 'foreach' over a dynamic array");
            return;
        } else {
            iterateConst(distp->exprp());
        }
        // Values and weights are read before the call (dv-solve evaluates them per call); of
        // a variable dv-solve draws, they may read the random variables it can solve before
        // the variable: not the variable, nor the elements or size of a dynamic array
        for (AstDistItem* itemp = distp->itemsp(); itemp;
             itemp = VN_AS(itemp->nextp(), DistItem)) {
            AstInsideRange* const rangep = VN_CAST(itemp->rangep(), InsideRange);
            for (AstNodeExpr* const operandp :
                 {itemp->weightp(), rangep ? rangep->lhsp() : itemp->rangep(),
                  rangep ? rangep->rhsp() : nullptr}) {
                if (!operandp) continue;
                if (!operandp->user1()) {
                    iterateConst(operandp);
                } else if (!ownVarp) {
                    unsupported(operandp, "'dist' of an expression, or under a condition that"
                                          " depends on a random variable, with a value or weight"
                                          " that depends on a random variable");
                } else if (operandp->exists([&](const AstNodeVarRef* refp) {
                               return refp->varp() == ownVarp;
                           })) {
                    unsupported(operandp, "'dist' with a value or weight that reads its own"
                                          " variable");
                } else if (operandp->exists([](const AstNode* nodep) {
                               const AstNodeExpr* fromp = nullptr;
                               if (const AstCMethodHard* const callp
                                   = VN_CAST(nodep, CMethodHard)) {
                                   fromp = callp->fromp();
                               } else if (const AstAssocSel* const selp
                                          = VN_CAST(nodep, AssocSel)) {
                                   fromp = selp->fromp();
                               }
                               return fromp && fromp->user1() && isDynArray(fromp->dtypep());
                           })) {
                    unsupported(operandp, "'dist' with a value or weight that reads an element"
                                          " or the size of a random dynamic array or queue");
                } else {
                    iterateConst(operandp);
                }
            }
        }
    }

    // VISITORS - constraint items
    void visit(AstConstraintExpr* nodep) override {
        if (nodep->isDisableSoft()) {
            // Applied to the soft constraints of the problem before it
            if (m_foreach) {
                unsupported(nodep, "'disable soft' in a 'foreach'");
            } else if (m_inlinePart) {
                unsupported(nodep, "'disable soft' in randomize() with {...} on a class with rand"
                                   " class handles, or extended with constraints");
            }
        } else if (AstDist* const distp = VN_CAST(nodep->exprp(), Dist)) {
            checkDist(distp);
        } else if (impliedDistp(nodep->exprp())) {
            // 'c -> x dist {...}', also chained: a 'dist' under the conditions
            VL_RESTORER(m_conditional);
            VL_RESTORER(m_randCondition);
            m_conditional = true;
            AstNodeExpr* exprp = nodep->exprp();
            while (AstLogIf* const ifp = VN_CAST(exprp, LogIf)) {
                iterateConst(ifp->lhsp());
                m_randCondition = m_randCondition || ifp->lhsp()->user1();
                exprp = ifp->rhsp();
            }
            checkDist(VN_AS(exprp, Dist));
        } else {
            iterateConst(nodep->exprp());
        }
    }
    void visit(AstConstraintIf* nodep) override {
        iterateConst(nodep->condp());
        VL_RESTORER(m_conditional);
        VL_RESTORER(m_randCondition);
        m_conditional = true;
        m_randCondition = m_randCondition || nodep->condp()->user1();
        iterateAndNextConstNull(nodep->thensp());
        iterateAndNextConstNull(nodep->elsesp());
    }
    void visit(AstConstraintUnique* nodep) override {
        if (m_levels) {
            unsupported(nodep, "'unique' in a 'foreach' over a dynamic array");
            return;
        }
        for (const AstNode* itemp = nodep->rangesp(); itemp; itemp = itemp->nextp()) {
            if (isNested(const_cast<AstNode*>(itemp))) {
                unsupported(itemp, "'unique' of a nested array, or an element of one");
                return;
            }
            if (m_conditional && isDynArray(itemp->dtypep())) {
                // Its elements are not variables to compare pair by pair
                unsupported(itemp, "'unique' of a dynamic array or queue in a conditional"
                                   " constraint or a block with constraint_mode()");
                return;
            }
            checkRandVarRef(itemp, "'unique'", true);
            // Of variables, not words
            if (!m_part && !isDynArray(itemp->dtypep()) && elementWidth(itemp) > VL_QUADSIZE) {
                unsupportedWide(itemp, "random variable wider than 64 bits");
            }
            if (elementWidth(itemp) != elementWidth(nodep->rangesp())) {
                unsupported(itemp, "'unique' of variables of different widths");
            }
        }
    }
    // nodep, 'a[i]' of a random dynamic array or queue a, else nullptr
    static AstCMethodHard* dynElemp(const AstNode* nodep) {
        AstCMethodHard* const atp = VN_CAST(const_cast<AstNode*>(nodep), CMethodHard);
        const AstVarRef* const refp = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
        if (!refp || atp->method() != VCMethod::ARRAY_AT || !isDynArray(refp->dtypep())
            || !refp->varp()->rand().isRandomizable()) {
            return nullptr;
        }
        return atp;
    }
    void visit(AstConstraintBefore* nodep) override {
        if (m_inlinePart) {
            unsupported(nodep, "'solve before' in randomize() with {...} on a class with rand"
                               " class handles, or extended with constraints");
            return;
        }
        for (AstNode* const listp : {nodep->lhssp(), nodep->rhssp()}) {
            for (AstNode* itemp = listp; itemp; itemp = itemp->nextp()) {
                // A member of a packed value: the value
                const AstNode* basep = itemp;
                while (const AstSel* const selp = VN_CAST(basep, Sel)) basep = selp->fromp();
                AstStructSel* const selp = VN_CAST(const_cast<AstNode*>(basep), StructSel);
                AstNode* const wholep = selp ? selp->fromp() : const_cast<AstNode*>(basep);
                const AstCMethodHard* const atp = VN_CAST(wholep, CMethodHard);
                if (importArrayVarp(wholep)
                    || (atp && atp->method() == VCMethod::ARRAY_AT
                        && importArrayVarp(atp->fromp()))) {
                    // Ordered as its object's (V3SolverDvsBuild importArrayId())
                    unsupported(itemp, "'solve before' of a dynamic array or queue of another"
                                       " object, or an element of one");
                    return;
                }
                if (isNested(wholep) && !dvsNestedDims(VN_AS(wholep, NodeExpr)->dtypep())) {
                    // A leaf, or a member of one: all the leaves (V3SolverDvsBuild beforeIds())
                    AstNodeExpr* const leafp = VN_AS(const_cast<AstNode*>(basep), NodeExpr);
                    if (!isNestedLeaf(leafp)) {
                        unsupported(itemp, "'solve before' of an element of a nested array other"
                                           " than a leaf");
                    } else {
                        checkNested(leafp);
                    }
                } else if (selp && VN_IS(selp->fromp(), CMethodHard)) {
                    checkField(selp);  // The elements' member
                } else if (AstCMethodHard* const atp = dynElemp(basep)) {
                    checkElement(atp);  // An element of a dynamic array or queue
                } else {
                    checkRandVarRef(basep, "'solve before'", true, true);
                }
            }
        }
    }
    // A 'foreach' over a nested array (V3SolverDvsBuild addNestedForeach()): over its outer
    // dimension, or all of them
    void checkNestedForeach(AstConstraintForeach* nodep, uint32_t dims,
                            const DvsNestVias& vias = {}) {
        AstNodeExpr* const fromp = nodep->headerp()->fromp();
        std::vector<const AstVar*> varps;
        for (const AstNode* elemp = nodep->headerp()->elementsp(); elemp; elemp = elemp->nextp()) {
            varps.push_back(VN_CAST(elemp, Var));
        }
        if ((varps.size() != 1 && varps.size() != dims)
            || std::find(varps.begin(), varps.end(), nullptr) != varps.end()) {
            unsupported(nodep, "'foreach' over some dimensions of a nested array, other than"
                               " its first or all of them");
            return;
        }
        checkNestedArray(nodep, fromp, vias);
        if (!checkLevel(nodep)) return;
        VL_RESTORER(m_levels);
        VL_RESTORER(m_soft);
        ++m_levels;
        m_soft = m_soft || nodep->isSoft();
        const AstVarRef* const refp = VN_CAST(fromp, VarRef);
        for (const AstVar* const varp : varps) {
            m_loopVars.insert(varp);
            m_loopFroms[varp] = fromp;
        }
        iterateAndNextConstNull(nodep->bodyp());
        for (const AstVar* const varp : varps) {
            m_loopVars.erase(varp);
            m_loopFroms.erase(varp);
        }
    }
    void visit(AstConstraintForeach* nodep) override {
        VL_RESTORER(m_foreach);
        m_foreach = true;
        AstNodeExpr* const fromp = nodep->headerp()->fromp();
        if (const uint32_t dims = dvsNestedDims(fromp->dtypep())) {
            checkNestedForeach(nodep, dims);
            return;
        }
        // Over the outer dimension of a nested array through its elements' members
        if (AstNodeExpr* const readp = dvsNestedRowsForeach(nodep)) {
            DvsNestVias vias;
            AstNodeExpr* const basep = dvsNestedPath(readp, nullptr, &vias);
            checkNestedForeach(nodep, dvsNestedDims(basep->dtypep(), vias), vias);
            return;
        }
        if (isDynArray(fromp->dtypep())) {
            // One loop variable, the index of a dynamic array or queue of scalars
            AstVar* const varp = VN_CAST(nodep->headerp()->elementsp(), Var);
            if (!varp || varp->nextp()) {
                unsupported(nodep, "'foreach' over more than one dimension of "
                                       + fromp->dtypep()->skipRefp()->prettyDTypeNameQ());
                return;
            }
            const AstVarRef* const refp = VN_CAST(fromp, VarRef);
            const bool rand
                = refp && (refp->varp()->rand().isRandomizable() || dvsIsHiddenSlot(refp->varp()));
            // An array of class handles of this object is a slot array: its handles' objects
            const bool slots = rand && dvsIsSlotArray(fromp->dtypep());
            // An associative array of them, or an array of arrays of them, is iterated
            // through hidden slots (V3SolverDvs hideHandles())
            if (slots && dvsIsLeafSlotArray(fromp->dtypep())) {
                unsupported(nodep, "'foreach' over "
                                       + fromp->dtypep()->skipRefp()->prettyDTypeNameQ()
                                       + " whose body reads its objects other than through"
                                         " the loop variables");
                return;
            }
            const AstMemberRef* const importp = VN_CAST(fromp, MemberRef);
            if (rand) {
                if (!slots) checkRandVar(refp, refp->varp());
            } else if (!refp && dvsRandPathBase(fromp)) {
                checkMemberArray(nodep, fromp);  // A rand member of a random variable
            } else if (VN_IS(fromp, StructSel) && readsLoopIndex(fromp)) {
                unsupportedElemMemberArray(nodep);
                return;
            } else if (importp && importp->varp()->rand().isRandomizable()
                       && dvsIsSlotPath(importp->fromp())) {
                // An import array. Not user1(): V3Randomize marks the expressions of
                // constraints, not 'foreach' headers.
                if (!checkImportArray(nodep, importp)) return;
            } else if (((elementWidth(fromp) > VL_QUADSIZE && !m_wideSite)
                        || !fromp->dtypep()
                                ->skipRefp()
                                ->subDTypep()
                                ->skipRefp()
                                ->isIntegralOrPacked())
                       && dvsStructFields(fromp->dtypep()->skipRefp()->subDTypep(), false).empty()
                       // Of class handles: their members read
                       && !VN_IS(fromp->dtypep()->skipRefp()->subDTypep()->skipRefp(),
                                 ClassRefDType)) {
                unsupported(nodep,
                            "'foreach' over " + fromp->dtypep()->skipRefp()->prettyDTypeNameQ());
            }
            // Of class handles that are not random: an array per member read, one at least
            if (!rand && VN_IS(fromp->dtypep()->skipRefp()->subDTypep()->skipRefp(), ClassRefDType)
                && (!refp || !nodep->bodyp()
                    || !nodep->bodyp()->existsAndNext([&](const AstMemberRef* selp) {
                           const AstCMethodHard* const atp = VN_CAST(selp->fromp(), CMethodHard);
                           const AstVarRef* const atRefp
                               = atp ? VN_CAST(atp->fromp(), VarRef) : nullptr;
                           return atRefp && atRefp->varp() == refp->varp();
                       }))) {
                unsupported(nodep, "'foreach' over a dynamic array or queue of class handles"
                                   " that is not random, other than a variable of this object"
                                   " whose elements' members it reads");
            }
            if (!checkLevel(nodep)) return;
            VL_RESTORER(m_levels);
            VL_RESTORER(m_soft);
            VL_RESTORER(m_slotForeach);
            ++m_levels;
            m_soft = m_soft || nodep->isSoft();
            m_slotForeach = m_slotForeach || slots;
            m_loopVars.insert(varp);
            m_loopFroms[varp] = fromp;
            if (dvsAssocOrdinalKeys(fromp->dtypep())) m_ordinalKeys.insert(varp);
            iterateAndNextConstNull(nodep->bodyp());
            m_loopVars.erase(varp);
            m_loopFroms.erase(varp);
            m_ordinalKeys.erase(varp);
            return;
        }
        // Each loop variable iterates a dimension of a fixed-size array, or the bits of a
        // vector (the last dimension, V3Width checked)
        const AstNodeDType* dtypep = nodep->headerp()->fromp()->dtypep();
        for (const AstNode* elemp = nodep->headerp()->elementsp(); elemp; elemp = elemp->nextp()) {
            const AstNodeDType* const skipp = dtypep->skipRefp();
            const AstBasicDType* const basicp = VN_CAST(skipp, BasicDType);
            if (const AstNodeArrayDType* const adtypep = VN_CAST(skipp, NodeArrayDType)) {
                dtypep = adtypep->subDTypep();
            } else if (!basicp || !basicp->isRanged()) {
                unsupported(nodep, "'foreach' over " + skipp->prettyDTypeNameQ());
                return;
            }
        }
        VL_RESTORER(m_soft);
        m_soft = m_soft || nodep->isSoft();
        iterateAndNextConstNull(nodep->bodyp());
    }

    // VISITORS - expressions
    void visit(AstNodeExpr* nodep) override {
        AstCMethodHard* const nullp = dvsSlotNullComparep(nodep);
        if (nullp && VN_IS(nullp->fromp(), VarRef)
            && dvsIsSlotVar(VN_AS(nullp->fromp(), VarRef)->varp())) {
            return;  // An element of a slot array
        }
        if ((nodep->user1() || readsLoopIndex(nodep)) && checkNested(nodep)) return;
        if (!nodep->user1() && readsLoopIndex(nodep)) {
            // Built over the loop index, of the operators dvsIsMappable() maps
            if (const AstVarRef* const refp = VN_CAST(nodep, VarRef)) {
                if (m_ordinalKeys.count(refp->varp())) unsupportedOrdinalKey(refp);
                return;
            }
            if (VN_IS(nodep, LambdaArgRef)) return;
            if (assocPath(nodep)) {
                checkAssocPath(nodep);
                return;
            }
            if (VN_IS(nodep, ArraySel)) {
                unsupported(nodep, "element of a fixed-size array that is not random at the"
                                   " index of a 'foreach' over a dynamic array");
                return;
            }
            if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
                checkField(selp);
                return;
            }
            if (AstMemberRef* const selp = VN_CAST(nodep, MemberRef)) {
                checkHandleMember(selp);
                return;
            }
            if (!dvsIsMappable(nodep)) {
                unsupported(nodep, nodep->prettyOperatorName()
                                       + " of the index of a 'foreach' over a dynamic array");
                return;
            }
            if (nodep->width() > VL_QUADSIZE
                && unsupportedWideRead(nodep, "operand wider than 64 bits in a constraint")) {
                return;
            }
            if (!checkOperator(nodep)) return;
            AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard);
            if (callp && callp->method() == VCMethod::ARRAY_AT
                && VN_IS(callp->dtypep()->skipRefp(), ClassRefDType)) {
                unsupported(nodep, "class handle in a dynamic array or queue that is not random,"
                                   " other than read through a member");
            } else if (callp && callp->method() == VCMethod::ARRAY_AT) {
                checkElement(callp);
            } else if (callp && callp->method() == VCMethod::ARRAY_INSIDE) {
                checkInside(callp);
            } else if (callp) {
                checkReduction(callp);
            } else {
                iterateChildrenConst(nodep);
            }
            return;
        }
        if (!nodep->user1()) {
            // Evaluated before the call, as a STATE variable or a constant
            const AstConst* const constp = VN_CAST(nodep, Const);
            // The operators of dvsIsMappable() take integral operands only
            if (constp && constp->num().isFourState()) {
                unsupported(nodep, "constant with X or Z bits in a constraint");
            } else if (nodep->width() > VL_QUADSIZE) {
                unsupportedWideRead(nodep, "operand wider than 64 bits in a constraint");
            }
            return;
        }
        if (assocPath(nodep)) {
            checkAssocPath(nodep);
            return;
        }
        if (VN_IS(nodep, ArraySel) && checkFieldElem(nodep)) return;
        if (VN_IS(nodep, VarRef) || VN_IS(nodep, ArraySel) || VN_IS(nodep, MemberRef)) {
            checkRandElement(nodep);
            return;
        }
        if (isArrayCompare(nodep)) {
            checkArrayCompare(VN_AS(nodep, NodeBiop));
            return;
        }
        if (AstStructSel* const selp = VN_CAST(nodep, StructSel)) {
            if (VN_IS(selp->fromp(), LambdaArgRef)) {
                // Not unrolled (V3SolverDvs unrollReductions())
                unsupported(nodep, "member of the 'item' of an array reduction or locator"
                                   " method over an array of unpacked structs other than a"
                                   " fixed-size one indexed from 0");
            } else if (VN_IS(selp->fromp(), CMethodHard)) {
                checkField(selp);  // Of an element of a dynamic array or queue
            } else {
                checkRandElement(selp);
            }
            return;
        }
        if (const AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard)) {
            if (callp->method() == VCMethod::ASSOC_SIZE) {
                // Not random: read before the call (V3SolverDvsBuild expr())
                if (readsLoopIndex(callp->fromp())) {
                    unsupported(nodep, "size of an associative array at the index of a"
                                       " 'foreach' over a dynamic array");
                }
                return;
            }
        }
        if (!dvsIsMappable(nodep)) {
            unsupported(nodep, nodep->prettyOperatorName() + " on random variables");
            return;
        }
        if (nodep->width() > VL_QUADSIZE
            && unsupportedWideRead(nodep, "expression wider than 64 bits on random variables")) {
            return;
        }
        if (!checkOperator(nodep)) return;
        if (AstCMethodHard* const callp = VN_CAST(nodep, CMethodHard)) {
            if (callp->method() == VCMethod::ARRAY_AT) {
                checkElement(callp);
            } else if (callp->method() == VCMethod::DYN_SIZE) {
                // A state value in a 'foreach' over the array (IEEE 1800-2023 18.5.8.1);
                // elsewhere a constraint on the size, solved before the elements
                const AstVarRef* const refp = VN_CAST(callp->fromp(), VarRef);
                if (!refp && dvsRandPathBase(callp->fromp())) {
                    checkMemberArray(nodep, callp->fromp());  // 's.q.size()'
                } else if (!refp && importArrayVarp(callp->fromp())) {
                    checkImportArray(nodep, callp->fromp());  // Of another object
                } else if (!refp || !refp->varp()->rand().isRandomizable()) {
                    iterateConst(callp->fromp());  // E.g. the result of find()
                } else if (!dvsIsSlotArray(refp->varp()->dtypep())) {
                    checkRandVar(refp, refp->varp());
                }
            } else if (callp->method() == VCMethod::ARRAY_INSIDE) {
                checkInside(callp);
            } else {
                checkReduction(callp);
            }
            return;
        }
        if (const AstSel* const selp = VN_CAST(nodep, Sel)) {
            if (selp->lsbp()->user1()) {
                unsupported(nodep, "bit select at a non-constant position of a random value");
                return;
            }
            const AstNodeExpr* const fromp = selp->fromp();
            if (fromp->width() > VL_QUADSIZE
                && (VN_IS(fromp, VarRef) || VN_IS(fromp, ArraySel) || VN_IS(fromp, MemberRef))) {
                checkRandElement(fromp, false, true);
                return;
            }
        }
        iterateChildrenConst(nodep);
    }
    void visit(AstNode* nodep) override {  // LCOV_EXCL_START
        nodep->v3fatalSrc("Unexpected constraint item");
    }  // LCOV_EXCL_STOP

public:
    // CONSTRUCTORS
    explicit DvsCheckVisitor(const DvsSite& site)
        : m_part{site.part}
        , m_inlinePart{site.inlinePart}
        , m_wideSite{dvsWideSite(site)} {
        for (const DvsSite::Block& block : site.blocks) {
            VL_RESTORER(m_conditional);
            m_conditional = block.modeVarp;
            iterateAndNextConstNull(block.itemsp);
        }
    }
    ~DvsCheckVisitor() override = default;
    bool supported() const { return m_supported; }
};

}  // namespace

bool dvsSiteSupported(const DvsSite& site) { return DvsCheckVisitor{site}.supported(); }

#endif  // HAVE_DV_SOLVE
