"""MK9 PC MKScript (.mko) files: reads the sections and disassembles the code.

  python mkscript.py MainMenu.mkobin              list the functions
  python mkscript.py MainMenu.mkobin Video_       disassemble the ones with Video_ in the name

The input is the MKScriptBinary object pulled out of Startup.xxx (the script
bytes come after its SourceFilename property).

Layout, from the game's loader (MKKE.exe 0x0045A660, 0x00459EA0, 0x0045A190):
  header: 1 (little endian), stamp, then 14 counts c[8..21]
  functions   c[8]   pointer slots (zero in the file), then records of
                     12 + 4 * rec[9] dwords: name, hash, code offset (dwords),
                     code size, data offset, data size, ...
  table A     c[9]   pointers, then 4 dword records
  table B     c[10]  8 dword records
  table C     c[11]  4 dword records
  table D     c[15]  2 dword records
  table E     c[12]  pointers, then 4 dword records
  table F     c[13]  pointers, then 5 dword records
  names       c[16]  the script's strings
  data        c[18]  globals and constants
  code        c[17]  instructions
  table G     c[19]  16 byte records

An instruction is: opcode, operand modes, argc | (source line << 16), then
argc dwords of arguments. Opcode 0 is a single dword that ends a block. The
opcodes are the 93 natives of module 0 (table at 0x00DE8488, opcode n is
entry n - 1). Operand k is immediate if mode bit 1 << 2k is set and a pointer
if 2 << 2k is. 0x40000000 | offset is a global, other positive values are
offsets into the function's frame, negative ones are imports.
"""
import struct
import sys


class Script:
    def __init__(self, blob):
        self.blob = blob
        u = lambda o: struct.unpack_from('<I', blob, o)[0]
        if blob[0] != 1:
            raise ValueError('not a little-endian script')
        self.stamp = u(4)
        order = [8, 9, 10, 11, 12, 13, 14, 15, 17, 16, 18, 19, 20, 21]
        self.c = {}
        for i, key in enumerate(order):
            self.c[key] = u(8 + 4 * i)
        p = 8 + 4 * len(order)
        p += 4 * self.c[8]                    # pointer slots, filled at load
        self.functions_at = p
        self.functions = []
        for _ in range(self.c[8]):
            rec = list(struct.unpack_from('<12I', blob, p))
            size = 12 + 4 * rec[9]
            self.functions.append({'at': p, 'rec': rec, 'extra': list(struct.unpack_from('<%dI' % (4 * rec[9]), blob, p + 48))})
            p += size * 4
        self.table_a = p; p += 4 * self.c[9] + 16 * self.c[9]
        self.table_b = p; p += 32 * self.c[10]
        self.table_c = p; p += 16 * self.c[11]
        self.table_d = p; p += 8 * self.c[15]
        self.table_e = p; p += 4 * self.c[12] + 16 * self.c[12]
        self.table_f = p; p += 4 * self.c[13] + 20 * self.c[13]
        self.names_at = p; p += self.c[16]
        self.data_at = p; p += self.c[18]
        self.code_at = p; p += self.c[17]
        self.table_g = p; p += 16 * self.c[19]
        self.end = p
        for f in self.functions:
            f['name'] = self.cstr(self.names_at + f['rec'][0] - 1)
            f['code'] = f['rec'][2] * 4          # byte offset in code

    def cstr(self, o):
        if not (0 <= o < len(self.blob)):
            return '?'
        e = self.blob.find(b'\0', o)
        return self.blob[o:e].decode('latin-1')

    def instructions(self, start, stop):
        """(offset, opcode, modes, argc, line, args) from start to stop (code byte offsets)."""
        o = start
        while o < stop:
            op = struct.unpack_from('<I', self.blob, self.code_at + o)[0]
            if op == 0:   # end of a block, just one dword
                yield o, 0, 0, 0, 0, []
                o += 4
                continue
            modes, ac = struct.unpack_from('<2I', self.blob, self.code_at + o + 4)
            argc, line = ac & 0xFFFF, ac >> 16
            args = list(struct.unpack_from('<%dI' % argc, self.blob, self.code_at + o + 12))
            yield o, op, modes, argc, line, args
            o += 12 + 4 * argc

    def function_range(self, index):
        start = self.functions[index]['code']
        later = sorted(f['code'] for f in self.functions if f['code'] > start)
        return start, (later[0] if later else self.c[17])


def load_from_export(path):
    d = open(path, 'rb').read()
    # UE3 export: SourceFilename StrProperty, None, then TArray<byte> (count, bytes).
    i = d.find(b'.mko\x00')
    o = i + 5 + 8                      # None tag
    count = struct.unpack_from('<I', d, o)[0]
    return Script(d[o + 4:o + 4 + count])


OPS = {1: 'setarg', 2: 'mov', 3: 'setlocal', 5: 'st_acc', 6: 'ld_acc', 7: 'index',
       0x21: 'lt', 0x22: 'eq', 0x2a: 'eq2', 0x3c: 'jz', 0x3d: 'jmp', 0x3e: 'call',
       0x3f: 'call_ext', 0x41: 'native', 0x45: 'inc', 0x47: 'dec', 0x4c: 'addr',
       0x52: 'not', 0x5c: 'switch'}


def operand(s, mode, k, v):
    if mode & (1 << (2 * k)):
        text = '#%d' % v if v < 0x10000 else '#%#x' % v
    elif v & 0x80000000:
        text = 'ext%d' % (v - (1 << 32))
    elif v & 0x40000000:
        off = v & 0x3FFFFFFF
        text = 'g%#x' % off
    else:
        text = 'l%#x' % v
    if mode & (2 << (2 * k)):
        text = '[' + text + ']'
    return text


def disassemble(s, index):
    """Lines of text for function `index`. setarg writes a value into the
    next instruction's arguments (that's how natives get theirs)."""
    st, en = s.function_range(index)
    lines = []
    for o, op, mode, argc, line, args in s.instructions(st, en):
        if op == 0:
            lines.append('  %05x  end' % o)
            continue
        name = OPS.get(op, 'op%02x' % op)
        nxt = o + 12 + 4 * argc
        if op in (0x3c, 0x3d):
            jump = args[0] - (1 << 32) if args[0] & 0x80000000 else args[0]
            ops = ['-> %05x' % (nxt + 4 * jump)]
        elif op == 0x3e:
            fi = args[0] - 1
            ops = [s.functions[fi]['name'] if 0 <= fi < len(s.functions) else '#%d' % args[0]] + ['%x' % a for a in args[1:]]
        elif op == 0x41:
            ops = ['N%04x:%d' % (args[0] >> 16, args[0] & 0xFFFF)] + \
                  [operand(s, mode >> 2, k, a) if a != 0xdeadbeef else '?' for k, a in enumerate(args[1:])]
        else:
            ops = [operand(s, mode, k, a) for k, a in enumerate(args)]
        lines.append('  %05x  L%-5d %-9s %s' % (o, line, name, ', '.join(ops)))
    return lines


if __name__ == '__main__':
    script = load_from_export(sys.argv[1])
    wanted = sys.argv[2] if len(sys.argv) > 2 else None
    for i, f in enumerate(script.functions):
        if wanted is None:
            print(i, f['name'])
        elif wanted in f['name']:
            print('\n== %d %s' % (i, f['name']))
            print('\n'.join(disassemble(script, i)))
