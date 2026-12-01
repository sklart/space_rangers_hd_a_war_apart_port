"""Incremental GCC objects shared by the Rangers host and Switch builds."""

from collections.abc import Callable
from pathlib import Path
import re
import stat
from tempfile import TemporaryDirectory


def dependency_paths(depfile: Path) -> list[Path] | None:
    """Read GCC -MMD output, including Windows paths and escaped spaces."""
    try:
        content = depfile.read_text(encoding="utf-8")
    except (OSError, UnicodeError):
        return None
    content = content.replace("\\\n", " ")
    marker = content.find(": ")
    if marker < 0:
        return None
    names = re.split(r"(?<!\\)\s+", content[marker + 2:].strip())
    return [Path(name.replace("\\ ", " ")) for name in names if name] or None


def object_current(obj: Path, depfile: Path, sources: list[Path], flags_stamp: Path,
                   file_stamps: dict[Path, tuple[bool, int]] | None = None) -> bool:
    if not obj.is_file():
        return False
    deps = dependency_paths(depfile)
    if deps is None:
        return False
    # A previous object can be newer than a newly selected overlay.
    # Check that GCC actually recorded the selected source.
    if any(source not in deps for source in sources):
        recorded = {path.resolve() for path in deps}
        if any(source.resolve() not in recorded for source in sources):
            return False
    threshold = obj.stat().st_mtime_ns
    for path in (*sources, flags_stamp, *deps):
        if file_stamps is not None and path in file_stamps:
            regular, modified = file_stamps[path]
        else:
            try:
                info = path.stat()
                regular, modified = stat.S_ISREG(info.st_mode), info.st_mtime_ns
            except OSError:
                regular, modified = False, 0
            if file_stamps is not None:
                file_stamps[path] = regular, modified
        if not regular or modified > threshold:
            return False
    return True


def publish_object(obj: Path, compile_to: Callable[[Path, Path], None]) -> None:
    """Stage both outputs before replacing an existing object cache entry."""
    depfile = obj.with_suffix(".d")
    with TemporaryDirectory(prefix="compile-", dir=obj.parent) as temporary:
        staging = Path(temporary)
        pending_object = staging / obj.name
        pending_deps = staging / depfile.name
        compile_to(pending_object, pending_deps)
        if not pending_object.is_file() or dependency_paths(pending_deps) is None:
            raise RuntimeError(f"Compiler did not produce both outputs for {obj}")
        # A failure during publication must leave a cache miss. An old object
        # paired with the new dependencies could incorrectly appear current.
        obj.unlink(missing_ok=True)
        pending_deps.replace(depfile)
        pending_object.replace(obj)


def compile_object(compiler: str, flags: list[str], source: Path, obj: Path,
                   invoke: Callable[[list[str]], object], render_path: Callable[[Path], str] = str) -> None:
    """Call GCC and publish matching outputs under their final names."""
    def compile_to(target: Path, dependencies: Path) -> None:
        invoke([compiler, *flags, "-MMD", "-MF", render_path(dependencies),
                "-MQ", render_path(obj), "-c", render_path(source), "-o", render_path(target)])

    publish_object(obj, compile_to)
