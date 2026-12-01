// DESCRIPTION: Verilator: Verilog Test module
//
// Out-of-bounds array indexes in constraints. IEEE 1800-2023 18.5.8.1: "Invalid or
// out-of-bounds array indices are not automatically eliminated"; the read then follows
// 7.4.5 (7.4.6 in 1800-2017) and returns the Table 7-1 default, 0 here. The index is a
// 32-bit int (12.7.3, 18.5.8.1), so a[i+1] at the last 'i' of 'int a[4]' reads 0 and
// must not wrap to a[0].
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

int randomize_result;

class Fixed;
  rand int a[4];  // Power of 2
  rand int b[5];  // Not a power of 2
  constraint c {
    a[0] == 7; a[1] == 1; a[2] == 2;
    // a[4] reads 0, so a[3] == 100 (wrapping would read a[0] and give 107)
    foreach (a[i]) i == 3 -> a[i] == a[i + 1] + 100;
    b[0] == 9; b[1] == 1; b[2] == 2; b[3] == 3;
    // b[8] reads 0, so b[4] == 100 (wrapping to 3 bits would read b[0] and give 109)
    foreach (b[i]) i == 4 -> b[i] == b[i + 4] + 100;
  }
endclass

class FixedNeg;
  rand int a[4];
  constraint c {
    a[3] == 5;
    // a[-1] reads 0 (wrapping would read a[3] and give 105)
    foreach (a[i]) i == 0 -> a[i] == a[i - 1] + 100;
  }
endclass

class FixedRandIdx;
  rand int a[4];
  rand bit [3:0] k;  // A solver-chosen index, wider than the address
  rand int x;
  constraint c {
    foreach (a[i]) a[i] == 10 + i;
    k == 5;
    x == a[k] + 1;  // a[5] reads 0 (wrapping would read a[1] and give 12)
  }
endclass

class Dyn;
  rand int d[];
  constraint c {
    d.size() == 4;
    d[0] == 7; d[1] == 1; d[2] == 2;
    // d[4] reads 0, so d[3] == 100
    foreach (d[i]) i == 3 -> d[i] == d[i + 1] + 100;
  }
endclass

class DynUnsized;
  rand int d[];  // Size not constrained: the current size, 4
  rand int x;
  int j = 5;
  constraint c {
    foreach (d[i]) d[i] == 20 + i;
    x == d[j] + 1;  // d[5] reads 0
  }
endclass

class Que;
  rand int q[$];
  constraint c {
    q.size() == 3;
    q[0] == 4; q[1] == 5;
    foreach (q[i]) i == 2 -> q[i] == q[i + 1] + 100;  // q[3] reads 0
  }
endclass

module t;
  initial begin
    Fixed f;
    FixedNeg fn;
    FixedRandIdx fr;
    Dyn d;
    DynUnsized du;
    Que q;
    f = new;
    fn = new;
    fr = new;
    d = new;
    du = new;
    du.d = new[4];
    q = new;
    repeat (3) begin
      randomize_result = f.randomize();
      `checkd(randomize_result, 1);
      `checkd(f.a[3], 100);
      `checkd(f.a[0], 7);
      `checkd(f.b[4], 100);
      `checkd(f.b[0], 9);

      randomize_result = fn.randomize();
      `checkd(randomize_result, 1);
      `checkd(fn.a[0], 100);

      randomize_result = fr.randomize();
      `checkd(randomize_result, 1);
      `checkd(fr.k, 5);
      `checkd(fr.x, 1);

      randomize_result = d.randomize();
      `checkd(randomize_result, 1);
      `checkd(d.d.size(), 4);
      `checkd(d.d[3], 100);

      randomize_result = du.randomize();
      `checkd(randomize_result, 1);
      `checkd(du.d.size(), 4);
      `checkd(du.d[3], 23);
      `checkd(du.x, 1);

      randomize_result = q.randomize();
      `checkd(randomize_result, 1);
      `checkd(q.q.size(), 3);
      `checkd(q.q[2], 100);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
