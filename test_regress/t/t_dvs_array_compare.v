// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// '==' and '!=' of whole fixed-size unpacked arrays, at constant and random indices, with
// --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Compare;
  rand bit [7:0] a[3];
  rand bit [7:0] b[3];
  rand bit [7:0] rows[4][3];
  rand bit [1:0] r;
  rand bit [7:0] c[2];
  bit [7:0] fixed[2] = '{8'h12, 8'h34};
  rand bit [69:0] w[2];  // Wider than 64 bits
  rand bit [69:0] v[2];
  rand bit [3:0] n[2];
  constraint c_ab {
    foreach (a[i]) a[i] inside {[0 : 3]};
    a == b;
  }
  constraint c_rows {
    foreach (rows[i, j]) rows[i][j] == i * 16 + j;
    rows[r] == b;  // A random row
  }
  constraint c_fixed {c == fixed;}
  constraint c_wide {
    w[0] == 70'h3f_0000_0000_0000_0001;
    w[1] == 5;
    v == w;
  }
  constraint c_neq {
    foreach (n[i]) n[i] < 2;
    n != '{0, 0};
    n != '{1, 1};
  }
endclass

module t;
  initial begin
    automatic Compare c = new;
    automatic int rowsSeen = 0;
    repeat (20) begin
      `check(c.randomize() == 1);
      `check(c.a == c.b);
      `check(c.rows[c.r] == c.b);
      `check(c.b[1] == c.b[0] + 1);
      `check(c.c == c.fixed);
      `check(c.v == c.w);
      `check(c.n[0] != c.n[1]);
      rowsSeen |= 1 << c.r;
    end
    `check(rowsSeen == 1);  // Rows other than 0 hold values above 3
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
