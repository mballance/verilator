// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Out-of-range array reads in constraints give the element type's default, 0
// (IEEE 1800-2023 7.4.5), also:
// - in a global constraint through a member path (18.5.9):
//   'if (i != 0) m_mid.m_arr[i-1].m_x < m_mid.m_arr[i].m_x' at i == 0, and a
//   read of m_mid.m_arr[k].m_x with k out of range
// - in a member of an out-of-range element: 's[k].arr[j]' with k or j out of
//   range
// An out-of-range element of an array of class handles is null, so a read
// through it, like one through a null element in range, fails randomize()
// unless a guard rules it out (18.5.12)

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

int randomize_result;

class Inner;
  rand int m_x;
endclass

class Middle;
  rand Inner m_arr[3];
  function new;
    foreach (m_arr[i]) m_arr[i] = new;
  endfunction
endclass

class GlobalOrder;
  rand Middle m_mid;
  rand int y;
  int k;
  constraint c {
    foreach (m_mid.m_arr[i]) {
      m_mid.m_arr[i].m_x inside {[-100 : 100]};
      if (i != 0) m_mid.m_arr[i-1].m_x < m_mid.m_arr[i].m_x;
    }
    m_mid.m_arr[1].m_x == 5;
`ifndef NO_GLOBAL_VAR_INDEX
    y == m_mid.m_arr[k].m_x;
`endif
  }
  function new;
    m_mid = new;
  endfunction
endclass

// Reads guarded by a state condition on the handle
class Guarded;
  rand Middle m_mid;
  rand int y;
  rand int z;
  int k;
  constraint c {
    if (m_mid.m_arr[k] != null) y == m_mid.m_arr[k].m_x;
    else y == 77;
    (m_mid.m_arr[k] != null) -> z == m_mid.m_arr[k].m_x + 1;
    (m_mid.m_arr[k] == null) -> z == 78;
  }
  function new;
    m_mid = new;
  endfunction
endclass

// An array of handles of this object
class Own;
  rand Inner m_arr[3];
  rand int y;
  int k;
  constraint c {y == m_arr[k].m_x;}
  function new;
    foreach (m_arr[i]) m_arr[i] = new;
  endfunction
endclass

// A queue of handles of this object
class OwnQ;
  rand Inner m_q[$];
  rand int y;
  int k;
  constraint c {y == m_q[k].m_x;}
  function new;
    Inner inner;
    repeat (3) begin
      inner = new;
      m_q.push_back(inner);
    end
  endfunction
endclass

typedef struct {rand int arr[4];} sa_t;

class StructArr;
  rand sa_t s[3];
  rand int y;
  int k;
  int j;
  constraint c {
    foreach (s[a]) foreach (s[a].arr[b]) s[a].arr[b] == a * 10 + b + 1;
    y == s[k].arr[j];
  }
endclass

module t;
  initial begin
    automatic GlobalOrder g = new;
    automatic StructArr sa = new;
    automatic Guarded gd = new;
    automatic Own own = new;
    automatic OwnQ ownq = new;

    g.k = 1;
    randomize_result = g.randomize();
    `checkd(randomize_result, 1);
    `checkd(g.m_mid.m_arr[1].m_x, 5);
    if (g.m_mid.m_arr[0].m_x >= g.m_mid.m_arr[1].m_x) `stop;
    if (g.m_mid.m_arr[1].m_x >= g.m_mid.m_arr[2].m_x) `stop;
`ifndef NO_GLOBAL_VAR_INDEX
    `checkd(g.y, 5);
    // Out of range: a read through a null handle, so randomize() fails and
    // leaves y as it was
    g.k = 3;
    randomize_result = g.randomize();
    `checkd(randomize_result, 0);
    `checkd(g.y, 5);
    g.k = -1;
    randomize_result = g.randomize();
    `checkd(randomize_result, 0);
    `checkd(g.y, 5);
    // A null element in range
    g.k = 2;
    g.m_mid.m_arr[2] = null;
    randomize_result = g.randomize();
    `checkd(randomize_result, 0);
    `checkd(g.y, 5);
    g.m_mid.m_arr[2] = new;
    randomize_result = g.randomize();
    `checkd(randomize_result, 1);
    `checkd(g.y, g.m_mid.m_arr[2].m_x);

    gd.k = 1;
    randomize_result = gd.randomize();
    `checkd(randomize_result, 1);
    `checkd(gd.y, gd.m_mid.m_arr[1].m_x);
    `checkd(gd.z, gd.m_mid.m_arr[1].m_x + 1);
    gd.k = 3;
    randomize_result = gd.randomize();
    `checkd(randomize_result, 1);
    `checkd(gd.y, 77);
    `checkd(gd.z, 78);
    gd.k = -1;
    randomize_result = gd.randomize();
    `checkd(randomize_result, 1);
    `checkd(gd.y, 77);
    `checkd(gd.z, 78);
    gd.k = 0;
    gd.m_mid.m_arr[0] = null;
    randomize_result = gd.randomize();
    `checkd(randomize_result, 1);
    `checkd(gd.y, 77);
    `checkd(gd.z, 78);
`endif

    own.k = 2;
    randomize_result = own.randomize();
    `checkd(randomize_result, 1);
    `checkd(own.y, own.m_arr[2].m_x);
    own.y = 42;
    own.k = 3;
    randomize_result = own.randomize();
    `checkd(randomize_result, 0);
    `checkd(own.y, 42);
    own.k = -1;
    randomize_result = own.randomize();
    `checkd(randomize_result, 0);
    `checkd(own.y, 42);
    own.k = 1;
    own.m_arr[1] = null;
    randomize_result = own.randomize();
    `checkd(randomize_result, 0);
    `checkd(own.y, 42);

    ownq.k = 2;
    randomize_result = ownq.randomize();
    `checkd(randomize_result, 1);
    `checkd(ownq.y, ownq.m_q[2].m_x);
    ownq.y = 42;
    ownq.k = 3;
    randomize_result = ownq.randomize();
    `checkd(randomize_result, 0);
    `checkd(ownq.y, 42);
    ownq.k = 0;
    ownq.m_q[0] = null;
    randomize_result = ownq.randomize();
    `checkd(randomize_result, 0);
    `checkd(ownq.y, 42);

    sa.k = 2;
    sa.j = 3;
    randomize_result = sa.randomize();
    `checkd(randomize_result, 1);
    `checkd(sa.s[2].arr[3], 24);
    `checkd(sa.y, 24);
    sa.k = 3;
    sa.j = 1;
    randomize_result = sa.randomize();
    `checkd(randomize_result, 1);
    `checkd(sa.y, 0);
    sa.k = -1;
    randomize_result = sa.randomize();
    `checkd(randomize_result, 1);
    `checkd(sa.y, 0);
    sa.k = 1;
    sa.j = 4;
    randomize_result = sa.randomize();
    `checkd(randomize_result, 1);
    `checkd(sa.y, 0);
    sa.k = 5;
    sa.j = 9;
    randomize_result = sa.randomize();
    `checkd(randomize_result, 1);
    `checkd(sa.y, 0);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
