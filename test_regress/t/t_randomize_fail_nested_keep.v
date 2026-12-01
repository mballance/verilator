// DESCRIPTION: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// A failed randomize() leaves the variables as they were and does not call
// post_randomize (IEEE 1800-2023 18.6.3, 18.11)
//
// Known issue: a rand variable no constraint names, in a class with rand class
// handles, or under randomize() with {...}, is still randomized when the solve
// fails; define TEST_UNCONSTRAINED_KEEP to check those too

`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);

// Without rand class handles
class Plain;
  rand bit [15:0] a;
  rand bit [15:0] free;  // Unconstrained
  rand bit [15:0] arr[4];  // Unconstrained
  rand bit [15:0] q[$];
  bit bad;
  int post_count;
  constraint c_a { a > 3; }
  constraint c_q { q.size() == 2; }
  constraint c_bad { bad -> a < 2; }  // With c_a: unsatisfiable when bad is set
  function void post_randomize;
    ++post_count;
  endfunction
endclass

class Leaf;
  rand bit [15:0] v;
  rand bit [15:0] u;  // Unconstrained
  bit bad;
  constraint c_v { v > 10; }
  constraint c_bad { bad -> v < 5; }  // With c_v: unsatisfiable when bad is set
endclass

class Mid;
  rand bit [15:0] m;
  rand Leaf leaf;
  constraint c_m { m != 0; }
  function new;
    leaf = new;
  endfunction
endclass

// With rand class handles, and a constraint across them
class Top;
  rand bit [15:0] a;
  rand bit [15:0] free;  // Unconstrained
  rand Leaf leaf;
  rand Mid mid;
  rand bit [7:0] q[];
  int post_count;
  constraint c_a { a > 3; }
  constraint c_q { q.size() inside {[1:4]}; }
  constraint c_global { leaf.v != mid.leaf.v; }
  constraint c_bad { a < 2; }  // With c_a: unsatisfiable
  function new;
    leaf = new;
    mid = new;
    c_bad.constraint_mode(0);
  endfunction
  function void post_randomize;
    ++post_count;
  endfunction
endclass

module t;
  Plain p;
  Top top;
  bit [15:0] a, free, arr1, q1, lv, lu, mm, mlv, mlu;
  int qsize;
  bit [7:0] q0;
  int ok;

  task automatic plain_check_kept(string what);
    $display("check Plain after failing %s", what);
    `checkh(p.a, a);
    `checkh(p.free, free);
    `checkh(p.arr[1], arr1);
    `checkh(p.q.size(), 2);
    `checkh(p.q[1], q1);
    `checkh(p.post_count, 1);
  endtask

  task automatic snap;
    a = top.a;
    free = top.free;
    lv = top.leaf.v;
    lu = top.leaf.u;
    qsize = top.q.size();
    q0 = top.q[0];
    mm = top.mid.m;
    mlv = top.mid.leaf.v;
    mlu = top.mid.leaf.u;
  endtask

  task automatic check_kept(string what);
    $display("check Top after failing %s", what);
    `checkh(top.a, a);
    `checkh(top.leaf.v, lv);
    `checkh(top.q.size(), qsize);
    `checkh(top.mid.m, mm);
    `checkh(top.mid.leaf.v, mlv);
    `checkh(top.post_count, 1);
`ifdef TEST_UNCONSTRAINED_KEEP
    `checkh(top.free, free);
    `checkh(top.leaf.u, lu);
    `checkh(top.q[0], q0);
    `checkh(top.mid.leaf.u, mlu);
`endif
  endtask

  initial begin
    p = new;
    ok = p.randomize();
    `checkh(ok, 1);
    a = p.a;
    free = p.free;
    arr1 = p.arr[1];
    q1 = p.q[1];
    p.bad = 1;
    for (int i = 0; i < 4; ++i) begin
      ok = p.randomize();
      `checkh(ok, 0);
      plain_check_kept("its constraint");
    end
    p.bad = 0;
    ok = p.randomize();
    `checkh(ok, 1);
    `checkh(p.post_count, 2);

    top = new;
    ok = top.randomize();
    `checkh(ok, 1);
    `checkh(top.post_count, 1);
    snap();

    // The top object's own constraints fail
    top.c_bad.constraint_mode(1);
    for (int i = 0; i < 4; ++i) begin
      ok = top.randomize();
      `checkh(ok, 0);
      check_kept("top constraint");
    end
    top.c_bad.constraint_mode(0);

    // A nested object's constraints fail
    top.mid.leaf.bad = 1;
    for (int i = 0; i < 4; ++i) begin
      ok = top.randomize();
      `checkh(ok, 0);
      check_kept("nested constraint");
    end
    top.mid.leaf.bad = 0;

    // An inline constraint fails
    for (int i = 0; i < 4; ++i) begin
      ok = top.randomize() with { a == 1; };
      `checkh(ok, 0);
      check_kept("inline constraint");
    end
    for (int i = 0; i < 4; ++i) begin
      ok = top.randomize() with { leaf.v == 2; };
      `checkh(ok, 0);
      check_kept("inline nested constraint");
    end

    // And a good randomize() still changes them
    ok = top.randomize();
    `checkh(ok, 1);
    `checkh(top.post_count, 2);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
