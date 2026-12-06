# crashaddr.py [crash.txt] [game.exe]: the last crash record's addresses as functions and source lines, read from
# the exe's .pdb (beside it) through dbghelp.dll, which comes with Windows. The exe defaults to the one the record's
# command line names, next to crash.txt.
import ctypes, os, re, sys
from ctypes import c_uint32, c_uint64, c_void_p, c_char, c_char_p, byref

txt = sys.argv[1] if len(sys.argv) > 1 else "crash.txt"
rec = open(txt, encoding="utf-8", errors="replace").read().split("---- crash ")[-1]
print("---- crash " + rec.split("\n", 1)[0])
exe = sys.argv[2] if len(sys.argv) > 2 else None
if not exe:
    cmd = re.search(r"^command (.*)$", rec, re.M).group(1).strip()
    first = cmd[1:].split('"', 1)[0] if cmd.startswith('"') else cmd.split(" ", 1)[0]
    exe = first if os.path.isabs(first) else os.path.join(os.path.dirname(os.path.abspath(txt)), os.path.basename(first))
exe = os.path.abspath(exe)
name = os.path.basename(exe).lower()


class SymbolInfo(ctypes.Structure):
    _fields_ = [("SizeOfStruct", c_uint32), ("TypeIndex", c_uint32), ("Reserved", c_uint64 * 2), ("Index", c_uint32),
                ("Size", c_uint32), ("ModBase", c_uint64), ("Flags", c_uint32), ("Value", c_uint64), ("Address", c_uint64),
                ("Register", c_uint32), ("Scope", c_uint32), ("Tag", c_uint32), ("NameLen", c_uint32),
                ("MaxNameLen", c_uint32), ("Name", c_char * 512)]


class Line64(ctypes.Structure):
    _fields_ = [("SizeOfStruct", c_uint32), ("Key", c_void_p), ("LineNumber", c_uint32), ("FileName", c_char_p), ("Address", c_uint64)]


dh = ctypes.WinDLL("dbghelp.dll")
proc = c_void_p(0x7FEE)                                   # any number: no live process is read
dh.SymSetOptions(0x2 | 0x10 | 0x4)                         # undecorated names, lines, deferred loads
dh.SymInitialize.argtypes = [c_void_p, c_char_p, ctypes.c_int]
dh.SymInitialize(proc, os.path.dirname(exe).encode(), 0)
dh.SymLoadModuleEx.argtypes = [c_void_p, c_void_p, c_char_p, c_char_p, c_uint64, c_uint32, c_void_p, c_uint32]
dh.SymLoadModuleEx.restype = c_uint64
BASE = 0x10000000
if not dh.SymLoadModuleEx(proc, None, exe.encode(), None, BASE, os.path.getsize(exe), None, 0):
    sys.exit("cannot load " + exe)
dh.SymFromAddr.argtypes = [c_void_p, c_uint64, ctypes.POINTER(c_uint64), ctypes.POINTER(SymbolInfo)]
dh.SymGetLineFromAddr64.argtypes = [c_void_p, c_uint64, ctypes.POINTER(c_uint32), ctypes.POINTER(Line64)]
for ln in rec.split("\n")[1:]:
    m = re.search(r"([\w.\-]+)\+0x([0-9a-f]+)", ln)
    if not m or m.group(1).lower() != name:
        if ln.strip(): print(ln)
        continue
    a = BASE + int(m.group(2), 16)
    s = SymbolInfo(); s.SizeOfStruct = 88; s.MaxNameLen = 500
    d = c_uint64(0)
    fn = s.Name.decode() + "+0x%x" % d.value if dh.SymFromAddr(proc, a, byref(d), byref(s)) else "?"
    L = Line64(); L.SizeOfStruct = ctypes.sizeof(Line64)
    d32 = c_uint32(0)
    at = "%s:%d" % (os.path.basename(L.FileName.decode()), L.LineNumber) if dh.SymGetLineFromAddr64(proc, a, byref(d32), byref(L)) else ""
    print(ln.rstrip(), "  ", fn, at)
