// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// rand_mode() and randomize() arguments on constrained static variables, dynamic arrays,
// queues and associative arrays with --solver-dvs

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct {
  rand bit [7:0] x;
  rand bit [7:0] y;
} pair_t;

class Arrays;
  rand bit [7:0] d[];
  rand bit [7:0] q[$];
  rand pair_t p[];
  rand bit [7:0] a[string];
  rand bit [7:0] z;
  static rand bit [7:0] s;
  constraint c_d {
    d.size() inside {[2 : 6]};
    foreach (d[i]) d[i] < 100;
  }
  constraint c_q {foreach (q[i]) q[i] > z;}
  constraint c_p {foreach (p[i]) p[i].x < p[i].y;}
  constraint c_a {foreach (a[k]) a[k] != z;}
  constraint c_s {s > z;}
  function new;
    q = '{1, 2, 3};
    p = new[2];
    a = '{"u": 0, "v": 0};
  endfunction
endclass

module t;
  initial begin
    automatic Arrays o = new;
    bit [7:0] d[];
    bit [7:0] q[$];
    pair_t p[];
    bit [7:0] a[string];
    bit [7:0] s;
    int changed;
    int sizes;

    `check(o.randomize() == 1);
    // Held: each keeps its size and elements
    o.d.rand_mode(0);
    o.q.rand_mode(0);
    o.p.rand_mode(0);
    o.a.rand_mode(0);
    o.s.rand_mode(0);
    o.q = '{200, 201};
    o.s = 255;
    repeat (10) begin
      d = o.d;
      q = o.q;
      p = o.p;
      a = o.a;
      s = o.s;
      `check(o.randomize() == 1);
      `check(o.d == d);
      `check(o.q == q);
      `check(o.p.size() == p.size());
      foreach (p[i]) `check(o.p[i].x == p[i].x && o.p[i].y == p[i].y);
      `check(o.a == a);
      `check(o.s == s);
      `check(o.z < 200);
    end
    // Random again
    o.d.rand_mode(1);
    o.q.rand_mode(1);
    o.p.rand_mode(1);
    o.a.rand_mode(1);
    o.s.rand_mode(1);
    changed = 0;
    repeat (10) begin
      d = o.d;
      `check(o.randomize() == 1);
      `check(o.d.size() inside {[2 : 6]});
      foreach (o.q[i]) `check(o.q[i] > o.z);
      foreach (o.p[i]) `check(o.p[i].x < o.p[i].y);
      `check(o.s > o.z);
      if (o.d != d) ++changed;
      sizes |= 1 << o.d.size();
    end
    `check(changed > 5);
    `check(sizes != (1 << o.d.size()));
    // randomize() arguments: the others are held (V3Randomize holds the variables of the
    // rand_mode() arrays of the arguments only, here not the static one's)
    repeat (10) begin
      d = o.d;
      q = o.q;
      `check(o.randomize(z) == 1);
      `check(o.d == d);
      `check(o.q == q);
      foreach (o.q[i]) `check(o.q[i] > o.z);
      `check(o.s > o.z);
    end
    repeat (10) begin
      q = o.q;
      `check(o.randomize(d, z) == 1);
      `check(o.q == q);
      `check(o.d.size() inside {[2 : 6]});
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
