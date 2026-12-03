"""Convert the native RGB565 capture adapter's RGB24 output to a lossless PNG."""
import struct
import zlib


def ppm_to_png(source, output, size):
    with source.open("rb") as stream:
        magic = stream.readline(12).strip()
        dimensions = stream.readline(40).split()
        maximum = stream.readline(12).strip()
        if magic != b"P6" or maximum != b"255" or tuple(map(int, dimensions)) != size:
            raise ValueError("unexpected native frame header")
        width, height = size
        if not (0 < width <= 4096 and 0 < height <= 4096):
            raise ValueError("unsupported frame dimensions")
        pitch = width * 3
        pixels = stream.read(pitch * height + 1)
        if len(pixels) != pitch * height:
            raise ValueError("incomplete or oversized native frame")

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    scanlines = b"".join(b"\0" + pixels[i:i + pitch] for i in range(0, len(pixels), pitch))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(scanlines, level=3)) + chunk(b"IEND", b""))
    output.write_bytes(png)
