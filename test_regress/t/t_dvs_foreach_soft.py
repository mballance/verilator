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

test.compile(verilator_flags2=['--binary', '--solver-dvs', '-Wno-WIDTH'])

test.execute()

cpps = test.glob_some(test.obj_dir + "/*.cpp")
# Soft constraints in a dv-solve foreach: each instance a priority of its own
test.file_grep_any(cpps, r'\(flags explicit soft-iter\)')
# Fixed-size arrays with soft constraints in their 'foreach' are problem arrays
for name in ['a', 'a2', 'n1', 'n2', 'sf', 'ds', 'ds2', 'da']:
    test.file_grep_any(cpps, r'\(array ' + name + r' u\d+')
test.file_grep_any(cpps, r'\(foreach n2 1')
# A descending dimension: a variable per element, in the order of the 'foreach'
for name in ['d', 'm']:
    test.file_grep_any(cpps, r'\(var \|' + name + r'\[1\]\| u\d+\)')
    for cpp in cpps:
        test.file_grep_not(cpp, r'\(array ' + name + r' ')

test.passes()
