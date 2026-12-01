// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Objects reached through associative arrays of rand class handles, arrays of arrays of
// them, and nested 'foreach'es over arrays of handles of several objects

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

class Leaf;
  rand int v;
  rand int w;
  constraint c_own {w inside {[0 : 9]};}
endclass

class Mid;
  rand Leaf by_name[string];
  rand Leaf q[$];
  rand Leaf one;
  function new(int n);
    by_name["a"] = new;
    by_name["b"] = new;
    repeat (n) begin
      Leaf l = new;
      q.push_back(l);
    end
    one = new;
  endfunction
endclass

class Top;
  string key = "b";
  int pick = 1;
  rand Mid mids[int];
  rand Mid holder;
  rand Leaf grid[int][$];
  constraint c_key {holder.by_name[key].v == 17;}
  constraint c_lit {holder.by_name["a"].v == 18;}
  // A 'foreach' over an associative array, its key read as a value
  constraint c_assoc {foreach (mids[i]) mids[i].one.v == i * 3;}
  // Nested over an array of another object, through the loop variable
  constraint c_nested {
    foreach (mids[i])
      foreach (mids[i].q[j])
        mids[i].q[j].v == 10 * i + j;
  }
  // Over an array of arrays of handles, all its dimensions
  constraint c_grid {
    foreach (grid[i])
      foreach (grid[i][j])
        grid[i][j].v == 100 + i + j;
  }
  // A state index into an array of handles of another object
  constraint c_state_idx {holder.q[pick].w == 7;}
  function new();
    mids[2] = new(2);
    mids[5] = new(3);
    holder = new(2);
    for (int i = 0; i < 3; ++i) begin
      for (int j = 0; j <= i; ++j) begin
        Leaf l = new;
        grid[i * 4].push_back(l);
      end
    end
  endfunction
endclass

// Null and missing elements: their objects are not read when a guard rules them out
class Guarded;
  rand Leaf m[int];
  rand int count;
  constraint c {
    foreach (m[i]) if (m[i] != null) m[i].v == i;
    count == m.num();
  }
endclass

module t;
  int randomize_result;
  initial begin
    automatic Top t = new;
    automatic Guarded g = new;
    repeat (5) begin
      randomize_result = t.randomize();
      `checkd(randomize_result, 1);
      `checkd(t.holder.by_name["b"].v, 17);
      `checkd(t.holder.by_name["a"].v, 18);
      foreach (t.mids[i]) begin
        `checkd(t.mids[i].one.v, i * 3);
        foreach (t.mids[i].q[j]) begin
          `checkd(t.mids[i].q[j].v, 10 * i + j);
          // Their own constraints are solved with them
          if (t.mids[i].q[j].w < 0 || t.mids[i].q[j].w > 9) $stop;
        end
      end
      foreach (t.grid[i]) foreach (t.grid[i][j]) `checkd(t.grid[i][j].v, 100 + i + j);
      `checkd(t.holder.q[1].w, 7);
    end
    // The key is read on each call
    t.key = "a";
    t.pick = 0;
    void'(t.c_lit.constraint_mode(0));
    randomize_result = t.randomize();
    `checkd(randomize_result, 1);
    `checkd(t.holder.by_name["a"].v, 17);
    `checkd(t.holder.q[0].w, 7);
    // An element added is iterated
    t.mids[9] = new(1);
    randomize_result = t.randomize();
    `checkd(randomize_result, 1);
    `checkd(t.mids[9].one.v, 27);
    `checkd(t.mids[9].q[0].v, 90);

    g.m[3] = new;
    g.m[4] = null;
    g.m[6] = new;
    randomize_result = g.randomize();
    `checkd(randomize_result, 1);
    `checkd(g.m[3].v, 3);
    `checkd(g.m[6].v, 6);
    `checkd(g.count, 3);
    `checkd(g.m.num(), 3);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
