// DESCRIPTION: Verilator: Verilog Test module
//
// Out-of-bounds unpacked array indexes, IEEE 1800-2023 7.4.5 (7.4.6 in 1800-2017):
// "Reading from an unpacked array of any kind with an invalid index shall return the
// value specified in Table 7-1. Writing to an array with an invalid index shall perform
// no operation". The index is self-determined (11.5.1), so 'i + 1' with an int 'i' is a
// 32-bit value and is not reduced to the bits needed to address the array: a[i+1] at
// the last 'i' of a power-of-2 array must not wrap to a[0].
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d (%s !== %s)\n", `__FILE__,`__LINE__, (gotv), (expv), `"gotv`", `"expv`"); `stop; end while(0);
// verilog_format: on

module t;
  typedef struct packed {
    bit [7:0] a;
    int b;
  } ps_t;
  int pa[4];  // Power of 2
  ps_t ps[4];  // Packed struct element
  int pb[5];  // Not a power of 2
  int pr[1:4];  // Power of 2, not from 0
  int pm[4][4];  // Two dimensions
  logic [7:0] pl[8];  // 4-state element
  int pd[];  // Dynamic
  int q[$];  // Queue
  int i, j, n, r;
  logic signed [1:0] s2;  // Signed and no wider than the address
  logic signed [3:0] s4;
  logic [39:0] w40;  // Wider than 32 bits
  logic [69:0] w70;  // Wider than 64 bits
  logic [1:0] u2;  // Narrow unsigned: always in range for pa
  int unsigned ui;

  initial begin
    foreach (pa[k]) pa[k] = 10 + k;
    foreach (pb[k]) pb[k] = 20 + k;
    foreach (pr[k]) pr[k] = 40 + k;
    foreach (pm[k, l]) pm[k][l] = 100 + 10 * k + l;
    foreach (pl[k]) pl[k] = 8'(50 + k);
    foreach (ps[k]) ps[k] = '{a: 8'(k + 1), b: 70 + k};
    pd = new[4];
    foreach (pd[k]) pd[k] = 30 + k;
    q = '{60, 61, 62, 63};
    i = 3;
    j = 4;
    n = -1;

    // Reads, in range
    `checkd(pa[i], 13);
    `checkd(pb[j], 24);
    `checkd(pr[i], 43);
    // Reads out of range return 0 (int); they must not wrap
    `checkd(pa[i + 1], 0);
    `checkd(pa[i - 4], 0);
    `checkd(pa[n], 0);
    `checkd(pa[i + 5], 0);
    `checkd(pb[j + 1], 0);
    `checkd(pb[j + 4], 0);  // 8 fits in 3 bits; it wrapped to pb[0]
    `checkd(pr[i + 2], 0);  // pr[5]
    `checkd(pr[i - 3], 0);  // pr[0]
    `checkd(pd[i + 1], 0);
    `checkd(q[i + 1], 0);
    ui = 32'hffff_ffff;
    `checkd(pa[ui], 0);
    // Out of range in a two-dimensional array, the inner index
    `checkd(pm[1][i + 1], 0);
    `checkd(pm[i][1], 131);
    // A packed struct element reads 0, not element 0
    `checkd(ps[i + 1], 40'h0);
    `checkd(ps[i].b, 73);
    // A four-state element reads X out of range (Table 7-1); Verilator gives the
    // --x-assign value, so only the in-range read is checked
    `checkd(pl[i + 4], 8'd57);

    // Signed index narrower than or as wide as the address: negative is out of range
    s2 = -1;  // pa[-1], not pa[3]
    `checkd(pa[s2], 0);
    s2 = 1;
    `checkd(pa[s2], 11);
    s4 = -8;
    `checkd(pa[s4], 0);
    s4 = 3;
    `checkd(pa[s4], 13);

    // Wide index: any upper bit set is out of range
    w40 = 40'h1_0000_0002;
    `checkd(pa[w40], 0);
    w40 = 40'h2;
    `checkd(pa[w40], 12);
    w70 = {6'h1, 64'h1};
    `checkd(pa[w70], 0);
    w70 = 70'h1;
    `checkd(pa[w70], 11);

    // Narrow unsigned index: in range, unchanged
    u2 = 3;
    `checkd(pa[u2], 13);

    // Constant out-of-range index reads 0 too
    `checkd(pa[4], 0);
    `checkd(pb[8], 0);

    // Writes out of range are ignored, and must not change another element
    pa[i + 1] = 99;
    pa[n] = 98;
    pb[j + 4] = 97;
    pr[i - 3] = 96;
    pm[1][i + 1] = 95;
    s2 = -1;
    pa[s2] = 94;
    w40 = 40'h1_0000_0000;
    pa[w40] = 93;
    foreach (pa[k]) `checkd(pa[k], 10 + k);
    foreach (pb[k]) `checkd(pb[k], 20 + k);
    foreach (pr[k]) `checkd(pr[k], 40 + k);
    foreach (pm[k, l]) `checkd(pm[k][l], 100 + 10 * k + l);
    // In-range writes still work
    pa[i] = 77;
    `checkd(pa[3], 77);
    pa[s2 + 1] = 70;
    `checkd(pa[0], 70);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
