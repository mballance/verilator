// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Fixed-size arrays that stay a variable per element, their 'foreach' unrolled, with
// --solver-dvs: what the folded form does not express as the unrolled one does

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Unroll;
  rand bit [1:0] w[6];  // A 'dist' of several weights in the body
  rand bit [7:0] fa[6];  // Reads w at its loop variable, so unrolled with it
  rand bit [7:0] f[2:0];  // Soft constraints over a descending range: from the left index
  rand bit [3:0] col[2][3];  // A dimension not iterated
  rand bit [3:0] p[3];  // 'unique' of elements
  rand bit [3:0] m[2][2];  // A random row
  rand bit r;
  rand bit [7:0] b[2];  // A packed member of an element in 'solve before'
  rand bit [7:0] y;
  constraint c_w {foreach (w[i]) w[i] dist {0 := 1, 3 := 3};}
  constraint c_fa {foreach (fa[i]) fa[i] == 8'(w[i]) + 8'(i);}
  // verilator lint_off NONSTD
  constraint c_f {soft foreach (f[i]) f[i] == 7;}
  // verilator lint_on NONSTD
  constraint c_f1 {f[1] == 9;}
  constraint c_col {foreach (col[, j]) col[1][j] == j;}
  constraint c_p {
    unique {p[0], p[1], p[2]};
    foreach (p[i]) p[i] < 3;
  }
  constraint c_m {
    foreach (m[i, j]) m[i][j] == i * 2 + j;
    m[r][1] == 3;
  }
  constraint c_b {
    b[0] == y;
    solve b[0][3:0] before y;
  }
endclass

module t;
  initial begin
    Unroll o;
    int wCount[4];
    o = new;
    repeat (100) begin
      `check(o.randomize() == 1);
      for (int i = 0; i < 6; ++i) begin
        `check(o.w[i] inside {0, 3});
        `check(o.fa[i] == o.w[i] + i);
        ++wCount[o.w[i]];
      end
      `check(o.f[0] == 7 && o.f[1] == 9 && o.f[2] == 7);
      for (int j = 0; j < 3; ++j) `check(o.col[1][j] == j);
      `check(o.p[0] != o.p[1] && o.p[0] != o.p[2] && o.p[1] != o.p[2]);
      `check(o.r == 1);
      `check(o.b[0] == o.y);
    end
    // Expected 150 and 450
    `check(wCount[0] > 90 && wCount[0] < 220);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
