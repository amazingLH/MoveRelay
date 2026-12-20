"""Supervise the persistent MoveRelay service for a single desktop session."""
import datetime
import json
import os
from pathlib import Path
import shutil
import socket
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
        return Path(sys.argv[sys.argv.index("--backend") + 1]) if "--backend" in sys.argv else base / "relayd_mysql.exe"
    work = base / "build/ide-full"
    if not (work / "CMakeCache.txt").exists():
        prefix = sp.check_output(["qmake", "-query", "QT_INSTALL_PREFIX"]).decode().strip()
        configure = ["cmake", "-S", str(base), "-B", str(work), "-G", "Visual Studio 16 2019",
                     "-A", "x64", "-T", "v141", "-DCMAKE_PREFIX_PATH=" + prefix,
                     "-DMOVERELAY_MYSQL_ROOT=" + str(Path(shutil.which("mysql")).resolve().parents[1])]
        for name in ("argon2", "hiredis"):
            src = base / ("build/_deps/" + name + "-src")
            if src.exists():
                configure.append("-DFETCHCONTENT_SOURCE_DIR_" + name.upper() + "=" + str(src))
        run(*configure)
    run("cmake", "--build", str(work), "--config", "Release", "--target", "relayd_mysql", "--parallel", "4")
    return work / "Release/relayd_mysql.exe"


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


def supervise():
    stop = threading.Event()
    threading.Thread(target=listen, args=(stop,), daemon=True).start()
    report("database")
    pairs = dict(line.split("=", 1) for line in (stack / ".env").read_text().splitlines()
                 if line.startswith("MR_") and "=" in line)
    try:
        with socket.create_connection(("127.0.0.1", 18764), 1):
            pass
    except OSError:
        run("docker", "compose", "up", "-d", "--no-build", "--wait", cwd=stack, timeout=120)
    if stop.is_set():
        return
    report("build")
    exe = backend()
    if stop.is_set():
        return
    http, ws, tcp = ports()
    env = os.environ.copy()
    env.pop("MOVERELAY_TEST_CLOCK", None)
    env.update(MOVERELAY_DB_HOST="127.0.0.1", MOVERELAY_DB_PORT="18764",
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
    try:
        supervise()
    except Exception:
        sys.exit(1)
