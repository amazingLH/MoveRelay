"""Run each integration suite on its own disposable PostgreSQL cluster."""
import os, secrets, subprocess as sp, sys, time, uuid
from pathlib import Path

def docker(*args, **kw):
    return sp.check_output(['docker', *args], **kw)

for script in sys.argv[1:] or ['tests/integration/integration_pg.py','tests/integration/integration_http.py','scripts/verification/check.py']:
    name = 'mr-check-' + uuid.uuid4().hex[:12]
    env = dict(os.environ, POSTGRES_PASSWORD=secrets.token_hex(24))
    docker('run','--rm','-d','--name',name,'-e','POSTGRES_PASSWORD','-e','POSTGRES_DB=moverelay_dev','-p','127.0.0.1::5432','pgvector/pgvector:pg16',env=env)
    try:
        port = docker('port',name,'5432/tcp').decode().strip().split(':')[-1]
        for _ in range(90):
            if sp.call(['docker','exec',name,'pg_isready','-h','127.0.0.1','-U','postgres','-d','moverelay_dev'],stdout=sp.DEVNULL)==0:
                break
            time.sleep(.25)
        else:
            raise RuntimeError('PostgreSQL startup timeout')
        sql = b'\n'.join(p.read_bytes() for p in sorted(Path("db/postgres").glob("00*.sql")))
        docker('exec','-i',name,'psql','-v','ON_ERROR_STOP=1','-U','postgres','-d','moverelay_dev','-1','-f','-',input=sql)
        env.update(MOVERELAY_DB_PORT=port,MOVERELAY_DB_USER='postgres',MOVERELAY_DB_PASSWORD=env['POSTGRES_PASSWORD'],MOVERELAY_DB_HOST='127.0.0.1',MOVERELAY_DB_NAME='moverelay_dev',MR_TEMP_DB='1',MR_TEST_CONTAINER=name)
        if script in ('test_pg_connection','test_pg_booking'):
            command = ['build/Release/' + script + '.exe']
        else:
            command = [sys.executable,script,'build/Release/relayd_pg.exe']
        sp.run(command,env=env,check=True,timeout=240)
    finally:
        docker('stop','-t','2',name)
