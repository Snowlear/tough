#!/usr/bin/env python3
"""
toughc - compiler for the Tough language.

    Tough source (.tgh)  ->  native x86-64 machine code  ->  Windows PE (.exe)

No assembler, linker or C toolchain is involved: this file encodes every
instruction itself and writes the executable byte by byte. The compiler is
split into front end (lexer + parser, target independent) and back end
(code generator + object writer). New targets (x86-64 ELF for Linux,
AArch64 for Raspberry Pi / Android / macOS) are added as new back ends.

Usage:
    python toughc.py program.tgh [-o out.exe] [--target win64] [--console] [--run]
"""
import os
import re
import struct
import subprocess
import sys

MASK64 = (1 << 64) - 1
TARGETS = ('win64',)
HERE = os.path.dirname(os.path.abspath(__file__))
LIB_DIR = os.environ.get('TOUGH_LIB') or os.path.normpath(os.path.join(HERE, '..', 'engine'))


def wrap64(v):
    v &= MASK64
    return v - (1 << 64) if v >> 63 else v


def align(v, a):
    return (v + a - 1) // a * a


def p32(v):
    return struct.pack('<i', v)


class CompileError(Exception):
    pass


# =====================================================================
# Lexer
# =====================================================================

KEYWORDS = {'fn', 'var', 'const', 'global', 'data', 'extern', 'use',
            'if', 'else', 'while', 'break', 'continue', 'return'}
OPERATORS = ['>>>',
             '==', '!=', '<=', '>=', '<<', '>>', '&&', '||', '->',
             '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=',
             '+', '-', '*', '/', '%', '&', '|', '^', '~', '!', '<', '>', '=',
             '(', ')', '{', '}', '[', ']', ',', ';', ':']
NUM_RE = re.compile(r'0[xX][0-9a-fA-F_]+|0[bB][01_]+|[0-9][0-9_]*')
IDENT_RE = re.compile(r'[A-Za-z_][A-Za-z0-9_]*')
ESCAPES = {'n': 10, 't': 9, 'r': 13, '0': 0, '\\': 92, '"': 34, "'": 39}
TYPES = {'i8', 'u8', 'i16', 'u16', 'i32', 'u32', 'i64', 'u64'}
TYPE_WIDTH = {'i8': 1, 'u8': 1, 'i16': 2, 'u16': 2, 'i32': 4, 'u32': 4, 'i64': 8, 'u64': 8}


class Tok:
    __slots__ = ('kind', 'val', 'where')

    def __init__(self, kind, val, where):
        self.kind, self.val, self.where = kind, val, where


def lex(src, fname):
    toks = []
    i, line, n = 0, 1, len(src)

    def err(msg):
        raise CompileError(f'{fname}:{line}: {msg}')

    while i < n:
        c = src[i]
        if c == '\n':
            line += 1
            i += 1
            continue
        if c in ' \t\r':
            i += 1
            continue
        if src.startswith('//', i):
            j = src.find('\n', i)
            i = n if j < 0 else j
            continue
        if src.startswith('/*', i):
            j = src.find('*/', i + 2)
            if j < 0:
                err('unterminated comment')
            line += src.count('\n', i, j)
            i = j + 2
            continue
        where = (fname, line)
        if c.isdigit():
            m = NUM_RE.match(src, i)
            t = m.group(0).replace('_', '')
            if t[:2] in ('0x', '0X'):
                v = int(t[2:], 16)
            elif t[:2] in ('0b', '0B'):
                v = int(t[2:], 2)
            else:
                v = int(t, 10)
            toks.append(Tok('num', wrap64(v), where))
            i = m.end()
            continue
        if c.isalpha() or c == '_':
            m = IDENT_RE.match(src, i)
            w = m.group(0)
            toks.append(Tok('kw' if w in KEYWORDS else 'id', w, where))
            i = m.end()
            continue
        if c == '"':
            out = bytearray()
            i += 1
            while True:
                if i >= n or src[i] == '\n':
                    err('unterminated string')
                ch = src[i]
                if ch == '"':
                    i += 1
                    break
                if ch == '\\':
                    e = src[i + 1] if i + 1 < n else ''
                    if e == 'x':
                        out.append(int(src[i + 2:i + 4], 16))
                        i += 4
                        continue
                    if e not in ESCAPES:
                        err(f'bad escape \\{e}')
                    out.append(ESCAPES[e])
                    i += 2
                    continue
                out += ch.encode('utf-8')
                i += 1
            toks.append(Tok('str', bytes(out), where))
            continue
        if c == "'":
            if src[i + 1:i + 2] == '\\':
                v = ESCAPES.get(src[i + 2:i + 3])
                j = i + 3
            else:
                v = ord(src[i + 1:i + 2] or '\0')
                j = i + 2
            if v is None or src[j:j + 1] != "'":
                err('bad character literal')
            toks.append(Tok('num', v, where))
            i = j + 1
            continue
        for op in OPERATORS:
            if src.startswith(op, i):
                toks.append(Tok('op', op, where))
                i += len(op)
                break
        else:
            err(f'unexpected character {c!r}')
    toks.append(Tok('eof', None, (fname, line)))
    return toks


# =====================================================================
# Parser  ->  AST made of tuples
# =====================================================================
#
# expressions:  ('num', v) ('str', bytes) ('name', n, where) ('addr', n, where)
#               ('un', op, e) ('bin', op, a, b) ('and', a, b) ('or', a, b)
#               ('call', name, [args], where)
# statements:   ('var', n, e|None, where) ('assign', n, op, e, where) ('expr', e)
#               ('if', cond, [then], [else]|None) ('while', cond, [body])
#               ('break', where) ('continue', where) ('return', e|None)

