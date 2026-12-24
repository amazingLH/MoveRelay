"""Supervise the persistent MoveRelay service for a single desktop session."""
import datetime
import json
import os
from pathlib import Path
import socket
import re
import subprocess as sp
import sys
import tempfile
import threading
import time
import urllib.request

base = Path(__file__).resolve().parent
stack = base / "TRAE_Agent_BG"


def report(stage, **fields):
    print(json.dumps(dict(stage=stage, **fields)), flush=True)


def run(*args, cwd=base, timeout=300):
    sp.run(args, cwd=cwd, check=True, timeout=timeout,
           stdout=sp.DEVNULL, stderr=sp.DEVNULL, stdin=sp.DEVNULL)


def backend():
    if "--ide" not in sys.argv:
        return Path(sys.argv[sys.argv.index("--backend") + 1]) if "--backend" in sys.argv else base / "relayd_pg.exe"
    run(sys.executable, str(stack / "pgclient.py"))
    work = base / "build/ide-full"
    if not (work / "CMakeCache.txt").exists():
        prefix = sp.check_output(["qmake", "-query", "QT_INSTALL_PREFIX"]).decode().strip()
        configure = ["cmake", "-S", str(base), "-B", str(work), "-G", "Visual Studio 16 2019",
                     "-A", "x64", "-T", "v141", "-DCMAKE_PREFIX_PATH=" + prefix]
        for name in ("argon2", "hiredis"):
            src = base / ("build/_deps/" + name + "-src")
            if src.exists():
                configure.append("-DFETCHCONTENT_SOURCE_DIR_" + name.upper() + "=" + str(src))
        run(*configure)
    run("cmake", "--build", str(work), "--config", "Release", "--target", "relayd_pg", "--parallel", "1", "--", "/nr:false")
    return work / "Release/relayd_pg.exe"


def ports():
    sockets = [socket.socket() for _ in range(3)]
    try:
        for sock in sockets:
            sock.bind(("127.0.0.1", 0))
        return [s.getsockname()[1] for s in sockets]
    finally:
        for sock in sockets:
            sock.close()


def listen(stop):
    try:
        os.read(0, 1)
    finally:
        stop.set()


def listening(port):
    try:
        with socket.create_connection(("127.0.0.1", port), 1):
            return True
    except OSError:
        return False


def ensure_services():
    # Only the business database is required to open the desktop client.
    if not listening(18766):
        run("docker", "compose", "up", "-d", "--no-build", "--no-recreate",
            "--wait", "knowledge-db", cwd=stack, timeout=120)
    for service, port in (("redis", 18765), ("search-api", 18763)):
        if listening(port):
            continue
        try:
            run("docker", "compose", "up", "-d", "--no-build", "--no-recreate",
                "--no-deps", service, cwd=stack, timeout=12)
        except (OSError, sp.SubprocessError):
            report("degraded", service=service)


def log_files(directory):
    return [f for f in directory.glob("http-*.jsonl*")
            if re.fullmatch(r"http-[0-9]{1,5}\.jsonl(?:\.1)?", f.name)]


def recent_report(directory, prefix=""):
    import math
    import datetime as dt
    since = (dt.datetime.now(dt.timezone.utc) - dt.timedelta(hours=24)).isoformat(timespec="milliseconds").replace("+00:00", "Z")
    durations, incidents = [], []
    for path in log_files(directory):
        try:
            with path.open(encoding="utf8", errors="replace") as lines:
                for line in lines:
                    try:
                        row = json.loads(line)
                        if row["utc"] < since or not row["requestId"].startswith(prefix):
                            continue
                        ms, status = int(row["elapsedMs"]), int(row["status"])
                        label = (row["utc"], row["requestId"], row["route"], status, ms)
                    except (ValueError, TypeError, KeyError, AttributeError):
                        continue
                    durations.append(ms)
                    if prefix or status >= 500 or status in (408, 429) or ms >= 1000:
                        incidents.append(label)
        except OSError:
            continue
    durations.sort()
    print("过去 24 小时可读取的请求", len(durations))
    if durations:
        print("P95 耗时", durations[math.ceil(.95*len(durations))-1], "ms")
    if not prefix:
        print("超时、限流、服务端错误或慢请求", len(incidents))
    for utc, rid, family, status, ms in sorted(incidents, reverse=True)[:10]:
        print(utc, rid, family, status, ms, "ms")


