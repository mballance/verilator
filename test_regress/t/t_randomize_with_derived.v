// DESCRIPTION: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// randomize() with {...} on a base-class handle, the object being of classes
// that add constraints, rand variables or neither (as riscv-dv's instruction
// classes): each object's own constraints and the inline ones hold

`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);

class Instr;
  rand bit [7:0] a;
  rand bit [7:0] b;
  bit en = 1;
  constraint c_a { a < 200; }
  function void quiet_b();
    b.rand_mode(0);
  endfunction
endclass

// A family class, adding constraints
class Fam extends Instr;
  rand bit [3:0] s;
  constraint c_s { s != 0; }
endclass

// Leaf classes adding no constraint and no rand variable
class Leaf0 extends Fam;
  int id = 0;
  function new;
    id = 10;
  endfunction
endclass
class Leaf1 extends Fam;
endclass
// A leaf of a leaf, adding a constraint
class Leaf1Sub extends Leaf1;
  constraint c_sub { s == 5; }
endclass
// And one below it adding nothing
class Leaf1SubSub extends Leaf1Sub;
endclass
// Adds a rand variable only
class LeafR extends Fam;
  rand bit [3:0] r;
endclass
// Overrides a constraint block of a base class
class LeafO extends Fam;
  constraint c_s { s == 9; }
endclass

class Caller;
  bit [7:0] lim = 100;
  function int gen(Instr h);
    return h.randomize() with { a + b < lim; if (en) b inside {[1:20]}; };
  endfunction
endclass

module t;
  Caller c;
  Instr objs[$];
  Leaf0 l0;
  Leaf1 l1;
  Leaf1Sub l1s;
  Leaf1SubSub l1ss;
  LeafR lr;
  LeafO lo;
  Fam f;
  Instr i;
  bit [7:0] held;

  initial begin
    c = new;
    l0 = new;
    l1 = new;
    l1s = new;
    l1ss = new;
    lr = new;
    lo = new;
    f = new;
    i = new;
    objs = '{i, f, l0, l1, l1s, l1ss, lr, lo};
    repeat (20) begin
      foreach (objs[n]) begin
        `checkh(c.gen(objs[n]), 1);
        `check(objs[n].a < 200 && objs[n].a + objs[n].b < 100);
        `check(objs[n].b >= 1 && objs[n].b <= 20);
      end
      `check(f.s != 0 && l0.s != 0 && l1.s != 0 && lr.s != 0);
      `checkh(l1s.s, 5);
      `checkh(l1ss.s, 5);
      `checkh(lo.s, 9);
      `checkh(l0.id, 10);
    end
    // rand_mode() of an inherited variable, through a leaf
    l0.quiet_b();
    held = l0.b;
    repeat (10) begin
      `checkh(c.gen(l0), 1);
      `checkh(l0.b, held);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
