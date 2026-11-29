// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Soft constraints in a 'foreach' over arrays with a descending dimension, with
// --solver-dvs: the iterations go from the left index to the right one (IEEE
// 1800-2023 12.7.3), and a later iteration's have a higher priority
// (18.5.13.1). Over nested arrays (a fixed-size dimension of queues, or queues
// of fixed-size arrays) and folded fixed-size arrays; with the reads of their
// elements, indices and rows that do not depend on the order

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Nest;
  rand int q[2:0][$];  // Rows of 2
  rand int x;
  rand int x2, y2;
  rand int qr[2:0][$];  // Rows of 1, 2, 3
  rand int xr;
  rand int p[$][1:0];  // A queue of 2 rows
  rand int xp;
  // i: 2, 1, 0; j: 0, 1. Last: i 0, j 1
  constraint c_x {foreach (q[i, j]) soft x == 10 * i + j;}
  constraint c_q {foreach (q[i, j]) q[i][j] == 10 * i + j;}
  // By iteration, then by order in the body: the last iteration's 'soft x2 == 1'
  // wins over 'soft y2 == 10' (the iteration before), so y2 is neither 1 nor 10
  constraint c_xy {
    foreach (q[i, j]) {
      soft x2 == 10 * i + j;
      soft y2 == 10 * i + j;
    }
    y2 != 1;
    y2 == 10 -> x2 != 1;
  }
  // Over the rows: i 2, 1, 0. The size of a row is a state value
  // verilator lint_off CONSTRAINTIGN
  constraint c_xr {foreach (qr[i]) soft xr == 10 * i + qr[i].size();}
  // verilator lint_on CONSTRAINTIGN
  constraint c_qr {
    foreach (qr[i, j]) qr[i][j] == 100 * i + j;
    qr[2][1] == 201;
  }
  // i: 0, 1; j: 1, 0. Last: i 1, j 0
  constraint c_xp {foreach (p[i, j]) soft xp == 10 * i + j;}
  constraint c_p {foreach (p[i, j]) p[i][j] == 10 * i + j;}
endclass

// Folded fixed-size arrays with a descending dimension
class Fixed;
  rand bit [7:0] d[3:0];
  rand int xd;
  rand bit [7:0] m[1:0][0:2];
  rand int xm;
  rand bit [7:0] e[3:1];
  rand bit [1:0] k;  // A random index
  rand bit [7:0] ek;
  rand bit [7:0] u[2:0];
  rand bit [7:0] t;
  int sum;
  constraint c_d {
    foreach (d[i]) {  // i: 3, 2, 1, 0
      d[i] == 3 * i + 1;
      soft xd == i;
    }
  }
  constraint c_m {
    foreach (m[i, j]) {  // Last: i 0, j 2
      m[i][j] == 10 * i + j;
      soft xm == 10 * i + j;
    }
  }
  constraint c_e {
    // e[0] is out of range, so 0
    foreach (e[i]) e[i] == e[i - 1] + 1;
    ek == e[k];
    k == 2;
  }
  constraint c_u {
    unique {u};
    foreach (u[i]) u[i] < 3;
    u.sum() with (item.index * item) == 8'(sum);
  }
  constraint c_t {
    t == d[2] + e[3];
    solve e[3] before t;
  }
endclass

module t;
  initial begin
    Nest n;
    Fixed f;
    n = new;
    f = new;
    for (int i = 0; i < 3; ++i) begin
      n.q[i] = '{0, 0};
      n.qr[i] = '{};
      for (int j = 0; j <= i; ++j) n.qr[i].push_back(0);
    end
    n.p = '{'{0, 0}, '{0, 0}};
    repeat (20) begin
      `check(n.randomize() == 1);
      `check(n.x == 1);
      `check(n.x2 == 1 && n.y2 != 1 && n.y2 != 10);
      `check(n.xr == 1);
      `check(n.xp == 10);
      for (int i = 0; i < 3; ++i) begin
        `check(n.q[i].size() == 2);
        `check(n.qr[i].size() == i + 1);
        for (int j = 0; j < 2; ++j) `check(n.q[i][j] == 10 * i + j);
        for (int j = 0; j <= i; ++j) `check(n.qr[i][j] == 100 * i + j);
      end
      for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) `check(n.p[i][j] == 10 * i + j);

      // u[i] * i over the storage order: u is a permutation of 0..2, with
      // (item.index * item) summing to 5 only for u[0] 0, u[1] 1, u[2] 2
      f.sum = 5;
      `check(f.randomize() == 1);
      for (int i = 0; i < 4; ++i) `check(f.d[i] == 3 * i + 1);
      `check(f.xd == 0);
      for (int i = 0; i < 2; ++i) for (int j = 0; j < 3; ++j) `check(f.m[i][j] == 10 * i + j);
      `check(f.xm == 2);
      `check(f.e[3] == 3 && f.e[2] == 2 && f.e[1] == 1);
      `check(f.ek == 2);
      `check(f.u[0] == 0 && f.u[1] == 1 && f.u[2] == 2);
      `check(f.t == 8'(f.d[2] + f.e[3]));
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
