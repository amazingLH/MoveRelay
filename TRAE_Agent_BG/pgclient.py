"""Fetch the x64 libpq runtime without installing a database server."""
import subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[1]
target = root / "build/pgclient"
if not list((target/"psycopg_binary.libs").glob("libpq-*.dll")):
    subprocess.run([sys.executable, "-m", "pip", "install", "--target", str(target), "--no-deps",
                    "--only-binary=:all:", "--platform", "win_amd64", "--python-version", "311",
                    "--abi", "cp311", "psycopg-binary==3.3.10"], check=True)
