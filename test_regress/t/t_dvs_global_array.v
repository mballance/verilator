// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Constraints across objects (IEEE 1800-2023 18.5.8) with --solver-dvs: the constraints of
// one object read a dynamic array or queue of scalars of another ('c.a.size()', 'c.a[i]',
// 'c.a.sum()'), an import array of the array export of the other object's part

// verilog_format: off
`define stop $stop
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);
// verilog_format: on

class Child;
  rand int a[];
  rand bit [7:0] q[$];  // Constrained by importers only
  rand bit [3:0] bq[$:3];  // Bounded: at most 4 elements
  rand bit [3:0] u[];
  constraint c {
    a.size() < 10;
    foreach (a[i]) a[i] inside {[0 : 30]};
  }
endclass

// A parent fixes the size of a child's array and constrains its elements, through 'foreach'
// and a reduction; only the parent constrains the size of the queues
class Parent;
  rand Child c;
  rand int total;
  constraint p {
    c.a.size() == 3;
    foreach (c.a[i]) c.a[i] > 5;
    c.a.sum() == 40;
    total == c.a.sum() + 1;
    c.q.size() == 5;
    foreach (c.q[i]) int'(c.q[i]) == i * 2;
    c.bq.size() > 0;
    c.u.size() == 4;
    foreach (c.u[i]) c.u[i] < 4;
    unique {c.u};
  }
  function new;
    c = new;
  endfunction
endclass

// A parent limits the size of a child's array that the child also constrains
class Limit;
  rand Child c;
  constraint p {
    c.a.size() inside {[6 : 12]};
  }
  function new;
    c = new;
  endfunction
endclass

// A guarded and an unguarded read through a handle that may be null
class Guarded;
  rand Child c;
  rand int x;
  constraint p {
    if (c != null) {
      c.a.size() == 2;
      x == c.a.sum();
    } else {
      x == -1;
    }
  }
endclass

class Unguarded;
  rand Child c;
  rand int x;
  constraint p {x == c.a.size();}
endclass

// The array layout of a derived class has its base class's first
class Base;
  rand int ba[];
  constraint b {foreach (ba[i]) ba[i] inside {[1 : 9]};}
endclass

class Derived extends Base;
  rand bit [15:0] da[];
  constraint d {foreach (da[i]) da[i] > 100;}
endclass

class Holder;
  rand Base h;  // A Derived object
  rand Derived d;
  constraint p {
    h.ba.size() == 2;
    foreach (h.ba[i]) h.ba[i] == 7;
    d.ba.size() == 3;
    d.da.size() == 1;
    d.da[0] < 105;
  }
  function new;
    Derived obj = new;
    h = obj;
    d = new;
  endfunction
endclass

// randomize() with {...}: a site part, which imports the arrays of the object randomized, and
// through its handles those of other objects
class Owner;
  rand int own[];
  rand Child c;
  constraint o {own.size() < 5;}
  function new;
    c = new;
  endfunction
  function int inClass();
    return randomize() with {
      own.size() == 4;
      foreach (own[i]) own[i] == i + 100;
      c.a.size() == 1;
    };
  endfunction
endclass

module t;
  initial begin
    Parent p;
    Limit l;
    Guarded g;
    Unguarded u;
    Holder h;
    Owner o;
    Derived dobj;
    int sum;

    p = new;
    repeat (10) begin
      `check(p.randomize() == 1);
      `check(p.c.a.size() == 3);
      sum = 0;
      foreach (p.c.a[i]) begin
        `check(p.c.a[i] > 5 && p.c.a[i] <= 30);
        sum += p.c.a[i];
      end
      `check(sum == 40);
      `check(p.total == 41);
      `check(p.c.q.size() == 5);
      foreach (p.c.q[i]) `check(int'(p.c.q[i]) == i * 2);
      `check(p.c.bq.size() >= 1 && p.c.bq.size() <= 4);
      `check(p.c.u.size() == 4);
      foreach (p.c.u[i]) for (int j = 0; j < i; ++j) `check(p.c.u[i] != p.c.u[j]);
    end

    // The child inactive: its array keeps its values, read as a state value
    p.c.rand_mode(0);
    p.c.a = '{10, 10, 20};
    `check(p.randomize() == 1);
    `check(p.c.a.size() == 3 && p.c.a[0] == 10 && p.c.a[1] == 10 && p.c.a[2] == 20);
    `check(p.total == 41);
    p.c.rand_mode(1);

    // The child's array inactive: held, its size too, though only the parent sizes the queue
    p.c.q.rand_mode(0);
    p.c.q = '{0, 2, 4, 6, 8};
    `check(p.randomize() == 1);
    `check(p.c.q.size() == 5 && p.c.q[4] == 8);
    p.c.q.rand_mode(1);

    l = new;
    repeat (10) begin
      `check(l.randomize() == 1);
      `check(l.c.a.size() >= 6 && l.c.a.size() <= 9);
      foreach (l.c.a[i]) `check(l.c.a[i] inside {[0 : 30]});
    end

    g = new;
    `check(g.randomize() == 1);
    `check(g.x == -1);
    g.c = new;
    `check(g.randomize() == 1);
    `check(g.c.a.size() == 2);
    `check(g.x == g.c.a[0] + g.c.a[1]);

    // Fails, warned once
    u = new;
    `check(u.randomize() == 0);

    h = new;
    repeat (5) begin
      `check(h.randomize() == 1);
      `check(h.h.ba.size() == 2 && h.h.ba[0] == 7 && h.h.ba[1] == 7);
      `check($cast(dobj, h.h));
      foreach (dobj.da[i]) `check(dobj.da[i] > 100);
      `check(h.d.ba.size() == 3);
      foreach (h.d.ba[i]) `check(h.d.ba[i] inside {[1 : 9]});
      `check(h.d.da.size() == 1 && h.d.da[0] > 100 && h.d.da[0] < 105);
    end

    o = new;
    repeat (5) begin
      `check(o.randomize() with {
        own.size() == 2;
        own.sum() == 10;
        foreach (own[i]) own[i] > 0;
        c.a.size() == 2;
        foreach (c.a[i]) c.a[i] == own[i];
      } == 1);
      `check(o.own.size() == 2 && o.own[0] + o.own[1] == 10 && o.own[0] > 0 && o.own[1] > 0);
      `check(o.c.a.size() == 2 && o.c.a[0] == o.own[0] && o.c.a[1] == o.own[1]);
      `check(o.inClass() == 1);
      `check(o.own.size() == 4);
      foreach (o.own[i]) `check(o.own[i] == i + 100);
      `check(o.c.a.size() == 1 && o.c.a[0] inside {[0 : 30]});
    end

    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
