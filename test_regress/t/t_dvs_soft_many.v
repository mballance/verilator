// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// More than 64 soft constraints in one randomize() call with --solver-dvs:
// of conflicting ones the later wins (IEEE 1800-2023 18.5.13)

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Many;
  rand bit [7:0] w;
  rand bit [7:0] x;
  rand bit [7:0] z;
  rand bit [7:0] arr[30];
  rand bit [7:0] y0;
  rand bit [7:0] y1;
  rand bit [7:0] y2;
  rand bit [7:0] y3;
  rand bit [7:0] y4;
  rand bit [7:0] y5;
  rand bit [7:0] y6;
  rand bit [7:0] y7;
  rand bit [7:0] y8;
  rand bit [7:0] y9;
  rand bit [7:0] y10;
  rand bit [7:0] y11;
  rand bit [7:0] y12;
  rand bit [7:0] y13;
  rand bit [7:0] y14;
  rand bit [7:0] y15;
  rand bit [7:0] y16;
  rand bit [7:0] y17;
  rand bit [7:0] y18;
  rand bit [7:0] y19;
  rand bit [7:0] y20;
  rand bit [7:0] y21;
  rand bit [7:0] y22;
  rand bit [7:0] y23;
  rand bit [7:0] y24;
  rand bit [7:0] y25;
  rand bit [7:0] y26;
  rand bit [7:0] y27;
  rand bit [7:0] y28;
  rand bit [7:0] y29;
  rand bit [7:0] y30;
  rand bit [7:0] y31;
  rand bit [7:0] y32;
  rand bit [7:0] y33;
  rand bit [7:0] y34;
  rand bit [7:0] y35;
  rand bit [7:0] y36;
  rand bit [7:0] y37;
  rand bit [7:0] y38;
  rand bit [7:0] y39;
  constraint c_soft {
    soft w == 8'd1;
    // 100 that conflict: only the last can hold
    soft x == 8'd0;
    soft x == 8'd1;
    soft x == 8'd2;
    soft x == 8'd3;
    soft x == 8'd4;
    soft x == 8'd5;
    soft x == 8'd6;
    soft x == 8'd7;
    soft x == 8'd8;
    soft x == 8'd9;
    soft x == 8'd10;
    soft x == 8'd11;
    soft x == 8'd12;
    soft x == 8'd13;
    soft x == 8'd14;
    soft x == 8'd15;
    soft x == 8'd16;
    soft x == 8'd17;
    soft x == 8'd18;
    soft x == 8'd19;
    soft x == 8'd20;
    soft x == 8'd21;
    soft x == 8'd22;
    soft x == 8'd23;
    soft x == 8'd24;
    soft x == 8'd25;
    soft x == 8'd26;
    soft x == 8'd27;
    soft x == 8'd28;
    soft x == 8'd29;
    soft x == 8'd30;
    soft x == 8'd31;
    soft x == 8'd32;
    soft x == 8'd33;
    soft x == 8'd34;
    soft x == 8'd35;
    soft x == 8'd36;
    soft x == 8'd37;
    soft x == 8'd38;
    soft x == 8'd39;
    soft x == 8'd40;
    soft x == 8'd41;
    soft x == 8'd42;
    soft x == 8'd43;
    soft x == 8'd44;
    soft x == 8'd45;
    soft x == 8'd46;
    soft x == 8'd47;
    soft x == 8'd48;
    soft x == 8'd49;
    soft x == 8'd50;
    soft x == 8'd51;
    soft x == 8'd52;
    soft x == 8'd53;
    soft x == 8'd54;
    soft x == 8'd55;
    soft x == 8'd56;
    soft x == 8'd57;
    soft x == 8'd58;
    soft x == 8'd59;
    soft x == 8'd60;
    soft x == 8'd61;
    soft x == 8'd62;
    soft x == 8'd63;
    soft x == 8'd64;
    soft x == 8'd65;
    soft x == 8'd66;
    soft x == 8'd67;
    soft x == 8'd68;
    soft x == 8'd69;
    soft x == 8'd70;
    soft x == 8'd71;
    soft x == 8'd72;
    soft x == 8'd73;
    soft x == 8'd74;
    soft x == 8'd75;
    soft x == 8'd76;
    soft x == 8'd77;
    soft x == 8'd78;
    soft x == 8'd79;
    soft x == 8'd80;
    soft x == 8'd81;
    soft x == 8'd82;
    soft x == 8'd83;
    soft x == 8'd84;
    soft x == 8'd85;
    soft x == 8'd86;
    soft x == 8'd87;
    soft x == 8'd88;
    soft x == 8'd89;
    soft x == 8'd90;
    soft x == 8'd91;
    soft x == 8'd92;
    soft x == 8'd93;
    soft x == 8'd94;
    soft x == 8'd95;
    soft x == 8'd96;
    soft x == 8'd97;
    soft x == 8'd98;
    soft x == 8'd99;
    // 40 that hold
    soft y0 == 8'd1;
    soft y1 == 8'd2;
    soft y2 == 8'd3;
    soft y3 == 8'd4;
    soft y4 == 8'd5;
    soft y5 == 8'd6;
    soft y6 == 8'd7;
    soft y7 == 8'd8;
    soft y8 == 8'd9;
    soft y9 == 8'd10;
    soft y10 == 8'd11;
    soft y11 == 8'd12;
    soft y12 == 8'd13;
    soft y13 == 8'd14;
    soft y14 == 8'd15;
    soft y15 == 8'd16;
    soft y16 == 8'd17;
    soft y17 == 8'd18;
    soft y18 == 8'd19;
    soft y19 == 8'd20;
    soft y20 == 8'd21;
    soft y21 == 8'd22;
    soft y22 == 8'd23;
    soft y23 == 8'd24;
    soft y24 == 8'd25;
    soft y25 == 8'd26;
    soft y26 == 8'd27;
    soft y27 == 8'd28;
    soft y28 == 8'd29;
    soft y29 == 8'd30;
    soft y30 == 8'd31;
    soft y31 == 8'd32;
    soft y32 == 8'd33;
    soft y33 == 8'd34;
    soft y34 == 8'd35;
    soft y35 == 8'd36;
    soft y36 == 8'd37;
    soft y37 == 8'd38;
    soft y38 == 8'd39;
    soft y39 == 8'd40;
    // Conflicts with the first, past the first 64
    soft w == 8'd2;
    // Gives way to the hard constraint
    soft z == 8'd50;
    z > 8'd100;
  }
  constraint c_arr {
    foreach (arr[i]) soft arr[i] == 8'(i * 3);
  }
