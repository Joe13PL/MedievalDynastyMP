"""PNG without libraries: writing pictures (RGB, RGBA, 8 or 16 bit grey) and reading the usual ones (grey, grey with
alpha, RGB, RGBA; 8 or 16 bits; not interlaced, not paletted), enough for height maps from other programs."""
import struct
import zlib
from array import array

SIGNATURE = b"\x89PNG\r\n\x1a\n"


def _chunk(tag, data):
    body = tag + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def encode(width, height, raw, channels=3, depth=8, level=6):
    """raw: the pixels row after row with no filter bytes (bytes, bytearray or for 16 bits an array('H'))."""
    if depth == 16:
        values = array("H", raw)
        if values.itemsize != 2:
            raise ValueError("16-bit samples need an array of 2-byte items")
        values.byteswap()  # PNG is big endian
        raw = values.tobytes()
    stride = width * channels * depth // 8
    if len(raw) != stride * height:
        raise ValueError(f"{len(raw)} bytes of pixels for {width}x{height}x{channels}x{depth}")
    rows = bytearray()
    view = memoryview(raw)
    for y in range(height):
        rows.append(0)
        rows += view[y * stride:(y + 1) * stride]
    colour = {1: 0, 2: 4, 3: 2, 4: 6}[channels]
    head = struct.pack(">IIBBBBB", width, height, depth, colour, 0, 0, 0)
    return SIGNATURE + _chunk(b"IHDR", head) + _chunk(b"IDAT", zlib.compress(bytes(rows), level)) + _chunk(b"IEND", b"")


def write(path, width, height, raw, channels=3, depth=8):
    with open(path, "wb") as f:
        f.write(encode(width, height, raw, channels, depth))


def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def decode(data):
    """-> (width, height, channels, depth, samples): samples a flat list of ints, row after row."""
    if data[:8] != SIGNATURE:
        raise ValueError("not a PNG file")
    pos, head, idat = 8, None, bytearray()
    while pos + 8 <= len(data):
        length, tag = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if tag == b"IHDR":
            head = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
        pos += 12 + length
    if not head:
        raise ValueError("a PNG without a header")
    width, height, depth, colour, _, _, interlace = head
    channels = {0: 1, 4: 2, 2: 3, 6: 4}.get(colour)
    if channels is None or depth not in (8, 16) or interlace:
        raise ValueError("only grey, grey+alpha, RGB and RGBA of 8 or 16 bits, not interlaced, can be read")
    if width * height > 64_000_000:
        raise ValueError("the picture is too large")
    raw = zlib.decompress(bytes(idat))
    bpp = channels * depth // 8
    stride = width * bpp
    out = bytearray(stride * height)
    prev = bytearray(stride)
    pos = 0
    for y in range(height):
        kind = raw[pos]
        line = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += 1 + stride
        if kind == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif kind == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif kind == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif kind == 4:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                up_left = prev[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + _paeth(left, prev[i], up_left)) & 255
        elif kind != 0:
            raise ValueError("a PNG row with an unknown filter")
        out[y * stride:(y + 1) * stride] = line
        prev = line
    if depth == 16:
        values = array("H")
        values.frombytes(bytes(out))
        values.byteswap()
        return width, height, channels, depth, values
    return width, height, channels, depth, out


def read(path):
    with open(path, "rb") as f:
        return decode(f.read())
