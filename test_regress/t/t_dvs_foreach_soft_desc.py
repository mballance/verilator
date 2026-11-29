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
test.file_grep_any(cpps, r'\(flags explicit soft-iter\)')
# Fixed-size arrays with a descending dimension are problem arrays, soft
# constraints in their 'foreach' included
for name in ['d', 'm', 'e', 'u']:
    test.file_grep_any(cpps, r'\(array ' + name + r' u\d+')

test.passes()
