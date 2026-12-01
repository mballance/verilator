// DESCRIPTION: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);

class Item;
  rand bit [7:0] a;
  rand bit [7:0] b;
  constraint c_ab { a < b; }
endclass

class Leaf;
  rand bit [7:0] a;
  constraint c_a { a < 200; }
endclass

class Holder;
  rand Leaf leaf;
  rand bit [7:0] x;
  constraint c_x { x > leaf.a; }
  function new;
    leaf = new;
  endfunction
endclass

module t;
  Item item;
  Holder holder;
  int ok;
  initial begin
    item = new;
    // The class site: 10 good solves
    repeat (10) begin
      ok = item.randomize();
      `checkh(ok, 1);
    end
    // The inline site: 2 good solves, 3 unsatisfiable
    repeat (2) begin
      ok = item.randomize() with { a == 1; };
      `checkh(ok, 1);
    end
    repeat (3) begin
      ok = item.randomize() with { b == 0; };
      `checkh(ok, 0);
    end
    // A solve across objects: 4 good solves
    holder = new;
    repeat (4) begin
      ok = holder.randomize();
      `checkh(ok, 1);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
