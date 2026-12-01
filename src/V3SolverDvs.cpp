// -*- mode: C++; c-file-style: "cc-mode" -*-
//*************************************************************************
// DESCRIPTION: Verilator: dv-solve constraint solver back-end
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
// V3SolverDvs's Transformations:
//
// Implements V3SolverBackend for the dv-solve library, selected by
// --solver-dvs. This file compiles to nothing unless Verilator is configured
// --with-dv-solve.
//
// Each randomize site becomes a dv-solve problem (V3SolverDvsBuild.cpp),
// emitted as a string literal of its text form, which also holds the names of
// its variables and the location and source of each constraint. The site
// calls VL_DVS_SOLVE (verilated_solver_dvs.h) with the text and the variables
// themselves; the runtime parses the text on its first solve. A site with a
// construct the builder does not support is reported as unsupported
// (V3SolverDvsCheck.cpp), and replaced by a failing solver result.
//
// Constraints across objects (IEEE 1800-2023 18.5.8) are solved from parts.
// A class with rand class handles (slots), the class of a slot, and the
// classes derived from them, each have a part: the problem of the class's own
// constraint blocks, whose variables are exported (with the dynamic arrays
// that other objects' constraints read, found before lowering) and which reads
// those of other objects through its slots (V3SolverDvsBuild.cpp). Its virtual
// __Vdvs_part method evaluates the part's state values, registers the part
// of the object (VL_DVS_PART), and then that of the object of each non-null
// slot. As the method is virtual, an object registers the part of its actual
// class. The randomize() of a class with slots registers the parts reached
// from the object (VL_DVS_PARTS_BEGIN, then __Vdvs_part), and dv-solve solves
// them together (VL_DVS_SOLVE_PARTS); that of any other class is unchanged.
// A randomize() with {...} on an object whose class has slots, or whose
// actual class may add constraints, is a part of its own (a site
// part): the inline constraints, which read the variables of the object
// through its slot 0. It registers itself (VL_DVS_SITE_PART), then the part of
// the object, so the object's actual class decides the object's constraints,
// and the inline constraints rank above them (IEEE 1800-2023 18.5.13).
// The constraints V3Randomize clones from the class of a rand handle into the
// class holding it are not solved, as they are those of the declared class,
// not of the object.
//
//*************************************************************************

#include "V3PchAstNoMT.h"  // VL_MT_DISABLED_CODE_UNIT

#include "V3SolverDvs.h"

#ifdef HAVE_DV_SOLVE

#include "V3MemberMap.h"
#include "V3SolverBackend.h"
#include "V3SolverDvsBuild.h"
#include "V3Task.h"

#include <dv_solve/dvs_writer.h>

// Libraries of the dv-solve runtime that a model links, relative to $(DV_SOLVE_ROOT), not
// to where configure found dv-solve. Configure takes them from pkg-config when it can;
// otherwise these are the Libs and Libs.private of dv-solve.pc.
#ifndef DV_SOLVE_RUNTIME_LDLIBS
#define DV_SOLVE_RUNTIME_LDLIBS "$(DV_SOLVE_ROOT)/lib/libdv_solve.a -lpthread -lm -lstdc++ -ldl"
#endif

//######################################################################
// Lowering of the randomize sites of one V3Randomize pass

class SolverDvsLowering final : public V3SolverLowering {
    // NODE STATE
    //  AstClass::user1()   -> bool. Is randomized (V3Randomize)
    //  AstNodeExpr::user1() -> bool. Depends on a random variable (V3Randomize, and
    //                                markRandDependent())

    // Name of the method registering the part of an object
    static constexpr const char* PART_TASK_NAME = "__Vdvs_part";
    // Most levels of calls inlined in a constraint, as one inlined expression may call
    static constexpr int MAX_INLINE_DEPTH = 16;

