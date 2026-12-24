"""Run under scripts/verification/probe.py against the disposable fixture only."""
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from backup import backup, verify

name = os.environ["MR_TEST_CONTAINER"]
if not re.fullmatch(r"mr-check-[0-9a-f]{12}", name) or os.environ.get("MR_TEMP_DB") != "1":
    raise SystemExit("Temporary database required")
source = ["docker", "exec", "-i", name]
with tempfile.TemporaryDirectory() as tmp:
    count = int(sp.check_output(source + ["psql", "-XAt", "-U", "postgres", "-d", "moverelay_dev",
                                          "-c", "SELECT count(*) FROM carts"]))
    path = backup(Path(tmp), source)
    assert verify(path)["carts"] == count > 0
    with path.open("ab") as f:
        f.write(b"x")
    try:
        verify(path)
    except ValueError:
        print("PostgreSQL isolated recovery and damaged archive rejection OK")
    else:
        raise AssertionError("damaged archive accepted")
