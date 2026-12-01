// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Dynamic arrays, queues, associative and nested arrays that are rand members of a rand
// struct; and members of fixed-size arrays of the elements of arrays of structs

`define check(cond) if (!(cond)) begin $display("%%Error: %s:%0d: failed", `__FILE__, `__LINE__); $stop; end

class Members;
  typedef struct {
    rand bit [7:0] x;  // Before the arrays: their problem variables' offsets
    rand int d[];
    rand int q[$];
    rand int ai[int];
    rand int as[string];
    rand int m[3][];
    int nr[];  // Not rand: keeps its value
    rand bit [31:0] u[];  // Not constrained: still randomized
    rand bit [7:0] y;  // After the arrays
  } s_t;
  rand s_t s;

  constraint c_x {s.x == 8'h11; s.y == 8'h22;}
  constraint c_d {
    s.d.size() == 4;
    foreach (s.d[i]) s.d[i] == i + 100;
  }
  constraint c_q {foreach (s.q[i]) s.q[i] inside {[200:209]}; unique {s.x, s.y};}
  constraint c_a {
    s.ai[5] == 55;
    s.ai[-3] == 33;
    s.as["k"] == 7;
    foreach (s.as[k]) s.as[k] > 0;
  }
  constraint c_m {foreach (s.m[i, j]) s.m[i][j] == i * 10 + j;}

  function new();
    s.q = '{0, 0, 0};
    s.ai[5] = 0;
    s.ai[-3] = 0;
    s.as["k"] = 0;
    s.as["l"] = -1;
    foreach (s.m[i]) s.m[i] = new[i + 1];
    s.nr = '{1, 2, 3};
    s.u = new[8];
  endfunction

  function void self_test();
    `check(s.x == 8'h11);
    `check(s.y == 8'h22);
    `check(s.d.size() == 4);
    foreach (s.d[i]) `check(s.d[i] == i + 100);
    `check(s.q.size() == 3);
    foreach (s.q[i]) `check(s.q[i] inside {[200:209]});
    `check(s.ai.size() == 2);
    `check(s.ai[5] == 55);
    `check(s.ai[-3] == 33);
    `check(s.as.size() == 2);
    `check(s.as["k"] == 7);
    `check(s.as["l"] > 0);
    foreach (s.m[i]) `check(s.m[i].size() == i + 1);
    foreach (s.m[i, j]) `check(s.m[i][j] == i * 10 + j);
    `check(s.nr.size() == 3 && s.nr[0] == 1 && s.nr[1] == 2 && s.nr[2] == 3);
    `check(s.u.size() == 8);
  endfunction
endclass

class FixedOfStructs;
  typedef struct {
    rand int q[$];
    rand int a;
    rand int aa[string];
  } e_t;
  rand e_t sa[2];

  constraint c {
    foreach (sa[i]) {
      sa[i].a == i + 1;
      foreach (sa[i].q[j]) sa[i].q[j] == sa[i].a * 100 + j;
      sa[i].aa["x"] == i + 40;
    }
    sa[1].q[0] == 200;
  }

  function new();
    sa[0].q = '{0, 0};
    sa[1].q = '{0, 0, 0};
    foreach (sa[i]) sa[i].aa["x"] = 0;
  endfunction
endclass

class ElemMembers;
  typedef struct {
    rand int f[3];
    rand int a;
    rand bit [3:0] g[2][2];
    bit c;
  } e_t;
  rand e_t da[];
  rand e_t qa[$];
  rand e_t aa[string];

  constraint c {
    foreach (da[i]) {
      da[i].a == i;
      foreach (da[i].f[j]) da[i].f[j] == i * 10 + j;
      foreach (da[i].g[j, k]) da[i].g[j][k] == j * 2 + k;
    }
    foreach (qa[i]) foreach (qa[i].f[j]) qa[i].f[j] inside {[20:29]};
    qa[0].f[2] == 25;
    foreach (aa[k]) {
      aa[k].a == 7;
      foreach (aa[k].f[j]) aa[k].f[j] == 30 + j;
    }
    aa["y"].g[1][0] == 9;
  }

  function new();
    da = new[2];
    da[1].c = 1;
    qa.push_back('{f: '{0, 0, 0}, a: 0, g: '{default: 0}, c: 0});
    qa.push_back('{f: '{0, 0, 0}, a: 0, g: '{default: 0}, c: 1});
    aa["x"].c = 1;
    aa["y"].c = 0;
  endfunction

  function void self_test();
    `check(da.size() == 2);
    foreach (da[i]) begin
      `check(da[i].a == i);
      foreach (da[i].f[j]) `check(da[i].f[j] == i * 10 + j);
      foreach (da[i].g[j, k]) `check(da[i].g[j][k] == j * 2 + k);
    end
    `check(da[0].c == 0 && da[1].c == 1);
    `check(qa.size() == 2);
    foreach (qa[i]) foreach (qa[i].f[j]) `check(qa[i].f[j] inside {[20:29]});
    `check(qa[0].f[2] == 25);
    `check(qa[0].c == 0 && qa[1].c == 1);
    `check(aa.size() == 2);
    foreach (aa[k]) begin
      `check(aa[k].a == 7);
      foreach (aa[k].f[j]) `check(aa[k].f[j] == 30 + j);
    end
    `check(aa["y"].g[1][0] == 9);
    `check(aa["x"].c == 1 && aa["y"].c == 0);
  endfunction
endclass

module t;
  Members m;
  FixedOfStructs f;
  ElemMembers e;
  bit [31:0] any;

  initial begin
    m = new;
    for (int n = 0; n < 5; ++n) begin
      `check(m.randomize());
      m.self_test();
      foreach (m.s.u[i]) any |= m.s.u[i];
    end
    `check(any != 0);  // Unconstrained, but randomized

    f = new;
    `check(f.randomize() with {sa[0].q.size() == 4;});
    `check(f.sa[0].a == 1 && f.sa[1].a == 2);
    `check(f.sa[0].q.size() == 4);
    foreach (f.sa[0].q[j]) `check(f.sa[0].q[j] == 100 + j);
    `check(f.sa[1].q.size() == 3);
    foreach (f.sa[1].q[j]) `check(f.sa[1].q[j] == 200 + j);
    `check(f.sa[0].aa["x"] == 40 && f.sa[1].aa["x"] == 41);

    e = new;
    for (int n = 0; n < 3; ++n) begin
      `check(e.randomize());
      e.self_test();
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