PREC = [['||'], ['&&'], ['|'], ['^'], ['&'], ['==', '!='], ['<', '<=', '>', '>='],
        ['<<', '>>', '>>>'], ['+', '-'], ['*', '/', '%']]
ASSIGN_OPS = {'=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^='}


class Program:
    def __init__(self):
        self.consts = {}    # name -> (expr, where)
        self.globals = {}   # name -> {'size': expr|None, 'init': expr|None, 'where'}
        self.datas = {}     # name -> {'type', 'items': [expr], 'where'}
        self.externs = {}   # name -> {'dll', 'params': [(n, type)], 'ret', 'where'}
        self.funcs = {}     # name -> {'params': [(n, type)], 'body', 'where'}
        self.order = []     # top-level names in declaration order
        self.loaded = set()


class Parser:
    def __init__(self, toks, prog, loader, path):
        self.toks, self.p, self.prog, self.loader, self.path = toks, 0, prog, loader, path

    # -- token helpers
    def peek(self, k=0):
        return self.toks[min(self.p + k, len(self.toks) - 1)]

    def next(self):
        t = self.toks[self.p]
        self.p += 1
        return t

    def err(self, msg, tok=None):
        t = tok or self.peek()
        raise CompileError(f'{t.where[0]}:{t.where[1]}: {msg}')

    def accept(self, kind, val=None):
        t = self.peek()
        if t.kind == kind and (val is None or t.val == val):
            self.p += 1
            return t
        return None

    def expect(self, kind, val=None):
        t = self.accept(kind, val)
        if not t:
            got = self.peek()
            self.err(f'expected {val or kind}, got {got.val if got.val is not None else got.kind!r}')
        return t

    def ident(self):
        return self.expect('id').val

    def declare(self, name, tok):
        pr = self.prog
        if name in pr.consts or name in pr.globals or name in pr.datas or name in pr.externs or name in pr.funcs:
            self.err(f'{name!r} is already declared', tok)
        pr.order.append(name)

    def type_name(self):
        t = self.expect('id')
        if t.val not in TYPES:
            self.err(f'unknown type {t.val!r}', t)
        return t.val

    def params(self):
        self.expect('op', '(')
        ps = []
        if not self.accept('op', ')'):
            while True:
                n = self.ident()
                ty = self.type_name() if self.accept('op', ':') else 'i64'
                ps.append((n, ty))
                if self.accept('op', ')'):
                    break
                self.expect('op', ',')
        return ps

    # -- top level
    def parse(self):
        pr = self.prog
        while self.peek().kind != 'eof':
            t = self.next()
            if t.kind != 'kw':
                self.err('expected a declaration (fn, var, const, global, data, extern, use)', t)
            if t.val == 'use':
                s = self.expect('str').val.decode()
                self.expect('op', ';')
                self.loader(s, self.path, t)
            elif t.val == 'extern':
                dll = self.expect('str').val.decode()
                self.expect('kw', 'fn')
                nt = self.peek()
                name = self.ident()
                ps = self.params()
                ret = self.type_name() if self.accept('op', '->') else 'i64'
                self.expect('op', ';')
                self.declare(name, nt)
                pr.externs[name] = {'dll': dll, 'params': ps, 'ret': ret, 'where': nt.where}
            elif t.val == 'const':
                nt = self.peek()
                name = self.ident()
                self.expect('op', '=')
                e = self.expr()
                self.expect('op', ';')
                self.declare(name, nt)
                pr.consts[name] = (e, nt.where)
            elif t.val == 'global':
                nt = self.peek()
                name = self.ident()
                size = init = None
                if self.accept('op', '['):
                    size = self.expr()
                    self.expect('op', ']')
                elif self.accept('op', '='):
                    init = self.expr()
                self.expect('op', ';')
                self.declare(name, nt)
                pr.globals[name] = {'size': size, 'init': init, 'where': nt.where}
            elif t.val == 'data':
                nt = self.peek()
                name = self.ident()
                self.expect('op', ':')
                ty = self.type_name()
                self.expect('op', '=')
                self.expect('op', '[')
                items = []
                while not self.accept('op', ']'):
                    items.append(self.expr())
                    if not self.accept('op', ','):
                        self.expect('op', ']')
                        break
                self.expect('op', ';')
                self.declare(name, nt)
                pr.datas[name] = {'type': ty, 'items': items, 'where': nt.where}
            elif t.val == 'fn':
                nt = self.peek()
                name = self.ident()
                ps = self.params()
                body = self.block()
                self.declare(name, nt)
                pr.funcs[name] = {'params': ps, 'body': body, 'where': nt.where}
            else:
                self.err(f'unexpected {t.val!r} at top level', t)

    # -- statements
    def block(self):
        self.expect('op', '{')
        out = []
        while not self.accept('op', '}'):
            out.append(self.statement())
        return out

    def statement(self):
        t = self.peek()
        if t.kind == 'kw':
            if t.val == 'var':
                self.next()
                name = self.ident()
                e = self.expr() if self.accept('op', '=') else None
                self.expect('op', ';')
                return ('var', name, e, t.where)
            if t.val == 'if':
                self.next()
                cond = self.expr()
                then = self.block()
                els = None
                if self.accept('kw', 'else'):
                    els = [self.statement()] if self.peek().val == 'if' else self.block()
                return ('if', cond, then, els)
            if t.val == 'while':
                self.next()
                cond = self.expr()
                return ('while', cond, self.block())
            if t.val in ('break', 'continue'):
                self.next()
                self.expect('op', ';')
                return (t.val, t.where)
            if t.val == 'return':
                self.next()
                e = None if self.peek().val == ';' else self.expr()
                self.expect('op', ';')
                return ('return', e)
            self.err(f'unexpected {t.val!r}')
        if t.kind == 'id' and self.peek(1).kind == 'op' and self.peek(1).val in ASSIGN_OPS:
            self.next()
            op = self.next().val
            e = self.expr()
            self.expect('op', ';')
            return ('assign', t.val, op, e, t.where)
        e = self.expr()
        self.expect('op', ';')
        return ('expr', e)

    # -- expressions
    def expr(self, level=0):
        if level == len(PREC):
            return self.unary()
        left = self.expr(level + 1)
        while self.peek().kind == 'op' and self.peek().val in PREC[level]:
            op = self.next().val
            right = self.expr(level + 1)
            if op == '&&':
                left = ('and', left, right)
            elif op == '||':
                left = ('or', left, right)
            else:
                left = ('bin', op, left, right)
        return left

    def unary(self):
        t = self.peek()
        if t.kind == 'op' and t.val in ('-', '!', '~'):
            self.next()
            return ('un', t.val, self.unary())
        if t.kind == 'op' and t.val == '&':
            self.next()
            nt = self.expect('id')
            return ('addr', nt.val, nt.where)
        return self.primary()

    def primary(self):
        t = self.next()
        if t.kind == 'num':
            return ('num', t.val)
        if t.kind == 'str':
            return ('str', t.val)
        if t.kind == 'id':
            if self.accept('op', '('):
                args = []
                if not self.accept('op', ')'):
                    while True:
                        args.append(self.expr())
                        if self.accept('op', ')'):
                            break
                        self.expect('op', ',')
                return ('call', t.val, args, t.where)
            return ('name', t.val, t.where)
        if t.kind == 'op' and t.val == '(':
            e = self.expr()
            self.expect('op', ')')
            return e
        self.err(f'unexpected {t.val!r} in expression', t)


