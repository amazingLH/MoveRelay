"""Start a disposable loopback-only MySQL instance and the Qt desktop client."""
from pathlib import Path
import os, subprocess as sp, sys, socket, secrets, shutil, time, tempfile
base=Path(__file__).resolve().parent
def port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        return str(sock.getsockname()[1])
def run():
    if not all(shutil.which(name) for name in ("mysqld","mysql","mysqladmin")):
        sys.exit("Install MySQL 8 and add its bin directory to PATH first.")
    folder=base if (base/'relayd_mysql.exe').exists() else base/'dist'
    env=os.environ.copy()
    secret=secrets.token_hex(24)
    appkey=secrets.token_hex(24)
    sqlport,http,ws,tcp=port(),port(),port(),port()
    env.update(MYSQL_PWD=secret,MOVERELAY_DB_HOST="127.0.0.1",MOVERELAY_DB_PORT=sqlport,MOVERELAY_DB_NAME="moverelay_dev",MOVERELAY_DB_USER="mr_local",MOVERELAY_DB_PASSWORD=appkey,MOVERELAY_HTTP_PORT=http,MOVERELAY_WS_PORT=ws)
    env.pop("MOVERELAY_TEST_CLOCK",None)
    client=dict(os.environ,MOVERELAY_API="http://127.0.0.1:"+http+"/api/v1",MOVERELAY_EVENTS="ws://127.0.0.1:"+ws+"/events")
    flags=getattr(sp,"CREATE_NO_WINDOW",0)
    def spawn(cmd,**kwargs):
        return sp.Popen(cmd,creationflags=flags,**kwargs)
    with tempfile.TemporaryDirectory(prefix="mr_local_") as tmp:
        root=Path(tmp)
        data=root/"data"
        args=["mysqld","--no-defaults","--mysqlx=0","--datadir="+str(data),"--bind-address=127.0.0.1","--port="+sqlport]
        print("正在启动独立临时库，关闭客户端后清空本次数据。")
        sp.run(args+["--initialize-insecure"],check=True,creationflags=flags)
        init=root/"init.sql"
        init.write_text(f"ALTER USER 'root'@'localhost' IDENTIFIED BY '{secret}';\n",encoding="ascii")
        db=spawn(args+["--init-file="+str(init)])
        cli=["--no-defaults","-uroot","-h127.0.0.1","-P"+sqlport]
        service=None
        try:
            for _ in range(60):
                if db.poll() is not None: raise RuntimeError("MySQL startup failed")
                if not sp.run(["mysqladmin",*cli,"status"],env=env,capture_output=True).returncode:break
                time.sleep(.25)
            else: raise RuntimeError("MySQL timeout")
            init.unlink()
            def execute(data):
                sp.run(["mysql",*cli,"--default-character-set=utf8mb4"],env=env,input=data,check=True)
            for script in sorted((base/"db/mysql").glob("00*.sql")):
                execute(script.read_bytes())
            execute(f"CREATE USER 'mr_local'@'localhost' IDENTIFIED BY '{appkey}'; GRANT SELECT,INSERT,UPDATE,DELETE ON moverelay_dev.* TO 'mr_local'@'localhost';".encode())
            env.pop("MYSQL_PWD")
            service=spawn([str(folder/"relayd_mysql.exe"),tcp],env=env)
            for _ in range(60):
                if service.poll() is not None:raise RuntimeError("relayd_mysql exited")
                try:
                    socket.create_connection(("127.0.0.1",int(http)),1).close()
                    break
                except OSError: time.sleep(.15)
            else: raise RuntimeError("API timeout")
            mode="--online-shot" if "--verify" in sys.argv else "--online"
            sp.run([str(folder/"MoveRelay.exe"),mode],env=client,check=True,cwd=tmp)
        finally:
            if service is not None:
                service.terminate()
                service.wait(10)
            if db.poll() is None:
                env["MYSQL_PWD"]=secret
                sp.run(["mysqladmin",*cli,"shutdown"],env=env,timeout=25)
                db.wait(15)
if __name__=="__main__":run()