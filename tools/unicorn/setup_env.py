"""Creates or updates the research tools' own virtual environment and installs their pinned requirements into it
with that environment's pip. Nothing is installed anywhere else and nothing is deleted."""
import argparse
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DEFAULT = os.path.join(ROOT, "build", "research-venv")
REQUIREMENTS = os.path.join(HERE, "requirements.txt")
PROTECTED = (".git", ".claude")


def venv_python(directory):
    parts = ("Scripts", "python.exe") if os.name == "nt" else ("bin", "python")
    return os.path.join(directory, *parts)


def _canonical(path):
    return os.path.normcase(os.path.realpath(path))


def _contains(parent, child):
    try:
        return os.path.commonpath([parent, child]) == parent
    except ValueError:
        return False


def checked_target(path):
    """venv writes its own files, a .gitignore among them, into the target: only a dedicated folder will do."""
    parts = re.split(r"[\\/]+", path.strip()) if path else [""]
    last = next((p for p in reversed(parts) if p), "")
    if not path or not path.strip() or last in (".", ".."):
        raise ValueError("refusing %r: name a dedicated folder" % path)
    target, root = _canonical(path), _canonical(ROOT)
    if _contains(target, root):
        raise ValueError("refusing %s: it is the repository or one of its parents" % target)
    if any(p.lower() in PROTECTED for p in parts + target.split(os.sep)):
        raise ValueError("refusing %s: protected folder" % target)
    if _contains(root, target) and target != _canonical(DEFAULT):
        raise ValueError("refusing %s: inside the repository only %s is allowed" % (target, DEFAULT))
    if os.path.exists(target):
        if not os.path.isdir(target):
            raise ValueError("refusing %s: not a folder" % target)
        if os.listdir(target) and not os.path.isfile(os.path.join(target, "pyvenv.cfg")):
            raise ValueError("refusing %s: it holds files and is not a virtual environment" % target)
    return os.path.realpath(path)


def _run(command):
    done = subprocess.run(command)
    if done.returncode:
        raise SystemExit(done.returncode)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--venv", default=DEFAULT, help="environment folder (default: build/research-venv)")
    args = parser.parse_args(argv)
    try:
        target = checked_target(args.venv)
    except ValueError as error:
        parser.error(str(error))
    python = venv_python(target)
    if not os.path.isfile(python):
        print("Creating %s" % target, flush=True)
        _run([sys.executable, "-I", "-m", "venv", target])
    # --isolated keeps PIP_* variables and user configuration from redirecting the install.
    _run([python, "-I", "-m", "pip", "--isolated", "--require-virtualenv", "install", "--disable-pip-version-check",
          "-r", REQUIREMENTS])
    print("Research interpreter: %s" % python)
    return 0


if __name__ == "__main__":
    sys.exit(main())
