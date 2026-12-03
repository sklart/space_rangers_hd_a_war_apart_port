"""Read validation records written by the actual game."""
import struct
import zlib
from hashlib import sha256

from switch_save_preview_probe import read_header


def committed_save(path, expected_size, expected_crc, *, read_description=True):
    """Verify the published bytes against the native transaction's validated generation."""
    digest = sha256()
    crc, size = 0, 0
    with path.open("rb") as source:
        if read_description:
            fields, _ = read_header(source.read(32_800))
            source.seek(0)
        while chunk := source.read(256 * 1024):
            size += len(chunk)
            if size > expected_size:
                raise ValueError("published save is larger than the committed transaction")
            crc = zlib.crc32(chunk, crc)
            digest.update(chunk)
    if size != expected_size or crc != expected_crc:
        raise ValueError("published save differs from the native transaction size or CRC32")
    identity = {"bytes": size, "sha256": digest.hexdigest(), "crc32": f"{crc:08x}"}
    if read_description:
        identity["description"] = fields[2]
    return identity


def completed_quests(path):
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError("truncated original quest completion record")
    checksum, count = struct.unpack_from("<Ii", data)
    if count <= 0 or count % 2 or len(data) != 8 + count * 4 or zlib.crc32(data[4:]) != checksum:
        raise ValueError("invalid original quest completion record")
    entries = struct.unpack_from(f"<{count}i", data, 8)
    return [index for index, status in enumerate(entries[1::2]) if status == 1]