def load_program(main_path, target):
    prog = Program()

    def load(spec, from_path, tok):
        spec = spec.replace('@TARGET', target)
        cands = [os.path.join(os.path.dirname(from_path), spec), os.path.join(LIB_DIR, spec)]
        for c in cands:
            if os.path.isfile(c):
                parse_file(os.path.normpath(os.path.abspath(c)))
                return
        raise CompileError(f'{tok.where[0]}:{tok.where[1]}: cannot find {spec!r}')

    def parse_file(path):
        if path in prog.loaded:
            return
        prog.loaded.add(path)
        with open(path, encoding='utf-8') as f:
            src = f.read()
        Parser(lex(src, os.path.relpath(path)), prog, load, path).parse()

    parse_file(os.path.normpath(os.path.abspath(main_path)))
    return prog


# =====================================================================
# x86-64 code generator (Windows x64 calling convention)
# =====================================================================
#
# Model: expression results live in RAX; RCX is the second operand;
# temporaries go on the machine stack. The number of temporaries pushed
# is tracked at compile time so every call is emitted with RSP 16-byte
# aligned. Every function uses the Win64 ABI, so Tough functions can be
# handed to the OS as callbacks (e.g. a window procedure) directly.
#
# Frame:  [rbp+16+8*i] = parameter i  (register args spilled to home space)
#         [rbp-8*(k+1)] = local k

ARG_LOAD = [b'\x48\x8b\x8c\x24', b'\x48\x8b\x94\x24', b'\x4c\x8b\x84\x24', b'\x4c\x8b\x8c\x24']
ALU = {'+': b'\x48\x01\xc8', '-': b'\x48\x29\xc8', '*': b'\x48\x0f\xaf\xc1',
       '&': b'\x48\x21\xc8', '|': b'\x48\x09\xc8', '^': b'\x48\x31\xc8',
       '<<': b'\x48\xd3\xe0', '>>': b'\x48\xd3\xf8', '>>>': b'\x48\xd3\xe8'}
ALU_IMM = {'+': b'\x48\x05', '-': b'\x48\x2d', '&': b'\x48\x25', '|': b'\x48\x0d', '^': b'\x48\x35'}
SHIFT_IMM = {'<<': b'\x48\xc1\xe0', '>>': b'\x48\xc1\xf8', '>>>': b'\x48\xc1\xe8'}
SETCC = {'==': 0x94, '!=': 0x95, '<': 0x9c, '<=': 0x9e, '>': 0x9f, '>=': 0x9d}
JCC_FALSE = {'==': 0x85, '!=': 0x84, '<': 0x8d, '<=': 0x8f, '>': 0x8e, '>=': 0x8c}
WIDEN = {'i8': b'\x48\x0f\xbe\xc0', 'u8': b'\x48\x0f\xb6\xc0', 'i16': b'\x48\x0f\xbf\xc0',
         'u16': b'\x48\x0f\xb7\xc0', 'i32': b'\x48\x63\xc0', 'u32': b'\x89\xc0', 'i64': b'', 'u64': b''}
LOADS = {'load8': b'\x48\x0f\xb6\x00', 'load16': b'\x48\x0f\xb7\x00', 'load32': b'\x8b\x00',
         'load64': b'\x48\x8b\x00', 'loadi8': b'\x48\x0f\xbe\x00', 'loadi16': b'\x48\x0f\xbf\x00',
         'loadi32': b'\x48\x63\x00'}