    // STATE
    std::map<const AstClass*, bool> m_extendedWithConstraints;  // Cache, see that method
    std::set<const AstClass*> m_slotClasses;  // Classes of the slots of the classes randomized
    std::map<const AstClass*, bool> m_partRecursive;  // Cache, see partRecursive()
    std::vector<const AstClass*> m_classps;  // All classes, for partRecursive()
    std::set<const AstNode*> m_stateCallps;  // Calls in constraints evaluated before the call
    // The arrays that the parts of classes export: those another object's constraints read
    // (DvsSite::arrayExportsp, arrayExports())
    std::set<const AstVar*> m_arrayExports;
    // The statements that set the hidden slots of each constraint block (hideHandles()),
    // before the part of an object of a class with the block is registered; owned
    std::map<const AstConstraint*, AstNodeStmt*> m_hiddenFills;
    size_t m_hiddenCount = 0;  // Hidden slots and key queues made, for their names

public:
    // CONSTRUCTORS
    SolverDvsLowering(VMemberMap& memberMap, V3UniqueNames& uniqueNames,
                      const RandModeVars& modeVars, VNDeleter& deleter)
        : V3SolverLowering{memberMap, uniqueNames, modeVars, deleter} {
        v3Global.rootp()->foreach([&](AstConstraint* constrp) {
            foldIsUnbounded(constrp->itemsp());
            foldLocatorSize(constrp->itemsp());
            unrollReductions(constrp->itemsp());
            // Not those not solved
            if (!isClone(constrp)) inlineFuncs(constrp->itemsp());
        });
        // Before the slots of any class are known, as it adds hidden slots
        v3Global.rootp()->foreach([&](AstClass* classp) {
            for (AstNode* itemp = classp->membersp(); itemp; itemp = itemp->nextp()) {
                AstConstraint* const constrp = VN_CAST(itemp, Constraint);
                if (constrp && !isClone(constrp) && constrp->itemsp()) {
                    hideHandles(classp, constrp);
                }
            }
        });
        v3Global.rootp()->foreach([&](const AstClass* classp) {
            if (!classp->user1()) return;
            for (const AstVar* const slotp : dvsSlots(classp)) {
                m_slotClasses.insert(dvsHandleClassp(slotp->dtypep()));
            }
        });
        arrayExports();
    }
    ~SolverDvsLowering() override {
        for (const auto& it : m_hiddenFills) {
            AstNode* const stmtsp = it.second;
            VL_DO_DANGLING(stmtsp->deleteTree(), stmtsp);
        }
    }

private:
    // METHODS
    // Whether a constraint block is one V3Randomize cloned from the class of a rand handle
    static bool isClone(const AstConstraint* constrp) {
        return constrp->name().find(GLOBAL_CONSTRAINT_SEPARATOR) != std::string::npos;
    }
    // Find the arrays that the parts of classes export (dvsIsArrayExport): those that another
    // object's constraints read, through rand handles ('s.q', as V3SolverDvsCheck accepts an
    // import), in the class's constraint blocks or the inline constraints of a randomize()
    // with {...}; and in those of a randomize() with {...}, the object's own, which a site
    // part imports. Known before any site is lowered, so the array layout of a class is the
    // same in its part and in its importers' (V3SolverDvsBuild arrayLayout()).
    void arrayExports() {
        if (!dvsArrayImports()) return;
        // The class declaring each member
        std::map<const AstVar*, const AstClass*> owners;
        v3Global.rootp()->foreach([&](const AstClass* classp) {
            for (const AstNode* itemp = classp->membersp(); itemp; itemp = itemp->nextp()) {
                if (const AstVar* const varp = VN_CAST(itemp, Var)) owners.emplace(varp, classp);
            }
        });
        // Of classp, or of a class it extends
        const auto memberOf = [&](const AstVar* varp, const AstClass* classp) {
            const auto it = owners.find(varp);
            return it != owners.end()
                   && (it->second == classp || AstClass::isClassExtendedFrom(classp, it->second));
        };
        // In inline constraints, the object randomized, before V3Randomize captures it
        const auto isObject = [](const AstNodeExpr* nodep) {
            const AstLambdaArgRef* const argp = VN_CAST(nodep, LambdaArgRef);
            return argp && !argp->index();
        };
        // Whether nodep is a slot path (dvsIsSlotPath): from this object, or in inline
        // constraints from the object randomized, a member of classp if a variable reference
        // (a randomize() with {...} on this object)
        const auto isSlotPath = [&](const AstNodeExpr* nodep, bool inlined,
                                    const AstClass* classp) {
            while (true) {
                const AstCMethodHard* const atp = VN_CAST(nodep, CMethodHard);
                if (const AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
                    nodep = selp->fromp();
                    continue;
                } else if (atp && atp->method() == VCMethod::ARRAY_AT) {
                    nodep = atp->fromp();
                    continue;
                }
                const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef);
                const AstMemberRef* const selp = VN_CAST(nodep, MemberRef);
                const AstVar* const varp = refp ? refp->varp() : selp ? selp->varp() : nullptr;
                if (!varp || !dvsIsSlotVar(varp)) return false;
                if (refp)
                    return inlined ? classp && memberOf(varp, classp) : varp->isClassMember();
                if (inlined && isObject(selp->fromp())) return true;
                nodep = selp->fromp();
            }
        };
        // The reads of another object's arrays in itemsp; if inlined, inline constraints, and
        // the reads of the object's own arrays (of classp if a randomize() with {...} on this
        // object)
        const auto addReads = [&](AstNode* itemsp, bool inlined, const AstClass* classp) {
            itemsp->foreachAndNext([&](const AstNodeExpr* nodep) {
                const AstMemberRef* const selp = VN_CAST(nodep, MemberRef);
                const AstVarRef* const refp = VN_CAST(nodep, VarRef);
                if (selp && dvsIsArrayExport(selp->varp())
                    && ((inlined && isObject(selp->fromp()))
                        || isSlotPath(selp->fromp(), inlined, classp))) {
                    m_arrayExports.insert(selp->varp());
                } else if (refp && classp && dvsIsArrayExport(refp->varp())
                           && memberOf(refp->varp(), classp)) {
                    m_arrayExports.insert(refp->varp());
                }
            });
        };
        v3Global.rootp()->foreach([&](AstConstraint* constrp) {
            if (!isClone(constrp) && constrp->itemsp()) {
                addReads(constrp->itemsp(), false, nullptr);
            }
        });
        // The inline constraints, before V3Randomize captures the caller's variables: of a
        // randomize() with {...} on this object, its members are variable references of its
        // class or a base class; on another object, members of the object randomized
        v3Global.rootp()->foreach([&](AstClass* classp) {
            classp->foreach([&](AstNodeFTaskRef* callp) {
                if (VN_IS(callp, MethodCall) || callp->name() != "randomize" || !callp->withp()) {
                    return;
                }
                if (callp->classOrPackagep() && callp->classOrPackagep()->name() == "std") return;
                addReads(callp->withp()->exprp(), true, classp);
            });
        });
        v3Global.rootp()->foreach([&](AstMethodCall* callp) {
            if (callp->name() == "randomize" && callp->withp()) {
                addReads(callp->withp()->exprp(), true, nullptr);
            }
        });
    }
    // The site of a randomize() of classp: the constraint blocks of the class, a block of a
    // derived class replacing that of the same name of its base (IEEE 1800-2023 18.5.2)
    DvsSite classSite(AstClass* classp, FileLine* flp, bool checkOnly) const {
        DvsSite site{classp, flp, {}, checkOnly};
        site.staticRandModeVarp = m_modeVars.staticRandModeVarp(classp);
        site.arrayExportsp = &m_arrayExports;
        std::map<std::string, const AstConstraint*> blocks;  // The block of each name
        classp->foreachMember([&](AstClass*, AstConstraint* constrp) {
            blocks[constrp->name()] = constrp;  // A base class's first
        });
        classp->foreachMember([&](AstClass*, AstConstraint* constrp) {
            if (isClone(constrp) || blocks[constrp->name()] != constrp) return;
            const RandomizeMode mode = {.asUQuad = constrp->user1()};
            AstVar* modeVarp = nullptr;
            if (mode.usesMode) {
                modeVarp = constrp->isStatic() ? m_modeVars.staticConstraintModeVarp(classp)
                                               : RandModeVars::constraintModeVarp(classp);
            }
            site.blocks.push_back({constrp->itemsp(), modeVarp, mode.index});
        });
        return site;
    }
    // True if a class derived from classp adds constraints. Unlike a class randomize(),
    // which is virtual, an inline or randomize(null) site is solved for the class of the
    // handle, and its problem would miss them.
    bool extendedWithConstraints(AstClass* classp) {
        if (!classp->isExtended()) return false;
        const auto pair = m_extendedWithConstraints.emplace(classp, false);
        if (pair.second) {
            v3Global.rootp()->foreach([&](const AstClass* derivedp) {
                if (derivedp == classp || !AstClass::isClassExtendedFrom(derivedp, classp)) return;
                for (const AstNode* itemp = derivedp->membersp(); itemp; itemp = itemp->nextp()) {
                    if (VN_IS(itemp, Constraint)) pair.first->second = true;
                }
            });
        }
        return pair.first->second;
    }
    // Whether an inline site on an object of classp is a site part: the objects of its
    // slots, or its actual class, may have constraints the problem of classp would miss
    bool hasSitePart(AstClass* classp) {
        return !dvsSlots(classp).empty() || extendedWithConstraints(classp);
    }
    // Whether classp has a part: it has slots, or it is or extends the class of a slot
    bool hasPart(const AstClass* classp) const {
        if (!dvsSlots(classp).empty()) return true;
        for (const AstClass* basep = classp; basep;
             basep = basep->extendsp() ? basep->extendsp()->classp() : nullptr) {
            if (m_slotClasses.count(basep)) return true;
        }
        return false;
    }
    // Whether the __Vdvs_part method of classp may call itself: a chain of slots leads back
    // to classp. A call on a slot may run the method of the slot's class, of a class it
    // extends, or of a class extending it, so each of those is followed.
    bool partRecursive(const AstClass* classp) {
        const auto pair = m_partRecursive.emplace(classp, false);
        if (!pair.second) return pair.first->second;
        const auto related = [](const AstClass* ap, const AstClass* bp) {
            return ap == bp || AstClass::isClassExtendedFrom(ap, bp)
                   || AstClass::isClassExtendedFrom(bp, ap);
        };
        if (m_classps.empty()) {
            v3Global.rootp()->foreach(
                [&](const AstClass* otherp) { m_classps.push_back(otherp); });
        }
        std::set<const AstClass*> seen;
        std::vector<const AstClass*> todo{classp};
        while (!todo.empty()) {
            const AstClass* const fromp = todo.back();
            todo.pop_back();
            for (const AstVar* const slotp : dvsSlots(fromp)) {
                const AstClass* const slotClassp = dvsHandleClassp(slotp->dtypep());
                for (const AstClass* const otherp : m_classps) {
                    if (!related(otherp, slotClassp)) continue;
                    if (otherp == classp) pair.first->second = true;
                    if (seen.insert(otherp).second) todo.push_back(otherp);
                }
            }
        }
        return pair.first->second;
    }
    // The __Vdvs_part method of classp, created on first use
    AstTask* partTaskp(AstClass* classp) {
        if (AstNode* const foundp = m_memberMap.findMember(classp, PART_TASK_NAME)) {
            return VN_AS(foundp, Task);
        }
        AstTask* const taskp = new AstTask{classp->fileline(), PART_TASK_NAME};
        taskp->classMethod(true);
        taskp->isVirtual(classp->isExtended());
        // A cycle of slots makes the method recursive (as V3Randomize's nested randomize())
        if (partRecursive(classp)) taskp->recursive(true);
        classp->addMembersp(taskp);
        m_memberMap.insert(classp, taskp);
        return taskp;
    }
    // Build the body of the __Vdvs_part method of classp, unless built already; return the
    // method, or nullptr if its part is not supported. If ownVars, the class's randomize()
    // solves the part.
    AstTask* makePartTask(AstClass* classp, bool ownVars) {
        if (AstNode* const foundp = m_memberMap.findMember(classp, PART_TASK_NAME)) {
            if (VN_AS(foundp, Task)->stmtsp()) return VN_AS(foundp, Task);
        }
        FileLine* const flp = classp->fileline();
        DvsSite site = classSite(classp, flp, false);
        site.part = true;
        for (const DvsSite::Block& block : site.blocks) {
            for (AstNode* itemp = block.itemsp; itemp; itemp = itemp->nextp()) {
                markRandDependent(itemp);
            }
        }
        AstTask* const taskp = partTaskp(classp);
        // Its hidden slots first, as the part reads them
        addHiddenFills(classp, taskp);
        AstNodeExpr* const callp = dvsNewPartCallp(site, taskp, ownVars);
        if (!callp) return nullptr;
        // Once registered, the parts of the objects of its slots (those of a hidden slot are
        // reached through the slots of the objects)
        AstNodeStmt* slotsp = nullptr;
        for (AstVar* const slotp : dvsSlots(classp)) {
            if (dvsIsHiddenSlot(slotp)) continue;
            AstTask* const slotTaskp = partTaskp(dvsHandleClassp(slotp->dtypep()));
            AstNodeModule* const modp = VN_AS(slotp->user2p(), NodeModule);
            const auto partOfp = [&](AstNodeExpr* refp) {
                AstMethodCall* const partCallp
                    = new AstMethodCall{flp, refp->cloneTree(false), PART_TASK_NAME, nullptr};
                partCallp->taskp(slotTaskp);
                partCallp->dtypeSetVoid();
                return new AstIf{flp, new AstNeq{flp, refp, new AstConst{flp, AstConst::Null{}}},
                                 partCallp->makeStmt()};
            };
            AstVarRef* const refp = new AstVarRef{flp, modp, slotp, VAccess::READ};
            if (dvsIsLeafSlotArray(slotp->dtypep())) {
                // Each leaf, through each dimension
                slotsp
                    = AstNode::addNext(slotsp, new AstBegin{flp, "__Vdvs_" + slotp->name(),
                                                            newLeavesLoopp(refp, partOfp), true});
                continue;
            }
            if (dvsIsSlotArray(slotp->dtypep())) {
                // foreach (slot[i]) if (slot[i] != null) slot[i].__Vdvs_part();
                AstVar* const indexp
                    = new AstVar{flp, VVarType::BLOCKTEMP, "__Vdvs_i", classp->findIntDType()};
                AstCMethodHard* const elemp
                    = new AstCMethodHard{flp, refp->cloneTree(false), VCMethod::ARRAY_AT,
                                         new AstVarRef{flp, indexp, VAccess::READ}};
                elemp->dtypep(slotp->dtypep()->skipRefp()->subDTypep());
                // In a block, whose variables V3Begin moves to the method
                slotsp = AstNode::addNext(
                    slotsp,
                    new AstBegin{flp, "__Vdvs_" + slotp->name(),
                                 new AstForeach{flp, new AstForeachHeader{flp, refp, indexp},
                                                partOfp(elemp)},
                                 true});
                continue;
            }
            forEachHandle(refp, [&](AstNodeExpr* elemp) {
                slotsp = AstNode::addNext(slotsp, partOfp(elemp));
            });
        }
        taskp->addStmtsp(new AstIf{flp, callp, slotsp});
        return taskp;
    }
    // Statements running fn on each leaf of arrayp, an array of class handles or of arrays of
    // them (dvsIsLeafSlotArray), through a loop over each of its dimensions; arrayp is taken
    static AstNodeStmt* newLeavesLoopp(AstNodeExpr* arrayp,
                                       const std::function<AstNodeStmt*(AstNodeExpr*)>& fn,
                                       int depth = 0) {
        FileLine* const flp = arrayp->fileline();
        const AstNodeDType* const dtypep = arrayp->dtypep()->skipRefp();
        if (VN_IS(dtypep, ClassRefDType)) return fn(arrayp);
        const AstAssocArrayDType* const assocp = VN_CAST(dtypep, AssocArrayDType);
        const AstUnpackArrayDType* const unpackp = VN_CAST(dtypep, UnpackArrayDType);
        AstNodeDType* const indexDTypep = assocp ? assocp->keyDTypep() : arrayp->findIntDType();
        AstVar* const indexp = new AstVar{flp, VVarType::BLOCKTEMP,
                                          "__Vdvs_i" + std::to_string(depth), indexDTypep};
        AstNodeExpr* elemp;
        AstNodeExpr* const indexRefp = new AstVarRef{flp, indexp, VAccess::READ};
        if (assocp) {
            elemp = new AstAssocSel{flp, arrayp->cloneTree(false), indexRefp};
        } else if (unpackp) {
            elemp = new AstArraySel{flp, arrayp->cloneTree(false), indexRefp};
        } else {
            elemp
                = new AstCMethodHard{flp, arrayp->cloneTree(false), VCMethod::ARRAY_AT, indexRefp};
        }
        elemp->dtypep(dtypep->subDTypep());
        return new AstForeach{flp, new AstForeachHeader{flp, arrayp, indexp},
                              newLeavesLoopp(elemp, fn, depth + 1)};
    }
    // Call fn with each class handle of refp, a handle or a fixed-size unpacked array of them,
    // in storage order: refp, or a new select of each element; fn takes each, refp is taken
    static void forEachHandle(AstNodeExpr* refp, const std::function<void(AstNodeExpr*)>& fn) {
        const AstUnpackArrayDType* const adtypep
            = VN_CAST(refp->dtypep()->skipRefp(), UnpackArrayDType);
        if (!adtypep) {
            fn(refp);
            return;
        }
        for (int i = 0; i < adtypep->elementsConst(); ++i) {
            forEachHandle(new AstArraySel{refp->fileline(), refp->cloneTree(false), i}, fn);
        }
        VL_DO_DANGLING(refp->deleteTree(), refp);
    }
    // Add to funcp, a method of classp, the start of a solve of parts, then firstp (or
    // nullptr), then the registration of the part of the object; return the solver result
    static AstNodeExpr* newPartsSolvep(FileLine* flp, AstClass* classp, AstNodeFTask* funcp,
                                       AstTask* taskp, AstNodeExpr* firstp) {
        AstCFuncHard* const beginp = new AstCFuncHard{flp, VCFunction::DVS_PARTS_BEGIN};
        beginp->dtypeSetVoid();
        funcp->addStmtsp(beginp->makeStmt());
        if (firstp) funcp->addStmtsp(firstp->makeStmt());
        AstClassRefDType* const refDTypep = new AstClassRefDType{flp, classp, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(refDTypep);
        AstMethodCall* const partCallp
            = new AstMethodCall{flp, new AstThisRef{flp, refDTypep}, taskp->name(), nullptr};
        partCallp->taskp(taskp);
        partCallp->dtypeSetVoid();
        funcp->addStmtsp(partCallp->makeStmt());
        AstCFuncHard* const solvep = new AstCFuncHard{flp, VCFunction::DVS_SOLVE_PARTS};
        solvep->dtypeSetBit();
        // VL_DVS_SOLVE_PARTS draws its seed from the object's RNG
        classp->baseMostClassp()->needRNG(true);
        return solvep;
    }
    // Solver result of an inline site of a site part, adding its statements to funcp
    AstNodeExpr* newSitePartResultp(FileLine* flp, AstClass* classp, AstNodeFTask* funcp,
                                    AstNode* itemsp) {
        // The part of each class the object may have
        AstTask* taskp = makePartTask(classp, !dvsSlots(classp).empty());
        v3Global.rootp()->foreach([&](AstClass* derivedp) {
            if (derivedp != classp && AstClass::isClassExtendedFrom(derivedp, classp)
                && !makePartTask(derivedp, !dvsSlots(derivedp).empty())) {
                taskp = nullptr;
            }
        });
        DvsSite site{classp, flp, {{itemsp, nullptr, 0}}, false};
        site.staticRandModeVarp = m_modeVars.staticRandModeVarp(classp);
        site.arrayExportsp = &m_arrayExports;
        site.part = true;
        site.inlinePart = true;
        AstNodeExpr* const sitePartp = dvsNewPartCallp(site, funcp, false);
        if (!taskp || !sitePartp) {
            if (sitePartp) VL_DO_DANGLING(sitePartp->deleteTree(), sitePartp);
            return new AstConst{flp, AstConst::BitFalseErroring{}};
        }
        return newPartsSolvep(flp, classp, funcp, taskp, sitePartp);
    }
    // Whether an inline site on an object of classp is solved by a virtual method of its
    // actual class (newVirtualSiteResultp): no class it may be has slots, so the problem of
    // that class's constraint blocks and the inline constraints is solved alone
    bool hasVirtualSite(AstClass* classp) {
        if (!dvsSlots(classp).empty()) return false;
        bool slots = false;
        v3Global.rootp()->foreach([&](const AstClass* derivedp) {
            if (AstClass::isClassExtendedFrom(derivedp, classp) && !dvsSlots(derivedp).empty()) {
                slots = true;
            }
        });
        return !slots;
    }
    // Whether the problem of an inline site on an object of derivedp, a class extending
    // another, is that of the class it extends: it declares no constraint block and no random
    // variable, and has the same rand_mode() and constraint_mode() arrays
    bool sameSiteAsBase(AstClass* derivedp) const {
        AstClass* const basep = derivedp->extendsp()->classp();
        for (const AstNode* itemp = derivedp->membersp(); itemp; itemp = itemp->nextp()) {
            if (VN_IS(itemp, Constraint)) return false;
            const AstVar* const varp = VN_CAST(itemp, Var);
            if (varp && (varp->rand().isRandomizable() || varp->isRandC())) return false;
        }
        return RandModeVars::randModeVarp(derivedp) == RandModeVars::randModeVarp(basep)
               && RandModeVars::constraintModeVarp(derivedp)
                      == RandModeVars::constraintModeVarp(basep)
               && m_modeVars.staticRandModeVarp(derivedp) == m_modeVars.staticRandModeVarp(basep)
               && m_modeVars.staticConstraintModeVarp(derivedp)
                      == m_modeVars.staticConstraintModeVarp(basep);
    }
    // Solver result of an inline site on an object of classp, a class that a class with
    // constraints extends, adding its statements to funcp: a call of a virtual method of
    // the object, which classp and each class extending it define, solving the constraint
    // blocks of its class and the inline constraints itemsp. The method takes the arguments
    // of funcp, the caller's variables the inline constraints read.
    AstNodeExpr* newVirtualSiteResultp(FileLine* flp, AstClass* classp, AstFunc* funcp,
                                       AstNode* itemsp) {
        const std::string name = "__Vdvs_" + funcp->name();
        std::vector<AstVar*> argps;  // The arguments of funcp
        for (AstNode* declp = funcp->declsp(); declp; declp = declp->nextp()) {
            AstVar* const varp = VN_CAST(declp, Var);
            if (varp && varp->isIO() && varp != funcp->fvarp()) argps.push_back(varp);
        }
        std::vector<AstClass*> classps{classp};
        v3Global.rootp()->foreach([&](AstClass* derivedp) {
            if (derivedp != classp && AstClass::isClassExtendedFrom(derivedp, classp)) {
                classps.push_back(derivedp);
            }
        });
        AstFunc* basep = nullptr;
        bool supported = true;
        for (AstClass* const ownerp : classps) {
            // A class whose problem is that of the class it extends inherits its method
            if (ownerp != classp && sameSiteAsBase(ownerp)) continue;
            AstFunc* const methodp = new AstFunc{flp, name, funcp->fvarp()->dtypep()};
            methodp->fileline()->warnOff(V3ErrorCode::NORETURN, true);
            methodp->classMethod(true);
            methodp->isVirtual(true);
            // Its own copy of each argument, which its copy of the items reads
            std::map<const AstVar*, AstVar*> copies;
            for (AstVar* const argp : argps) {
                AstVar* const copyp = argp->cloneTree(false);
                copies.emplace(argp, copyp);
                methodp->addDeclsp(copyp);
            }
            AstNode* const copyItemsp = itemsp->cloneTree(true);
            for (AstNode* itemp = copyItemsp; itemp; itemp = itemp->nextp()) {
                itemp->foreach([&](AstNodeVarRef* refp) {
                    const auto it = copies.find(refp->varp());
                    if (it != copies.end()) {
                        refp->varp(it->second);
                        return;
                    }
                    // A member of the object, declared in classp or a class it extends: in
                    // the method of a derived class, V3Scope finds it in the declaring class
                    AstVarRef* const varRefp = VN_CAST(refp, VarRef);
                    AstClass* const declClassp = VN_CAST(refp->varp()->user2p(), Class);
                    if (varRefp && declClassp && declClassp != ownerp
                        && !varRefp->classOrPackagep()) {
                        varRefp->classOrPackagep(declClassp);
                    }
                });
            }
            ownerp->addMembersp(methodp);
            m_memberMap.insert(ownerp, methodp);
            DvsSite site = classSite(ownerp, flp, false);
            site.blocks.push_back({copyItemsp, nullptr, 0});
            AstNodeExpr* const resultp = dvsNewSolveCallp(site, methodp, false);
            methodp->addStmtsp(new AstAssign{
                flp, new AstVarRef{flp, methodp->fvarp(), VAccess::WRITE},
                resultp ? resultp : new AstConst{flp, AstConst::BitFalseErroring{}}});
            pushDeletep(copyItemsp);
            if (ownerp == classp) basep = methodp;
            // Reported once: the site fails
            if (!resultp) {
                supported = false;
                break;
            }
        }
        if (!supported) return new AstConst{flp, AstConst::BitFalseErroring{}};
        AstArg* argsp = nullptr;
        for (AstVar* const argp : argps) {
            argsp = AstNode::addNext(argsp,
                                     new AstArg{flp, "", new AstVarRef{flp, argp, VAccess::READ}});
        }
        AstClassRefDType* const refDTypep = new AstClassRefDType{flp, classp, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(refDTypep);
        AstMethodCall* const callp
            = new AstMethodCall{flp, new AstThisRef{flp, refDTypep}, name, argsp};
        callp->taskp(basep);
        callp->dtypeFrom(basep);
        return callp;
    }
    // Solver result of the site
    static AstNodeExpr* newResultp(const DvsSite& site, AstNodeFTask* funcp, bool ownVars) {
        if (AstNodeExpr* const callp = dvsNewSolveCallp(site, funcp, ownVars)) return callp;
        return new AstConst{site.flp, AstConst::BitFalseErroring{}};
    }

    // $isunbounded() is true only of the '$' token, never of an operand of a constraint:
    // false, with the warning of the SMT back-end. It has no runtime implementation, so is
    // replaced before the items are checked.
    void foldIsUnbounded(AstNode* itemsp) {
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](AstIsUnbounded* nodep) {
                // Without the instance, as the SMT back-end reports it
                nodep->fileline()->v3warn(CONSTRAINTIGN, "Unsupported: $isunbounded() in a"
                                                         " constraint, treating as constant");
                nodep->replaceWith(new AstConst{nodep->fileline(), AstConst::BitFalse{}});
                pushDeletep(nodep);
            });
        }
    }

    // 'a.find(...) with (c).size()' is the number of elements for which c holds: replaced,
    // before the items are checked, by the reduction 'a.sum() with (c ? 1 : 0)', which
    // V3SolverDvsBuild maps (also for find_index, whose result has as many entries). The size
    // of find_first/find_last (and _index) is that sum, 0 or more, folded to 0 or 1. Other
    // reads of the result of a locator method stay unsupported (V3SolverDvsCheck).
    void foldLocatorSize(AstNode* itemsp) {
        std::vector<AstCMethodHard*> sizeps;
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](AstCMethodHard* sizep) {
                if (sizep->method() == VCMethod::DYN_SIZE) sizeps.push_back(sizep);
            });
        }
        // Innermost first, as the tree of one is moved into that of another
        for (auto it = sizeps.rbegin(); it != sizeps.rend(); ++it) {
            AstCMethodHard* const sizep = *it;
            AstCMethodHard* const findp = VN_CAST(sizep->fromp(), CMethodHard);
            if (!findp || !findp->withp()) continue;
            bool atMostOne;
            switch (findp->method()) {
            case VCMethod::ARRAY_FIND:
            case VCMethod::ARRAY_FIND_INDEX: atMostOne = false; break;
            case VCMethod::ARRAY_FIND_FIRST:
            case VCMethod::ARRAY_FIND_FIRST_INDEX:
            case VCMethod::ARRAY_FIND_LAST:
            case VCMethod::ARRAY_FIND_LAST_INDEX: atMostOne = true; break;
            default: continue;
            }
            FileLine* const flp = sizep->fileline();
            AstWith* const withp = findp->withp()->unlinkFrBack();
            AstNodeExpr* const condp = VN_AS(withp->exprp(), NodeExpr)->unlinkFrBack();
            const auto intp = [&](uint32_t value) {
                // Sized, as an unsized one adds a dtype of another minimum width
                AstConst* const constp = new AstConst{flp, AstConst::WidthedValue{}, 32, value};
                constp->dtypeFrom(sizep);  // int
                return constp;
            };
            // Marked as V3Randomize marks the nodes it replaces (AstNodeExpr::user1())
            const bool dependent = sizep->user1();
            AstCond* const countp = new AstCond{flp, condp, intp(1), intp(0)};
            countp->dtypeFrom(sizep);
            countp->user1(condp->user1());
            withp->addExprp(countp);
            withp->dtypeFrom(sizep);
            AstCMethodHard* const sump
                = new AstCMethodHard{flp, findp->fromp()->unlinkFrBack(), VCMethod::ARRAY_R_SUM};
            sump->withp(withp);
            sump->dtypeFrom(sizep);
            sump->user1(dependent);
            AstNodeExpr* resultp = sump;
            if (atMostOne) {
                AstNeq* const anyp = new AstNeq{flp, sump, intp(0)};
                anyp->user1(dependent);
                resultp = new AstCond{flp, anyp, intp(1), intp(0)};
                resultp->user1(dependent);
            }
            resultp->dtypeFrom(sizep);  // int
            sizep->replaceWith(resultp);
            pushDeletep(sizep);
        }
    }

    // Add the AstNodeExpr::user1() marks of the expressions that read one that has it
    static bool markDependentUp(AstNode* nodep) {
        bool dependent = false;
        for (AstNode* const childp :
             {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            for (AstNode* itemp = childp; itemp; itemp = itemp->nextp()) {
                if (markDependentUp(itemp)) dependent = true;
            }
        }
        if (!VN_IS(nodep, NodeExpr)) return false;
        if (dependent && !VN_IS(nodep, NodeVarRef)) nodep->user1(true);
        return nodep->user1();
    }
    // Mark nodep, and the expressions it is an operand of, as depending on a random variable
    static void markDependentAbove(AstNode* nodep) {
        while (VN_IS(nodep, NodeExpr)) {
            nodep->user1(true);
            AstNode* backp = nodep->backp();
            while (backp && backp->nextp() == nodep) {  // Up a list, to its parent
                nodep = backp;
                backp = nodep->backp();
            }
            nodep = backp;
        }
    }
    // A reduction with a 'with' clause over a fixed-size array (indexed from 0) of unpacked
    // structs is unrolled into its terms, each the 'with' expression of one element, as
    // 'a[0].m' and the like are mapped where 'item.m' is not; so is one over such an array
    // that is not random, whose 'with' expression reads a random variable ('a[0] > r').
    // Others are left as they are, for V3SolverDvsCheck; one whose 'with' expression reads a
    // random variable is marked so (AstNodeExpr::user1()), even if its array is not random,
    // so it is not evaluated before the call.
    void unrollReductions(AstNode* itemsp) {
        std::vector<AstCMethodHard*> callps;
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](AstCMethodHard* callp) { callps.push_back(callp); });
        }
        // Innermost first, as the tree of one is cloned into that of another
        for (auto it = callps.rbegin(); it != callps.rend(); ++it) {
            AstCMethodHard* const callp = *it;
            AstWith* const withp = callp->withp();
            if (!withp) continue;
            switch (callp->method()) {
            case VCMethod::ARRAY_R_AND:
            case VCMethod::ARRAY_R_OR:
            case VCMethod::ARRAY_R_PRODUCT:
            case VCMethod::ARRAY_R_SUM:
            case VCMethod::ARRAY_R_XOR: break;
            default: continue;
            }
            AstNodeExpr* const bodyp = VN_AS(withp->exprp(), NodeExpr);
            const bool bodyDependent
                = bodyp->exists([](const AstNodeExpr* nodep) { return nodep->user1(); });
            const bool stateArray = !callp->fromp()->user1() && bodyDependent;
            const AstUnpackArrayDType* const adtypep
                = VN_CAST(callp->fromp()->dtypep()->skipRefp(), UnpackArrayDType);
            const AstStructDType* const structp
                = adtypep ? VN_CAST(adtypep->subDTypep()->skipRefp(), StructDType) : nullptr;
            if (!adtypep || adtypep->lo() != 0 || adtypep->elementsConst() < 1
                || (!stateArray && (!structp || structp->packed()))) {
                if (bodyDependent && !callp->user1()) markDependentAbove(callp);
                continue;
            }
            FileLine* const flp = callp->fileline();
            AstNodeExpr* resultp = nullptr;
            for (int i = 0; i < adtypep->elementsConst(); ++i) {
                AstNodeExpr* termp = bodyp->cloneTree(false);
                // The arguments of this 'with', not of one nested in its expression
                std::set<const AstLambdaArgRef*> nested;
                termp->foreach([&](AstWith* innerp) {
                    innerp->foreach([&](const AstLambdaArgRef* refp) { nested.insert(refp); });
                });
                std::vector<AstLambdaArgRef*> argps;
                const auto addArg = [&](AstLambdaArgRef* refp) {
                    if (!nested.count(refp)) argps.push_back(refp);
                };
                termp->foreach(addArg);
                for (AstLambdaArgRef* const refp : argps) {
                    AstNodeExpr* newp;
                    if (refp->index()) {
                        V3Number num{refp, refp->width()};
                        num.setQuad(i);
                        num.isSigned(refp->isSigned());
                        newp = new AstConst{refp->fileline(), num};
                    } else {
                        AstConst* const indexp
                            = new AstConst{refp->fileline(), AstConst::WidthedValue{}, 32,
                                           static_cast<uint32_t>(i)};
                        AstNodeExpr* const fromp = callp->fromp()->cloneTree(false);
                        newp = new AstArraySel{refp->fileline(), fromp, indexp};
                        newp->user1(fromp->user1());
                    }
                    newp->dtypeFrom(refp);
                    if (termp == refp) {
                        termp = newp;
                    } else {
                        refp->replaceWith(newp);
                    }
                    VL_DO_DANGLING(refp->deleteTree(), refp);
                }
                if (!resultp) {
                    resultp = termp;
                    continue;
                }
                switch (callp->method()) {
                case VCMethod::ARRAY_R_AND: resultp = new AstAnd{flp, resultp, termp}; break;
                case VCMethod::ARRAY_R_OR: resultp = new AstOr{flp, resultp, termp}; break;
                case VCMethod::ARRAY_R_PRODUCT: resultp = new AstMul{flp, resultp, termp}; break;
                case VCMethod::ARRAY_R_SUM: resultp = new AstAdd{flp, resultp, termp}; break;
                default: resultp = new AstXor{flp, resultp, termp}; break;
                }
                resultp->dtypeFrom(callp);
            }
            // Marked as V3Randomize marks the nodes it replaces (AstNodeExpr::user1())
            markDependentUp(resultp);
            callp->replaceWith(resultp);
            pushDeletep(callp);
            if (resultp->user1()) markDependentAbove(resultp);
        }
    }

    // The expression a function returns, if its body only computes it from its input ports
    // (and calls, unless method, as it is inlined into a call on another object); else
    // nullptr. Its last assignment to the return variable (the first, of two, is its
    // initializer), in a body with no condition or loop that could select another one.
    static AstNodeExpr* returnExprp(AstFunc* funcp, bool method) {
        AstVar* const retVarp = funcp->fvarp();
        if (!retVarp) return nullptr;
        if (funcp->exists([&](const AstNode* nodep) {
                return VN_IS(nodep, If) || VN_IS(nodep, Case) || VN_IS(nodep, Loop)
                       || (method && VN_IS(nodep, NodeFTaskRef));
            })) {
            return nullptr;
        }
        AstNodeExpr* retExprp = nullptr;
        int assigns = 0;
        funcp->foreach([&](AstNodeAssign* assignp) {
            const AstVarRef* const lhsp = VN_CAST(assignp->lhsp(), VarRef);
            if (lhsp && lhsp->varp() == retVarp) {
                retExprp = assignp->rhsp();
                ++assigns;
            } else {
                assigns = 3;  // Of another variable
            }
        });
        if (assigns > 2 || !retExprp) return nullptr;
        return retExprp;
    }
    // The parent of nodep, not the previous node in its list
    static AstNode* parentp(AstNode* nodep) {
        while (nodep->backp() && nodep->backp()->nextp() == nodep) nodep = nodep->backp();
        return nodep->backp();
    }
    // Whether an expression nodep depends on a random variable, from the marks of its operands
    bool childrenMark(const AstNode* nodep) const {
        if (m_stateCallps.count(nodep)) return false;
        bool dependent = false;
        const auto mark = [&](const AstNode* listp) {
            for (const AstNode* itemp = listp; itemp; itemp = itemp->nextp()) {
                dependent |= itemp->user1() != 0;
            }
        };
        if (const AstNodeFTaskRef* const callp = VN_CAST(nodep, NodeFTaskRef)) {
            mark(callp->argsp());  // Not the object called (as V3Randomize marks it)
        } else if (const AstArg* const argp = VN_CAST(nodep, Arg)) {
            mark(argp->exprp());
        } else {
            for (const AstNode* const childp :
                 {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
                mark(childp);
            }
        }
        return dependent;
    }
    // Update the marks of the expressions above nodep, after its own changed
    void remarkAbove(AstNode* nodep) {
        for (AstNode* abovep = parentp(nodep);
             abovep && (VN_IS(abovep, NodeExpr) || VN_IS(abovep, Arg)); abovep = parentp(abovep)) {
            const bool dependent = childrenMark(abovep);
            if (dependent == (abovep->user1() != 0)) return;
            abovep->user1(dependent);
        }
    }
    // Set the marks of nodep, an expression inlined from a function body: of the arguments
    // as their originals (argps), of the variables of the body by whether they are random
    bool markInlined(AstNode* nodep, const std::set<const AstNode*>& argps) {
        if (argps.count(nodep)) return nodep->user1();
        bool dependent = false;
        for (AstNode* const childp :
             {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            for (AstNode* itemp = childp; itemp; itemp = itemp->nextp()) {
                dependent |= markInlined(itemp, argps);
            }
        }
        if (const AstNodeVarRef* const refp = VN_CAST(nodep, NodeVarRef)) {
            dependent = refp->varp()->rand().isRandomizable() && !isHandle(refp);
        }
        nodep->user1(dependent);
        return dependent;
    }
    // Copy the marks of fromp, an expression, to top, its clone
    static void copyMarks(const AstNode* fromp, AstNode* top) {
        top->user1(fromp->user1());
        const AstNode* const fromChildps[]
            = {fromp->op1p(), fromp->op2p(), fromp->op3p(), fromp->op4p()};
        AstNode* const toChildps[] = {top->op1p(), top->op2p(), top->op3p(), top->op4p()};
        for (int i = 0; i < 4; ++i) {
            const AstNode* fromItemp = fromChildps[i];
            for (AstNode* toItemp = toChildps[i]; fromItemp && toItemp;
                 fromItemp = fromItemp->nextp(), toItemp = toItemp->nextp()) {
                copyMarks(fromItemp, toItemp);
            }
        }
    }
    // The function callp calls inlined, its arguments for its ports; or nullptr if the
    // function is not one returning an expression of its input ports
    static AstNodeExpr* newInlinedp(AstNodeFTaskRef* callp, std::set<const AstNode*>& argps) {
        AstFunc* const funcp = VN_CAST(callp->taskp(), Func);
        AstNodeExpr* const retExprp
            = funcp ? returnExprp(funcp, VN_IS(callp, MethodCall)) : nullptr;
        if (!retExprp || retExprp->width() != callp->width()) return nullptr;
        std::map<const AstVar*, AstNodeExpr*> argOf;
        for (const auto& tconnect : V3Task::taskConnects(callp, funcp->declsp(), nullptr, false)) {
            if (!tconnect.first->isReadOnly()) return nullptr;
            if (tconnect.second && tconnect.second->exprp()) {
                argOf.emplace(tconnect.first, tconnect.second->exprp());
            }
        }
        const bool otherVar = retExprp->exists([&](const AstNodeVarRef* refp) {
            return !argOf.count(refp->varp()) || refp->access().isWriteOrRW();
        });
        if (otherVar) return nullptr;
        // Substituted through a placeholder parent, as the root may be a port
        AstNodeExpr* inlinedp = retExprp->cloneTree(false);
        AstArg* const holderp = new AstArg{callp->fileline(), "", inlinedp};
        holderp->foreach([&](AstNodeVarRef* refp) {
            AstNodeExpr* const argp = argOf.at(refp->varp());
            AstNodeExpr* const clonep = argp->cloneTree(false);
            copyMarks(argp, clonep);
            argps.insert(clonep);
            refp->replaceWith(clonep);
            VL_DO_DANGLING(refp->deleteTree(), refp);
        });
        inlinedp = holderp->exprp()->unlinkFrBack();
        VL_DO_DANGLING(holderp->deleteTree(), holderp);
        return inlinedp;
    }
    // Whether nodep reads a loop variable of a 'foreach'
    static bool readsLoopVar(const AstNode* nodep, const std::set<const AstVar*>& loopVarps) {
        return nodep->exists(
            [&](const AstNodeVarRef* refp) { return loopVarps.count(refp->varp()); });
    }
    // Inline the calls under nodep, innermost first; see inlineFuncs()
    void inlineCalls(AstNode* nodep, const std::set<const AstVar*>& loopVarps, int depth) {
        for (AstNode* const childp :
             {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            AstNode* nextp;
            for (AstNode* itemp = childp; itemp; itemp = nextp) {
                nextp = itemp->nextp();
                inlineCalls(itemp, loopVarps, depth);
            }
        }
        AstNodeFTaskRef* const callp = VN_CAST(nodep, NodeFTaskRef);
        // Not a call returning a class handle, whose members are another object's
        if (!callp || m_stateCallps.count(callp) || isHandle(callp)) return;
        const bool dependent = callp->user1();
        if (!dependent && !readsLoopVar(callp, loopVarps)) return;
        std::set<const AstNode*> argps;
        AstNodeExpr* const inlinedp
            = depth < MAX_INLINE_DEPTH ? newInlinedp(callp, argps) : nullptr;
        if (!inlinedp) {
            // A loop variable of a 'foreach' over a dynamic array is reported as unsupported
            if (!dependent) return;
            // Without the instance, as the SMT back-end reports it
            callp->fileline()->v3warn(
                CONSTRAINTIGN, "Unsupported: complex function in constraint, treating as state");
            m_stateCallps.insert(callp);
            callp->user1(false);
            remarkAbove(callp);
            return;
        }
        markInlined(inlinedp, argps);
        callp->replaceWith(inlinedp);
        pushDeletep(callp);
        remarkAbove(inlinedp);
        inlineCalls(inlinedp, loopVarps, depth + 1);
    }
    // A call in a constraint of a function that returns an expression of its input ports is
    // inlined, its arguments for its ports, as the SMT back-end does, when it depends on a
    // random variable or reads the index of a 'foreach' (an index of a dynamic array is not
    // known before the call); with a random argument, a call of any other function is
    // evaluated before the call, with the warning of the SMT back-end. Done before the items
    // are checked, once per item, setting the marks of the expressions changed.
    void inlineFuncs(AstNode* itemsp) {
        std::set<const AstVar*> loopVarps;
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](const AstConstraintForeach* foreachp) {
                for (const AstNode* elemp = foreachp->headerp()->elementsp(); elemp;
                     elemp = elemp->nextp()) {
                    if (const AstVar* const varp = VN_CAST(elemp, Var)) loopVarps.insert(varp);
                }
            });
        }
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            inlineCalls(itemp, loopVarps, 0);
        }
        // The size of an element of a nested array is not solved: a state value, with the
        // warning of the SMT back-end (without the instance, as it reports it)
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](AstCMethodHard* callp) {
                if (callp->method() != VCMethod::DYN_SIZE || !callp->user1()
                    || !dvsNestedPath(callp->fromp())) {
                    return;
                }
                callp->fileline()->v3warn(
                    CONSTRAINTIGN, "Unsupported: randomizing this expression, treating as state");
                m_stateCallps.insert(callp);
                callp->user1(false);
                remarkAbove(callp);
            });
        }
    }

    // In this.randomize() with {...}, the caller's object is the one randomized: make its
    // random members, captured as '__Vthis.member', references to the random variables.
    // Return the new first item.
    AstNode* ownRandMembers(AstNode* itemsp, const AstVar* thisVarp) {
        // The items are constraint items, not statements: visit each one (an item is never
        // itself a member reference, so the head of the list is not replaced)
        for (AstNode* itemp = itemsp; itemp; itemp = itemp->nextp()) {
            itemp->foreach([&](AstMemberRef* selp) {
                const AstVarRef* const fromp = VN_CAST(selp->fromp(), VarRef);
                if (!fromp || fromp->varp() != thisVarp
                    || !selp->varp()->rand().isRandomizable()) {
                    return;
                }
                AstVar* const varp = selp->varp();
                AstVarRef* const refp = new AstVarRef{
                    selp->fileline(), VN_AS(varp->user2p(), NodeModule), varp, VAccess::READ};
                refp->user1(true);
                selp->replaceWith(refp);
                pushDeletep(selp);
            });
        }
        return itemsp;
    }
    // HIDDEN SLOTS
    // The constraints of a class read the objects of its rand class handles through slot
    // paths (V3SolverDvsBuild): each element of a fixed-size array of handles is a slot, a
    // dynamic array or queue of them a slot array, whose element a slot path selects by a
    // constant or the index of a 'foreach' over it (once per path). Others are read through
    // hidden slots (dvsAddHiddenSlot), members of the class that the part's method sets
    // before it registers the part (addHiddenFills()):
    //  * An object selected from an associative array of handles, or an array of arrays of
    //    them with a dynamic dimension (dvsIsLeafSlotArray), by keys and indices read before
    //    the call ('a["k"].x', 's.a[k].x'): a hidden handle, null if a handle on the way is
    //    null or a key is not in its array (IEEE 1800-2023 7.8.6: the read is of a null
    //    handle, which dv-solve refuses unless a guard rules it out).
    //  * A 'foreach' over such an array, or nested 'foreach'es over arrays of handles of
    //    which two are dynamic (a 'foreach' over an array of an object of a 'foreach' over an
    //    array of handles), the body of each but the last that 'foreach' only: flattened
    //    into a 'foreach' over hidden queues, one per object its body reads through the loop
    //    variables (the handle there, null as above), and key queues, one per loop variable
    //    it reads otherwise (its value), each element of each queue that of one iteration of
    //    the 'foreach'es, in their order (IEEE 1800-2023 12.7.3). An iteration over an array
    //    of a null handle has nothing to iterate.
    // Each hidden slot takes the rand_mode() of the variable it is reached from; the handles
    // after it must not have one. The objects stay reached through the class's own slots, so
    // they are solved whether the constraints read them or not.

    // If nodep selects an element of an array: the array, and in indexpr its index or key
    static AstNodeExpr* selFromp(AstNodeExpr* nodep, AstNodeExpr** indexpr = nullptr) {
        AstNodeExpr* indexp = nullptr;
        AstNodeExpr* fromp = nullptr;
        if (AstArraySel* const selp = VN_CAST(nodep, ArraySel)) {
            indexp = selp->bitp();
            fromp = selp->fromp();
        } else if (AstAssocSel* const selp = VN_CAST(nodep, AssocSel)) {
            indexp = selp->bitp();
            fromp = selp->fromp();
        } else if (AstCMethodHard* const atp = VN_CAST(nodep, CMethodHard)) {
            if (atp->method() != VCMethod::ARRAY_AT || atp->pinsp()->nextp()) return nullptr;
            indexp = atp->pinsp();
            fromp = atp->fromp();
        }
        if (indexpr) *indexpr = indexp;
        return fromp;
    }
    // If nodep is a path of rand class handles of this object, through rand class-handle
    // members of objects (without a rand_mode()) and elements of arrays of them, to a handle
    // or an array of them: its root, a slot member of this object's class; else nullptr
    static AstVar* handlePathRootp(AstNodeExpr* nodep) {
        while (true) {
            if (AstNodeExpr* const fromp = selFromp(nodep)) {
                nodep = fromp;
            } else if (AstMemberRef* const selp = VN_CAST(nodep, MemberRef)) {
                const AstVar* const varp = selp->varp();
                const RandomizeMode mode = {.asUQuad = varp->user1()};
                if (!varp->rand().isRandomizable() || varp->lifetime().isStatic()
                    || !dvsHandleClassp(varp->dtypep()) || mode.usesMode) {
                    return nullptr;
                }
                nodep = selp->fromp();
            } else {
                AstVarRef* const refp = VN_CAST(nodep, VarRef);
                if (!refp || !refp->varp()->isClassMember() || dvsIsHiddenSlot(refp->varp())
                    || !dvsIsSlotVar(refp->varp())) {
                    return nullptr;
                }
                return refp->varp();
            }
        }
    }
    // Whether a select of an element of fromp, an array of class handles (or of arrays of
    // them) on a handle path, is one no slot path expresses: of an associative array, or of
    // a slot array of leaves (dvsIsLeafSlotArray) or an array of it
    static bool isHiddenSelect(AstNodeExpr* fromp) {
        if (VN_IS(fromp->dtypep()->skipRefp(), AssocArrayDType)) return true;
        while (AstNodeExpr* const subp = selFromp(fromp)) fromp = subp;
        return dvsIsLeafSlotArray(fromp->dtypep());
    }
    // Whether nodep reads a variable of varps
    static bool readsVar(const AstNode* nodep, const std::set<const AstVar*>& varps) {
        return nodep->exists([&](const AstNodeVarRef* refp) { return varps.count(refp->varp()); });
    }
    // The loop variables of a 'foreach'
    static std::vector<AstVar*> loopVars(const AstConstraintForeach* nodep) {
        std::vector<AstVar*> varps;
        for (AstNode* elemp = nodep->headerp()->elementsp(); elemp; elemp = elemp->nextp()) {
            if (AstVar* const varp = VN_CAST(elemp, Var)) varps.push_back(varp);
        }
        return varps;
    }
    // A new member of classp of dtypep, the next hidden name with prefix
    AstVar* newHiddenMemberp(AstClass* classp, FileLine* flp, const std::string& prefix,
                             AstNodeDType* dtypep) {
        AstVar* const varp = new AstVar{
            flp, VVarType::MEMBER, "__Vdvs_" + prefix + std::to_string(m_hiddenCount++), dtypep};
        varp->user2p(classp);
        classp->addMembersp(varp);
        return varp;
    }
    static AstQueueDType* newQueueDTypep(FileLine* flp, AstNodeDType* elemDTypep) {
        AstQueueDType* const queueDTypep = new AstQueueDType{flp, elemDTypep, nullptr};
        v3Global.rootp()->typeTablep()->addTypesp(queueDTypep);
        return queueDTypep;
    }
    // A statement, setting handle readings of valuep: if each handle valuep reads a member of
    // is not null, setp(valuep), else setp(a null handle)
    static AstNodeStmt* newNullSafep(AstNodeExpr* valuep,
                                     const std::function<AstNodeStmt*(AstNodeExpr*)>& setp) {
        FileLine* const flp = valuep->fileline();
        std::vector<AstNodeExpr*> handleps;  // Outermost first
        valuep->foreach([&](AstMemberRef* selp) { handleps.push_back(selp->fromp()); });
        AstNodeStmt* stmtp = setp(valuep);
        for (auto it = handleps.begin(); it != handleps.end(); ++it) {
            AstNodeExpr* const handlep = *it;
            stmtp = new AstIf{
                flp,
                new AstNeq{flp, handlep->cloneTree(false), new AstConst{flp, AstConst::Null{}}},
                stmtp, setp(new AstConst{flp, AstConst::Null{}})};
        }
        return stmtp;
    }
    // Statements that add the iterations of the 'foreach'es of chain, from level, with
    // varMap their loop variables in the statements, each running innerp() at the innermost
    // level; an array read through a null handle has none
    static AstNodeStmt* newChainLoopsp(const std::vector<AstConstraintForeach*>& chain,
                                       size_t level, std::map<const AstVar*, AstVar*>& varMap,
                                       const std::function<AstNodeStmt*()>& innerp) {
        if (level == chain.size()) return innerp();
        AstForeachHeader* const headerp = chain[level]->headerp();
        FileLine* const flp = headerp->fileline();
        AstNodeExpr* const fromp = newMappedp(headerp->fromp(), varMap);
        AstNode* elemsp = nullptr;
        for (AstNode* elemp = headerp->elementsp(); elemp; elemp = elemp->nextp()) {
            if (AstVar* const varp = VN_CAST(elemp, Var)) {
                AstVar* const newp = new AstVar{flp, VVarType::BLOCKTEMP, "__Vdvs_" + varp->name(),
                                                varp->dtypep()};
                varMap[varp] = newp;
                elemsp = AstNode::addNext(elemsp, newp);
            } else {
                elemsp = AstNode::addNext(elemsp, new AstEmpty{flp});
            }
        }
        AstNodeStmt* const bodyp = newChainLoopsp(chain, level + 1, varMap, innerp);
        AstNodeStmt* stmtp = new AstForeach{flp, new AstForeachHeader{flp, fromp, elemsp}, bodyp};
        // The handles the array is read through
        std::vector<AstNodeExpr*> handleps;
        fromp->foreach([&](AstMemberRef* selp) { handleps.push_back(selp->fromp()); });
        for (AstNodeExpr* const handlep : handleps) {
            stmtp = new AstIf{
                flp,
                new AstNeq{flp, handlep->cloneTree(false), new AstConst{flp, AstConst::Null{}}},
                stmtp};
        }
        return stmtp;
    }
    // A copy of nodep, its references to variables of varMap to their values
    static AstNodeExpr* newMappedp(AstNodeExpr* nodep,
                                   const std::map<const AstVar*, AstVar*>& varMap) {
        AstNodeExpr* const newp = nodep->cloneTree(false);
        newp->foreach([&](AstNodeVarRef* refp) {
            const auto it = varMap.find(refp->varp());
            if (it != varMap.end()) refp->varp(it->second);
        });
        return newp;
    }
    // Add stmtp to the statements that set the hidden slots of constrp
    void addHiddenFill(const AstConstraint* constrp, AstNodeStmt* stmtp) {
        AstNodeStmt*& stmtspr = m_hiddenFills[constrp];
        stmtspr = AstNode::addNext(stmtspr, stmtp);
    }
    // Add to taskp, the __Vdvs_part method of classp, the statements that set the hidden
    // slots of the constraint blocks of classp
    void addHiddenFills(AstClass* classp, AstTask* taskp) {
        std::map<std::string, const AstConstraint*> blocks;  // As classSite()
        classp->foreachMember(
            [&](AstClass*, AstConstraint* constrp) { blocks[constrp->name()] = constrp; });
        classp->foreachMember([&](AstClass*, AstConstraint* constrp) {
            if (isClone(constrp) || blocks[constrp->name()] != constrp) return;
            const auto it = m_hiddenFills.find(constrp);
            if (it != m_hiddenFills.end()) { taskp->addStmtsp(it->second->cloneTree(true)); }
        });
    }
    // Read the objects of the constraint block constrp of classp that no slot path reaches
    // through hidden slots (see above)
    void hideHandles(AstClass* classp, AstConstraint* constrp) {
        std::set<const AstVar*> loopVarps;
        hideIn(classp, constrp, constrp->itemsp(), loopVarps);
    }
    // Hide the handles of the items from itemsp on (see above), loopVarps the variables of
    // the 'foreach'es around them
    void hideIn(AstClass* classp, AstConstraint* constrp, AstNode* itemsp,
                std::set<const AstVar*>& loopVarps) {
        for (AstNode* itemp = itemsp; itemp;) {
            AstNode* const nextp = itemp->nextp();
            if (AstConstraintForeach* foreachp = VN_CAST(itemp, ConstraintForeach)) {
                if (AstConstraintForeach* const newp
                    = flattenForeach(classp, constrp, foreachp, loopVarps)) {
                    foreachp = newp;
                }
                const std::vector<AstVar*> varps = loopVars(foreachp);
                for (AstVar* const varp : varps) loopVarps.insert(varp);
                hideIn(classp, constrp, foreachp->bodyp(), loopVarps);
                for (AstVar* const varp : varps) loopVarps.erase(varp);
            } else if (AstConstraintIf* const ifp = VN_CAST(itemp, ConstraintIf)) {
                hideExpr(classp, constrp, ifp->condp(), loopVarps);
                hideIn(classp, constrp, ifp->thensp(), loopVarps);
                hideIn(classp, constrp, ifp->elsesp(), loopVarps);
            } else {
                hideExpr(classp, constrp, itemp, loopVarps);
            }
            itemp = nextp;
        }
    }
    // Make each object that nodep, an item or expression of no 'foreach', reads through a
    // hidden select at keys read before the call a hidden handle
    void hideExpr(AstClass* classp, AstConstraint* constrp, AstNode* nodep,
                  const std::set<const AstVar*>& loopVarps) {
        // The outermost handles to hide
        std::vector<AstNodeExpr*> handleps;
        std::function<void(AstNode*)> find = [&](AstNode* np) {
            AstNodeExpr* const exprp = VN_CAST(np, NodeExpr);
            if (exprp && isHiddenHandle(exprp, loopVarps)) {
                handleps.push_back(exprp);
                return;
            }
            for (AstNode* const childp : {np->op1p(), np->op2p(), np->op3p(), np->op4p()}) {
                for (AstNode* subp = childp; subp; subp = subp->nextp()) find(subp);
            }
        };
        find(nodep);
        for (AstNodeExpr* const handlep : handleps) {
            FileLine* const flp = handlep->fileline();
            AstVar* const varp = newHiddenMemberp(classp, flp, "hslot", handlep->dtypep());
            dvsAddHiddenSlot(varp);
            varp->user1(handlePathRootp(handlep)->user1());  // Its rand_mode()
            addHiddenFill(constrp, newNullSafep(handlep->cloneTree(false), [&](AstNodeExpr* vp) {
                              return new AstAssign{
                                  flp, new AstVarRef{flp, classp, varp, VAccess::WRITE}, vp};
                          }));
            AstVarRef* const refp = new AstVarRef{flp, classp, varp, VAccess::READ};
            refp->user1(false);
            handlep->replaceWith(refp);
            VL_DO_DANGLING(pushDeletep(handlep), handlep);
        }
    }
    // Whether nodep is a class handle on a handle path (handlePathRootp) through a hidden
    // select whose indices and keys are read before the call, and do not read loopVarps
    static bool isHiddenHandle(AstNodeExpr* nodep, const std::set<const AstVar*>& loopVarps) {
        if (!VN_IS(nodep->dtypep()->skipRefp(), ClassRefDType) || !selFromp(nodep)
            || !handlePathRootp(nodep) || readsVar(nodep, loopVarps)) {
            return false;
        }
        bool hidden = false;
        for (AstNodeExpr* np = nodep; np;) {
            AstNodeExpr* indexp = nullptr;
            if (AstNodeExpr* const fromp = selFromp(np, &indexp)) {
                if (indexp->user1()) return false;  // Random
                // Or an element of an array of another object at an index read before the
                // call, which no slot path selects (V3SolverDvsBuild hiddenSlot())
                AstNodeExpr* arrayp = fromp;
                while (AstNodeExpr* const subp = selFromp(arrayp)) arrayp = subp;
                hidden = hidden || isHiddenSelect(fromp)
                         || (!VN_IS(indexp, Const) && VN_IS(arrayp, MemberRef));
                np = fromp;
            } else if (AstMemberRef* const selp = VN_CAST(np, MemberRef)) {
                np = selp->fromp();
            } else {
                np = nullptr;
            }
        }
        return hidden;
    }
    // If the chain of 'foreach'es from nodep (see above) is flattened, replace it with the
    // 'foreach' over hidden queues and return that; else nullptr
    AstConstraintForeach* flattenForeach(AstClass* classp, AstConstraint* constrp,
                                         AstConstraintForeach* nodep,
                                         const std::set<const AstVar*>& loopVarps) {
        // The chain: a 'foreach' over an array of handles on a handle path, the body of each
        // but the last a 'foreach' over one read through the loop variables
        std::vector<AstConstraintForeach*> chain;
        std::set<const AstVar*> chainVarps;
        size_t dynamics = 0;  // Over dynamic arrays, queues and associative arrays
        bool hidden = false;  // Over an array a slot path does not express
        for (AstConstraintForeach* foreachp = nodep; foreachp;) {
            AstNodeExpr* const fromp = foreachp->headerp()->fromp();
            if (!dvsHandleClassp(fromp->dtypep()) || !handlePathRootp(fromp)
                || readsVar(fromp, loopVarps)
                || (!chain.empty() && !readsVar(fromp, chainVarps))) {
                break;
            }
            chain.push_back(foreachp);
            for (AstVar* const varp : loopVars(foreachp)) chainVarps.insert(varp);
            const AstNodeDType* const fromDTypep = fromp->dtypep()->skipRefp();
            if (VN_IS(fromDTypep, DynArrayDType) || VN_IS(fromDTypep, QueueDType)
                || VN_IS(fromDTypep, AssocArrayDType)) {
                ++dynamics;
            }
            hidden = hidden || isHiddenSelect(fromp);
            fromp->foreach([&](AstNodeExpr* exprp) {
                if (AstNodeExpr* const subp = selFromp(exprp)) {
                    hidden = hidden || isHiddenSelect(subp);
                }
            });
            AstConstraintForeach* const innerp = VN_CAST(foreachp->bodyp(), ConstraintForeach);
            foreachp = innerp && !innerp->nextp() ? innerp : nullptr;
        }
        if (chain.empty() || (!hidden && dynamics < 2) || loopVars(nodep).empty()) {
            return nullptr;
        }
        // The objects the body reads through the loop variables: of each select that reads
        // one, the handle it is, or that selects through it
        AstNode* const bodyp = chain.back()->bodyp();
        std::vector<AstNodeExpr*> handleps;
        bool ok = true;
        bodyp->foreachAndNext([&](AstNodeExpr* exprp) {
            AstNodeExpr* indexp = nullptr;
            if (!selFromp(exprp, &indexp) || !readsVar(indexp, chainVarps)) return;
            AstNodeExpr* handlep = exprp;
            while (handlep && !VN_IS(handlep->dtypep()->skipRefp(), ClassRefDType)) {
                AstNodeExpr* const parentp = VN_CAST(handlep->backp(), NodeExpr);
                handlep = parentp && selFromp(parentp) == handlep ? parentp : nullptr;
            }
            if (!handlep && !dvsHandleClassp(exprp->dtypep())) return;  // Not of handles
            if (!handlep || !handlePathRootp(handlep) || readsVar(handlep, loopVarps)) {
                ok = false;
                return;
            }
            handleps.push_back(handlep);
        });
        if (!ok) return nullptr;
        // Only the outermost: a handle selected through another is in it
        std::vector<AstNodeExpr*> outers;
        for (AstNodeExpr* const handlep : handleps) {
            bool inner = false;
            for (AstNodeExpr* const otherp : handleps) {
                if (otherp == handlep) continue;
                for (AstNode* np = handlep->backp(); np && !inner; np = np->backp()) {
                    inner = np == otherp;
                    if (VN_IS(np, NodeConstraintItem)) break;
                }
            }
            if (!inner && std::find(outers.begin(), outers.end(), handlep) == outers.end()) {
                outers.push_back(handlep);
            }
        }
        for (AstNodeExpr* const handlep : outers) {
            AstNodeExpr* indexp = nullptr;
            for (AstNodeExpr* np = handlep; np;) {
                if (AstNodeExpr* const fromp = selFromp(np, &indexp)) {
                    if (indexp->user1()) return nullptr;  // A random index
                    np = fromp;
                } else if (AstMemberRef* const selp = VN_CAST(np, MemberRef)) {
                    np = selp->fromp();
                } else {
                    np = nullptr;
                }
            }
        }
        // Iterated over a key queue if the body reads no object
        if (outers.empty() && loopVars(chain.back()).empty()) return nullptr;
        FileLine* const flp = nodep->fileline();
        AstVar* const rootp = handlePathRootp(nodep->headerp()->fromp());
        // The loop index of the new 'foreach'
        AstVar* const indexp = loopVars(nodep).front()->cloneTree(false);
        indexp->name("__Vdvs_k" + std::to_string(m_hiddenCount++));
        if (indexp->childDTypep()) indexp->childDTypep()->unlinkFrBack()->deleteTree();
        indexp->dtypep(nodep->findIntDType());
        // A hidden queue per object read, the same for the same path
        struct Queue final {
            AstNodeExpr* exprp;  // The path, in the body
            AstVar* varp;  // The queue
        };
        std::vector<Queue> queues;
        std::map<AstNodeExpr*, AstVar*> queueOf;
        for (AstNodeExpr* const handlep : outers) {
            AstVar* varp = nullptr;
            for (const Queue& queue : queues) {
                if (queue.exprp->sameTree(handlep)) varp = queue.varp;
            }
            if (!varp) {
                varp = newHiddenMemberp(classp, flp, "hqueue",
                                        newQueueDTypep(flp, handlep->dtypep()));
                dvsAddHiddenSlot(varp);
                varp->user1(rootp->user1());  // Its rand_mode()
                queues.push_back({handlep, varp});
            }
            queueOf[handlep] = varp;
        }
        // A key queue per loop variable read otherwise
        std::map<const AstVar*, AstVar*> keyOf;
        std::vector<std::pair<AstVar*, AstVar*>> keys;  // Loop variable, its queue
        const auto keyQueuep = [&](AstVar* varp) {
            AstVar*& keypr = keyOf[varp];
            if (!keypr) {
                keypr
                    = newHiddenMemberp(classp, flp, "hkeys", newQueueDTypep(flp, varp->dtypep()));
                keys.emplace_back(varp, keypr);
            }
            return keypr;
        };
        // The new body: each object its queue's element, each loop variable its key's
        for (AstNodeExpr* const handlep : outers) {
            AstVar* const queuep = queueOf.at(handlep);
            AstCMethodHard* const atp = new AstCMethodHard{
                handlep->fileline(), new AstVarRef{flp, classp, queuep, VAccess::READ},
                VCMethod::ARRAY_AT, new AstVarRef{flp, indexp, VAccess::READ}};
            atp->dtypep(handlep->dtypep());
            atp->fromp()->user1(true);  // As a slot array: its elements' objects are solved
            atp->user1(true);
            handlep->replaceWith(atp);
            // The path is kept with its queue, for its statements; another copy is deleted
            bool kept = false;
            for (const Queue& queue : queues) kept = kept || queue.exprp == handlep;
            if (!kept) pushDeletep(handlep);
        }
        std::vector<AstNodeVarRef*> keyRefps;
        bodyp->foreachAndNext([&](AstNodeVarRef* refp) {
            if (chainVarps.count(refp->varp())) keyRefps.push_back(refp);
        });
        for (AstNodeVarRef* const refp : keyRefps) {
            AstVar* const varp = refp->varp();
            AstCMethodHard* const atp = new AstCMethodHard{
                refp->fileline(), new AstVarRef{flp, classp, keyQueuep(varp), VAccess::READ},
                VCMethod::ARRAY_AT, new AstVarRef{flp, indexp, VAccess::READ}};
            atp->dtypep(varp->dtypep());
            refp->replaceWith(atp);
            VL_DO_DANGLING(pushDeletep(refp), refp);
        }
        // Over the first hidden queue, or with none a key queue
        AstVar* domainp;
        if (!queues.empty()) {
            domainp = queues.front().varp;
        } else {
            domainp = keyQueuep(loopVars(chain.back()).front());
        }
        // The statements that set the queues, the paths and loop variables read through
        // the loops of the statements
        AstNodeStmt* fillsp = nullptr;
        for (const Queue& queue : queues) {
            AstCMethodHard* const clearp = new AstCMethodHard{
                flp, new AstVarRef{flp, classp, queue.varp, VAccess::WRITE}, VCMethod::DYN_CLEAR};
            clearp->dtypeSetVoid();
            fillsp = AstNode::addNext(fillsp, clearp->makeStmt());
        }
        for (const auto& key : keys) {
            AstCMethodHard* const clearp = new AstCMethodHard{
                flp, new AstVarRef{flp, classp, key.second, VAccess::WRITE}, VCMethod::DYN_CLEAR};
            clearp->dtypeSetVoid();
            fillsp = AstNode::addNext(fillsp, clearp->makeStmt());
        }
        std::map<const AstVar*, AstVar*> varMap;
        AstNodeStmt* const loopsp = newChainLoopsp(chain, 0, varMap, [&]() {
            AstNodeStmt* stmtsp = nullptr;
            for (const Queue& queue : queues) {
                AstVar* const queuep = queue.varp;
                stmtsp = AstNode::addNext(
                    stmtsp,
                    newNullSafep(newMappedp(queue.exprp, varMap), [&](AstNodeExpr* valuep) {
                        AstCMethodHard* const pushp = new AstCMethodHard{
                            flp, new AstVarRef{flp, classp, queuep, VAccess::WRITE},
                            VCMethod::ARRAY_PUSH_BACK, valuep};
                        pushp->dtypeSetVoid();
                        return pushp->makeStmt();
                    }));
            }
            for (const auto& key : keys) {
                AstCMethodHard* const pushp = new AstCMethodHard{
                    flp, new AstVarRef{flp, classp, key.second, VAccess::WRITE},
                    VCMethod::ARRAY_PUSH_BACK,
                    new AstVarRef{flp, varMap.at(key.first), VAccess::READ}};
                pushp->dtypeSetVoid();
                stmtsp = AstNode::addNext(stmtsp, pushp->makeStmt());
            }
            return stmtsp;
        });
        // In a block, whose variables V3Begin moves to the method
        fillsp = AstNode::addNext(fillsp,
                                  new AstBegin{flp, "__Vdvs_" + domainp->name(), loopsp, true});
        addHiddenFill(constrp, fillsp);
        // The paths moved into the statements; the 'foreach'es replaced
        for (const Queue& queue : queues) pushDeletep(queue.exprp);
        AstNode* const newBodyp = bodyp->unlinkFrBackWithNext();
        AstConstraintForeach* const newp = new AstConstraintForeach{
            flp,
            new AstForeachHeader{flp, new AstVarRef{flp, classp, domainp, VAccess::READ}, indexp},
            VN_AS(newBodyp, NodeConstraintItem), nodep->isSoft()};
        newp->headerp()->fromp()->user1(!queues.empty());
        nodep->replaceWith(newp);
        VL_DO_DANGLING(pushDeletep(nodep), nodep);
        return newp;
    }

    // A class handle, or a fixed-size unpacked array of them (a dynamic array of them is a
    // random variable: its size)
    static bool isHandle(const AstNode* nodep) {
        return dvsHandleClassp(nodep->dtypep()) && !dvsIsSlotArray(nodep->dtypep());
    }
    // Set AstNodeExpr::user1() on the expressions that depend on a random variable. The marks
    // of RandomizeMarkVisitor predate the capture of the caller's variables, which made a
    // random member of the caller '__Vthis.member', a state value; only the marks of the
    // variable references, and of members of random objects, are kept. A class handle is
    // a state value: the objects solved are those the handles hold at the call.
    bool markRandDependent(AstNode* nodep) {
        if (m_stateCallps.count(nodep)) {
            nodep->user1(false);
            return false;
        }
        bool dependent = false;
        for (AstNode* const childp :
             {nodep->op1p(), nodep->op2p(), nodep->op3p(), nodep->op4p()}) {
            for (AstNode* itemp = childp; itemp; itemp = itemp->nextp()) {
                dependent |= markRandDependent(itemp);
            }
        }
        if (VN_IS(nodep, Arg)) return dependent;  // Of a function call
        if (!VN_IS(nodep, NodeExpr)) return false;
        if (VN_IS(nodep, AssocSel) && VN_IS(nodep->dtypep()->skipRefp(), ClassRefDType)) {
            // An object of an associative array, whose size is not random
            dependent = false;
        } else if (VN_IS(nodep, NodeVarRef)) {
            dependent = nodep->user1() && !isHandle(nodep);
        } else if (const AstMemberRef* const selp = VN_CAST(nodep, MemberRef)) {
            // A random member of a random object, or of the 'item' of a reduction, or of an
            // object reached through rand handles of this one
            dependent = selp->user1() && !isHandle(nodep)
                        && (dependent || VN_IS(selp->fromp(), LambdaArgRef)
                            || dvsIsSlotPath(selp->fromp()));
        }
        nodep->user1(dependent);
        return dependent;
    }

