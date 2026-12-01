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
test.top_filename = 't/t_randomize_fail_nested_keep.v'
# Same as t_randomize_fail_nested_keep, on the SMT back-end
test.verilator_flags3 += ['--solver-smt']

if not test.have_solver:
    test.skip("No constraint solver installed")
if not test.have_dv_solve_default:
    test.skip("SMT is the default solver, so t_randomize_fail_nested_keep runs on it")

test.compile(verilator_flags2=['--binary'])

test.execute(all_run_flags=['+verilator+wno+unsatconstr+1'])

test.passes()
