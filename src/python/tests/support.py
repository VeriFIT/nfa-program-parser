import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1]
PROGRAMS = Path(__file__).resolve().parent / "programs"


def available(module):
    return importlib.util.find_spec(module) is not None


class Workspace:
    """A temporary directory holding automata and scripts, and the runs of pyinterpret on them."""

    def __init__(self):
        self.directory = tempfile.TemporaryDirectory()
        self.path = Path(self.directory.name)

    def close(self):
        self.directory.cleanup()

    def file(self, name, text):
        path = self.path / name
        path.write_text(text)
        return str(path)

    def run(self, engine, script, *arguments):
        program = self.file("script.matasc", script)
        return subprocess.run(
            [sys.executable, "-m", "pyinterpret.interpret", engine, program, *arguments],
            capture_output=True,
            text=True,
            env={**os.environ, "PYTHONPATH": str(SOURCE)},
        )


def records(stdout):
    """The 'label: value' lines of stdout as a dict, and the other lines as a list."""
    labelled, other = {}, []
    for line in stdout.splitlines():
        label, colon, value = line.partition(": ")
        if colon and label not in labelled:
            labelled[label] = value
        else:
            other.append(line)
    return labelled, other