public:
    // V3SolverLowering
    void prepareClass(AstClass*) override {}
    void startClass(AstClass*) override {}
    void lowerConstraintMethod(AstNodeModule*, AstConstraint*, AstCMethodHard*) override {}
    AstNodeExpr* lowerClassRandomize(AstClass* classp, AstFunc* randomizep, AstVar*) override {
        FileLine* const flp = classp->fileline();
        const bool hasSlots = !dvsSlots(classp).empty();
        AstTask* const taskp = hasPart(classp) ? makePartTask(classp, hasSlots) : nullptr;
        // The solver owns the variables it solves, __VBasicRand (emitted next) the others
        if (!hasSlots) return newResultp(classSite(classp, flp, false), randomizep, true);
        if (!taskp) return new AstConst{flp, AstConst::BitFalseErroring{}};
        // The parts of the objects reached from this one, solved together
        return newPartsSolvep(flp, classp, randomizep, taskp, nullptr);
    }
    // The solve of the parts sets all the objects' exports: __VBasicRand, which may reach a
    // sub-object constrained only by its holder's actual class, must not follow it
    bool basicRandomizeFirst(const AstClass* classp) const override {
        return !dvsSlots(classp).empty();
    }
    void addAfterClassSolve(AstClass*, AstFunc*) override {}
    void lowerInlineRandomize(AstNodeFTaskRef* nodep, AstClass* classp, AstFunc* randomizeFuncp,
                              AstNode* capturedTreep, const AstVar* thisVarp,
                              AstNodeExpr* basicRandomizeCallp) override {
        const AstMethodCall* const callp = VN_CAST(nodep, MethodCall);
        if (thisVarp && (!callp || VN_IS(callp->fromp(), ThisRef))) {
            capturedTreep = ownRandMembers(capturedTreep, thisVarp);
        }
        foldIsUnbounded(capturedTreep);
        foldLocatorSize(capturedTreep);
        unrollReductions(capturedTreep);
        inlineFuncs(capturedTreep);
        for (AstNode* itemp = capturedTreep; itemp; itemp = itemp->nextp()) {
            markRandDependent(itemp);
        }
        FileLine* const flp = nodep->fileline();
        AstNodeExpr* resultp;
        if (hasSitePart(classp) && hasVirtualSite(classp)) {
            resultp = newVirtualSiteResultp(flp, classp, randomizeFuncp, capturedTreep);
        } else if (hasSitePart(classp)) {
            resultp = newSitePartResultp(flp, classp, randomizeFuncp, capturedTreep);
        } else {
            DvsSite site = classSite(classp, flp, false);
            site.blocks.push_back({capturedTreep, nullptr, 0});
            resultp = newResultp(site, randomizeFuncp, false);
        }
        // __VBasicRand of the class has been emitted already, and randomizes the variables
        // that only the inline constraints name: it is called first, and the solver then
        // overrides the variables it solves
        AstVar* const retVarp = randomizeFuncp->fvarp();
        randomizeFuncp->addStmtsp(new AstAssign{flp, new AstVarRef{flp, retVarp, VAccess::WRITE},
                                                new AstAnd{flp, basicRandomizeCallp, resultp}});
        pushDeletep(capturedTreep);
    }
    AstNodeExpr* lowerStdRandomizeWith(AstNodeFTaskRef* nodep, AstFunc* randomizeFuncp,
                                       AstNode* capturedTreep, AstVar* stdrandp) override {
        // The random variables are the arguments, the function's references to them
        for (AstNode* declp = randomizeFuncp->declsp(); declp; declp = declp->nextp()) {
            AstVar* const varp = VN_CAST(declp, Var);
            if (varp && varp->isStdRandomizeArg()) varp->rand(VRandAttr::RAND);
        }
        foldIsUnbounded(capturedTreep);
        foldLocatorSize(capturedTreep);
        unrollReductions(capturedTreep);
        inlineFuncs(capturedTreep);
        for (AstNode* itemp = capturedTreep; itemp; itemp = itemp->nextp()) {
            markRandDependent(itemp);
        }
        DvsSite site{nullptr, nodep->fileline(), {{capturedTreep, nullptr, 0}}, false};
        site.stdrandp = stdrandp;
        pushDeletep(capturedTreep);
        return newResultp(site, randomizeFuncp, false);
    }
    AstNodeExpr* lowerCheckOnly(AstClass* classp, AstFunc* funcp) override {
        // A class with rand class handles is refused by the front end
        if (extendedWithConstraints(classp)) {
            classp->v3error("Unsupported: randomize(null) on a handle of a class that a class"
                            " with constraints extends"
                            << dvsUnsupportedWith());
            return new AstConst{classp->fileline(), AstConst::BitFalseErroring{}};
        }
        return newResultp(classSite(classp, classp->fileline(), true), funcp, false);
    }
};