STORES = {'store8': b'\x88\x01', 'store16': b'\x66\x89\x01', 'store32': b'\x89\x01', 'store64': b'\x48\x89\x01'}
MEMOPS = {  # dst, value/src, count   ->   rdx, rax, rcx
    'memfill8': b'\x57\x48\x89\xd7\xf3\xaa\x5f',                      # push rdi; mov rdi,rdx; rep stosb; pop rdi
    'memfill32': b'\x57\x48\x89\xd7\xf3\xab\x5f',                     # ... rep stosd
    'memcopy': b'\x56\x57\x48\x89\xc6\x48\x89\xd7\xf3\xa4\x5f\x5e',   # push rsi/rdi; rsi=rax; rdi=rdx; rep movsb
}
BUILTINS = set(LOADS) | set(STORES) | set(MEMOPS) | {'call_ptr'}


def fits32(v):
    return -(1 << 31) <= v < (1 << 31)


def fold(op, a, b, where):
    if op == '+': r = a + b
    elif op == '-': r = a - b
    elif op == '*': r = a * b
    elif op in ('/', '%'):
        if b == 0:
            raise CompileError(f'{where}: division by zero in constant expression')
        q = abs(a) // abs(b)
        q = q if (a < 0) == (b < 0) else -q
        r = q if op == '/' else a - b * q
    elif op == '&': r = a & b
    elif op == '|': r = a | b
    elif op == '^': r = a ^ b
    elif op == '<<': r = a << (b & 63)
    elif op == '>>': r = a >> (b & 63)
    elif op == '>>>': r = (a & MASK64) >> (b & 63)
    elif op == '==': r = int(a == b)
    elif op == '!=': r = int(a != b)
    elif op == '<': r = int(a < b)
    elif op == '<=': r = int(a <= b)
    elif op == '>': r = int(a > b)
    elif op == '>=': r = int(a >= b)
    else:
        raise CompileError(f'unknown operator {op}')
    return wrap64(r)


def walk_refs(node, out):
    """Collect every identifier a function body mentions (for dead-code elimination)."""
    if isinstance(node, tuple):
        if node and node[0] in ('name', 'addr', 'call') and isinstance(node[1], str):
            out.add(node[1])
        if node and node[0] == 'assign':
            out.add(node[1])
        for x in node:
            walk_refs(x, out)
    elif isinstance(node, list):
        for x in node:
            walk_refs(x, out)


