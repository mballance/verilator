// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Random unpacked structs, and fixed-size arrays of them, with --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef enum bit [1:0] {
  RD,
  WR,
  RMW
} op_t;

typedef struct packed {
  bit [3:0] hi;
  bit [3:0] lo;
} byte_t;

typedef struct {
  rand bit [3:0] lo;
  rand bit [3:0] hi;
} range_t;

typedef struct {
  rand op_t op;
  rand range_t r;  // Nested
  rand bit [7:0] data[3];  // Fixed-size array member
  rand byte_t b;  // Packed member
  rand bit [79:0] wide;  // Words, not read
  bit [7:0] tag;  // Not random: keeps its value
  bit [3:0] n;
  real weight;  // Not random, not read
} item_t;

class Item;
  rand item_t s;
  rand item_t a[3];
  rand bit [1:0] idx;
  rand bit [7:0] x;

  constraint c_s {
    s.op != RMW;
    s.r.lo < s.r.hi;
    foreach (s.data[i]) s.data[i] == s.r.lo + i;
    s.b.hi == s.r.hi;
    x == s.r.hi + 1;
    s.n == 7;  // Not rand, but read: solved, as with the SMT back-end
  }
  constraint c_a {
    idx < 3;
    foreach (a[i]) {
      a[i].r.hi == i;
      a[i].op dist {RD := 1, WR := 1};
    }
    unique {a[0].data[0], a[1].data[0], a[2].data[0]};
    a[idx].data[1] == 8'h5a;  // An element at a random index
    solve a[0].op before a[0].r.lo;
    solve a[1].b.hi before a[1].b.lo;  // Of the same packed member
  }
endclass

module t;
  initial begin
    Item it;
    item_t old;
    int ops[3];
    int hi[16];
    int count;
    int wides;
    it = new;
    it.s.tag = 8'h42;
    it.s.weight = 1.5;
    for (int n = 0; n < 100; ++n) begin
      `check(it.randomize() == 1);
      `check(it.s.op inside {RD, WR} && it.s.r.lo < it.s.r.hi);
      foreach (it.s.data[i]) `check(it.s.data[i] == it.s.r.lo + i);
      `check(it.s.b.hi == it.s.r.hi);
      `check(it.s.tag == 8'h42 && it.s.weight == 1.5);
      `check(it.x == it.s.r.hi + 1 && it.s.n == 7);
      `check(it.idx < 3 && it.a[it.idx].data[1] == 8'h5a);
      foreach (it.a[i]) `check(it.a[i].r.hi == i && it.a[i].op != RMW);
      `check(it.a[0].data[0] != it.a[1].data[0] && it.a[0].data[0] != it.a[2].data[0]);
      `check(it.a[1].data[0] != it.a[2].data[0]);
      ++ops[it.a[2].op];
      ++hi[it.s.b.lo];  // Unconstrained members vary
      if (it.s.wide[79:64] != 0) ++wides;
    end
    `check(ops[RD] > 20 && ops[WR] > 20 && wides > 90);
    foreach (hi[i]) if (hi[i] != 0) ++count;
    `check(count > 8);
    `check(it.randomize() with {s.r.lo == 3;} == 1);
    `check(it.s.r.lo == 3 && it.s.data[2] == 5);
    // rand_mode() holds all the members
    it.s.rand_mode(0);
    old = it.s;
    for (int n = 0; n < 10; ++n) begin
      `check(it.randomize() == 1);
      `check(it.s == old);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
