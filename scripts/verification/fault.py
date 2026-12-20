"""Verify fallback and cache refill with a private disposable Redis."""
import datetime, json, os, secrets, socket, subprocess as sp, sys, time, urllib.request, uuid
if os.environ.get("MR_TEMP_DB") != "1":
    raise SystemExit("Run with probe.py")

def port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        return str(sock.getsockname()[1])

name = "mr-redis-" + uuid.uuid4().hex[:12]
http = port()
day = str(datetime.date.today() + datetime.timedelta(days=1))
env = dict(os.environ, MOVERELAY_HTTP_PORT=http, MOVERELAY_WS_PORT=port(),
           MOVERELAY_REDIS_HOST="127.0.0.1", MOVERELAY_REDIS_PASSWORD=secrets.token_hex(24))
env["REDISCLI_AUTH"] = env["MOVERELAY_REDIS_PASSWORD"]

def docker(*args):
    return sp.check_output(["docker",*args],env=env).decode().strip()

def inventory():
    with urllib.request.urlopen(f"http://127.0.0.1:{http}/api/v1/slots?date={day}",timeout=4) as response:
        return json.load(response)["carts"]

def exists():
    return docker("exec",name,"redis-cli","EXISTS","mr:pg:v1:slots:main:"+day)=="1"

docker("run","-d","--name",name,"-e","REDISCLI_AUTH","-p","127.0.0.1::6379","redis:7-alpine",
       "sh","-c",'exec redis-server --save "" --requirepass "$REDISCLI_AUTH"')
proc=None
try:
    env["MOVERELAY_REDIS_PORT"]=docker("port",name,"6379/tcp").split(":")[-1]
    proc=sp.Popen([sys.argv[1],port()],env=env)
    time.sleep(1)
    before=inventory()
    assert len(before)==3 and exists()
    docker("pause",name)
    try:
        for _ in range(4):
            assert inventory()==before
    finally:
        docker("unpause",name)
    docker("exec",name,"redis-cli","FLUSHDB")
    time.sleep(2)
    for _ in range(4):
        assert inventory()==before
    assert exists()
    print("Redis outage: PostgreSQL fallback and cache refill OK")
finally:
    if proc:
        proc.terminate()
        proc.wait()
    docker("rm","-f",name)
