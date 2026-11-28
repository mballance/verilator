// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Dynamic arrays reached through members of unpacked structs that are not random, the
// elements of a dynamic array ('cfg[i].sub[j].d') with --solver-dvs: a nested array of the
// leaves' members the constraints name, solved in every element; the other members keep their
// values (as the SMT back-end)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct {
  rand bit c;
  rand bit [7:0] d;
} sub_t;

typedef struct {sub_t sub[];} cfg_t;

// Of t_constraint_foreach class F: an element at a constant index, and 'solve before'
class F;
  rand cfg_t cfg[];
  rand bit b;
  function new();
    cfg = new[4];
    foreach (cfg[i]) begin
      cfg[i].sub = new[i + 2];
      foreach (cfg[i].sub[j]) cfg[i].sub[j].c = 1'b1;
    end
  endfunction
  constraint f {
    foreach (cfg[i]) {
      solve b before cfg[i].sub[0].d;
      cfg[i].sub[0].d[0] != b;
    }
  }
endclass

// Ragged rows: the last element of each row (the size of a row is a state value)
class R;
  rand cfg_t cfg[];
  function new();
    cfg = new[3];
    foreach (cfg[i]) cfg[i].sub = new[3 - i];
  endfunction
  constraint r {
    foreach (cfg[i]) {
      cfg[i].sub[cfg[i].sub.size() - 1].d == 8'(10 + i);
      cfg[i].sub[0].d != 0;
    }
  }
endclass

// A fixed-size array through the member, leaves that are not structs, and a nested array that
// is not random
typedef struct {sub_t f[3];} fix_t;
typedef struct {bit [7:0] v[];} vec_t;
class M;
  rand fix_t fx[];
  rand vec_t w[];
  vec_t m[];
  rand bit [7:0] x;
  function new();
    fx = new[2];
    w = new[3];
    foreach (w[i]) w[i].v = new[2];
    m = new[2];
    m[0].v = '{8'd1, 8'd2};
    m[1].v = '{8'd3};
  endfunction
  constraint c_fx {foreach (fx[i]) fx[i].f[2].d == 8'(i + 5);}
  constraint c_w {foreach (w[i]) w[i].v[1] == 8'(w[i].v[0] + 1);}
  constraint c_m {
    x inside {[1 : 4]};
    foreach (m[i]) x != m[i].v[0];
    x != m[0].v[1];
  }
endclass

module t;
  initial begin
    automatic F f = new;
    automatic R r = new;
    automatic M m = new;
    int dchanged;
    int prev[4][8];
    dchanged = 0;
    repeat (20) begin
      `check(f.randomize() == 1);
      foreach (f.cfg[i]) begin
        `check(f.cfg[i].sub.size() == i + 2);
        `check(f.cfg[i].sub[0].d[0] != f.b);
        foreach (f.cfg[i].sub[j]) begin
          `check(f.cfg[i].sub[j].c == 1'b1);
          if (f.cfg[i].sub[j].d != prev[i][j]) ++dchanged;
          prev[i][j] = f.cfg[i].sub[j].d;
        end
      end
    end
    // Every element's d is solved, not only the one named
    `check(dchanged > 100);

    repeat (5) begin
      `check(r.randomize() == 1);
      foreach (r.cfg[i]) begin
        `check(r.cfg[i].sub.size() == 3 - i);
        `check(r.cfg[i].sub[r.cfg[i].sub.size() - 1].d == 10 + i);
        `check(r.cfg[i].sub[0].d != 0);
      end
    end

    repeat (5) begin
      `check(m.randomize() == 1);
      foreach (m.fx[i]) `check(m.fx[i].f[2].d == i + 5);
      foreach (m.w[i]) `check(m.w[i].v[1] == 8'(m.w[i].v[0] + 1));
      `check(m.x == 4);
      `check(m.m[0].v[0] == 1 && m.m[0].v[1] == 2 && m.m[1].v[0] == 3);
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
