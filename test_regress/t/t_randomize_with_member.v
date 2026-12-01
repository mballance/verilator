// DESCRIPTION: Verilog Test module
//
// This file ONLY is placed under the Creative Commons Public Domain.
// SPDX-FileCopyrightText: 2026 Wilson Snyder
// SPDX-License-Identifier: CC0-1.0

// randomize() with {...} whose inline constraints read non-rand members of the
// object randomized, declared in its class or a base class, on a handle of a
// class that a class with constraints extends (riscv-dv's randomize_gpr())

`define stop $stop
`define checkh(gotv,expv) do if ((gotv) !== (expv)) begin $write("%%Error: %s:%0d:  got='h%x exp='h%x\n", `__FILE__,`__LINE__, (gotv), (expv)); `stop; end while(0);
`define check(cond) do if (!(cond)) begin $write("%%Error: %s:%0d: check failed\n", `__FILE__,`__LINE__); `stop; end while(0);

class Instr;
  rand bit [4:0] rd;
  bit has_rd = 1;
  bit [4:0] lim = 8;
  // A method of the class
  function int gen_self();
    return randomize() with { if (has_rd) { rd < lim; } };
  endfunction
  function int gen_this();
    return this.randomize() with { if (this.has_rd) { this.rd < this.lim; } };
  endfunction
endclass

// Adds a constraint block
class Amo extends Instr;
  rand bit aq;
  bit [4:0] floor_v = 2;
  constraint c_aq { aq == 0; }
endclass

class AmoSub extends Amo;
  constraint c_rd { rd != 3; }
endclass

// No constraint blocks below Plain
class Plain;
  rand bit [4:0] rd;
  bit has_rd = 1;
endclass
class PlainSub extends Plain;
  rand bit [3:0] x;
endclass

// Calls from another class
class Stream;
  function int gen_if(Instr instr);
    return instr.randomize() with { if (has_rd) { rd < 8; } };
  endfunction
  function int gen_lim(Instr instr);
    return instr.randomize() with { rd < lim; };
  endfunction
  function int gen_local(Instr instr, bit [4:0] hi);
    return instr.randomize() with { rd < lim; rd >= hi; };
  endfunction
  // On a handle of the derived class: members of the base and of the derived class
  function int gen_amo(Amo amo);
    return amo.randomize() with { if (has_rd) { rd < lim; rd >= floor_v; } };
  endfunction
  function int gen_plain(Plain p);
    return p.randomize() with { if (has_rd) { rd < 4; } };
  endfunction
endclass

module t;
  Stream s;
  Instr i;
  Amo a;
  AmoSub as;
  Plain p;
  PlainSub ps;
  bit [4:0] hi;

  initial begin
    s = new;
    a = new;
    as = new;
    p = new;
    ps = new;
    repeat (20) begin
      // Through a base handle, the actual class adding constraints
      i = a;
      `checkh(s.gen_if(i), 1);
      `check(a.rd < 8);
      `checkh(a.aq, 0);
      i = as;
      `checkh(s.gen_if(i), 1);
      `check(as.rd < 8 && as.rd != 3);
      `checkh(as.aq, 0);
      // Without 'if'
      a.lim = 5;
      i = a;
      `checkh(s.gen_lim(i), 1);
      `check(a.rd < 5);
      a.lim = 8;
      // With a caller's variable too
      hi = 4;
      `checkh(s.gen_local(as, hi), 1);
      `check(as.rd >= 4 && as.rd < 8 && as.rd != 3);
      // A member of the derived class, on a derived handle
      `checkh(s.gen_amo(as), 1);
      `check(as.rd >= 2 && as.rd < 8 && as.rd != 3);
      `checkh(as.aq, 0);
      // From a method of the class
      i = as;
      `checkh(i.gen_self(), 1);
      `check(as.rd < 8 && as.rd != 3);
      `checkh(i.gen_this(), 1);
      `check(as.rd < 8 && as.rd != 3);
      `checkh(a.gen_this(), 1);
      `check(a.rd < 8);
      // The member is read when randomize() is called
      a.has_rd = 0;
      a.lim = 1;
      `checkh(a.gen_this(), 1);
      a.has_rd = 1;
      `checkh(a.gen_this(), 1);
      `checkh(a.rd, 0);
      a.lim = 8;
      // No class with constraints below the handle's class
      `checkh(s.gen_plain(ps), 1);
      `check(ps.rd < 4);
      `checkh(s.gen_plain(p), 1);
      `check(p.rd < 4);
    end
    $write("*-* All Finished *-*\n");
    $finish;
  end
endmodule
