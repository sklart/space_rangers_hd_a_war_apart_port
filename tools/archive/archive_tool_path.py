"""Allow archived entry points to use shared helpers under tools/."""
from pathlib import Path
import sys

sys.path.append(str(Path(__file__).resolve().parents[1]))
