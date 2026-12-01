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
test.top_filename = 't/t_constraint_nested_dyn_array.v'
# Same as t_constraint_nested_dyn_array, on the dvs back-end
test.verilator_flags3 += ['--solver-dvs']

if not test.have_dv_solve:
    test.skip("Verilator not configured with dv-solve")
if test.have_dv_solve_default:
    test.skip("dv-solve is the default solver, so t_constraint_nested_dyn_array runs on it")

test.compile(verilator_flags2=['--binary', '-Wno-WIDTH'])

test.execute()

test.passes()
