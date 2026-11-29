// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Constraints on the elements of a fixed-size unpacked array of queues or
// dynamic arrays ('int q[2:0][$]', IEEE 1800-2023 7.4.5, 7.10) in a 'foreach'
// over all its dimensions (18.5.8.1) and at constant indices, with rows of
// different sizes that the code changes between randomize() calls: the
// solved values are the elements' (18.5.8)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class N;
  rand int q[2:0][$];  // Rows of 2
  rand int x;
  rand int qr[2:0][$];  // Rows of 1, 2, 3, then 2, 3, 4
  rand bit [7:0] d[2][];  // Dynamic arrays, rows of 3
  constraint c_q {
    foreach (q[i, j]) q[i][j] == 10 * i + j;
    x == q[2][1];
  }
  constraint c_qr {
    foreach (qr[i, j]) qr[i][j] == 100 * i + j;
    qr[2][1] == 201;
  }
  constraint c_d {foreach (d[i, j]) d[i][j] == 8'(20 * i + j);}
endclass

module t;
  initial begin
    N n;
    n = new;
    for (int i = 0; i < 3; ++i) begin
      n.q[i] = '{0, 0};
      for (int j = 0; j <= i; ++j) n.qr[i].push_back(0);
    end
    for (int i = 0; i < 2; ++i) n.d[i] = new[3];
    for (int k = 0; k < 4; ++k) begin
      if (k == 2) for (int i = 0; i < 3; ++i) n.qr[i].push_back(0);
      `check(n.randomize() == 1);
      for (int i = 0; i < 3; ++i) begin
        `check(n.q[i].size() == 2);
        for (int j = 0; j < 2; ++j) `check(n.q[i][j] == 10 * i + j);
        `check(n.qr[i].size() == i + (k >= 2 ? 2 : 1));
        foreach (n.qr[i][j]) `check(n.qr[i][j] == 100 * i + j);
      end
      `check(n.x == 21);
      for (int i = 0; i < 2; ++i) for (int j = 0; j < 3; ++j) `check(n.d[i][j] == 20 * i + j);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
