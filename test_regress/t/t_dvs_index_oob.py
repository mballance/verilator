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
test.top_filename = 't/t_constraint_index_oob.v'

if not test.have_dv_solve:
    test.skip("Verilator not configured with dv-solve")

# Out-of-bounds reads in constraints give 0 (IEEE 1800-2023 18.5.8.1, 7.4.5)
test.compile(verilator_flags2=['--binary', '--solver-dvs', '-Wno-WIDTH'])

test.execute()

cpps = test.glob_some(test.obj_dir + "/*.cpp")
# The fixed arrays' 'foreach' index is read as all 32 bits, unsigned (so a negative index
# is out of range too), not cut to the 2 or 3 bits that address the array
test.file_grep_any(cpps, r"\(\[\] a \(\[:\] \(\+ \(idx 0\) 32'sd1\) 31 0\)\)")
test.file_grep_any(cpps, r"\(\[\] a \(\[:\] \(- \(idx 0\) 32'sd1\) 31 0\)\)")
test.file_grep_any(cpps, r"\(\[\] b \(\[:\] \(\+ \(idx 0\) 32'sd4\) 31 0\)\)")
for cpp in cpps:
    test.file_grep_not(cpp, r"\(\[:\] \([+-] \(idx 0\) 32'sd[14]\) [12] 0\)")

test.passes()
