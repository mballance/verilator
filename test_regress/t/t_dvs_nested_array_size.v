// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The size of a row of a nested array with --solver-dvs: not solved, a state value, with the
// warning of the SMT back-end

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Inner;
  rand int q[$][$];
  rand int x;
  constraint c {
    q[1].size() < 5;
    x == q[0].size() + q[1].size();
    foreach (q[i]) q[i][q[i].size() - 1] == 7;
  }
  function new;
    q = '{'{1, 2}, '{3, 4, 5}};
  endfunction
endclass

module t;
  initial begin
    Inner c;
    c = new;
    repeat (5) begin
      `check(c.randomize() == 1);
      `check(c.q.size() == 2 && c.q[0].size() == 2 && c.q[1].size() == 3);
      `check(c.x == 5);
      `check(c.q[0][1] == 7 && c.q[1][2] == 7);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
