// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Nested dynamic arrays and queues that --solver-dvs does not solve

class Unsup;
  rand int q[$][$];
  rand int q3[$][$][$];
  rand int x;
  rand bit [79:0] w[$][$];
  rand int a[1:2][$];
  rand int r[$][$];
  constraint c_some {foreach (q3[i, j]) q3[i][j][0] == 1;}
  constraint c_sum {q[0].sum() == 3;}
  constraint c_inside {x inside {q[1]};}
  constraint c_dist {q[0][0] dist {1 := 1, 2 := 2};}
  constraint c_unique {unique {q[0][0], x};}
  constraint c_before {solve r[0] before x;}
  constraint c_wide {foreach (w[i, j]) w[i][j] != 0;}
  constraint c_lo {foreach (a[i, j]) a[i][j] == 0;}
  constraint c_inner {foreach (q3[i]) q3[i][0].size() == 2;}
  // Through a rand member of the elements of a dynamic array: an array per element
  typedef struct {rand bit [7:0] v[];} rv_t;
  rand rv_t rv[];
  constraint c_rvia {rv[0].v[1] == 1;}
endclass

module t;
  Unsup u;
  initial begin
    u = new;
    void'(u.randomize());
  end
endmodule
