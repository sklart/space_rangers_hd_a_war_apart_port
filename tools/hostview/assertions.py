"""Read validation records written by the actual game."""
import struct
import zlib


def completed_quests(path):
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError("truncated original quest completion record")
    checksum, count = struct.unpack_from("<Ii", data)
    if count <= 0 or count % 2 or len(data) != 8 + count * 4 or zlib.crc32(data[4:]) != checksum:
        raise ValueError("invalid original quest completion record")
    entries = struct.unpack_from(f"<{count}i", data, 8)
    return [index for index, status in enumerate(entries[1::2]) if status == 1]
