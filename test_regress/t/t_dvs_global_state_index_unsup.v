// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Elements of arrays of rand class handles selected by an index that --solver-dvs does not
// read before the call

class Leaf;
  rand bit [7:0] x;
endclass

// A random index
class BadRand;
  rand Leaf q[$];
  rand int ridx;
  constraint c {q[ridx].x == 1;}
endclass

// The index of a 'foreach' over a dynamic array that is not of handles
class BadLoop;
  rand Leaf q[$];
  int vals[];
  constraint c {foreach (vals[i]) q[vals[i]].x == 2;}
endclass

class Inline;
  rand Leaf q[$];
  int pick;
endclass

module t;
  initial begin
    BadRand br;
    BadLoop bl;
    Inline n;
    br = new;
    bl = new;
    n = new;
    void'(br.randomize());
    void'(bl.randomize());
    // In a randomize() with {...}
    void'(n.randomize() with {q[pick].x == 4;});
  end
endmodule
