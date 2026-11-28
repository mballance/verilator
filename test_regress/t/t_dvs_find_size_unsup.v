// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Array locator methods in a constraint that --solver-dvs does not support: other than as
// the size of their result, and the 'item' of an array of unpacked structs that is not of
// a fixed size indexed from 0, or over an array that is not random, not of a fixed size

typedef struct {rand bit [3:0] len;} entry_t;

class Cls;
  rand bit [7:0] a[4];
  rand bit [7:0] v;
  rand entry_t d[];
  rand entry_t f[1:4];
  int s[] = '{1, 2, 3};
  constraint c_size {d.size() == 3;}
  constraint c_elem {v == a.find_first(x) with (x > 8'd5)[0];}
  constraint c_dyn {d.find(item) with (item.len > 4'd2).size() == 1;}
  constraint c_dyn_sum {d.sum() with (int'(item.len)) == 7;}
  constraint c_range {f.find(item) with (item.len == 4'd1).size() == 1;}
  constraint c_state {s.find(item) with (item > v).size() == 1;}
endclass

module t;
  initial begin
    automatic Cls c = new;
    void'(c.randomize());
  end
endmodule
