"""Pixel comparisons with explicit regions, masks and tolerances."""
import hashlib
from pathlib import Path


def compare(reference: Path, candidate: Path, difference: Path, *, region=None,
            masks=(), tolerance=0, maximum_changed=0, exact_file=False):
    from PIL import Image, ImageChops, ImageDraw

    def rectangle(box, size):
        x, y, width, height = box
        if not (x >= 0 and y >= 0 and width > 0 and height > 0 and
                x + width <= size[0] and y + height <= size[1]):
            raise ValueError(f"region {box} is outside {size}")
        return x, y, x + width, y + height

    if not 0 <= tolerance <= 255 or maximum_changed < 0:
        raise ValueError("invalid comparison thresholds")
    with Image.open(reference) as first, Image.open(candidate) as second:
        if first.size != second.size:
            raise ValueError(f"frame sizes differ: {first.size} versus {second.size}")
        size = first.size
        diff = ImageChops.difference(first.convert("RGB"), second.convert("RGB"))
    active = Image.new("L", size)
    draw = ImageDraw.Draw(active)
    bounds = rectangle(region, size) if region else (0, 0, *size)
    draw.rectangle((bounds[0], bounds[1], bounds[2]-1, bounds[3]-1), fill=255)
    for mask in masks:
        x, y, right, bottom = rectangle(mask, size)
        draw.rectangle((x, y, right-1, bottom-1), fill=0)
    included = active.histogram()[255]
    if not included:
        raise ValueError("comparison covers no pixels")
    diff = Image.composite(diff, Image.new("RGB", size), active)
    red, green, blue = diff.split()
    peaks = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    changed = peaks.point([0 if n <= tolerance else 255 for n in range(256)])
    count = changed.histogram()[255]
    channel_sum = sum(value * count for channel in (red, green, blue)
                      for value, count in enumerate(channel.histogram()))
    with reference.open("rb") as first, candidate.open("rb") as second:
        identical = hashlib.file_digest(first, "sha256").digest() == hashlib.file_digest(second, "sha256").digest()
    difference.parent.mkdir(parents=True, exist_ok=True)
    diff.save(difference, format="PNG")
    passed = count <= maximum_changed and (identical or not exact_file)
    return {"status": "PASS" if passed else "FAIL", "identical_files": identical, "exact_file": exact_file,
            "size": size, "pixels_compared": included, "changed_pixels": count,
            "bounds": changed.getbbox(), "maximum": peaks.getextrema()[1],
            "mean": channel_sum / (included * 3), "channel_tolerance": tolerance,
            "maximum_changed": maximum_changed, "region": region, "masks": masks,
            "difference": str(difference)}
