// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The operators --solver-dvs maps only in some cases

class BitCountDyn;
  rand bit [7:0] q[];
  constraint c {foreach (q[i]) $countones(q[i]) == 1;}
endclass

class OneHotReduce;
  rand bit [7:0] q[];
  constraint c {q.sum() with (int'($onehot(item))) == 2;}
endclass

class CountBitsControl;
  rand bit [7:0] x;
  bit b;
  constraint c {$countbits(x, b) == 1;}
endclass

class PowExponent;
  rand int x;
  rand int y;
  constraint c {3 ** y == x;}
endclass

module t;
  initial begin
    BitCountDyn a1;
    OneHotReduce a2;
    CountBitsControl a3;
    PowExponent a4;
    a1 = new;
    void'(a1.randomize());
    a2 = new;
    void'(a2.randomize());
    a3 = new;
    void'(a3.randomize());
    a4 = new;
    void'(a4.randomize());
  end
endmodule
