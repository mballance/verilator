#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_constraint_index_oob.v'
# Tests the SMT back-end specifically
test.verilator_flags3 += ['--solver-smt']

if not test.have_solver:
    test.skip("No constraint solver installed")

# Out-of-bounds reads in constraints give 0 (IEEE 1800-2023 18.5.8.1, 7.4.5)
test.compile(verilator_flags2=['--binary', '-Wno-WIDTH'])

test.execute()

test.passes()
