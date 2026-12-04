"""Pure-Python LZO1X decompressor (what MK9 PC's packages use)."""


def decompress(src, out_len):
    dst = bytearray()
    ip = 0

    def length_ext(base):
        nonlocal ip
        n = 0
        while src[ip] == 0:
            n += 255
            ip += 1
        n += src[ip]
        ip += 1
        return base + n

    def copy_match(dist, length):
        start = len(dst) - dist
        for i in range(length):
            dst.append(dst[start + i])

    t = src[ip]
    state = 0
    if t > 17:
        ip += 1
        n = t - 17
        dst += src[ip:ip + n]
        ip += n
        state = 4 if n >= 4 else n
    while True:
        t = src[ip]
        ip += 1
        if t < 16:
            if state == 0:
                n = 3 + (length_ext(15) if t == 0 else t)
                dst += src[ip:ip + n]
                ip += n
                state = 4
                continue
            if state == 4:
                # match of 3 at distance (2049 + ...)
                dist = 2049 + (t >> 2) + (src[ip] << 2)
                ip += 1
                copy_match(dist, 3)
            else:
                dist = 1 + (t >> 2) + (src[ip] << 2)
                ip += 1
                copy_match(dist, 2)
        elif t >= 64:
            length = (t >> 5) - 1 + 2
            dist = 1 + ((t >> 2) & 7) + (src[ip] << 3)
            ip += 1
            copy_match(dist, length)
        elif t >= 32:
            length = 2 + (length_ext(31) if (t & 31) == 0 else (t & 31))
            v = src[ip] | (src[ip + 1] << 8)
            ip += 2
            dist = 1 + (v >> 2)
            copy_match(dist, length)
        else:  # 16..31
            length = 2 + (length_ext(7) if (t & 7) == 0 else (t & 7))
            v = src[ip] | (src[ip + 1] << 8)
            ip += 2
            dist = ((t & 8) << 11) + (v >> 2)
            if dist == 0:
                break  # end of stream
            dist += 16384
            copy_match(dist, length)
        # trailing literals (low 2 bits of the last byte read)
        n = src[ip - 2] & 3
        if n:
            dst += src[ip:ip + n]
            ip += n
        state = n
    return bytes(dst[:out_len])
