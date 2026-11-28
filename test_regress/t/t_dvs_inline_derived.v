// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// randomize() with {...} on a handle of a class that a class with constraints extends, the
// inline constraints reading dynamic arrays, with --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct {rand bit [7:0] v;} entry_t;

class Base;
  rand int unsigned len;
  rand bit [7:0] data[];
  rand entry_t ents[];
  rand bit [7:0] x;
  constraint c_len {
    len inside {[1 : 8]};
    data.size() == len;
    ents.size() == 2;
  }
  constraint c_soft {soft x == 1;}
endclass

class Derived extends Base;
  constraint c_derived {foreach (data[i]) data[i] == i + 100;}
endclass

class Derived2 extends Derived;
  rand bit [7:0] y;
  constraint c_y {y == x + 1;}
endclass

class Caller;
  int n = 3;
  function int run(Base b);
    return b.randomize() with {
      len == n;
      ents[1].v == 7;
    };
  endfunction
endclass

module t;
  initial begin
    automatic Base b = new;
    automatic Derived d = new;
    automatic Derived2 d2 = new;
    automatic Caller c = new;
    automatic Base h;
    int k;
    repeat (10) begin
      k = 5;
      h = b;
      `check(h.randomize() with {
        len == local::k;
        data[0] == 9;
        solve len before data;
      } == 1);
      `check(b.len == 5 && b.data.size() == 5 && b.data[0] == 9);
      `check(b.x == 1);

      h = d;  // The object's class adds constraints
      `check(h.randomize() with {
        len == local::k - 1;
        soft x == 2;  // Above the class's soft constraint
      } == 1);
      `check(d.len == 4 && d.data.size() == 4);
      foreach (d.data[i]) `check(d.data[i] == i + 100);
      `check(d.x == 2);
      h = d2;
      `check(c.run(h) == 1);
      `check(d2.len == 3 && d2.data.size() == 3 && d2.data[2] == 102);
      `check(d2.ents.size() == 2 && d2.ents[1].v == 7);
      `check(d2.y == d2.x + 1);
    end
    h = d;
    k = h.randomize() with {data[0] == 1;};  // Against c_derived
    `check(k == 0);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
