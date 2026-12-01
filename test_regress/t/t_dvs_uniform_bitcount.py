#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap
import randomize_uniform_common

test.scenarios('vlt')
test.top_filename = 't/t_randomize_uniform_bitcount.v'

if not test.have_dv_solve:
    test.skip("Verilator not configured with dv-solve")
if test.have_dv_solve_default:
    test.skip("dv-solve is the default solver, so t_randomize_uniform_bitcount runs on it")

# The default of each compile() of randomize_uniform_common.run()
test.verilator_flags2 = ['--solver-dvs']

SOLUTIONS = [i for i in range(256) if bin(i).count('1') == 4]  # C(8,4) = 70

randomize_uniform_common.run(test, SOLUTIONS, r'\d+', key=int)
