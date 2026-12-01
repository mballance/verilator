// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// randc variables of objects solved together with the object holding them
// (IEEE 1800-2023 18.4.2, 18.5.8): each object keeps its own cycles

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

int randomize_result;

class Item;
  randc bit [1:0] c;
  rand bit [3:0] other;
endclass

class Holder;
  rand Item a;
  rand Item items[$];
  rand bit [1:0] limit;
  // The cycle of each object is of the values the constraints allow
  constraint c_limit {
    limit == 2;
    a.c < 3;
    foreach (items[i]) items[i].c != limit;
  }
  function new;
    a = new;
    repeat (2) begin
      Item it = new;
      items.push_back(it);
    end
  endfunction
endclass

module t;
  initial begin
    automatic Holder h = new;
    automatic bit [3:0] seen_a = 0;
    automatic bit [3:0] seen0 = 0;
    automatic bit [3:0] seen1 = 0;
    // Three cycles of three values each
    repeat (3) begin
      seen_a = 0;
      seen0 = 0;
      seen1 = 0;
      repeat (3) begin
        randomize_result = h.randomize();
        `checkd(randomize_result, 1);
        if (h.a.c >= 3 || h.items[0].c == 2 || h.items[1].c == 2) $stop;
        `checkd(seen_a[h.a.c], 0);
        `checkd(seen0[h.items[0].c], 0);
        `checkd(seen1[h.items[1].c], 0);
        seen_a[h.a.c] = 1;
        seen0[h.items[0].c] = 1;
        seen1[h.items[1].c] = 1;
      end
      `checkd(seen_a, 4'b0111);
      `checkd(seen0, 4'b1011);
      `checkd(seen1, 4'b1011);
    end
    // With its rand_mode() off, a randc variable keeps its value
    h.a.c.rand_mode(0);
    h.a.c = 1;
    repeat (4) begin
      randomize_result = h.randomize();
      `checkd(randomize_result, 1);
      `checkd(h.a.c, 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