class X64Gen:
    def __init__(self, prog):
        self.prog = prog
        self.code = bytearray()
        self.labels = {}
        self.rel_fix = []     # (pos, label)     rel32 to a code label
        self.data_fix = []    # (pos, symbol)    rip-relative to a data symbol
        self.strings = {}     # bytes -> index
        self.imports = {}     # dll -> [function names]
        self.nlabel = 0
        self.const_cache, self.const_busy = {}, set()
        self.locals = {}
        self.depth = 0

    # -- emission helpers
    def e(self, b):
        self.code += b

    def new_label(self):
        self.nlabel += 1
        return f'.L{self.nlabel}'

    def place(self, label):
        self.labels[label] = len(self.code)

    def rel(self, prefix, label):
        self.e(prefix)
        self.rel_fix.append((len(self.code), label))
        self.e(b'\0\0\0\0')

    def rip(self, prefix, sym):
        self.e(prefix)
        self.data_fix.append((len(self.code), sym))
        self.e(b'\0\0\0\0')

    def push(self):
        self.e(b'\x50')
        self.depth += 1

    def pop_rax(self):
        self.e(b'\x58')
        self.depth -= 1

    def mov_rax_imm(self, v):
        if v == 0:
            self.e(b'\x31\xc0')                              # xor eax, eax
        elif 0 < v < (1 << 32):
            self.e(b'\xb8' + struct.pack('<I', v))           # mov eax, imm32 (zero-extends)
        elif fits32(v):
            self.e(b'\x48\xc7\xc0' + p32(v))                 # mov rax, simm32
        else:
            self.e(b'\x48\xb8' + struct.pack('<q', v))       # mov rax, imm64

    def import_sym(self, name):
        ext = self.prog.externs[name]
        fns = self.imports.setdefault(ext['dll'], [])
        if name not in fns:
            fns.append(name)
        return ('iat', ext['dll'], name)

    def str_sym(self, s):
        if s not in self.strings:
            self.strings[s] = len(self.strings)
        return ('str', self.strings[s])

    # -- name classification
    def kind_of(self, name):
        if name in self.locals: return 'local'
        pr = self.prog
        if name in pr.consts: return 'const'
        if name in pr.globals: return 'gbuf' if pr.globals[name]['size'] is not None else 'gvar'
        if name in pr.datas: return 'data'
        if name in pr.funcs: return 'func'
        if name in pr.externs: return 'extern'
        return None

    def const_eval(self, e):
        k = e[0]
        if k == 'num':
            return e[1]
        if k == 'name':
            n = e[1]
            if self.kind_of(n) != 'const':
                return None
            if n in self.const_cache:
                return self.const_cache[n]
            if n in self.const_busy:
                raise CompileError(f'{e[2][0]}:{e[2][1]}: circular constant {n!r}')
            self.const_busy.add(n)
            saved, self.locals = self.locals, {}
            v = self.const_eval(self.prog.consts[n][0])
            self.locals = saved
            self.const_busy.discard(n)
            if v is None:
                w = self.prog.consts[n][1]
                raise CompileError(f'{w[0]}:{w[1]}: constant {n!r} is not a compile-time expression')
            self.const_cache[n] = v
            return v
        if k == 'un':
            v = self.const_eval(e[2])
            if v is None:
                return None
            return wrap64(-v if e[1] == '-' else ~v if e[1] == '~' else int(v == 0))
        if k == 'bin':
            a = self.const_eval(e[2])
            b = self.const_eval(e[3]) if a is not None else None
            return None if b is None else fold(e[1], a, b, '')
        if k in ('and', 'or'):
            a = self.const_eval(e[1])
            b = self.const_eval(e[2]) if a is not None else None
            if b is None:
                return None
            return int(bool(a) and bool(b)) if k == 'and' else int(bool(a) or bool(b))
        return None

    def must_const(self, e, where, what):
        v = self.const_eval(e)
        if v is None:
            raise CompileError(f'{where[0]}:{where[1]}: {what} must be a compile-time constant')
        return v

    def err(self, where, msg):
        raise CompileError(f'{where[0]}:{where[1]}: {msg}')

    # -- loading operands
    def is_simple(self, e):
        if self.const_eval(e) is not None:
            return True
        return e[0] == 'name' and self.kind_of(e[1]) in ('local', 'gvar')

    def load_rcx(self, e):
        v = self.const_eval(e)
        if v is not None:
            self.e(b'\x48\xb9' + struct.pack('<q', v))       # mov rcx, imm64
        elif self.kind_of(e[1]) == 'local':
            self.e(b'\x48\x8b\x8d' + p32(self.locals[e[1]]))  # mov rcx, [rbp+d]
        else:
            self.rip(b'\x48\x8b\x0d', ('global', e[1]))      # mov rcx, [rip+g]

    # -- expressions (result in rax)
    def gen_expr(self, e):
        v = self.const_eval(e)
        if v is not None:
            self.mov_rax_imm(v)
            return
        k = e[0]
        if k == 'str':
            self.rip(b'\x48\x8d\x05', self.str_sym(e[1]))   # lea rax, [rip+s]
        elif k == 'name':
            self.gen_name(e[1], e[2])
        elif k == 'addr':
            n, where = e[1], e[2]
            kind = self.kind_of(n)
            if kind == 'local':
                self.e(b'\x48\x8d\x85' + p32(self.locals[n]))   # lea rax, [rbp+d]
            elif kind in ('gvar', 'gbuf'):
                self.rip(b'\x48\x8d\x05', ('global', n))
            elif kind == 'data':
                self.rip(b'\x48\x8d\x05', ('global', n))
            elif kind == 'func':
                self.rel(b'\x48\x8d\x05', 'fn:' + n)
            else:
                self.err(where, f'cannot take the address of {n!r}')
        elif k == 'un':
            self.gen_expr(e[2])
            if e[1] == '-':
                self.e(b'\x48\xf7\xd8')                     # neg rax
            elif e[1] == '~':
                self.e(b'\x48\xf7\xd0')                     # not rax
            else:
                self.e(b'\x48\x85\xc0\x0f\x94\xc0\x48\x0f\xb6\xc0')  # test; sete al; movzx
        elif k in ('and', 'or'):
            lend, lshort = self.new_label(), self.new_label()
            jcc = b'\x0f\x84' if k == 'and' else b'\x0f\x85'
            self.gen_expr(e[1])
            self.e(b'\x48\x85\xc0')
            self.rel(jcc, lshort)
            self.gen_expr(e[2])
            self.e(b'\x48\x85\xc0\x0f\x95\xc0\x48\x0f\xb6\xc0')      # test; setne al; movzx
            self.rel(b'\xe9', lend)
            self.place(lshort)
            self.mov_rax_imm(0 if k == 'and' else 1)
            self.place(lend)
        elif k == 'bin':
            self.gen_binary(e[1], e[2], e[3])
        elif k == 'call':
            self.gen_call(e)
        else:
            raise CompileError(f'internal: unknown expression {k}')

    def gen_name(self, n, where):
        kind = self.kind_of(n)
        if kind == 'local':
            self.e(b'\x48\x8b\x85' + p32(self.locals[n]))       # mov rax, [rbp+d]
        elif kind == 'gvar':
            self.rip(b'\x48\x8b\x05', ('global', n))            # mov rax, [rip+g]
        elif kind in ('gbuf', 'data'):
            self.rip(b'\x48\x8d\x05', ('global', n))            # lea rax, [rip+g]
        elif kind == 'func':
            self.rel(b'\x48\x8d\x05', 'fn:' + n)                # lea rax, [rip+fn]
        elif kind == 'extern':
            self.rip(b'\x48\x8b\x05', self.import_sym(n))       # mov rax, [rip+iat]
        else:
            self.err(where, f'unknown name {n!r}')

    def gen_operands(self, a, b):
        """a -> rax, b -> rcx."""
        if self.is_simple(b):
            self.gen_expr(a)
            self.load_rcx(b)
        else:
            self.gen_expr(a)
            self.push()
            self.gen_expr(b)
            self.e(b'\x48\x89\xc1')                             # mov rcx, rax
            self.pop_rax()

    def gen_binary(self, op, a, b):
        c = self.const_eval(b)
        if c is not None and fits32(c):
            if op in ALU_IMM:
                self.gen_expr(a)
                self.e(ALU_IMM[op] + p32(c))
                return
            if op in SHIFT_IMM:
                self.gen_expr(a)
                self.e(SHIFT_IMM[op] + bytes([c & 63]))
                return
            if op == '*':
                self.gen_expr(a)
                self.e(b'\x48\x69\xc0' + p32(c))                # imul rax, rax, imm32
                return
            if op in SETCC:
                self.gen_expr(a)
                self.e(b'\x48\x3d' + p32(c) + bytes([0x0f, SETCC[op], 0xc0]) + b'\x48\x0f\xb6\xc0')
                return
        self.gen_operands(a, b)
        if op in ALU:
            self.e(ALU[op])
        elif op in ('/', '%'):
            self.e(b'\x48\x99\x48\xf7\xf9')                     # cqo; idiv rcx
            if op == '%':
                self.e(b'\x48\x89\xd0')                         # mov rax, rdx
        elif op in SETCC:
            self.e(b'\x48\x39\xc8' + bytes([0x0f, SETCC[op], 0xc0]) + b'\x48\x0f\xb6\xc0')
        else:
            raise CompileError(f'internal: operator {op}')

    def jump_if_false(self, cond, label):
        if cond[0] == 'bin' and cond[1] in JCC_FALSE:
            op, a, b = cond[1], cond[2], cond[3]
            c = self.const_eval(b)
            if c is not None and fits32(c):
                self.gen_expr(a)
                self.e(b'\x48\x3d' + p32(c))                    # cmp rax, imm32
            else:
                self.gen_operands(a, b)
                self.e(b'\x48\x39\xc8')                         # cmp rax, rcx
            self.rel(bytes([0x0f, JCC_FALSE[op]]), label)
            return
        if cond[0] == 'and':
            self.jump_if_false(cond[1], label)
            self.jump_if_false(cond[2], label)
            return
        v = self.const_eval(cond)
        if v is not None:
            if not v:
                self.rel(b'\xe9', label)
            return
        self.gen_expr(cond)
        self.e(b'\x48\x85\xc0')
        self.rel(b'\x0f\x84', label)

    # -- calls
    def emit_call(self, args, target, ret='i64'):
        """target: ('label', l) | ('iat', sym) | ('ptr',) with the pointer pushed just before args."""
        n = len(args)
        for a in args:
            self.gen_expr(a)
            self.push()
        extra = 8 if target[0] == 'ptr' else 0
        frame = 32 + 8 * max(0, n - 4)
        if (self.depth * 8 + frame) % 16:
            frame += 8
        self.e(b'\x48\x81\xec' + p32(frame))                    # sub rsp, frame
        for i in range(n):
            off = frame + 8 * (n - 1 - i)
            if i < 4:
                self.e(ARG_LOAD[i] + p32(off))
            else:
                self.e(b'\x48\x8b\x84\x24' + p32(off))          # mov rax, [rsp+off]
                self.e(b'\x48\x89\x84\x24' + p32(32 + 8 * (i - 4)))
        if target[0] == 'label':
            self.rel(b'\xe8', target[1])
        elif target[0] == 'iat':
            self.rip(b'\xff\x15', target[1])                    # call [rip+iat]
        else:
            self.e(b'\x48\x8b\x84\x24' + p32(frame + 8 * n))    # mov rax, [rsp+fnptr]
            self.e(b'\xff\xd0')                                 # call rax
        self.e(b'\x48\x81\xc4' + p32(frame + 8 * n + extra))    # add rsp, ...
        self.depth -= n + (1 if extra else 0)
        self.e(WIDEN[ret])

    def gen_call(self, e):
        name, args, where = e[1], e[2], e[3]
        kind = self.kind_of(name)
        if kind is None and name in BUILTINS:
            return self.gen_builtin(name, args, where)
        if kind == 'func':
            f = self.prog.funcs[name]
            if len(args) != len(f['params']):
                self.err(where, f'{name} expects {len(f["params"])} argument(s), got {len(args)}')
            self.emit_call(args, ('label', 'fn:' + name))
        elif kind == 'extern':
            x = self.prog.externs[name]
            if len(args) != len(x['params']):
                self.err(where, f'{name} expects {len(x["params"])} argument(s), got {len(args)}')
            self.emit_call(args, ('iat', self.import_sym(name)), x['ret'])
        elif kind in ('local', 'gvar'):
            self.err(where, f'{name!r} is a variable; call a function pointer with call_ptr({name}, ...)')
        else:
            self.err(where, f'unknown function {name!r}')

    def gen_builtin(self, name, args, where):
        def need(k):
            if len(args) != k:
                self.err(where, f'{name} expects {k} argument(s), got {len(args)}')
        if name in LOADS:
            need(1)
            self.gen_expr(args[0])
            self.e(LOADS[name])
        elif name in STORES:
            need(2)
            self.gen_expr(args[0])
            self.push()
            self.gen_expr(args[1])
            self.e(b'\x59')                                     # pop rcx
            self.depth -= 1
            self.e(STORES[name])
        elif name in MEMOPS:
            need(3)
            for a in args:
                self.gen_expr(a)
                self.push()
            self.e(b'\x59\x58\x5a')                             # pop rcx; pop rax; pop rdx
            self.depth -= 3
            self.e(MEMOPS[name])
        elif name == 'call_ptr':
            if not args:
                self.err(where, 'call_ptr needs a function pointer')
            self.gen_expr(args[0])
            self.push()
            self.emit_call(args[1:], ('ptr',))

    # -- statements
    def local_slot(self, name, where):
        if name not in self.locals:
            self.nlocal += 1
            self.locals[name] = -8 * self.nlocal
        return self.locals[name]

    def store_name(self, name, where):
        kind = self.kind_of(name)
        if kind == 'local':
            self.e(b'\x48\x89\x85' + p32(self.locals[name]))    # mov [rbp+d], rax
        elif kind == 'gvar':
            self.rip(b'\x48\x89\x05', ('global', name))         # mov [rip+g], rax
        elif kind is None:
            self.err(where, f'unknown variable {name!r} (declare it with var)')
        else:
            self.err(where, f'cannot assign to {name!r}')

    def gen_block(self, stmts):
        for s in stmts:
            self.gen_stmt(s)
            assert self.depth == 0, 'internal: stack depth leaked'

    def gen_stmt(self, s):
        k = s[0]
        if k == 'var':
            _, name, e, where = s
            if e is None:
                self.mov_rax_imm(0)
            else:
                self.gen_expr(e)
            self.local_slot(name, where)
            self.store_name(name, where)
        elif k == 'assign':
            _, name, op, e, where = s
            if op != '=':
                e = ('bin', op[:-1], ('name', name, where), e)
            self.gen_expr(e)
            self.store_name(name, where)
        elif k == 'expr':
            self.gen_expr(s[1])
        elif k == 'if':
            lelse, lend = self.new_label(), self.new_label()
            self.jump_if_false(s[1], lelse)
            self.gen_block(s[2])
            if s[3] is not None:
                self.rel(b'\xe9', lend)
                self.place(lelse)
                self.gen_block(s[3])
                self.place(lend)
            else:
                self.place(lelse)
        elif k == 'while':
            ltop, lend = self.new_label(), self.new_label()
            self.place(ltop)
            self.jump_if_false(s[1], lend)
            self.loops.append((ltop, lend))
            self.gen_block(s[2])
            self.loops.pop()
            self.rel(b'\xe9', ltop)
            self.place(lend)
        elif k in ('break', 'continue'):
            if not self.loops:
                self.err(s[1], f'{k} outside of a loop')
            self.rel(b'\xe9', self.loops[-1][1 if k == 'break' else 0])
        elif k == 'return':
            if s[1] is None:
                self.mov_rax_imm(0)
            else:
                self.gen_expr(s[1])
            self.rel(b'\xe9', self.ret_label)

    def gen_func(self, name, f):
        self.place('fn:' + name)
        self.locals = {p: 16 + 8 * i for i, (p, _) in enumerate(f['params'])}
        self.nlocal, self.depth, self.loops = 0, 0, []
        self.ret_label = self.new_label()
        self.e(b'\x55\x48\x89\xe5\x48\x81\xec')                 # push rbp; mov rbp,rsp; sub rsp, imm32
        patch = len(self.code)
        self.e(b'\0\0\0\0')
        self.e(b'\x48\x89\x4d\x10\x48\x89\x55\x18\x4c\x89\x45\x20\x4c\x89\x4d\x28')  # spill rcx,rdx,r8,r9
        for i, (p, ty) in enumerate(f['params']):
            if WIDEN[ty]:
                off = 16 + 8 * i
                self.e(b'\x48\x8b\x85' + p32(off) + WIDEN[ty] + b'\x48\x89\x85' + p32(off))
        self.gen_block(f['body'])
        self.mov_rax_imm(0)
        self.place(self.ret_label)
        self.e(b'\xc9\xc3')                                     # leave; ret
        struct.pack_into('<i', self.code, patch, align(self.nlocal * 8, 16))

    def generate(self):
        pr = self.prog
        if 'main' not in pr.funcs:
            raise CompileError('no fn main() found')
        if pr.funcs['main']['params']:
            raise CompileError('fn main() takes no parameters')
        if 'ExitProcess' not in pr.externs:
            pr.externs['ExitProcess'] = {'dll': 'kernel32.dll', 'params': [('code', 'u32')], 'ret': 'i64',
                                         'where': ('<builtin>', 0)}
        # entry stub: align stack, call main, exit with its result
        self.e(b'\x48\x83\xec\x28')                             # sub rsp, 40
        self.rel(b'\xe8', 'fn:main')
        self.e(b'\x89\xc1')                                     # mov ecx, eax
        self.rip(b'\xff\x15', self.import_sym('ExitProcess'))
        # only functions reachable from main are compiled
        todo, seen = ['main'], set()
        while todo:
            n = todo.pop()
            if n in seen or n not in pr.funcs:
                continue
            seen.add(n)
            refs = set()
            walk_refs(pr.funcs[n]['body'], refs)
            todo.extend(refs)
        self.compiled = [n for n in pr.order if n in seen]
        for n in self.compiled:
            self.gen_func(n, pr.funcs[n])
        for pos, label in self.rel_fix:
            if label not in self.labels:
                raise CompileError(f'internal: unresolved label {label}')
            struct.pack_into('<i', self.code, pos, self.labels[label] - (pos + 4))


