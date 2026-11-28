// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// 'dist' of an expression, under a condition that depends on a random variable, and in an
// implication, with --solver-dvs: the weights hold (IEEE 1800-2023 18.5.3)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct packed {
  bit [3:0] hi;
  bit [3:0] lo;
} pair_t;

class Sub;
  rand bit [3:0] x;
endclass

class Holder;  // An import
  rand Sub s;
  constraint c_s {s.x dist {1 := 1, 2 := 3};}
  function new;
    s = new;
  endfunction
endclass

class Expr;
  rand bit [7:0] v;  // Its low bits
  rand pair_t p;  // A member of a packed struct
  rand bit b;
  rand bit [3:0] x, y;  // A conditional
  rand bit [7:0] s;  // A sum
  rand bit [3:0] n;  // A bucket that cannot hold
  constraint c_v {v[3:0] dist {0 := 3, [1 : 4] := 1};}
  constraint c_p {p.lo dist {5 :/ 1, [8 : 9] :/ 3};}
  constraint c_xy {(b ? x : y) dist {7 := 1, 9 := 3};}
  constraint c_s {(s + 8'd1) dist {8'd10 := 1, 8'd20 := 1};}
  constraint c_n {
    n[1:0] dist {0 := 9, 3 := 1};
    n[1:0] != 0;
  }
endclass

class Cond;
  int w = 25;
  rand bit mode;
  rand bit en;
  rand bit [7:0] x;
  rand bit [7:0] r;  // A ':=' range against a value
  rand bit [3:0] k;  // Weights read before the call
  rand bit [3:0] z;  // All weights 0: no constraint
  rand bit [2:0] a[4];
  constraint c_x {
    if (mode) {
      x dist {0 := 1, 255 := 3};
    } else {
      x dist {0 := 3, 255 := 1};
    }
  }
  constraint c_r {mode -> en -> r dist {[0 : 9] := 1, 10 := 10};}
  constraint c_k {en -> k dist {1 := w, 2 := 100 - w};}
  constraint c_z {en -> z dist {3 := w - 25};}
  constraint c_a {
    foreach (a[i]) {
      en -> a[i] dist {[0 : 1] :/ 9, [2 : 5] :/ 1};
    }
  }
endclass

class Gate;
  bit gate;
  rand bit [3:0] a[4];
  rand bit [3:0] q[];
  constraint c_a {
    foreach (a[i]) {
      gate -> (a[i] dist {0 := 1, 9 := 3});
    }
  }
  constraint c_q {
    q.size() == 4;
    foreach (q[i]) {
      q[i][1:0] dist {0 :/ 0, [1 : 3] :/ 1};
    }
  }
endclass

module t;
  initial begin
    Expr e;
    Cond c;
    Gate g;
    Holder h;
    int zeros, eights, nines, twenties, ones;
    int mode1, mode1max, mode0, mode0zero, rlow, rten, a01, ks, zs;
    e = new;
    c = new;
    g = new;
    h = new;
    for (int n = 0; n < 700; ++n) begin
      `check(e.randomize() == 1);
      `check(e.v[3:0] inside {[0 : 4]});
      if (e.v[3:0] == 0) ++zeros;
      `check(e.p.lo inside {5, 8, 9});
      if (e.p.lo != 5) ++eights;
      if (e.b) begin
        `check(e.x inside {7, 9});
        if (e.x == 9) ++nines;
      end
      else begin
        `check(e.y inside {7, 9});
        if (e.y == 9) ++nines;
      end
      `check(e.s inside {9, 19});
      if (e.s == 19) ++twenties;
      `check(e.n[1:0] == 3);
    end
    `check(zeros > 240 && zeros < 360);  // 300 expected
    `check(eights > 460 && eights < 590);  // 525 expected
    `check(nines > 460 && nines < 590);  // 525 expected
    `check(twenties > 280 && twenties < 420);  // 350 expected
    for (int n = 0; n < 1000; ++n) begin
      `check(c.randomize() == 1);
      if (c.mode) begin
        ++mode1;
        `check(c.x inside {0, 255});
        if (c.x == 255) ++mode1max;
      end
      else begin
        ++mode0;
        `check(c.x inside {0, 255});
        if (c.x == 0) ++mode0zero;
      end
      if (c.mode && c.en) begin
        `check(c.r <= 10);
        if (c.r < 2) ++rlow;
        if (c.r == 10) ++rten;
      end
    end
    `check(mode0 > 0 && mode1 > 0);
    `check(mode1max * 100 > mode1 * 60 && mode1max * 100 < mode1 * 90);  // 75%
    `check(mode0zero * 100 > mode0 * 60 && mode0zero * 100 < mode0 * 90);  // 75%
    // en and mode on: r is 10 half the time, each of 0..9 a twentieth
    rlow = 0;
    rten = 0;
    for (int n = 0; n < 400; ++n) begin
      `check(c.randomize() with {mode && en;} == 1);
      `check(c.r <= 10);
      if (c.r < 2) ++rlow;
      if (c.r == 10) ++rten;
      `check(c.k inside {1, 2});
      if (c.k == 1) ++ks;
      if (c.z == 3) ++zs;
      foreach (c.a[i]) begin
        `check(c.a[i] <= 5);
        if (c.a[i] < 2) ++a01;
      end
    end
    `check(rten > 150 && rten < 250);  // 200 expected
    `check(rlow > 15 && rlow < 70);  // 40 expected
    `check(ks > 60 && ks < 140);  // 100 expected
    `check(zs < 80);  // Any value: 3 not favored
    `check(a01 > 1300 && a01 < 1580);  // 1440 expected of 1600
    // Weights read on each call
    c.w = 100;
    for (int n = 0; n < 20; ++n) begin
      `check(c.randomize() with {en;} == 1);
      `check(c.k == 1);
    end
    // en off: no distribution
    a01 = 0;
    for (int n = 0; n < 200; ++n) begin
      `check(c.randomize() with {!en;} == 1);
      foreach (c.a[i]) if (c.a[i] < 2) ++a01;
    end
    `check(a01 > 120 && a01 < 280);  // 200 expected of 800
    // A variable of another object
    twenties = 0;
    for (int n = 0; n < 400; ++n) begin
      `check(h.randomize() == 1);
      `check(h.s.x inside {1, 2});
      if (h.s.x == 2) ++twenties;
    end
    `check(twenties > 250 && twenties < 350);  // 300 expected
    // An implication of a condition read before the call
    ones = 0;
    for (int n = 0; n < 200; ++n) begin
      `check(g.randomize() == 1);
      foreach (g.q[i]) `check(g.q[i][1:0] != 0);
    end
    g.gate = 1;
    for (int n = 0; n < 200; ++n) begin
      `check(g.randomize() == 1);
      foreach (g.a[i]) begin
        `check(g.a[i] inside {0, 9});
        if (g.a[i] == 9) ++ones;
      end
    end
    `check(ones > 520 && ones < 680);  // 600 expected of 800
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
