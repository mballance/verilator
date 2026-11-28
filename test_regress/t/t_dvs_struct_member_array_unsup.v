// DESCRIPTION: Verilator: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// Array members of rand structs that --solver-dvs does not support

class Item;
  rand int v;
endclass

class OfHandles;
  typedef struct {rand Item h[];} s_t;
  rand s_t s;
  constraint c {s.h.size() == 2;}
endclass

class OfStructs;
  typedef struct {rand int x;} e_t;
  typedef struct {rand e_t q[$];} s_t;
  rand s_t s;
  constraint c {s.q.size() == 2;}
endclass

class AssocOfArrays;
  typedef struct {rand int a[int][2];} s_t;
  rand s_t s;
  constraint c {s.a[1][0] == 2;}
endclass

class RandIndex;
  typedef struct {rand int d[];} s_t;
  rand s_t sa[2];
  rand bit k;
  constraint c {sa[k].d.size() == 2;}
endclass

class StateIndex;
  typedef struct {rand int d[];} s_t;
  rand s_t sa[2];
  bit k;
  constraint c {sa[k].d.size() == 2;}
endclass

class Whole;
  typedef struct {rand int d[];} s_t;
  rand s_t s;
  constraint c {s.d.sum() == 5;}
endclass

class ElemOfElem;
  typedef struct {rand int d[];} e_t;
  rand e_t q[];
  constraint c {foreach (q[i]) q[i].d.size() == 1;}
endclass

class ElemOfStateElem;
  typedef struct {
    rand int d[];
    int a;
  } e_t;
  e_t q[];
  rand int x;
  constraint c {foreach (q[i]) foreach (q[i].d[j]) x != q[i].d[j];}
endclass

class FieldIndex;
  typedef struct {
    rand int f[3];
    rand bit [1:0] a;
  } e_t;
  rand e_t q[];
  constraint c {foreach (q[i]) q[i].f[q[i].a] == 1;}
endclass

/* verilator lint_off SIDEEFFECT */
class FieldWhole;
  typedef struct {rand int f[3];} e_t;
  rand e_t aa[int];
  constraint c {foreach (aa[k]) aa[k].f == '{1, 2, 3};}
endclass
/* verilator lint_on SIDEEFFECT */

class Mode;
  typedef struct {rand int d[];} s_t;
  rand s_t s;
  constraint c {foreach (s.d[i]) s.d[i] == i;}
endclass

class WithHandle;
  typedef struct {rand int d[];} s_t;
  rand s_t s;
  rand Item h;
  function new;
    h = new;
  endfunction
endclass

module t;
  OfHandles a1;
  OfStructs a2;
  AssocOfArrays a3;
  RandIndex a4;
  StateIndex a5;
  Whole a6;
  ElemOfElem a7;
  ElemOfStateElem a7s;
  FieldIndex a8;
  FieldWhole a9;
  Mode m;
  WithHandle w;
  initial begin
    a1 = new;
    void'(a1.randomize());
    a2 = new;
    void'(a2.randomize());
    a3 = new;
    void'(a3.randomize());
    a4 = new;
    void'(a4.randomize());
    a5 = new;
    void'(a5.randomize());
    a6 = new;
    void'(a6.randomize());
    a7 = new;
    void'(a7.randomize());
    a7s = new;
    void'(a7s.randomize());
    a8 = new;
    void'(a8.randomize());
    a9 = new;
    void'(a9.randomize());
    m = new;
    m.s.rand_mode(0);
    void'(m.randomize());
    w = new;
    void'(w.randomize() with {s.d.size() == 2;});
  end
endmodule
