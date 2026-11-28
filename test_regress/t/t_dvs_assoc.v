// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Associative arrays with string and wide keys, of arrays and of unpacked structs, and
// their size(), with --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct {
  rand bit [7:0] lo;
  rand bit [7:0] hi;
  bit [7:0] fixed;
} pair_t;

class Keys;
  rand bit [7:0] s[string];
  rand bit [7:0] w[bit [99:0]];
  rand byte b[byte];  // Signed keys
  rand bit [7:0] sum[string];
  bit [7:0] limit[string];  // Not random: read in a 'foreach' over it
  rand bit [7:0] x;
  string key = "two";
  constraint c_s {
    foreach (s[k]) s[k] inside {[1 : 9]};
    s["one"] == 1;
    s[key] == 2;  // A key read before the call
    s["none"] == 0;  // No such element: reads 0
  }
  constraint c_w {
    w[100'h8_0000_0000_0000_0000_0000_0000] == 80;
    w[100'h1_0000_0000] == 90;
  }
  constraint c_b {b[-1] == -5;}
  constraint c_sum {
    sum.sum() with (int'(item)) == 30;
    foreach (sum[k]) sum[k] >= 9;
    sum.size() == 3;  // Not random: as it is
  }
  constraint c_x {
    foreach (limit[k]) x != limit[k];
    x < 4;
  }
  function new;
    s = '{"one": 0, "two": 0, "three": 0};
    w = '{100'h8_0000_0000_0000_0000_0000_0000: 0, 100'h1_0000_0000: 0};
    b = '{-1: 0, 1: 0};
    sum = '{"a": 0, "b": 0, "c": 0};
    limit = '{"x": 3, "y": 1};
  endfunction
endclass

class Leaves;
  rand bit [7:0] n[string][int];
  rand bit [7:0] u[string][3];
  rand pair_t p[string];
  rand pair_t q[int];
  int i = 2;
  constraint c_n {
    n["a"][1] == 11;
    n["a"][i] == 12;
    n["b"][1] == 21;
  }
  constraint c_u {
    u["x"][0] == 1;
    u["x"][2] == u["x"][0] + 1;
    u["y"][1] == 7;
  }
  constraint c_p {
    foreach (p[k]) {
      p[k].lo < p[k].hi;
      p[k].hi < 4;
    }
    p["m"].lo == 1;
  }
  constraint c_q {q[5].hi == q[6].lo + 1;}
  function new;
    n["a"][1] = 0;
    n["a"][2] = 0;
    n["b"][1] = 0;
    for (int j = 0; j < 3; ++j) begin
      u["x"][j] = 0;
      u["y"][j] = 0;
    end
    p["m"] = '{lo: 0, hi: 0, fixed: 7};
    p["n"] = '{lo: 0, hi: 0, fixed: 7};
    q[5] = '{default: 0};
    q[6] = '{default: 0};
  endfunction
endclass

module t;
  initial begin
    automatic Keys k = new;
    automatic Leaves l = new;
    repeat (10) begin
      `check(k.randomize() == 1);
      `check(k.s.size() == 3);
      `check(k.s["one"] == 1);
      `check(k.s["two"] == 2);
      `check(k.s["three"] inside {[1 : 9]});
      `check(!k.s.exists("none"));
      `check(k.w[100'h8_0000_0000_0000_0000_0000_0000] == 80);
      `check(k.w[100'h1_0000_0000] == 90);
      `check(k.b[-1] == -5);
      `check(k.sum["a"] + k.sum["b"] + k.sum["c"] == 30);
      `check(k.x == 0 || k.x == 2);

      `check(l.randomize() == 1);
      `check(l.n.size() == 2);
      `check(l.n["a"][1] == 11);
      `check(l.n["a"][2] == 12);
      `check(l.n["b"][1] == 21);
      `check(l.u["x"][0] == 1);
      `check(l.u["x"][2] == 2);
      `check(l.u["y"][1] == 7);
      `check(l.p["m"].lo == 1);
      `check(l.p["m"].hi inside {[2 : 3]});
      `check(l.p["n"].lo < l.p["n"].hi);
      `check(l.p["n"].hi < 4);
      `check(l.p["m"].fixed == 7);
      `check(l.q[5].hi == l.q[6].lo + 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