//######################################################################
// Back-end

class V3SolverDvs final : public V3SolverBackend {
public:
    std::string runtimeHeader() const override { return "verilated_solver_dvs.h"; }
    std::vector<std::string> runtimeCppFiles() const override {
        return {"verilated_random.cpp", "verilated_solver_dvs.cpp"};
    }
    std::vector<std::string> runtimeCFlags() const override {
        return {"-I$(DV_SOLVE_ROOT)/include", "-DDVS_STATIC"};
    }
    std::vector<std::string> runtimeLdLibs() const override { return {DV_SOLVE_RUNTIME_LDLIBS}; }
    std::vector<std::pair<std::string, std::string>> runtimeMakeVars() const override {
        return {{"DV_SOLVE_ROOT", V3Options::getenvDV_SOLVE_ROOT()}};
    }
    std::unique_ptr<V3SolverLowering> newLowering(VMemberMap& memberMap,
                                                  V3UniqueNames& uniqueNames,
                                                  const RandModeVars& modeVars,
                                                  VNDeleter& deleter) const override {
        return std::unique_ptr<V3SolverLowering>{
            new SolverDvsLowering{memberMap, uniqueNames, modeVars, deleter}};
    }
};

V3SolverBackend* newV3SolverDvs() { return new V3SolverDvs; }

uint32_t dvSolveFormatVersion() { return DVS_PROBLEM_FORMAT_VERSION; }

#else

uint32_t dvSolveFormatVersion() { return 0; }

#endif  // HAVE_DV_SOLVE

std::string dvsUnsupportedWith() {
    if (v3Global.opt.solverBackendSet()) return " with --solver-dvs";
    return " with --solver-dvs (the default back-end; use --solver-smt)";
}
