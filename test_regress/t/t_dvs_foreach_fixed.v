// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Fixed-size arrays as dv-solve problem arrays, their 'foreach' folded, with --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef enum bit [2:0] {
  A = 1,
  B = 2,
  C = 5
} e_t;

class Fold;
  rand bit [7:0] up[5];  // Strictly increasing
  rand bit [7:0] n[3];  // n[i] == n[i-1] + 1: n[-1] is out of range, reads 0
  rand bit [7:0] dn[3];  // dn[i] > dn[i+1]: dn[3] is out of range, reads 0
  rand bit [7:0] r[4:2];  // Descending range, from 2
  rand bit [3:0] g[2][3];  // 2-D, at the loop variables
  rand bit [3:0] h[3][2];  // 2-D, a loop variable and a constant index
  rand bit [7:0] v[5];
  rand bit [2:0] k;  // A random index
  rand bit [2:0] z;  // Out of range, or the element that is 0
  rand bit [3:0] x[3];
  rand bit [3:0] y[2];  // A 'foreach' in a 'foreach'
  rand bit [7:0] s[4];
  rand bit [2:0] u[4];  // 'unique' of the whole array
  rand e_t e[3];  // Enum leaves
  rand bit [7:0] t;
  int lim = 40;  // Read before the call
  constraint c_up {
    foreach (up[i]) {
      up[i] inside {[1 : lim]};
      i > 0 -> up[i] > up[i-1];
    }
  }
  constraint c_n {foreach (n[i]) n[i] == n[i-1] + 1;}
  constraint c_dn {foreach (dn[i]) dn[i] > dn[i+1];}
  constraint c_r {foreach (r[q]) r[q] == q * 2;}
  constraint c_g {foreach (g[i, j]) g[i][j] == i * 3 + j;}
  constraint c_h {
    foreach (h[i, j]) h[i][j] == h[i][0] + j;
    h[0][0] == 1;
    h[1][0] == 4;
    h[2][0] == 7;
  }
  constraint c_v {
    foreach (v[i]) v[i] == i * 10;
    v[k] == 30;
    v[z] == 0;
    z != 0;
  }
  constraint c_xy {
    foreach (x[i]) x[i] inside {[1 : 4]};
    foreach (y[j]) y[j] inside {[1 : 4]};
    foreach (x[i]) foreach (y[j]) x[i] != y[j];
  }
  constraint c_s {
    foreach (s[i]) s[i] < 10;
    s.sum() with (item.index < 2 ? int'(item) : 0) == 15;
  }
  constraint c_u {unique {u};}
  constraint c_e {foreach (e[i]) e[i] != A;}
  constraint c_t {
    t inside {up};
    solve up[0] before t;
  }
endclass

module t;
  initial begin
    Fold o;
    int seen;
    o = new;
    repeat (50) begin
      `check(o.randomize() == 1);
      for (int i = 0; i < 5; ++i) `check(o.up[i] >= 1 && o.up[i] <= 40);
      for (int i = 1; i < 5; ++i) `check(o.up[i] > o.up[i-1]);
      `check(o.n[0] == 1 && o.n[1] == 2 && o.n[2] == 3);
      `check(o.dn[0] > o.dn[1] && o.dn[1] > o.dn[2] && o.dn[2] > 0);
      for (int q = 2; q <= 4; ++q) `check(o.r[q] == q * 2);
      for (int i = 0; i < 2; ++i) for (int j = 0; j < 3; ++j) `check(o.g[i][j] == i * 3 + j);
      for (int i = 0; i < 3; ++i) for (int j = 0; j < 2; ++j) `check(o.h[i][j] == 3 * i + 1 + j);
      for (int i = 0; i < 5; ++i) `check(o.v[i] == i * 10);
      `check(o.k == 3);
      `check(o.z >= 5);
      foreach (o.x[i]) foreach (o.y[j]) `check(o.x[i] != o.y[j]);
      `check(o.s[0] + o.s[1] == 15);
      for (int i = 0; i < 4; ++i) for (int j = 0; j < i; ++j) `check(o.u[i] != o.u[j]);
      for (int i = 0; i < 3; ++i) `check(o.e[i] inside {B, C});
      `check(o.t inside {o.up[0], o.up[1], o.up[2], o.up[3], o.up[4]});
      if (o.s[2] != o.s[3]) ++seen;
    end
    `check(seen > 30);
    // Unsatisfiable: the folded constraint is listed once
    `check(o.randomize() with {up[4] > lim;} == 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
