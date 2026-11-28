// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// 'dist' whose weights and values read random variables with --solver-dvs: dv-solve solves
// those first, and the weights then hold (IEEE 1800-2023 18.5.3)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Weighted;  // Weights of a random variable
  rand bit mode;
  rand bit [3:0] x;
  constraint c {x dist {0 := (mode ? 9 : 1), [1 : 15] :/ (mode ? 1 : 9)};}
endclass

class Bound;  // A range bound of a random variable
  rand bit [7:0] lim;
  rand bit [7:0] y;
  constraint c {
    lim inside {[10 : 20]};
    y dist {[0 : lim] :/ 1, [lim + 8'd1 : 255] :/ 3};
  }
endclass

class Guarded;  // A value of a random variable, under a state guard
  bit en;
  rand bit [3:0] k;
  rand bit [3:0] z;
  constraint c {
    k inside {[1 : 3]};
    if (en) z dist {k := 1, [0 : 15] :/ 0};
  }
endclass

module t;
  localparam int N = 1000;

  initial begin
    Weighted w;
    Bound b;
    Guarded g;
    int n[2];
    int zeros[2];
    int low;
    int other;

    w = new;
    n = '{0, 0};
    zeros = '{0, 0};
    repeat (N) begin
      `check(w.randomize() == 1);
      ++n[w.mode];
      if (w.x == 0) ++zeros[w.mode];
    end
    $display("mode 0: %0d of %0d zero; mode 1: %0d of %0d zero", zeros[0], n[0], zeros[1], n[1]);
    `check(n[0] > N / 4 && n[1] > N / 4);
    // 1 in 10, and 9 in 10
    `check(zeros[0] * 4 < n[0]);
    `check(zeros[1] * 4 > n[1] * 3);

    b = new;
    low = 0;
    repeat (N) begin
      `check(b.randomize() == 1);
      `check(b.lim >= 10 && b.lim <= 20);
      if (b.y <= b.lim) ++low;
    end
    $display("y <= lim: %0d of %0d", low, N);
    // 1 in 4
    `check(low > N * 15 / 100 && low < N * 35 / 100);

    g = new;
    g.en = 1;
    repeat (100) begin
      `check(g.randomize() == 1);
      `check(g.z == g.k);
    end
    g.en = 0;
    other = 0;
    repeat (100) begin
      `check(g.randomize() == 1);
      if (g.z != g.k) ++other;
    end
    `check(other > 50);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
