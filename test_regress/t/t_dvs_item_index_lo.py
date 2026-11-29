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
test.top_filename = "t/t_constraint_item_index_lo.v"

if not test.have_dv_solve:
    test.skip("Verilator not configured with dv-solve")

test.compile(verilator_flags2=['--binary', '--solver-dvs', '-Wno-WIDTH'])

test.execute()

cpps = test.glob_some(test.obj_dir + "/*.cpp")
# A reduction kept a dv-solve reduce: 'item.index' is the loop index plus the low index
test.file_grep_any(cpps, r"\(\.sum a 0 \(\+ \(idx 0\) 32'sd2\)\)")
test.file_grep_any(cpps, r"\(\.sum n 0 \(\+ \(idx 0\) 32'sd-2\)\)")

test.passes()
