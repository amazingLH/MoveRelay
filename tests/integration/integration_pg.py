"""Exercise relayd_pg against the isolated development database."""
import concurrent.futures as cf
import datetime, hashlib, json, os, shutil, socket, subprocess, sys, time, uuid

BASE = 900100
FIRST = BASE + 1
LAST = BASE + 16
container = os.environ.get('MR_TEST_CONTAINER', '')
if not container.startswith("mr-check-"):
    raise SystemExit("Use scripts/verification/probe.py for an isolated PostgreSQL instance")

def sql(statement):
    result = subprocess.run(['docker','exec','-i',container,'psql','-v','ON_ERROR_STOP=1','-At','-U','postgres','-d','moverelay_dev'],
                            input=statement.encode(), capture_output=True, check=True)
    return result.stdout.decode().strip()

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
        "DELETE FROM outbox x USING orders o WHERE x.aggregate_type='order' AND x.aggregate_id=CAST(o.id AS text) AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM audit_log WHERE actor_user_id BETWEEN %s AND %s",
        "DELETE FROM idempotency WHERE actor_user_id BETWEEN %s AND %s",
        "DELETE FROM notifications x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM messages x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM credit_ledger x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM helpers x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM waitlist WHERE user_id BETWEEN %s AND %s",
        "DELETE FROM cart_slots x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
        "DELETE FROM user_slots x USING orders o WHERE x.order_id=o.id AND o.user_id BETWEEN %s AND %s",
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
                raise RuntimeError('relayd_pg exited during startup')
            time.sleep(.04)
    proc.kill()
    raise RuntimeError('startup failed')

def connect(token):
    sock = socket.create_connection(('127.0.0.1', port), 5)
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
    sock, stream, _ = connect(tokens[n])
    with sock, stream:
        send(sock, key=keys[n], requestId=keys[n], protocolVersion=1, **req)
        wait_jobs(stream)

with socket.socket() as probe:
    probe.bind(('127.0.0.1', 0))
    port = probe.getsockname()[1]
req = {'op': 'book', 'from': 0, 'to': 2,
       'date': str(datetime.date.today() + datetime.timedelta(days=2)), 'slot': 5}
tokens = [uid() for _ in range(16)]
keys = [uid() for _ in tokens]
cleanup()
batch=[]
for index, token in enumerate(tokens):
    user_id = FIRST + index
    batch.append("INSERT INTO users(id,login_name,display_name,password_hash) VALUES(%s,'fixture-%s','Fixture %s','fixture-not-a-password')" % (user_id, user_id, user_id))
    batch.append("INSERT INTO user_roles(user_id,role_code) VALUES(%s,'student')" % user_id)
    batch.append("INSERT INTO sessions(id,user_id,token_hash,expires_at) VALUES('%s',%s,'%s',LOCALTIMESTAMP+interval '1 day')" % (uid(), user_id, hashlib.sha256(token.encode()).hexdigest()))
