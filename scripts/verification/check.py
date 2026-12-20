import os
if os.environ.get("MR_TEMP_DB")!="1":raise SystemExit("Use probe.py with an isolated database")
"""Verify REST and WebSocket against relayd_mysql using disposable users."""
import base64, datetime, hashlib, http.client, json, os, shutil, socket, struct, subprocess, sys, time, uuid

DB_HOST = os.environ.get('MOVERELAY_DB_HOST', '127.0.0.1')
DB_PORT = os.environ.get('MOVERELAY_DB_PORT', '3306')
DB_USER = os.environ.get('MOVERELAY_DB_USER', 'moverelay_app')
DB_NAME = os.environ.get('MOVERELAY_DB_NAME', 'moverelay_dev')
MYSQL = shutil.which('mysql')
if DB_NAME != 'moverelay_dev' or not MYSQL:
    raise SystemExit('Requires mysql CLI and MOVERELAY_DB_NAME=moverelay_dev')

def uid():
    return str(uuid.uuid4())

def sql(statement):
    env = os.environ.copy()
    env['MYSQL_PWD'] = os.environ.get('MOVERELAY_DB_PASSWORD', '')
    result = subprocess.run([MYSQL, '--host=' + DB_HOST, '--port=' + DB_PORT,
                             '--user=' + DB_USER, '--database=' + DB_NAME,
                             '--default-character-set=utf8mb4', '-e', statement],
                            env=env, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr.strip())
    return result.stdout.strip()

def cleanup():
    users = "(SELECT id FROM users WHERE login_name IN('rest-a','rest-b'))"
    statements = [
        "DELETE x FROM outbox x JOIN orders o ON x.aggregate_type='order' AND x.aggregate_id=CAST(o.id AS CHAR) WHERE o.user_id IN " + users,
        "DELETE FROM audit_log WHERE actor_user_id IN " + users,
        "DELETE FROM idempotency WHERE actor_user_id IN " + users,
        "DELETE x FROM notifications x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE x FROM messages x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE x FROM credit_ledger x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE x FROM helpers x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE FROM waitlist WHERE user_id IN " + users,
        "DELETE x FROM cart_slots x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE x FROM user_slots x JOIN orders o ON x.order_id=o.id WHERE o.user_id IN " + users,
        "DELETE FROM orders WHERE user_id IN " + users,
        "DELETE FROM sessions WHERE user_id IN " + users,
        "DELETE FROM user_roles WHERE user_id IN " + users,
        "DELETE FROM users WHERE login_name IN('rest-a','rest-b')",
    ]
    for statement in statements:
        sql(statement)

def free_port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]

def request(method, path, body=None, token=None, key=None):
    connection = http.client.HTTPConnection('127.0.0.1', HTTP_PORT, timeout=10)
    headers = {'Content-Type': 'application/json'}
    if token:
        headers['Authorization'] = 'Bearer ' + token
    if key:
        headers['Idempotency-Key'] = key
        headers['X-Request-Id'] = key
    connection.request(method, path, json.dumps(body).encode() if body is not None else None, headers)
    response = connection.getresponse()
    data = response.read()
    connection.close()
    return response.status, json.loads(data) if data else {}