endclass

module t;
  Many m;
  initial begin
    m = new;
    repeat (5) begin
      `check(m.randomize() == 1);
      `check(m.w == 2);
      `check(m.x == 99);
      `check(m.z > 100);
      `check(m.y0 == 1);
      `check(m.y1 == 2);
      `check(m.y2 == 3);
      `check(m.y3 == 4);
      `check(m.y4 == 5);
      `check(m.y5 == 6);
      `check(m.y6 == 7);
      `check(m.y7 == 8);
      `check(m.y8 == 9);
      `check(m.y9 == 10);
      `check(m.y10 == 11);
      `check(m.y11 == 12);
      `check(m.y12 == 13);
      `check(m.y13 == 14);
      `check(m.y14 == 15);
      `check(m.y15 == 16);
      `check(m.y16 == 17);
      `check(m.y17 == 18);
      `check(m.y18 == 19);
      `check(m.y19 == 20);
      `check(m.y20 == 21);
      `check(m.y21 == 22);
      `check(m.y22 == 23);
      `check(m.y23 == 24);
      `check(m.y24 == 25);
      `check(m.y25 == 26);
      `check(m.y26 == 27);
      `check(m.y27 == 28);
      `check(m.y28 == 29);
      `check(m.y29 == 30);
      `check(m.y30 == 31);
      `check(m.y31 == 32);
      `check(m.y32 == 33);
      `check(m.y33 == 34);
      `check(m.y34 == 35);
      `check(m.y35 == 36);
      `check(m.y36 == 37);
      `check(m.y37 == 38);
      `check(m.y38 == 39);
      `check(m.y39 == 40);
      foreach (m.arr[i]) `check(m.arr[i] == 8'(i * 3));
    end
    // An inline soft constraint is later than the class's: it wins
    `check(m.randomize() with { soft x == 8'd200; } == 1);
    `check(m.x == 200);
    `check(m.w == 2);
    `check(m.y39 == 40);
    `check(m.z > 100);
    // The class's again
    `check(m.randomize() == 1);
    `check(m.x == 99);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
