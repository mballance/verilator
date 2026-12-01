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

if not test.have_dv_solve:
    test.skip("Verilator not configured with dv-solve")

test.compile(verilator_flags2=['--binary', '--solver-dvs', '--stats'])

stats_file = test.obj_dir + "/solver_stats.txt"

test.execute(all_run_flags=[
    '+verilator+wno+unsatconstr+1', '+verilator+seed+5', '+verilator+solver+stats+' + stats_file
])

test.file_grep(stats_file, r'^# Verilator solver statistics: Verilator \S+.*, seed 5$')
test.file_grep(stats_file, r'^# +site +solver +calls +ok +unsat +fail +total_ms +max_ms +objs +vars'
               r' +arrays +cons +bytes$')


def check_row(line, calls, ok, unsat, fail, objs, nvars, arrays, cons):
    # site solver calls ok unsat fail total_ms max_ms objs vars arrays cons bytes
    groups = test.file_grep(
        stats_file, r'^t/t_dvs_solver_stats.v:' + str(line) + r' +dvs' +
        r' +(\d+) +(\d+) +(\d+) +(\d+) +[\d.]+ +[\d.]+ +(\d+) +(\d+) +(\d+) +(\d+) +[1-9]\d*$')
    exp = tuple(str(n) for n in (calls, ok, unsat, fail, objs, nvars, arrays, cons))
    if groups is not None and groups != exp:
        test.error("Row of line " + str(line) + ": got " + str(groups) + " expected " + str(exp))


check_row(10, 10, 10, 0, 0, 1, 2, 0, 1)  # The class site
check_row(43, 2, 2, 0, 0, 1, 2, 0, 2)  # The inline sites
check_row(47, 3, 0, 3, 0, 1, 2, 0, 2)
check_row(21, 4, 4, 0, 0, 2, 3, 0, 2)  # The solve across objects

test.file_grep(test.stats, r'Randomize, dv-solve problem text bytes\s+(\d+)')

test.passes()
