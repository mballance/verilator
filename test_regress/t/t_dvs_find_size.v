// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// The size of the result of an array locator method in a constraint with --solver-dvs:
// solved as the number of the elements for which its 'with' clause holds

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

typedef enum bit [1:0] {
  READ,
  WRITE,
  FLUSH,
  INVALID
} cmd_e;

typedef struct {
  rand cmd_e kind;
  rand bit [3:0] len;
} entry_t;

class Fixed;
  rand cmd_e items[8];
  rand bit [7:0] v[6];
  constraint c_items {items.find(item) with (item == WRITE).size() == 3;}
  // With a named argument and its index
  constraint c_v {
    v.find(x) with (x.index < 3 && x > 8'd200).size() == 2;
    v.find_index(x) with (x < 8'd10).size() >= 2;
  }
  // At most one entry: whether any element matches
  constraint c_first {
    items.find_first(item) with (item == INVALID).size() == 1;
    items.find_last_index(item) with (item == FLUSH).size() == 0;
  }
endclass

class Dyn;
  rand bit [7:0] d[];
  rand int q[$];
  constraint c_size {
    d.size() inside {[4:8]};
    q.size() == 5;
  }
  constraint c_d {d.find(x) with (x > 8'd100).size() == 2;}
  constraint c_q {
    foreach (q[i]) q[i] inside {[0:9]};
    q.find_index(x) with (x == 7).size() == 2;
  }
endclass

// The array is not random: the condition reads a random variable
class State;
  int vals[8] = '{1, 2, 3, 4, 5, 6, 7, 8};
  rand int t;
  constraint c_t {
    t inside {[0:20]};
    vals.find(x) with (x > t).size() >= 3;
  }
endclass

class Struct;
  rand entry_t e[6];
  constraint c_e {
    e.find(item) with (item.kind == WRITE).size() == 2;
    e.find(item) with (item.len > 4'd12).size() == 1;
    e.find_index(x) with (x.index >= 3 && x.kind == READ).size() == 2;
    e.sum() with (int'(item.len)) <= 40;
  }
endclass

// A struct member that is not rand: a state value
typedef struct {cmd_e kind;} plain_t;
class Plain;
  rand plain_t p[4];
  rand bit [3:0] n;
  constraint c_n {n == p.find(item) with (item.kind == FLUSH).size();}
endclass

function automatic int count_cmd(cmd_e a[8], cmd_e c);
  int n = 0;
  foreach (a[i]) if (a[i] == c) n++;
  return n;
endfunction

module t;
  initial begin
    automatic Fixed f = new();
    automatic Dyn d = new();
    automatic State s = new();
    automatic Struct st = new();
    automatic Plain pl = new();
    automatic int n;
    automatic int first_write[int];
    automatic int ts[int];
    automatic int inl[int];
    repeat (100) begin
      `check(f.randomize() == 1);
      `check(count_cmd(f.items, WRITE) == 3);
      `check(count_cmd(f.items, INVALID) >= 1);
      `check(count_cmd(f.items, FLUSH) == 0);
      n = 0;
      foreach (f.v[i]) if (i < 3 && f.v[i] > 200) n++;
      `check(n == 2);
      n = 0;
      foreach (f.v[i]) if (f.v[i] < 10) n++;
      `check(n >= 2);
      foreach (f.items[i]) if (f.items[i] == WRITE) begin
        first_write[i] = 1;
        break;
      end

      `check(d.randomize() == 1);
      `check(d.d.size() >= 4 && d.d.size() <= 8);
      `check(d.q.size() == 5);
      n = 0;
      foreach (d.d[i]) if (d.d[i] > 100) n++;
      `check(n == 2);
      n = 0;
      foreach (d.q[i]) begin
        `check(d.q[i] >= 0 && d.q[i] <= 9);
        if (d.q[i] == 7) n++;
      end
      `check(n == 2);

      `check(s.randomize() == 1);
      `check(s.t >= 0 && s.t <= 5);
      ts[s.t] = 1;

      `check(st.randomize() == 1);
      n = 0;
      foreach (st.e[i]) if (st.e[i].kind == WRITE) n++;
      `check(n == 2);
      n = 0;
      foreach (st.e[i]) if (st.e[i].len > 12) n++;
      `check(n == 1);
      n = 0;
      foreach (st.e[i]) if (i >= 3 && st.e[i].kind == READ) n++;
      `check(n == 2);
      n = 0;
      foreach (st.e[i]) n += st.e[i].len;
      `check(n <= 40);

      `check(pl.randomize() == 1);
      n = 0;
      foreach (pl.p[i]) if (pl.p[i].kind == FLUSH) n++;
      `check(pl.n == n);

      // Inline constraints
      `check(f.randomize() with {items.find(item) with (item == READ).size() == 2;} == 1);
      `check(count_cmd(f.items, READ) == 2);
      `check(count_cmd(f.items, WRITE) == 3);
    end
    // Random, not one solution
    `check(first_write.num() > 1);
    `check(ts.num() > 1);
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
