"""MK9 (UE3 v472, licensee 46) package tables, PS3 big-endian or PC little-endian."""
import struct

class Package:
    def __init__(self, data, endian='>'):
        self.b = data; self.e = endian
        u = lambda o: struct.unpack_from(endian + 'i', data, o)[0]
        o = 20
        fl = u(o); o += 4 + fl
        self.flags, nc, no, ec, eo, ic, io = struct.unpack_from(endian + '7i', data, o)
        self.names = []; p = no
        for _ in range(nc):
            l = u(p); self.names.append(data[p+4:p+4+l-1].decode('latin-1')); p += 4 + l + 8
        self.imports = []; p = io
        for _ in range(ic):
            v = struct.unpack_from(endian + '7i', data, p); p += 28
            self.imports.append((self.names[v[2]], v[4], self.names[v[5]]))
        self.exports = []; p = eo
        for _ in range(ec):
            cls, sup, outer, ni, nn, arch = struct.unpack_from(endian + '6i', data, p); p += 24 + 8
            size, off = struct.unpack_from(endian + '2i', data, p); p += 8
            cm = u(p); p += 4 + cm * 12
            p += 4
            gn = u(p); p += 4 + gn * 4
            p += 12
            self.exports.append(dict(cls=cls, outer=outer, name=self.names[ni], num=nn, size=size, off=off))
        self.table_end = p

    def class_name(self, c):
        if c < 0: return self.imports[-c - 1][2]
        if c > 0: return self.exports[c - 1]['name']
        return 'Class'