# =====================================================================
# PE32+ writer (Windows x64 executable)
# =====================================================================

def build_pe(gen, console):
    prog = gen.prog
    code = gen.code
    TEXT_RVA, FA, SA = 0x1000, 0x200, 0x1000
    data_rva = align(TEXT_RVA + len(code), SA)
    data, sym = bytearray(), {}

    # import directory, lookup tables, address tables, hint/name entries, dll names
    dlls = list(gen.imports)
    data += bytes(20 * (len(dlls) + 1))
    ilt, iat = {}, {}
    for d in dlls:
        ilt[d] = len(data)
        data += bytes(8 * (len(gen.imports[d]) + 1))
    iat_start = len(data)
    for d in dlls:
        iat[d] = len(data)
        data += bytes(8 * (len(gen.imports[d]) + 1))
    iat_end = len(data)
    hint = {}
    for d in dlls:
        for fn in gen.imports[d]:
            if len(data) % 2:
                data.append(0)
            hint[(d, fn)] = len(data)
            data += b'\0\0' + fn.encode() + b'\0'
    dllname = {}
    for d in dlls:
        dllname[d] = len(data)
        data += d.encode() + b'\0'
    for k, d in enumerate(dlls):
        struct.pack_into('<IIIII', data, 20 * k, data_rva + ilt[d], 0, 0, data_rva + dllname[d], data_rva + iat[d])
        for j, fn in enumerate(gen.imports[d]):
            v = data_rva + hint[(d, fn)]
            struct.pack_into('<Q', data, ilt[d] + 8 * j, v)
            struct.pack_into('<Q', data, iat[d] + 8 * j, v)
            sym[('iat', d, fn)] = iat[d] + 8 * j

    # string literals
    for s, idx in gen.strings.items():
        sym[('str', idx)] = len(data)
        data += s + b'\0'

    # initialised globals and data tables
    gen.locals = {}
    for name in prog.order:
        if name in prog.globals and prog.globals[name]['size'] is None:
            g = prog.globals[name]
            init = 0 if g['init'] is None else gen.must_const(g['init'], g['where'], 'global initializer')
            data += bytes(align(len(data), 8) - len(data))
            sym[('global', name)] = len(data)
            data += struct.pack('<q', init)
        elif name in prog.datas:
            d = prog.datas[name]
            w = TYPE_WIDTH[d['type']]
            data += bytes(align(len(data), max(w, 8)) - len(data))
            sym[('global', name)] = len(data)
            for item in d['items']:
                v = gen.must_const(item, d['where'], 'data item') & ((1 << (8 * w)) - 1)
                data += v.to_bytes(w, 'little')
    raw_len = len(data)

    # zero-initialised buffers (not stored in the file)
    end = raw_len
    for name in prog.order:
        if name in prog.globals and prog.globals[name]['size'] is not None:
            g = prog.globals[name]
            size = gen.must_const(g['size'], g['where'], 'buffer size')
            if size <= 0:
                raise CompileError(f'{g["where"][0]}:{g["where"][1]}: buffer size must be positive')
            end = align(end, 16)
            sym[('global', name)] = end
            end += size
    vsize = end

    for pos, s in gen.data_fix:
        struct.pack_into('<i', code, pos, data_rva + sym[s] - (TEXT_RVA + pos + 4))

    text_raw, data_raw = align(len(code), FA), align(raw_len, FA)
    text_ptr = 0x200
    data_ptr = text_ptr + text_raw
    size_image = align(data_rva + vsize, SA)

    dos = bytearray(64)
    dos[0:2] = b'MZ'
    struct.pack_into('<I', dos, 0x3C, 64)
    coff = struct.pack('<HHIIIHH', 0x8664, 2, 0, 0, 0, 240, 0x0023)
    opt = struct.pack('<HBBIIIIIQIIHHHHHHIIIIHHQQQQII',
                      0x20B, 1, 0, text_raw, data_raw, vsize - raw_len, TEXT_RVA, TEXT_RVA,
                      0x140000000, SA, FA, 6, 0, 0, 1, 6, 0, 0, size_image, 0x200, 0,
                      3 if console else 2, 0x8100, 0x100000, 0x1000, 0x100000, 0x1000, 0, 16)
    dirs = [(0, 0)] * 16
    dirs[1] = (data_rva, 20 * (len(dlls) + 1))
    dirs[12] = (data_rva + iat_start, iat_end - iat_start)
    opt += b''.join(struct.pack('<II', *d) for d in dirs)
    sections = struct.pack('<8sIIIIIIHHI', b'.text', len(code), TEXT_RVA, text_raw, text_ptr, 0, 0, 0, 0, 0x60000020)
    sections += struct.pack('<8sIIIIIIHHI', b'.data', vsize, data_rva, data_raw, data_ptr, 0, 0, 0, 0, 0xC0000040)
    header = bytes(dos) + b'PE\0\0' + coff + opt + sections
    header += bytes(0x200 - len(header))
    return header + bytes(code) + bytes(text_raw - len(code)) + bytes(data) + bytes(data_raw - raw_len)


