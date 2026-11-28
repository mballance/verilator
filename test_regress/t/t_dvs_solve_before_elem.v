// DESCRIPTION: Verilator: Verilog Test module
//
// 'solve before' of elements of a dynamic array with --solver-dvs: per element
// in a 'foreach', ordered at each call's sizes (IEEE 1800-2023 18.5.10)
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define check(gotv) do if (!(gotv)) begin $write("%%Error: %s:%0d: failed\n", `__FILE__, `__LINE__); `stop; end while(0);
// verilog_format: on

// Pairs of one array (t_constraint_foreach class E): not a cycle. With the even
// element first it is 0 once in 256; solved together, about half the time
class Pairs;
  rand bit [7:0] a[];
  function new();
    a = new[10];
  endfunction
  constraint c {
    foreach (a[i]) {
      solve a[(i / 2) * 2] before a[(i / 2) * 2 + 1];
      a[(i / 2) * 2] == 0 || a[(i / 2) * 2 + 1] == 0;
    }
  }
endclass

// The same pairs of a member of unpacked structs, the odd element first
typedef struct {rand bit [7:0] v;} item_t;
class StructPairs;
  rand item_t q[$];
  function new();
    repeat (10) q.push_back('{v: 0});
  endfunction
  constraint c {
    foreach (q[i]) {
      solve q[(i / 2) * 2 + 1].v before q[(i / 2) * 2].v;
      q[(i / 2) * 2].v == 0 || q[(i / 2) * 2 + 1].v == 0;
    }
  }
endclass

// A chain over more elements than 255 stages; the last edge's end is out of range
class Chain;
  rand bit [15:0] a[];
  function new();
    a = new[300];
  endfunction
  constraint c {
    foreach (a[i]) {
      solve a[i] before a[i + 1];
      i + 1 < a.size() -> a[i] <= a[i + 1];
    }
  }
endclass

// A cycle only when a[2] exists: randomize() fails at that size
class Cycle;
  rand bit [7:0] a[];
  constraint c {
    foreach (a[i]) {
      solve a[i] before a[i + 1];
    }
    solve a[2] before a[0];
  }
endclass

// A scalar before the elements: b is 1 about half the time (solved together,
// almost never)
class ScalarFirst;
  rand bit b;
  rand bit [7:0] a[];
  function new();
    a = new[6];
  endfunction
  constraint c {
    foreach (a[i]) {
      solve b before a[i];
      b -> a[i] == 0;
    }
  }
endclass

// The elements before a scalar: all 0 once in 64 (solved together, 4 in 5)
class ScalarLast;
  rand bit a[];
  rand bit [7:0] y;
  function new();
    a = new[6];
  endfunction
  constraint c {
    foreach (a[i]) {
      solve a[i] before y;
      a[i] -> y == 0;
    }
  }
endclass

module t;
  initial begin
    automatic Pairs p = new;
    automatic StructPairs sp = new;
    automatic Chain ch = new;
    automatic Cycle cy = new;
    automatic ScalarFirst sf = new;
    automatic ScalarLast sl = new;
    int evenZeros, oddZeros, ones, allZero;

    evenZeros = 0;
    repeat (40) begin
      `check(p.randomize() == 1);
      for (int k = 0; k < 10; k += 2) begin
        `check(p.a[k] == 0 || p.a[k+1] == 0);
        if (p.a[k] == 0) ++evenZeros;
      end
    end
    `check(evenZeros < 20);  // Of 200: about 1 when ordered, 100 when not

    oddZeros = 0;
    repeat (40) begin
      `check(sp.randomize() == 1);
      `check(sp.q.size() == 10);
      for (int k = 0; k < 10; k += 2) begin
        `check(sp.q[k].v == 0 || sp.q[k+1].v == 0);
        if (sp.q[k+1].v == 0) ++oddZeros;
      end
    end
    `check(oddZeros < 20);

    repeat (3) begin
      `check(ch.randomize() == 1);
      for (int k = 0; k + 1 < 300; ++k) `check(ch.a[k] <= ch.a[k+1]);
    end

    cy.a = new[2];
    `check(cy.randomize() == 1);
    cy.a = new[3];
    `check(cy.randomize() == 0);
    cy.a = new[1];
    `check(cy.randomize() == 1);

    ones = 0;
    repeat (60) begin
      `check(sf.randomize() == 1);
      foreach (sf.a[i]) `check(!sf.b || sf.a[i] == 0);
      ones += sf.b;
    end
    `check(ones > 10 && ones < 50);

    allZero = 0;
    repeat (60) begin
      `check(sl.randomize() == 1);
      `check(sl.a.or() == 0 || sl.y == 0);
      if (sl.a.or() == 0) ++allZero;
    end
    `check(allZero < 20);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
