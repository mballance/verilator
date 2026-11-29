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

# Each array is a problem array, each 'foreach' one dv-solve foreach
cpps = test.glob_some(test.obj_dir + "/*.cpp")
for name in ['up', 'n', 'dn', 'r', 'g', 'h', 'v', 'x', 'y', 's', 'u', 'e']:
    test.file_grep_any(cpps, r'\(array ' + name + r' [us]\d+\)')
    test.file_grep_any(cpps, r'vlDvsFixed(<\d+ULL>)?\(this->__PVT__' + name + r'\)')
# A descending dimension: its leaves from the end of its storage
test.file_grep_any(cpps, r'vlDvsFixed<1ULL>\(this->__PVT__r\)')
test.file_grep_any(cpps, r'\(foreach x 0\\n')
test.file_grep_any(cpps, r'\(foreach y 1\\n')
test.file_grep_any(cpps, r'\(unique \(elems u\)\)')
test.file_grep_any(cpps, r'\(before \(\[\] up 32\'sd0\) t\)')
for cpp in cpps:
    test.file_grep_not(cpp, r'\|up\[0\]\|')

test.file_grep(test.obj_dir + '/vlt_sim.log',
               r'%Warning-UNSATCONSTR: t/t_dvs_foreach_fixed.v:\d+: Unsatisfied constraints in')
test.file_grep_count(test.obj_dir + '/vlt_sim.log', r"up\[i\] inside \{\[1 : lim\]\};'", 1)

test.passes()