# =====================================================================
# Driver
# =====================================================================

def compile_file(src, out, target='win64', console=False):
    if target not in TARGETS:
        raise CompileError(f'unknown target {target!r} (available: {", ".join(TARGETS)})')
    prog = load_program(src, target)
    gen = X64Gen(prog)
    gen.generate()
    image = build_pe(gen, console)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, 'wb') as f:
        f.write(image)
    return gen, image


def main(argv):
    args = argv[1:]
    if not args or '-h' in args or '--help' in args:
        print(__doc__.strip())
        return 0
    src, out, target, console, run = None, None, 'win64', False, False
    i = 0
    while i < len(args):
        a = args[i]
        if a == '-o':
            out = args[i + 1]
            i += 1
        elif a == '--target':
            target = args[i + 1]
            i += 1
        elif a == '--console':
            console = True
        elif a == '--run':
            run = True
        elif a.startswith('-'):
            print(f'toughc: unknown option {a}', file=sys.stderr)
            return 2
        else:
            src = a
        i += 1
    if src is None:
        print('toughc: no input file', file=sys.stderr)
        return 2
    out = out or os.path.splitext(src)[0] + '.exe'
    try:
        gen, image = compile_file(src, out, target, console)
    except CompileError as ex:
        print(f'error: {ex}', file=sys.stderr)
        return 1
    print(f'toughc: {out}  ({len(image)} bytes, {len(gen.code)} bytes of code, '
          f'{len(gen.compiled)} functions, imports: {", ".join(gen.imports)})')
    if run:
        return subprocess.call([os.path.abspath(out)])
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
