// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Constraints across objects (IEEE 1800-2023 18.5.8) with --solver-dvs: an element of an
// array of rand class handles selected by an index that is a state value ('q[pick].x')

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Leaf;
  rand bit [7:0] x;
  rand bit [7:0] y;
endclass

class Node;
  rand Leaf b;
  function new;
    b = new;
  endfunction
endclass

// A queue, selected by a state index, read twice (one slot) and with a second index
class QPick;
  rand Leaf q[$];
  int pick;
  int other;
  constraint c {
    q[pick].x inside {[10 : 20]};
    q[pick].y == q[pick].x + 1;
    q[other].x > 200;
  }
  function new;
    for (int i = 0; i < 4; ++i) begin
      Leaf l = new;
      q.push_back(l);
    end
  endfunction
endclass

// A fixed-size array, the index an expression, and a path past the element
class FixPick;
  rand Node arr[3];
  bit [1:0] k;
  constraint c {
    arr[k + 1].b.x == 77;
  }
  function new;
    foreach (arr[i]) arr[i] = new;
  endfunction
endclass

// Out of range: the handle is null, so the read fails unless a guard rules it out
class Guarded;
  rand Leaf q[$];
  int pick;
  constraint c {
    q[pick] != null -> q[pick].x == 5;
  }
  function new;
    Leaf l = new;
    q.push_back(l);
  endfunction
endclass

class Unguarded;
  rand Leaf q[$];
  int pick;
  constraint c {
    q[pick].x == 5;
  }
  function new;
    Leaf l = new;
    q.push_back(l);
  endfunction
endclass

// An index in an unrolled 'foreach' over a fixed-size array of state values
class Indices;
  rand Leaf q[$];
  int idx[2];
  constraint c {
    foreach (idx[i]) q[idx[i]].x == 8'(30 + i);
  }
  function new;
    for (int i = 0; i < 4; ++i) begin
      Leaf l = new;
      q.push_back(l);
    end
  endfunction
endclass

module t;
  initial begin
    QPick qp;
    FixPick fp;
    Guarded g;
    Unguarded u;
    Indices ix;

    qp = new;
    for (int p = 0; p < 4; ++p) begin
      qp.pick = p;
      qp.other = (p + 1) % 4;
      repeat (10) begin
        `check(qp.randomize() == 1);
        `check(qp.q[p].x >= 10 && qp.q[p].x <= 20);
        `check(qp.q[p].y == qp.q[p].x + 1);
        `check(qp.q[qp.other].x > 200);
      end
    end
    // Both indices select the same element, so the constraints conflict
    qp.pick = 2;
    qp.other = 2;
    `check(qp.randomize() == 0);
    // An inactive array: its elements keep their values, which the constraints read
    qp.pick = 1;
    qp.other = 3;
    qp.q.rand_mode(0);
    qp.q[1].x = 15;
    qp.q[1].y = 16;
    qp.q[3].x = 201;
    `check(qp.randomize() == 1);
    `check(qp.q[1].x == 15 && qp.q[1].y == 16 && qp.q[3].x == 201);
    qp.q[1].y = 99;
    `check(qp.randomize() == 0);
    `check(qp.q[1].y == 99);
    qp.q.rand_mode(1);
    `check(qp.randomize() == 1);
    `check(qp.q[1].y == qp.q[1].x + 1);

    fp = new;
    for (int k = 0; k < 2; ++k) begin
      fp.k = k[1:0];
      repeat (5) begin
        `check(fp.randomize() == 1);
        `check(fp.arr[k + 1].b.x == 77);
      end
    end

    g = new;
    g.pick = 0;
    `check(g.randomize() == 1);
    `check(g.q[0].x == 5);
    g.pick = 7;
    `check(g.randomize() == 1);
    g.pick = -1;
    `check(g.randomize() == 1);

    u = new;
    u.pick = 0;
    `check(u.randomize() == 1);
    `check(u.q[0].x == 5);
    u.pick = 3;
    `check(u.randomize() == 0);

    ix = new;
    ix.idx[0] = 3;
    ix.idx[1] = 1;
    repeat (5) begin
      `check(ix.randomize() == 1);
      `check(ix.q[3].x == 30 && ix.q[1].x == 31);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