def diagnostics():
    """Read-only preflight. Never print credentials or start containers."""
    def query(service, *args):
        # A release folder intentionally contains no Compose credentials.
        # Locate this project's running container without parsing its .env file.
        containers = sp.check_output([
            "docker", "ps", "-q", "--filter", "label=com.docker.compose.project=trae_agent_bg",
            "--filter", "label=com.docker.compose.service=" + service],
            timeout=8, stderr=sp.DEVNULL).split()
        if len(containers) != 1:
            return b""
        return sp.check_output(["docker", "exec", containers[0].decode("ascii"), *args],
                               cwd=stack, timeout=8, stderr=sp.DEVNULL).strip()

    def search():
        direct = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with direct.open("http://127.0.0.1:18763/health", timeout=4) as reply:
            data = json.load(reply)
            return isinstance(data, dict) and bool(data.get("encoder")) and int(data.get("entries", 0)) > 0

    checks = {
        "knowledge-db": lambda: listening(18766) and query(
            "knowledge-db", "psql", "-XAt", "-U", "postgres", "-d", "moverelay_dev",
            "-c", "SELECT 1 FROM carts LIMIT 1") == b"1",
        "redis": lambda: listening(18765) and query(
            "redis", "sh", "-c", 'REDISCLI_AUTH="$REDIS_PASSWORD" redis-cli ping') == b"PONG",
        "search-api": search,
    }
    results = {}
    for name, check in checks.items():
        try:
            results[name] = bool(check())
        except (OSError, sp.SubprocessError, ValueError, TypeError):
            results[name] = False
    report("preflight", **results)
    if "--interactive" in sys.argv:
        for name, hint in {"knowledge-db": "检查 Docker Desktop 和业务库初始化，勿删除数据卷",
                           "redis": "缓存不可用，检查 redis 容器，库存可回源数据库",
                           "search-api": "检查检索容器及知识索引，普通预约可独立使用"}.items():
            print(name, "正常" if results[name] else hint)
    return 0 if all(results.values()) else 1


def supervise():
    stop = threading.Event()
    threading.Thread(target=listen, args=(stop,), daemon=True).start()
    report("database")
    pairs = dict(line.split("=", 1) for line in (stack / ".env").read_text().splitlines()
                 if line.startswith("MR_") and "=" in line)
    ensure_services()
    if stop.is_set():
        return
    # Upgrade existing installations without replacing the persistent volume.
    migration = (base / "db/postgres/hunnan.sql").read_bytes()
    sp.run(["docker","compose","exec","-T","knowledge-db","psql","-X","-q","-1",
            "-v","ON_ERROR_STOP=1","-U","postgres","-d","moverelay_dev","-f","-"],
           input=migration,cwd=stack,check=True,timeout=45,stdout=sp.DEVNULL)
    report("build")
    exe = backend()
    if stop.is_set():
        return
    http, ws, tcp = ports()
    env = os.environ.copy()
    if os.environ.get("LOCALAPPDATA"):
        logs = Path(os.environ["LOCALAPPDATA"]) / "MoveRelay" / "logs"
        try:
            logs.mkdir(parents=True, exist_ok=True)
            for old in log_files(logs):
                if time.time() - old.stat().st_mtime > 7 * 86400:
                    old.unlink(missing_ok=True)
            env["MOVERELAY_HTTP_LOG"] = str(logs / f"http-{http}.jsonl")
        except OSError:
            report("degraded", service="logs")
    env.pop("MOVERELAY_TEST_CLOCK", None)
    env.pop("DASHSCOPE_API_KEY", None)
    import hmac
    env.setdefault("MOVERELAY_PASS_KEY", hmac.digest(pairs["MR_DB_PASSWORD"].encode(), b"MoveRelay/pass/v1", "sha256").hex())
    env.update(MOVERELAY_DB_HOST="127.0.0.1", MOVERELAY_DB_PORT="18766",
               MOVERELAY_DB_NAME="moverelay_dev", MOVERELAY_DB_USER="mr_local",
               MOVERELAY_DB_PASSWORD=pairs["MR_DB_PASSWORD"],
               MOVERELAY_REDIS_HOST="127.0.0.1", MOVERELAY_REDIS_PORT="18765",
               MOVERELAY_REDIS_PASSWORD=pairs["MR_CACHE_PASSWORD"],
               MOVERELAY_HTTP_PORT=str(http), MOVERELAY_WS_PORT=str(ws))
    report("starting")
    with tempfile.TemporaryDirectory(prefix="mr_service_") as cwd:
        service = sp.Popen([str(exe), str(tcp)], env=env, cwd=cwd, stdin=sp.DEVNULL,
                           stdout=sp.DEVNULL, stderr=sp.DEVNULL,
                           creationflags=getattr(sp, "CREATE_NO_WINDOW", 0))
        try:
            url = f"http://127.0.0.1:{http}/api/v1/slots?date={datetime.date.today().isoformat()}"
            direct = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            for _ in range(60):
                if stop.wait(.2):
                    return
                if service.poll() is not None:
                    raise RuntimeError()
                try:
                    with direct.open(url, timeout=1) as reply:
                        if isinstance(json.load(reply).get("carts"), list):
                            break
                except OSError:
                    continue
            else:
                raise RuntimeError()
            report("ready", http=http, ws=ws)
            while not stop.wait(.5):
                if service.poll() is not None:
                    raise RuntimeError()
        finally:
            if service.poll() is None:
                service.terminate()
                service.wait(5)


if __name__ == "__main__":
    if "--check" in sys.argv:
        sys.exit(diagnostics())
    if "--report" in sys.argv:
        prefix = sys.argv[2].lower() if len(sys.argv) > 2 else ""
        if prefix and not re.fullmatch("[0-9a-f-]{8,36}", prefix):
            sys.exit("请填写请求号或其前 8 位")
        recent_report(Path(os.environ["LOCALAPPDATA"]) / "MoveRelay" / "logs", prefix)
        sys.exit(0)
    try:
        supervise()
    except Exception:
        sys.exit(1)