class WebSocket:
    def __init__(self, token):
        self.sock = socket.create_connection(('127.0.0.1', WS_PORT), 10)
        self.buffer = b''
        key = base64.b64encode(os.urandom(16)).decode()
        path = '/events?token=' + token + '&lastEventId=0'
        self.sock.sendall((f'GET {path} HTTP/1.1\r\nHost: 127.0.0.1\r\n'
                           'Upgrade: websocket\r\nConnection: Upgrade\r\n'
                           f'Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n').encode())
        while b'\r\n\r\n' not in self.buffer:
            self.buffer += self.sock.recv(4096)
        headers, self.buffer = self.buffer.split(b'\r\n\r\n', 1)
        expected = base64.b64encode(hashlib.sha1((key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()).digest())
        assert headers.startswith(b'HTTP/1.1 101') and expected in headers

    def exact(self, size):
        while len(self.buffer) < size:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError('WebSocket closed')
            self.buffer += chunk
        result, self.buffer = self.buffer[:size], self.buffer[size:]
        return result

    def read(self):
        first, second = self.exact(2)
        length = second & 0x7f
        if length == 126:
            length = struct.unpack('!H', self.exact(2))[0]
        elif length == 127:
            length = struct.unpack('!Q', self.exact(8))[0]
        masked = second & 0x80
        mask = self.exact(4) if masked else None
        payload = self.exact(length)
        if mask:
            payload = bytes(value ^ mask[index % 4] for index, value in enumerate(payload))
        opcode = first & 0x0f
        if opcode == 9:
            self.send(10, payload)
            return self.read()
        if opcode == 8:
            raise ConnectionError('WebSocket close frame')
        return json.loads(payload)

    def send(self, opcode, payload=b''):
        mask = os.urandom(4)
        header = bytes([0x80 | opcode])
        size = len(payload)
        if size < 126:
            header += bytes([0x80 | size])
        else:
            header += bytes([0x80 | 126]) + struct.pack('!H', size)
        masked = bytes(value ^ mask[index % 4] for index, value in enumerate(payload))
        self.sock.sendall(header + mask + masked)

    def until(self, predicate):
        for _ in range(100):
            message = self.read()
            if predicate(message):
                return message
        raise AssertionError('WebSocket expected message not received')

    def close(self):
        self.send(8)
        self.sock.close()

TCP_PORT = free_port()
HTTP_PORT = free_port()
WS_PORT = free_port()
os.environ['MOVERELAY_HTTP_PORT'] = str(HTTP_PORT)
os.environ['MOVERELAY_WS_PORT'] = str(WS_PORT)
DATE = str(datetime.date.today() + datetime.timedelta(days=2))
cleanup()
proc = subprocess.Popen([sys.argv[1], str(TCP_PORT)], stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL)
try:
    for _ in range(100):
        try:
            status, _ = request('GET', '/api/v1/slots?date=' + DATE)
            if status == 200:
                break
        except OSError:
            time.sleep(.05)
    else:
        raise RuntimeError('HTTP startup failed')
    if os.environ.get('MR_TEMP_DB') == '1':
        sample = dict(loginName='liu', password='test12', role='student')
        status, problem = request('POST', '/api/v1/users', sample)
        assert status == 400 and '密码太短' in problem['error'], (status, problem)
        assert sql("SELECT COUNT(*) FROM users WHERE login_name='liu'").splitlines()[-1] == '0'
    status, _ = request('POST', '/api/v1/users', {'loginName': 'rest-a', 'displayName': 'Rest A',
                                                  'password': 'rest-a-password', 'role': 'student'})
    assert status == 201
    status, _ = request('POST', '/api/v1/users', {'loginName': 'rest-b', 'displayName': 'Rest B',
                                                  'password': 'rest-b-password', 'role': 'volunteer'})
    assert status == 201
    status, login_a = request('POST', '/api/v1/sessions', {'loginName': 'rest-a', 'password': 'rest-a-password'})
    assert status == 201
    status, login_b = request('POST', '/api/v1/sessions', {'loginName': 'rest-b', 'password': 'rest-b-password'})
    assert status == 201
    token_a, token_b = login_a['token'], login_b['token']
    import datetime
    def call(path,token,body=None,expected=(200,201)):
        status,data=request('GET' if body is None else 'POST','/api/v1/'+path,body,token,uid())
        assert status in expected,(path,status,data)
        return data
    os.environ.update(MOVERELAY_API=f"http://127.0.0.1:{HTTP_PORT}/api/v1",MOVERELAY_EVENTS=f"ws://127.0.0.1:{WS_PORT}/events",MOVERELAY_UI_TEST_USER="rest-a",MOVERELAY_UI_TEST_PASSWORD="rest-a-password")
    subprocess.run([str(__import__("pathlib").Path(sys.argv[1]).resolve().parent/"MoveRelay.exe"),"--online","--test-ui"],cwd="build",check=True,timeout=10)
    day=str(datetime.date.today()+datetime.timedelta(days=1))
    body=dict(date=day,slot=9,to=1,need=True,helperLimit=2,note="A",durationSlots=1,**{'from':0})
    a=call('orders',token_a,dict(body,preferredCart=3))['orderId']
    path='orders/'+a
    call(path+'/withdraw',token_b,{},(403,))
    call(path+'/withdraw',token_a,{})
    kept=call(path,token_a)
    assert kept['state']=='booked' and not kept['needHelper'] and int(kept['cartId'])==3
    call(path+'/helpers',token_b,{},(409,))
    call(path+'/recruit',token_a,{})
    call(path+'/helpers',token_b,{})
    call(path+'/withdraw',token_a,{},(409,))
    assert request('DELETE','/api/v1/'+path+'/helpers',{},token_b,uid())[0]==200
    call(path+'/helpers',token_b,{})
    call(path+'/message',token_b,{'message':'hello'})
    assert 'hello' in call(path,token_a)['messages'][0]
    sql("UPDATE orders SET pickup_deadline=UTC_TIMESTAMP()+INTERVAL 5 MINUTE WHERE id="+str(a))
    code=call(path+'/pass',token_a,{})['code']
    call(path+'/pickup',token_a,{'code':'bad'},(409,))
    call(path+'/pickup',token_a,{'code':code})
    call(path+'/return',token_a,{'code':code},(409,))
    call(path+'/return',token_a,{})
    call(path+'/rate',token_a,{'target':call('dashboard',token_b)['userId'],'stars':5})
    assert call('dashboard',token_a)['credits']==2
    assert call('dashboard',token_b)['credits']==5
    assert call('notifications',token_a)['notifications']
    sql("UPDATE carts SET status='repair' WHERE id>1")
    body['slot']=11
    b=call('orders',token_a,body)['orderId']
    waiting=call('orders',token_b,dict(body,confirm=True,alternatives=[12]))['orderId']
    q='orders/'+waiting
    assert call(q,token_b)['position']==1
    call('orders/'+b+'/cancel',token_a,{})
    detail=call(q,token_b)
    assert detail['state']=='confirming',detail
    call(q+'/confirm',token_b,{'revision':1},(409,))
    call(q+'/confirm',token_b,{'revision':detail['revision']})
    sql("UPDATE orders SET pickup_deadline=UTC_TIMESTAMP()-INTERVAL 1 MINUTE WHERE id="+waiting)
    time.sleep(7)
    assert call(q,token_b)['state']=='expired',call(q,token_b)
    ticket=call(q+'/appeal',token_b,{'message':'review'})['ticket']
    call('orders/'+ticket+'/resolve',token_a,{'status':'accepted'},(403,))
    sql("INSERT INTO user_roles(user_id,role_code) SELECT id,'admin' FROM users WHERE login_name='rest-a'")
    call('orders/'+ticket+'/resolve',token_a,{'status':'accepted'})
    assert call('dashboard',token_b)['credits']==5
    call('orders/1/report',token_b,{'message':'wheel'})
    sql("UPDATE carts SET status='available' WHERE id=1")
    f=call('orders',token_a,dict(body,slot=13))['orderId']
    spare=call('orders',token_a,dict(body,slot=14))['orderId']
    x=call('orders',token_b,dict(body,slot=13,alternatives=[14]))['orderId']
    call('orders/'+spare+'/cancel',token_a,{})
    assert call('orders/'+x,token_b)['slot']==14
    call('orders/'+x+'/pickup',token_b,{},(409,))
    call('orders/1/device',token_a,{'status':'disabled'},(409,))
    if os.environ.get('MR_TEMP_DB') == '1':
        sample['password'] = 'test1234'
        status, _ = request('POST', '/api/v1/users', sample)
        assert status == 201, status
        assert sql("SELECT display_name FROM users WHERE login_name='liu'").splitlines()[-1] == 'liu'
        status, result = request('POST', '/api/v1/sessions', sample)
        assert status == 201 and result.get('token')
        status, result = request('POST', '/api/v1/users', sample)
        assert status == 409 and '已注册' in result['error']
        print('Registration validation, persistence, login and duplicate check OK')
    print('Extended API OK')
finally:
    proc.terminate()
    proc.wait()
