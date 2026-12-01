#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import glob
import re

import vltest_bootstrap

test.scenarios('vlt')

if not test.have_solver:
    test.skip("No constraint solver installed")

test.compile(verilator_flags2=['--binary'])

test.execute()

if test.have_dv_solve_default:
    # Only Instr, Fam, Leaf1Sub, LeafR and LeafO solve the site: the others inherit
    # the method of the class they extend
    count = 0
    for filename in glob.glob(test.obj_dir + "/*.h"):
        count += len(re.findall(r'__Vdvs___Vrandwith\w*\(', test.file_contents(filename)))
    if count != 5:
        test.error("Expected 5 classes to solve the inline site, got " + str(count))

test.passes()
