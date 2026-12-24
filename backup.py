"""Back up MoveRelay business data and rehearse recovery without replacing live data."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import secrets
import subprocess as sp
import tempfile
import time
import uuid

STACK = Path(__file__).resolve().parent / "TRAE_Agent_BG"
DB = "moverelay_dev"
IMAGE = "pgvector/pgvector:pg16"


def digest(path):
    with path.open("rb") as f:
        h = hashlib.sha256()
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
        return h.hexdigest()


def backup(directory, source):
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    path = directory / (time.strftime("MoveRelay-%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8] + ".dump")
    partial = path.with_suffix(".part")
    try:
        with partial.open("xb") as out:
            sp.run(source + ["pg_dump", "-U", "postgres", "-Fc", "--no-owner", "--no-acl",
                             "--exclude-table-data=public.sessions", "--exclude-table-data=public.passes",
                             "-d", DB], cwd=STACK, stdout=out, check=True, timeout=300)
        if not partial.stat().st_size:
            raise RuntimeError("空备份")
        checksum = digest(partial)
        path.with_suffix(".sha256").write_text(checksum, encoding="ascii")
        partial.replace(path)
        return path
    finally:
        partial.unlink(missing_ok=True)


def verify(path):
    if path.suffix != ".dump" or digest(path) != path.with_suffix(".sha256").read_text().strip():
        raise ValueError("文件校验失败，停止恢复演练")
    name = "mr-restore-" + uuid.uuid4().hex
    docker = ["docker", "exec", "-i", name]
    env = dict(os.environ, POSTGRES_PASSWORD=secrets.token_hex(32))
    sp.run(["docker", "run", "--rm", "-d", "--network", "none", "--name", name,
            "-e", "POSTGRES_PASSWORD", "-e", "POSTGRES_DB=" + DB, IMAGE],
           env=env, stdout=sp.DEVNULL, check=True, timeout=90)
    try:
        for _ in range(100):
            if sp.call(docker + ["pg_isready", "-h", "127.0.0.1", "-U", "postgres", "-d", DB],
                       stdout=sp.DEVNULL, timeout=6) == 0:
                break
            time.sleep(.25)
        else:
            raise RuntimeError("演练数据库未就绪")
        with path.open("rb") as f:
            sp.run(docker + ["pg_restore", "-U", "postgres", "--single-transaction", "--no-owner",
                             "--no-acl", "-d", DB], stdin=f, check=True, timeout=300)
        sql = """SELECT json_build_object('users',(SELECT count(*) FROM users),
            'orders',(SELECT count(*) FROM orders),'tickets',(SELECT count(*) FROM tickets),
            'carts',(SELECT count(*) FROM carts),'sessions',(SELECT count(*) FROM sessions),
            'passes',(SELECT count(*) FROM passes))"""
        counts = json.loads(sp.check_output(docker + ["psql", "-XAt", "-U", "postgres",
                                                      "-d", DB, "-c", sql], timeout=15))
        if not counts["carts"] or counts["sessions"] or counts["passes"]:
            raise RuntimeError("恢复后的车辆或临时凭证检查失败")
        return counts
    finally:
        sp.run(["docker", "stop", "-t", "2", name], check=True, timeout=30, stdout=sp.DEVNULL)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verify", type=Path, help="只在一次性容器中验证本机生成的备份")
    args = parser.parse_args()
    path = args.verify
    if not path:
        if not (STACK / ".env").is_file():
            raise SystemExit("当前目录尚未初始化。请在原安装目录运行 Backup-Local.cmd，不要复制或上传密钥。")
        directory = Path(os.environ.get("LOCALAPPDATA", Path.home())) / "MoveRelay" / "backups"
        path = backup(directory, ["docker", "compose", "exec", "-T", "knowledge-db"])
        print("备份已保存，请勿上传或打包", path, flush=True)
    print("隔离恢复验证通过", verify(path))


if __name__ == "__main__":
    main()
