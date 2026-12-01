// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Members of elements of arrays of structs and class handles in constraints
// (IEEE 1800-2023 18.5.8.1, 7.4.5, 8.12):
// - fixed-size arrays whose element count needs an index wider than 4 bits
//   (16 structs, 32 handles); the index is kept at full width (7.4.5)
// - an out-of-range element in a branch not taken: 'if (i != 0)' around
//   'it[i-1]' at i == 0
// - a read of an out-of-range element's member gives 0 (7.4.5)
// - a shallow copy (8.12) of an object with a queue or associative array of
//   structs: the copy's randomize() writes the copy's elements

// verilog_format: off
`define stop $stop
`define checkd(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got=%0d exp=%0d\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
// verilog_format: on

int randomize_result;

typedef struct {rand int x;} s_t;

class Item;
  rand int v;
endclass

class Struct16;
  rand s_t s[16];
  constraint c {
    foreach (s[i]) s[i].x == i + 100;
  }
endclass

class Handle32;
  rand Item it[32];
  constraint c {
    it[20].v == 5;
    foreach (it[i]) {
      it[i].v inside {[-1000 : 1000]};
      if (i != 0) it[i].v > it[i-1].v;
    }
  }
  function new;
    foreach (it[i]) it[i] = new;
  endfunction
endclass

class OutOfRange;
  rand s_t s[4];
  rand int y;
  int k;
  constraint c {
    foreach (s[i]) s[i].x == i + 1;
    y == s[k].x;
  }
endclass

class QueueCopy;
  rand s_t q[$];
  rand s_t a[int];
  constraint c {
    foreach (q[i]) q[i].x == i + 7;
    a[3].x == 33;
  }
  function new;
    q = '{'{x: 0}, '{x: 0}};
    a[3] = '{x: 0};
  endfunction
endclass

module t;
  initial begin
    automatic Struct16 s16 = new;
    automatic Handle32 h32 = new;
    automatic OutOfRange oor = new;
    automatic QueueCopy q1 = new;
    automatic QueueCopy q2;

    randomize_result = s16.randomize();
    `checkd(randomize_result, 1);
    foreach (s16.s[i]) `checkd(s16.s[i].x, i + 100);

    randomize_result = h32.randomize();
    `checkd(randomize_result, 1);
    `checkd(h32.it[20].v, 5);
    for (int i = 1; i < 32; i++) if (h32.it[i].v <= h32.it[i-1].v) `stop;

    oor.k = 2;
    randomize_result = oor.randomize();
    `checkd(randomize_result, 1);
    `checkd(oor.y, 3);
    oor.k = 7;
    randomize_result = oor.randomize();
    `checkd(randomize_result, 1);
    `checkd(oor.y, 0);
    oor.k = -1;
    randomize_result = oor.randomize();
    `checkd(randomize_result, 1);
    `checkd(oor.y, 0);

    randomize_result = q1.randomize();
    `checkd(randomize_result, 1);
    q2 = new q1;
    q2.q[0].x = 0;
    q2.q[1].x = 0;
    q2.a[3].x = 0;
    randomize_result = q2.randomize();
    `checkd(randomize_result, 1);
    `checkd(q2.q[0].x, 7);
    `checkd(q2.q[1].x, 8);
    `checkd(q2.a[3].x, 33);
    `checkd(q1.q[0].x, 7);
    `checkd(q1.a[3].x, 33);

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
