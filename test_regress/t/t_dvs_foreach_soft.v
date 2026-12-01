// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Soft constraints in 'foreach' bodies with --solver-dvs: a later iteration's
// have a higher priority (IEEE 1800-2023 18.5.13.1), the iterations going
// from the left index to the right one (12.7.3). Over fixed-size arrays (kept
// a dv-solve foreach) and dynamic arrays, nested, with 'disable soft'

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Fixed;
  rand bit [7:0] a[4];
  rand int x;
  rand bit [7:0] a2[2];
  rand int x2, y2;
  rand bit [3:0] n1[3];
  rand bit [3:0] n2[2];
  rand int xn;
  rand bit [7:0] sf[3];
  // Later iterations win: x == 3
  constraint c_x {foreach (a[i]) soft x == i;}
  // By iteration, then by order in the body: 'soft x2 == 1' (iteration 1) wins over
  // 'soft y2 == 0' (iteration 0), so y2 is neither 0 nor 1
  constraint c_xy {
    foreach (a2[i]) {
      soft x2 == i;
      soft y2 == i;
    }
    y2 != 1;
    y2 == 0 -> x2 != 1;
  }
  // Nested: iteration 2 of n1 holds, from the least important, xn == 102, the
  // instances of n2 (20, 21), then xn == 202
  constraint c_n {
    foreach (n1[i]) {
      soft xn == 100 + i;
      foreach (n2[j]) soft xn == 10 * i + j;
      soft xn == 200 + i;
    }
    xn < 200;
    xn != 21;
    xn != 20;
  }
  // verilator lint_off NONSTD
  constraint c_sf {soft foreach (sf[i]) sf[i] == 7;}
  // verilator lint_on NONSTD
  constraint c_sf1 {sf[1] == 9;}
endclass

class Dyn;
  rand int q[];
  rand int xq;
  rand bit [7:0] q2[];
  rand int x2, y2;
  rand bit [7:0] r[];
  rand bit [3:0] n2[2];
  rand int xr;
  constraint c_size {
    q.size() == 4;
    q2.size() == 2;
    r.size() == 3;
  }
  constraint c_x {foreach (q[i]) soft xq == i;}
  constraint c_xy {
    foreach (q2[i]) {
      soft x2 == i;
      soft y2 == i;
    }
    y2 != 1;
    y2 == 0 -> x2 != 1;
  }
  // A dynamic array around a fixed one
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
endclass

// Descending dimensions: from the left index (a vector unrolled)
class Desc;
  rand bit [7:0] d[3:0];
  rand int xd;
  rand bit [3:0] v;
  rand int xv;
  rand bit [7:0] m[1:0][0:2];
  rand int xm;
  constraint c_d {
    foreach (d[i]) {  // i: 3, 2, 1, 0
      d[i] < 10;
      soft xd == i;
    }
  }
  constraint c_v {foreach (v[i]) soft xv == i;}  // i: 3, 2, 1, 0
  constraint c_m {
    foreach (m[i, j]) {  // last: i 0, j 2
      m[i][j] < 10;
      soft xm == 10 * i + j;
    }
  }
endclass

class Disable;
  rand bit [7:0] ds[4];
  rand bit [7:0] ds2[3];
  rand int xd;
  rand bit [7:0] da[3];
  rand int dq[];
  rand int xq;
  constraint c_size {dq.size() == 3;}
  constraint c1 {
    foreach (ds[i]) soft ds[i] == 5;
    foreach (ds2[i]) soft ds2[i] == 7;
    foreach (da[i]) soft xd == i;
    foreach (dq[i]) soft xq == i;
  }
  constraint c2 {
    disable soft ds;
    disable soft ds2;
    disable soft xd;
    disable soft xq;
  }
  constraint c3 {foreach (ds2[i]) soft ds2[i] == i;}
endclass

module t;
  initial begin
    Fixed f;
    Dyn dy;
    Desc de;
    Disable di;
    int nds, nxd, nxq;
    f = new;
    dy = new;
    de = new;
    di = new;
    repeat (20) begin
      `check(f.randomize() == 1);
      `check(f.x == 3);
      `check(f.x2 == 1 && f.y2 != 0 && f.y2 != 1);
      `check(f.xn == 102);
      `check(f.sf[0] == 7 && f.sf[1] == 9 && f.sf[2] == 7);

      `check(dy.randomize() == 1);
      `check(dy.q.size() == 4 && dy.xq == 3);
      `check(dy.x2 == 1 && dy.y2 != 0 && dy.y2 != 1);
      `check(dy.xr == 102);

      `check(de.randomize() == 1);
      `check(de.xd == 0);
      `check(de.xv == 0);
      `check(de.xm == 2);

      `check(di.randomize() == 1);
      for (int i = 0; i < 3; ++i) `check(di.ds2[i] == i);
      nds += di.ds[0] != 5 ? 1 : 0;
      nxd += di.xd inside {[0 : 2]} ? 0 : 1;
      nxq += di.xq inside {[0 : 2]} ? 0 : 1;
    end
    // Disabled: the values are free
    `check(nds > 15 && nxd > 15 && nxq > 15);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
