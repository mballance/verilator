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

# Out-of-bounds reads give the default, writes do nothing (IEEE 1800-2023 7.4.5)
test.compile(verilator_flags2=['--binary', '-Wno-SELRANGE', '-Wno-WIDTH'])

test.execute()

test.passes()