sql(';\n'.join(batch))
p = start()
try:
    sock, stream, _ = connect(tokens[0])
    with sock, stream:
        inventory = request_slots(sock, stream, req['date'])
        assert len(inventory['carts']) == 3 and inventory['waitlist'] == []
    with cf.ThreadPoolExecutor(16) as pool:
        list(pool.map(book, range(16)))
    sock, stream, jobs = connect(tokens[0])
    with sock, stream:
        assert len(jobs) == 16 and sorted(job['cart'] for job in jobs) == [0] * 13 + [1, 2, 3]
        inventory = request_slots(sock, stream, req['date'])
        assert all(cart['occupiedSlots'] == [5] for cart in inventory['carts'])
        assert inventory['waitlist'] == [{'slot': 5, 'count': 13}]
        send(sock, key=keys[0], requestId=keys[0], protocolVersion=1, **req)
        assert len(wait_jobs(stream)) == 16
        send(sock, key=keys[0], requestId=keys[0], protocolVersion=1, **{**req, 'to': 3})
        assert read(stream)['code'] == 409
    for index, token in enumerate(tokens):
        sock, stream, jobs = connect(token)
        with sock, stream:
            if jobs[0]['mine']:
                send(sock, op='cancel', id=jobs[0]['id'], key=uid(), requestId=uid())
                jobs = wait_jobs(stream, owner_jobs=0)
                assert jobs[0]['state'] == '取消' and jobs[3]['state'] == '预约'
                assert jobs[3]['cart'] == 1
                inventory = request_slots(sock, stream, req['date'])
                assert inventory['waitlist'] == [{'slot': 5, 'count': 12}]
                break
    else:
        raise AssertionError('owner of first order not found')
    sock, stream, jobs = connect(tokens[0])
    with sock, stream:
        request_id = uid()
        send(sock, key=request_id, requestId=request_id, **{**req, 'slot': 7, 'need': True})
        jobs = wait_jobs(stream)
        order_id = jobs[-1]['id']
        assert len(jobs) == 17 and jobs[-1]['state'] == '预约'
        request_id = uid()
        send(sock, op='reschedule', id=order_id, key=request_id, requestId=request_id,
             **{k: v for k, v in {**req, 'slot': 8, 'durationSlots': 2, 'need': True}.items() if k != 'op'})
        assert wait_accepted(stream, request_id)['revision'] == 2
        jobs = wait_jobs(stream)
        assert jobs[-1]['slot'] == 8 and jobs[-1]['durationSlots'] == 2
        send(sock, op='reschedule', id=order_id, key=request_id, requestId=request_id,
             **{k: v for k, v in {**req, 'slot': 8, 'durationSlots': 2, 'need': True}.items() if k != 'op'})
        assert wait_accepted(stream, request_id)['revision'] == 2
        jobs = wait_jobs(stream)
        send(sock, op='reschedule', id=order_id, key=request_id, requestId=request_id,
             **{k: v for k, v in {**req, 'slot': 9, 'durationSlots': 2, 'need': True}.items() if k != 'op'})
        assert read(stream)['code'] == 409
        send(sock, op='help', phone='13800000001', id=order_id, key=uid(), requestId=uid())
        assert read(stream)['code'] == 403
    sock, stream, jobs = connect(tokens[1])
    with sock, stream:
        request_id = uid()
        send(sock, op='help', phone='13800000001', id=order_id, key=request_id, requestId=request_id)
        assert wait_accepted(stream, request_id)['operation'] == 'help'
        jobs = wait_jobs(stream)
        assert jobs[-1]['helping'] and jobs[-1]['matched']
        send(sock, op='help', phone='13800000001', id=order_id, key=uid(), requestId=uid())
        assert read(stream)['code'] == 409
        request_id = uid()
        send(sock, op='leave', id=order_id, key=request_id, requestId=request_id)
        assert wait_accepted(stream, request_id)['operation'] == 'leave'
    sock, stream, jobs = connect(tokens[0])
    with sock, stream:
        request_id = uid()
        sql("UPDATE orders SET pickup_deadline=LOCALTIMESTAMP+interval '5 minutes' WHERE id="+str(order_id))
        send(sock, op='start', id=order_id, key=request_id, requestId=request_id)
        assert wait_accepted(stream, request_id)['state'] == 'picked_up'
        request_id = uid()
        send(sock, op='finish', id=order_id, key=request_id, requestId=request_id)
        assert wait_accepted(stream, request_id)['state'] == 'completed'
finally:
    p.terminate()
    p.wait()
p = start()
try:
    sock, stream, jobs = connect(tokens[0])
    with sock, stream:
        assert len(jobs) == 17 and jobs[0]['state'] == '取消' and jobs[3]['cart'] == 1
        assert jobs[-1]['state'] == '完成' and jobs[-1]['slot'] == 8
        send(sock, key=keys[0], requestId=keys[0], protocolVersion=1, **{**req, 'to': 3})
        assert read(stream)['code'] == 409
    try:
        connect(uid())
        raise AssertionError('invalid session unexpectedly accepted')
    except ConnectionError as error:
        assert '401' in str(error)
    sock = socket.create_connection(('127.0.0.1', port), 5)
    stream = sock.makefile('rb')
    with sock, stream:
        send(sock, op='register', loginName='fixture-network-auth', displayName='Network Auth',
             password='fixture-secure-password', role='student', requestId=uid())
        assert read(stream)['accepted']
        send(sock, op='register', loginName='fixture-network-auth', displayName='Network Auth',
             password='fixture-secure-password', role='student', requestId=uid())
        assert read(stream)['code'] == 409
        send(sock, op='login', role='student', loginName='fixture-network-auth', password='incorrect-password',
             requestId=uid())
        assert read(stream)['code'] == 401
        send(sock, op='login', role='student', loginName='fixture-network-auth', password='fixture-secure-password',
             requestId=uid())
        login = read(stream)
        assert login['accepted'] and login['token']
    sock, stream, _ = connect(login['token'])
    with sock, stream:
        request_id = uid()
        send(sock, op='logout', key=request_id, requestId=request_id)
        assert read(stream)['loggedOut']
    try:
        connect(login['token'])
        raise AssertionError('revoked session unexpectedly accepted')
    except ConnectionError as error:
        assert '401' in str(error)
finally:
    p.terminate()
    p.wait()
cleanup()
print('relayd_pg: 16 clients, 3 carts, 13 waitlisted, session ACL, registration/login/logout, idempotency, reschedule, promotion, helper, pickup/return and restart OK')
