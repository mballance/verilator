// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Arrays of another object that --solver-dvs does not import: only dynamic arrays and queues
// of scalars, not in 'solve before', nor through an element of an array of class handles

typedef struct {
  rand bit [7:0] m;
} s_t;

class Leaf;
  rand bit [7:0] x;
endclass

class Sub;
  rand bit [7:0] q[];
  rand bit [7:0] aa[int];
  rand s_t sq[];
  rand bit [7:0] nq[][];
  rand Leaf hq[];
  rand bit [99:0] wq[];
endclass

class Assoc;
  rand Sub s;
  constraint c {
    s.aa[3] == 1;
    foreach (s.aa[k]) s.aa[k] != 2;
  }
endclass

class Struct;
  rand Sub s;
  constraint c {
    s.sq.size() == 2;
    s.sq[0].m == 1;
  }
endclass

class Nested;
  rand Sub s;
  constraint c {s.nq.size() == 2;}
endclass

class Handles;
  rand Sub s;
  constraint c {s.hq.size() == 1;}
endclass

class Wide;
  rand Sub s;
  constraint c {s.wq.size() == 1;}
endclass

class Before;
  rand Sub s;
  rand bit [7:0] x;
  constraint c {
    s.q.size() == 2;
    x < 4;
    solve s.q before x;
  }
endclass

class BeforeElem;
  rand Sub s;
  rand bit [7:0] x;
  constraint c {
    s.q.size() == 2;
    x < 4;
    solve s.q[0] before x;
  }
endclass

class InHandles;
  rand Sub subs[$];
  constraint c {foreach (subs[i]) subs[i].q.size() == 2;}
endclass

class Site;
  rand bit [7:0] aa[int];
  rand Leaf l;
endclass

module t;
  initial begin
    Assoc a1;
    Struct a2;
    Nested a3;
    Handles a4;
    Wide a5;
    Before a6;
    BeforeElem a7;
    InHandles a8;
    Site a9;
    a1 = new;
    void'(a1.randomize());
    a2 = new;
    void'(a2.randomize());
    a3 = new;
    void'(a3.randomize());
    a4 = new;
    void'(a4.randomize());
    a5 = new;
    void'(a5.randomize());
    a6 = new;
    void'(a6.randomize());
    a7 = new;
    void'(a7.randomize());
    a8 = new;
    void'(a8.randomize());
    a9 = new;
    void'(a9.randomize() with {aa[1] == 2;});
  end
endmodule
