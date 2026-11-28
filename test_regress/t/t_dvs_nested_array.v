// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Nested dynamic arrays and queues with --solver-dvs: problem arrays of their leaves,
// 'foreach' over all their dimensions or the first, elements at any indices, and a
// constrained outer size

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef struct {
  rand bit [7:0] a;
  rand bit [7:0] b;
  bit [7:0] n;
} s_t;

// Ragged rows, a 'foreach' over all dimensions, the loop variables as values and as indices
class Ragged;
  rand int q[$][$];
  rand int d[][];
  rand bit [7:0] qf[$][3];
  rand bit [7:0] fq[2][$];
  rand byte q3[$][][$];
  constraint c_q {
    foreach (q[i, j]) {
      q[i][j] inside {[0 : 1000]};
      j == 0 -> q[i][j] == 100 * i;
      j > 0 -> q[i][j] == q[i][j - 1] + 1;
    }
  }
  constraint c_d {foreach (d[i, j]) d[i][j] == i - j;}
  constraint c_qf {foreach (qf[i, j]) qf[i][j] == 8'(i * 3 + j);}
  constraint c_fq {foreach (fq[i, j]) fq[i][j] == 8'(10 * i + j);}
  constraint c_q3 {foreach (q3[i, j, k]) q3[i][j][k] == byte'(i * 9 + j * 3 + k);}
  function new;
    q = '{'{0, 0}, '{0, 0, 0}, '{0}, '{}};
    d = new[3];
    d[0] = new[1];
    d[2] = new[4];
    qf = '{'{0, 0, 0}, '{0, 0, 0}};
    fq[0] = '{0};
    fq[1] = '{0, 0, 0};
    q3 = '{'{'{0}, '{0, 0}}, '{}, '{'{0, 0, 0}}};
  endfunction
  function void check;
    `check(q.size() == 4 && q[0].size() == 2 && q[1].size() == 3 && q[2].size() == 1);
    `check(q[3].size() == 0);
    foreach (q[i, j]) `check(q[i][j] == 100 * i + j);
    `check(d.size() == 3 && d[0].size() == 1 && d[1].size() == 0 && d[2].size() == 4);
    foreach (d[i, j]) `check(d[i][j] == i - j);
    foreach (qf[i, j]) `check(qf[i][j] == 8'(i * 3 + j));
    `check(fq[0].size() == 1 && fq[1].size() == 3);
    foreach (fq[i, j]) `check(fq[i][j] == 8'(10 * i + j));
    `check(q3.size() == 3 && q3[0][1].size() == 2 && q3[2][0].size() == 3);
    foreach (q3[i, j, k]) `check(q3[i][j][k] == byte'(i * 9 + j * 3 + k));
  endfunction
endclass

// Elements at constant indices, out of range included (0, IEEE 1800-2023 7.4.6); a 'foreach'
// over the first dimension; a STATE index
class Indexed;
  rand int d[][];
  rand int x;
  rand int y;
  rand int z;
  rand bit [7:0] r[$][$];
  int k = 1;
  constraint c_d {
    d[0][0] == 10;
    d[1][0] inside {20, 30, 40};
    d[1][1] > 50;
    d[1][1] < 60;
    d[0][2] inside {5, 15, 25};
    x == d[3][0];  // Out of range: 0
    y == d[0][7];  // Out of range: 0
    z == d[k][k];
  }
  constraint c_r {foreach (r[i]) r[i][0] == 8'(i + 1);}
  function new;
    d = new[2];
    d[0] = new[3];
    d[1] = new[2];
    r = '{'{0, 0}, '{0}, '{0, 0, 0}};
  endfunction
  function void check;
    `check(d.size() == 2 && d[0].size() == 3 && d[1].size() == 2);
    `check(d[0][0] == 10);
    `check(d[1][0] inside {20, 30, 40});
    `check(d[1][1] > 50 && d[1][1] < 60);
    `check(d[0][2] inside {5, 15, 25});
    `check(x == 0 && y == 0);
    `check(z == d[1][1]);
    foreach (r[i]) `check(r[i][0] == 8'(i + 1));
  endfunction
endclass

// A constrained outer size: rows dropped at the back, new ones as a resize makes them (empty,
// or of a fixed-size dimension's leaves), their leaves then solved
class Sized;
  rand int q[$][$];
  rand bit [7:0] f[$][2];
  rand int n;
  constraint c_n {n inside {[1 : 5]};}
  constraint c_q {
    q.size() == n;
    foreach (q[i, j]) q[i][j] == i * 10 + j;
  }
  constraint c_f {
    f.size() inside {[2 : 6]};
    f.size() != n;
    foreach (f[i, j]) f[i][j] == 8'(i + j * 100);
  }
  function new;
    q = '{'{0, 0}, '{0}, '{0, 0, 0}};
    f = '{'{0, 0}};
  endfunction
  function void check(const ref int rows[$]);
    `check(q.size() == n);
    for (int i = 0; i < n; ++i) `check(q[i].size() == (i < rows.size() ? rows[i] : 0));
    foreach (q[i, j]) `check(q[i][j] == i * 10 + j);
    `check(f.size() >= 2 && f.size() <= 6 && f.size() != n);
    foreach (f[i, j]) `check(f[i][j] == 8'(i + j * 100));
  endfunction
endclass

// Leaves of unpacked structs: a problem array per rand member
class Structs;
  rand s_t s[][];
  rand s_t t[$][2];
  constraint c_s {
    foreach (s[i, j]) {
      s[i][j].a < s[i][j].b;
      s[i][j].b == 8'(i * 4 + j + 1);
    }
  }
  constraint c_t {
    foreach (t[i, j]) t[i][j].a == 8'(i + j);
    t[1][0].b == t[0][0].a + 7;
  }
  function new;
    s_t e[2];
    s = new[2];
    s[0] = new[2];
    s[1] = new[3];
    t.push_back(e);
    t.push_back(e);
    foreach (s[i, j]) s[i][j].n = 8'hee;
  endfunction
  function void check;
    foreach (s[i, j]) begin
      `check(s[i][j].a < s[i][j].b);
      `check(s[i][j].b == 8'(i * 4 + j + 1));
      `check(s[i][j].n == 8'hee);
    end
    `check(t.size() == 2);
    foreach (t[i, j]) `check(t[i][j].a == 8'(i + j));
    `check(t[1][0].b == t[0][0].a + 7);
  endfunction
endclass

// A nested array that is not random, read in a 'foreach' over it; one random read in
// randomize() with {...}, and ordered by 'solve before'
class Mixed;
  bit [7:0] m[][];
  rand bit [7:0] x;
  rand int arr[][];
  rand int w;
  constraint c_m {
    foreach (m[i, j]) x != m[i][j];
    x < 6;
  }
  constraint c_order {solve arr before w;}
  function new;
    m = new[2];
    m[0] = '{0, 1};
    m[1] = '{2, 3, 4};
    arr = new[2];
    arr[1] = new[2];
  endfunction
endclass

module t;
  initial begin
    Ragged rg;
    Indexed ix;
    Sized sz;
    Structs st;
    Mixed mx;
    int rows[$];
    bit sizes[int];
    rg = new;
    ix = new;
    sz = new;
    st = new;
    mx = new;
    repeat (10) begin
      `check(rg.randomize() == 1);
      rg.check();
      `check(ix.randomize() == 1);
      ix.check();
      rows = {};
      foreach (sz.q[i]) rows.push_back(sz.q[i].size());
      `check(sz.randomize() == 1);
      sz.check(rows);
      sizes[sz.q.size() * 8 + sz.f.size()] = 1;
      `check(st.randomize() == 1);
      st.check();
      `check(mx.randomize() == 1);
      `check(mx.x == 5);
      `check(mx.randomize() with {w == arr[1][1] + 1;} == 1);
      `check(mx.w == mx.arr[1][1] + 1);
      `check(mx.arr.size() == 2 && mx.arr[0].size() == 0 && mx.arr[1].size() == 2);
    end
    `check(sizes.size() > 1);
    // A rand_mode() off: the leaves and outer size kept
    begin
      int held[$][$];
      sz.q.rand_mode(0);
      held = sz.q;
      `check(sz.randomize() == 1);
      `check(sz.q == held);
      `check(sz.n == held.size());
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
