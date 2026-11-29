// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Constraints in a 'foreach' over a dynamic array or queue whose size the
// solver sets apply on every randomize() call, the first one included: the
// size is solved first (IEEE 1800-2023 18.5.8.1), then the loop iterates the
// elements (18.5.8.1, 12.7.3). Bodies that name no element: soft constraints
// (18.5.13.1, a later iteration's win), hard ones, and a fixed-size array
// nested in the loop; and a size that changes between calls

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Dyn;
  rand int q[];
  rand int xq;
  rand bit [7:0] q2[];
  rand int x2, y2;
  rand int u[$];
  rand int hu;
  rand bit [7:0] r[];
  rand bit [3:0] n2[2];
  rand int xr;
  int len;
  rand int s[];
  rand int xs;
  constraint c_size {
    q.size() == 4;
    q2.size() == 2;
    u.size() == 3;
    r.size() == 3;
    s.size() == len;
  }
  // Soft: the last iteration's wins, xq == 3
  constraint c_x {foreach (q[i]) soft xq == i;}
  // By iteration, then by order in the body: 'soft x2 == 1' (iteration 1) wins
  // over 'soft y2 == 0' (iteration 0), so y2 is neither 0 nor 1
  constraint c_xy {
    foreach (q2[i]) {
      soft x2 == i;
      soft y2 == i;
    }
    y2 != 1;
    y2 == 0 -> x2 != 1;
  }
  // Hard, naming no element: hu > 2, hu < 4
  constraint c_hu {
    foreach (u[i]) hu > i;
    hu < 4;
  }
  // A fixed-size array nested in the loop: xr == 102 (see t_dvs_foreach_soft)
  constraint c_n {
    foreach (r[i]) {
      soft xr == 100 + i;
      foreach (n2[j]) soft xr == 10 * i + j;
      soft xr == 200 + i;
    }
    xr < 200;
    xr != 21;
    xr != 20;
  }
  // The size from a state variable: xs == len - 1
  constraint c_s {foreach (s[i]) soft xs == i;}
endclass

module t;
  initial begin
    Dyn d;
    d = new;
    for (int n = 0; n < 5; ++n) begin
      d.len = 2 + n;
      `check(d.randomize() == 1);
      `check(d.q.size() == 4 && d.xq == 3);
      `check(d.q2.size() == 2 && d.x2 == 1 && d.y2 != 0 && d.y2 != 1);
      `check(d.u.size() == 3 && d.hu == 3);
      `check(d.r.size() == 3 && d.xr == 102);
      `check(d.s.size() == 2 + n && d.xs == 1 + n);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
