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

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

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

    g.k = 1;
    `checkd(g.randomize(), 1);
    `checkd(g.m_mid.m_arr[1].m_x, 5);
    if (g.m_mid.m_arr[0].m_x >= g.m_mid.m_arr[1].m_x) `stop;
    if (g.m_mid.m_arr[1].m_x >= g.m_mid.m_arr[2].m_x) `stop;
`ifndef NO_GLOBAL_VAR_INDEX
    `checkd(g.y, 5);
    g.k = 3;
    `checkd(g.randomize(), 1);
    `checkd(g.y, 0);
    g.k = -1;
    `checkd(g.randomize(), 1);
    `checkd(g.y, 0);
`endif

    sa.k = 2;
    sa.j = 3;
    `checkd(sa.randomize(), 1);
    `checkd(sa.s[2].arr[3], 24);
    `checkd(sa.y, 24);
    sa.k = 3;
    sa.j = 1;
    `checkd(sa.randomize(), 1);
    `checkd(sa.y, 0);
    sa.k = -1;
    `checkd(sa.randomize(), 1);
    `checkd(sa.y, 0);
    sa.k = 1;
    sa.j = 4;
    `checkd(sa.randomize(), 1);
    `checkd(sa.y, 0);
    sa.k = 5;
    sa.j = 9;
    `checkd(sa.randomize(), 1);
    `checkd(sa.y, 0);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
