// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Values wider than 64 bits read whole with --solver-dvs: scalars, signed ones, a state
// operand, unpacked arrays and queues of them, 'unique', std::randomize(). Every 32-bit word
// is random. A wide value read through bit selects only, in a call with soft constraints,
// is solved as its words; so is one read whole there, which dv-solve narrows (comparisons,
// bitwise operators, a sum that needs no more than 64 bits, reductions, a state operand).
// Operators wider than 64 bits in a call with dynamic arrays.

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Scalar;
  rand bit [99:0] x;
  rand bit signed [79:0] s;
  bit [99:0] lim;  // A state operand
  constraint c {
    x > lim;
    x[99:96] != 4'hf;
    s < -80'sd1000;
    s > -(80'sd1 <<< 70);
  }
endclass

class Fixed;
  rand bit [71:0] a[3];
  constraint c {
    unique {a};
    foreach (a[i]) a[i][71:70] == 2'b0;
    a[0] + a[1] == a[2];
  }
endclass

class Queue;
  rand bit [79:0] q[$];
  constraint c {
    q.size() == 4;
    foreach (q[i]) {
      q[i][79:76] == 4'(i);
      if (i > 0) q[i] > q[i - 1];
    }
  }
endclass

class SoftWords;
  typedef struct packed {
    bit [39:0] hi;
    bit [39:0] lo;
  } pair_t;
  rand pair_t p;  // 80 bits, read through its members only
  constraint c {
    p.hi > 40'd5;
    soft p.lo == 40'd7;
  }
endclass

class SoftWhole;
  rand bit [99:0] x;
  rand bit signed [79:0] s;
  rand bit [71:0] a[2];
  rand bit [31:0] y;
  rand bit [31:0] z;
  rand bit [99:0] u;
  bit [99:0] lim;  // A state operand, as its words
  bit [99:0] set[2];  // A state array, as its elements' words
  constraint c {
    u inside {set};
    a.sum() with (72'(item[71:64])) < 72'd300;
    x > lim;
    x[99:96] != 4'hf;
    s < -80'sd1000;
    s > -(80'sd1 <<< 70);
    (a[0] ^ a[1]) == 72'hff_0000_0000_0000_0000;
    a.xor() != 0;
    100'(y) + 100'(z) > 100'h1_0000_0000;
  }
  constraint c_soft {
    soft x[3:0] == 4'h5;
    soft s[0] == 1'b1;
  }
endclass

class DistWhole;
  rand bit [79:0] w;
  rand bit [3:0] k;
  constraint c {
    k dist {0 := 1, [1 : 15] := 3};
    w > 80'h8000_0000_0000_0000_0000;
    w[3:0] == k;
  }
endclass

class RandcWhole;
  randc bit [3:0] r;
  rand bit [79:0] w;
  constraint c {w == ({r, 76'h0} | 80'h5);}
endclass

class ArrayWide;
  rand bit [7:0] q[];
  rand bit [99:0] w;
  constraint c {
    q.size() == 3;
    foreach (q[i]) q[i] == 8'(100'(i) + 100'd1);
    w > {4'h1, 96'h0};
    w % 100'd1000 == 100'(q[2]);
  }
endclass

module t;
  localparam int N = 32;

  // Number of the n values in vals that differ from the one before
  function automatic int changes(bit [31:0] vals[N]);
    int count = 0;
    for (int i = 1; i < N; ++i) count += vals[i] != vals[i - 1];
    return count;
  endfunction

  initial begin
    Scalar sc;
    Fixed fx;
    Queue qu;
    SoftWords sw;
    SoftWhole sh;
    ArrayWide aw;
    DistWhole dw;
    RandcWhole rw;
    bit seen_r[bit [3:0]];
    bit [31:0] xw0[N];
    bit [31:0] xw1[N];
    bit [31:0] xw2[N];
    bit [31:0] sw1[N];
    bit [31:0] qw1[N];
    bit [95:0] v;

    sc = new;
    sc.lim = {4'h7, 96'h0};
    for (int i = 0; i < N; ++i) begin
      `check(sc.randomize() == 1);
      `check(sc.x > sc.lim);
      `check(sc.x[99:96] != 4'hf);
      `check(sc.s < -80'sd1000);
      `check(sc.s > -(80'sd1 <<< 70));
      xw0[i] = sc.x[31:0];
      xw1[i] = sc.x[63:32];
      xw2[i] = sc.x[95:64];
      sw1[i] = sc.s[63:32];
    end
    `check(changes(xw0) > N / 2);
    `check(changes(xw1) > N / 2);
    `check(changes(xw2) > N / 2);
    `check(changes(sw1) > N / 2);

    fx = new;
    for (int i = 0; i < N; ++i) begin
      `check(fx.randomize() == 1);
      `check(fx.a[0] != fx.a[1] && fx.a[1] != fx.a[2] && fx.a[0] != fx.a[2]);
      `check(fx.a[0] + fx.a[1] == fx.a[2]);
      foreach (fx.a[j]) `check(fx.a[j][71:70] == 2'b0);
    end

    qu = new;
    for (int i = 0; i < N; ++i) begin
      `check(qu.randomize() == 1);
      `check(qu.q.size() == 4);
      foreach (qu.q[j]) begin
        `check(qu.q[j][79:76] == 4'(j));
        if (j > 0) `check(qu.q[j] > qu.q[j-1]);
      end
      qw1[i] = qu.q[2][63:32];
    end
    `check(changes(qw1) > N / 2);

    sw = new;
    for (int i = 0; i < N; ++i) begin
      `check(sw.randomize() == 1);
      `check(sw.p.hi > 40'd5);
      `check(sw.p.lo == 40'd7);
    end

    sh = new;
    sh.lim = {4'h7, 96'h0};
    sh.set = '{{4'h9, 96'h1234}, {4'h3, 64'h0, 32'hffff_ffff}};
    for (int i = 0; i < N; ++i) begin
      `check(sh.randomize() == 1);
      `check(sh.x > sh.lim && sh.x[99:96] != 4'hf && sh.x[3:0] == 4'h5);
      `check(sh.s < -80'sd1000 && sh.s > -(80'sd1 <<< 70) && sh.s[0] == 1'b1);
      `check((sh.a[0] ^ sh.a[1]) == 72'hff_0000_0000_0000_0000);
      `check((sh.a[0] ^ sh.a[1]) != 0);
      `check(100'(sh.y) + 100'(sh.z) > 100'h1_0000_0000);
      `check(sh.u == sh.set[0] || sh.u == sh.set[1]);
      `check(72'(sh.a[0][71:64]) + 72'(sh.a[1][71:64]) < 72'd300);
      xw0[i] = sh.x[31:0];
      xw1[i] = sh.x[63:32];
      xw2[i] = sh.x[95:64];
      sw1[i] = sh.s[63:32];
    end
    `check(changes(xw0) > N / 2);
    `check(changes(xw1) > N / 2);
    `check(changes(xw2) > N / 2);
    `check(changes(sw1) > N / 2);

    dw = new;
    for (int i = 0; i < N; ++i) begin
      `check(dw.randomize() == 1);
      `check(dw.w > 80'h8000_0000_0000_0000_0000 && dw.w[3:0] == dw.k);
      xw1[i] = dw.w[63:32];
    end
    `check(changes(xw1) > N / 2);

    rw = new;
    for (int i = 0; i < 16; ++i) begin
      `check(rw.randomize() == 1);
      `check(rw.w == ({rw.r, 76'h0} | 80'h5));
      seen_r[rw.r] = 1;
    end
    `check(seen_r.num() == 16);

    aw = new;
    for (int i = 0; i < N; ++i) begin
      `check(aw.randomize() == 1);
      `check(aw.q.size() == 3);
      foreach (aw.q[j]) `check(aw.q[j] == 8'(j + 1));
      `check(aw.w > {4'h1, 96'h0} && aw.w % 100'd1000 == 100'(aw.q[2]));
      xw0[i] = aw.w[31:0];
    end
    `check(changes(xw0) > N / 2);

    for (int i = 0; i < N; ++i) begin
      `check(std::randomize(v) with {
        v[95:64] == 32'h1234_5678;
        v[31:0] != 0;
        v < 96'h1234_5678_8000_0000_0000_0000;
      } == 1);
      `check(v[95:64] == 32'h1234_5678 && v[31:0] != 0 && v[63:32] < 32'h8000_0000);
      xw0[i] = v[31:0];
    end
    `check(changes(xw0) > N / 2);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
