#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_dvs_solver_stats.v'
# Same as t_dvs_solver_stats, on the SMT back-end
test.verilator_flags3 += ['--solver-smt']

if not test.have_solver:
    test.skip("No constraint solver installed")

test.compile(verilator_flags2=['--binary'])

stats_file = test.obj_dir + "/solver_stats.txt"

test.execute(all_run_flags=[
    '+verilator+wno+unsatconstr+1', '+verilator+seed+5', '+verilator+solver+stats+' + stats_file
])

test.file_grep(stats_file, r'^# Verilator solver statistics: Verilator \S+.*, seed 5$')
test.file_grep(stats_file, r'^# +site +solver +calls +ok +unsat +fail +total_ms +max_ms +objs +vars'
               r' +arrays +cons +bytes$')
# An SMT row is keyed by the first constraint of the problem: the class and the inline
# sites of Item share c_ab's; Holder's starts with the clone of Leaf's c_a
# calls ok unsat fail, then total_ms max_ms, then objs vars arrays cons bytes
sizes = r' +[\d.]+ +[\d.]+ +1 +2 +0 +2 +[1-9]\d*$'
test.file_grep(stats_file, r'^t/t_dvs_solver_stats.v:13 +smt +15 +12 +3 +0' + sizes)
test.file_grep(stats_file, r'^t/t_dvs_solver_stats.v:18 +smt +4 +4 +0 +0' + sizes)

test.passes()
