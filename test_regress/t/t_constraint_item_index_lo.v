// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// 'item.index' in an array reduction's 'with' clause is the index of the
// element (IEEE 1800-2023 7.12.4), not its offset from the low index, for a
// fixed-size array whose range does not start at 0: ascending, descending
// (12.7.3, the index of each element whatever the order), of vectors, from a
// negative index, and of an array with a rand_mode() bit (18.8; unrolled with
// --solver-dvs). 'item' is the element at that index. A 'foreach' loop
// variable over such an array is the index too (12.7.3)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class C;
  rand int a[2:5];
  rand int b[5:2];
  rand bit [7:0] c[3:6];
  rand int n[-2:1];
  rand int r[2:4];  // rand_mode() is called on it
  rand int sa, sb, sc, sn, sr;
  rand int f[2:5];
  rand int g[5:2];
  constraint c_range {
    foreach (a[i]) a[i] inside {[0 : 9]};
    foreach (b[i]) b[i] inside {[0 : 9]};
    foreach (c[i]) c[i] < 10;
    foreach (n[i]) n[i] inside {[0 : 9]};
    foreach (r[i]) r[i] inside {[0 : 9]};
  }
  // Sums of the indices: 2 + 3 + 4 + 5, -2 - 1 + 0 + 1, and 2 + 3 + 4
  constraint c_sum {
    sa == a.sum() with (int'(item.index));
    sb == b.sum() with (int'(item.index));
    sc == c.sum() with (int'(item.index) * 100);
    sn == n.sum() with (int'(item.index));
    sr == r.sum() with (int'(item.index));
  }
  // The element at an index: 'item' and 'item.index' agree
  constraint c_pick {
    a.sum() with (item.index == 2 ? item : 0) == 7;
    a.sum() with (item.index == 5 ? item : 0) == 4;
    b.sum() with (item.index == 5 ? item : 0) == 8;
    b.sum() with (item.index == 2 ? item : 0) == 1;
    c.sum() with (int'(item.index == 6 ? item : 0)) == 9;
    n.sum() with (int'(item.index) == -2 ? item : 0) == 6;
    r.sum() with (item.index == 3 ? item : 0) == 5;
  }
  // Both 'item' and 'item.index' in each term: 2*a[2] + 3*a[3] + 4*a[4] + 5*a[5]
  rand int wa;
  constraint c_weighted {wa == a.sum() with (int'(item.index) * item);}
  // Loop variables
  constraint c_loop {
    foreach (f[i]) f[i] == 10 * i;
    foreach (g[i]) g[i] == 10 * i + 1;
  }
  // An array as a set of 'inside' (11.4.13): its elements, g[2] the only one left
  rand int xin;
  constraint c_inside {
    xin inside {g};
    xin != 31;
    xin != 41;
    xin != 51;
  }
endclass

module t;
  initial begin
    C o;
    int w;
    o = new;
    o.r.rand_mode(1);
    repeat (5) begin
      `check(o.randomize() == 1);
      `check(o.sa == 14);
      `check(o.sb == 14);
      `check(o.sc == 1800);
      `check(o.sn == -2);
      `check(o.sr == 9);
      `check(o.a[2] == 7);
      `check(o.a[5] == 4);
      `check(o.b[5] == 8);
      `check(o.b[2] == 1);
      `check(o.c[6] == 9);
      `check(o.n[-2] == 6);
      `check(o.r[3] == 5);
      w = 0;
      for (int i = 2; i <= 5; ++i) w += i * o.a[i];
      `check(o.wa == w);
      for (int i = 2; i <= 5; ++i) `check(o.f[i] == 10 * i);
      for (int i = 2; i <= 5; ++i) `check(o.g[i] == 10 * i + 1);
      `check(o.xin == 21);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
