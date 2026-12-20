import os
if os.environ.get("MR_TEMP_DB")!="1":raise SystemExit("Use probe.py with an isolated database")
from pathlib import Path
import socket, time, subprocess, sys, os, datetime, json, urllib.request,secrets
def port():
 with socket.socket() as s:
  s.bind(('127.0.0.1',0));return str(s.getsockname()[1])
http=port()
env=dict(os.environ,MOVERELAY_HTTP_PORT=http,MOVERELAY_WS_PORT=port(),MOVERELAY_REDIS_HOST="127.0.0.1",MOVERELAY_REDIS_PORT=port(),MOVERELAY_REDIS_PASSWORD=secrets.token_hex(16))
folder=Path(os.environ["MR_REDIS_BIN"])
def redis():
 return subprocess.Popen([str(folder/"redis-server.exe"),"--bind","127.0.0.1","--port",env["MOVERELAY_REDIS_PORT"],"--save","","--appendonly","no","--requirepass",env["MOVERELAY_REDIS_PASSWORD"]],cwd=folder,stdout=subprocess.DEVNULL)
day=str(datetime.date.today()+datetime.timedelta(days=1))
def inventory():
 return json.load(urllib.request.urlopen("http://127.0.0.1:"+http+"/api/v1/slots?date="+day,timeout=6))
def exists():
 return subprocess.check_output([str(folder/"redis-cli.exe"),"-h","127.0.0.1","-p",env["MOVERELAY_REDIS_PORT"],"EXISTS","mr:v1:slots:main:"+day],env=dict(env,REDISCLI_AUTH=env["MOVERELAY_REDIS_PASSWORD"])).strip()
r=redis()
p=subprocess.Popen([sys.argv[1],port()],env=env)
try:
 time.sleep(1)
 before=inventory()
 assert exists()==b"1"
 r.terminate();r.wait()
 for _ in range(4):assert inventory()["carts"]==before["carts"]
 r=redis();time.sleep(2)
 for _ in range(4):assert inventory()["carts"]==before["carts"]
 assert exists()==b"1"
 print("Redis outage: inventory fallback and cache repopulation OK")
finally:
 p.terminate();p.wait()
 r.terminate();r.wait()