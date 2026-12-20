import os
if os.environ.get("MR_TEMP_DB")!="1":raise SystemExit("Use probe.py with an isolated database")
"""Exercise relayd_mysql against the isolated development database."""
import concurrent.futures as cf
import datetime, hashlib, json, os, shutil, socket, subprocess, sys, time, uuid

BASE = 900100
FIRST = BASE + 1
LAST = BASE + 100
DB_HOST = os.environ.get('MOVERELAY_DB_HOST', '127.0.0.1')
DB_PORT = os.environ.get('MOVERELAY_DB_PORT', '3306')
DB_NAME = os.environ.get('MOVERELAY_DB_NAME', 'moverelay_dev')
DB_USER = os.environ.get('MOVERELAY_DB_USER', 'moverelay_app')
MYSQL = shutil.which('mysql')
if DB_NAME != 'moverelay_dev' or not MYSQL:
    raise SystemExit('Requires mysql CLI and MOVERELAY_DB_NAME=moverelay_dev')

def sql(statement):
    env = os.environ.copy()
    env['MYSQL_PWD'] = os.environ.get('MOVERELAY_DB_PASSWORD', '')
    result = subprocess.run([MYSQL, '--host=' + DB_HOST, '--port=' + DB_PORT,
                             '--user=' + DB_USER, '--batch', '--skip-column-names',
                             '--default-character-set=utf8mb4', '--database=' + DB_NAME,
                             '-e', statement],
                            env=env, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or 'mysql command failed')

def uid():
    return str(uuid.uuid4())

def send(sock, **fields):
    sock.sendall(json.dumps(fields).encode() + b'\n')

def read(stream):
    line = stream.readline()
    if not line:
        raise ConnectionError('service closed connection')
    return json.loads(line)

def cleanup():
    statements = [
        "DELETE x FROM outbox x JOIN orders o ON x.aggregate_type='order' AND x.aggregate_id=CAST(o.id AS CHAR) WHERE o.user_id BETWEEN %s AND %s",
        "DELETE FROM audit_log WHERE actor_user_id BETWEEN %s AND %s",
        "DELETE FROM idempotency WHERE actor_user_id BETWEEN %s AND %s",
        "DELETE x FROM notifications x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE x FROM messages x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE x FROM credit_ledger x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE x FROM helpers x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE FROM waitlist WHERE user_id BETWEEN %s AND %s",
        "DELETE x FROM cart_slots x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE x FROM user_slots x JOIN orders o ON x.order_id=o.id WHERE o.user_id BETWEEN %s AND %s",
        "DELETE FROM orders WHERE user_id BETWEEN %s AND %s",
        "DELETE FROM sessions WHERE user_id BETWEEN %s AND %s",
        "DELETE FROM user_roles WHERE user_id BETWEEN %s AND %s",
        "DELETE FROM users WHERE id BETWEEN %s AND %s",
    ]
    for statement in statements:
        sql(statement % (FIRST, LAST))
    sql("DELETE FROM audit_log WHERE actor_user_id IN(SELECT id FROM users WHERE login_name='fixture-network-auth')")
    sql("DELETE FROM sessions WHERE user_id IN(SELECT id FROM users WHERE login_name='fixture-network-auth')")
    sql("DELETE FROM user_roles WHERE user_id IN(SELECT id FROM users WHERE login_name='fixture-network-auth')")
    sql("DELETE FROM users WHERE login_name='fixture-network-auth'")

def start():
    for k in ("MOVERELAY_HTTP_PORT","MOVERELAY_WS_PORT"):
        with socket.socket() as temp:
            temp.bind(("127.0.0.1",0))
            os.environ[k]=str(temp.getsockname()[1])
    proc = subprocess.Popen([sys.argv[1], str(port)], stdout=subprocess.DEVNULL,
                            stderr=None)
    for _ in range(100):
        try:
            socket.create_connection(('127.0.0.1', port), 1).close()
            return proc
        except OSError:
            if proc.poll() is not None:
                raise RuntimeError('relayd_mysql exited during startup')
            time.sleep(.04)
    proc.kill()
    raise RuntimeError('startup failed')

def connect(token,endpoint=None):
    sock = socket.create_connection(('127.0.0.1', endpoint or port), 20)
    send(sock, token=token)
    stream = sock.makefile('rb')
    response = read(stream)
    if 'error' in response:
        raise ConnectionError(response)
    assert response['protocolVersion'] == 1 and response['serverTime']
    assert 'student' in response['roles'] and response['revision']
    return sock, stream, response['jobs']

def wait_jobs(stream, owner_jobs=1):
    while True:
        response = read(stream)
        if 'error' in response:
            raise AssertionError(response)
        if 'jobs' in response:
            jobs = response['jobs']
            if sum(1 for job in jobs if job['mine']) >= owner_jobs:
                return jobs

def request_slots(sock, stream, date):
    request_id = uid()
    send(sock, op='slots', date=date, key=request_id, requestId=request_id)
    while True:
        response = read(stream)
        if 'error' in response:
            raise AssertionError(response)
        if response.get('accepted'):
            return response

def wait_accepted(stream, request_id):
    while True:
        response = read(stream)
        if 'error' in response:
            raise AssertionError(response)
        if response.get('accepted') and response.get('requestId') == request_id:
            return response

def book(n):
    begin=time.perf_counter()
    sock, stream, _ = connect(tokens[n],ports[n%2])
    with sock, stream:
        send(sock, key=keys[n], requestId=keys[n], protocolVersion=1, **req)
        wait_jobs(stream)
        return (time.perf_counter()-begin)*1000

with socket.socket() as probe:
    probe.bind(('127.0.0.1', 0))
    port = probe.getsockname()[1]
req = {'op': 'book', 'from': 0, 'to': 2,
       'date': str(datetime.date.today() + datetime.timedelta(days=2)), 'slot': 5}
tokens = [uid() for _ in range(100)]
keys = [uid() for _ in tokens]
cleanup()
for index, token in enumerate(tokens):
    user_id = FIRST + index
    sql("INSERT INTO users(id,login_name,display_name,password_hash) VALUES(%s,'fixture-%s','Fixture %s','fixture-not-a-password')" % (user_id, user_id, user_id))
    sql("INSERT INTO user_roles(user_id,role_code) VALUES(%s,'student')" % user_id)
    sql("INSERT INTO sessions(id,user_id,token_hash,expires_at) VALUES('%s',%s,'%s',DATE_ADD(UTC_TIMESTAMP(6),INTERVAL 1 DAY))" % (uid(), user_id, hashlib.sha256(token.encode()).hexdigest()))

ports=[port]
procs=[start()]
try:
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0))
        port=probe.getsockname()[1]
    ports.append(port)
    procs.append(start())
    t=time.perf_counter()
    with cf.ThreadPoolExecutor(16) as pool:
        times=sorted(pool.map(book,range(100)))
    duration=time.perf_counter()-t
    for port in ports:
        sock,stream,jobs=connect(tokens[0])
        with sock,stream:
            assert len(jobs)==100 and sorted(x['cart'] for x in jobs)==[0]*97+[1,2,3]
    print("MySQL x2,100 requests/16 concurrent, 3 booked, 97 queued. RPS %.1f, p50/p95/p99 ms %.1f %.1f %.1f"%(100/duration,times[49],times[94],times[98]))
finally:
    for p in procs:p.terminate();p.wait()
