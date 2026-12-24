import os
if os.environ.get("MR_TEMP_DB")!="1":raise SystemExit("Use probe.py with an isolated database")
"""Verify REST and WebSocket against relayd_pg using disposable users."""
import base64, datetime, hashlib, http.client, json, os, shutil, socket, struct, subprocess, sys, time, uuid

def uid():
    return str(uuid.uuid4())

container = os.environ.get('MR_TEST_CONTAINER', '')
if not container.startswith("mr-check-"):
    raise SystemExit("Use scripts/verification/probe.py for an isolated PostgreSQL instance")

def sql(statement):
    result = subprocess.run(['docker','exec','-i',container,'psql','-v','ON_ERROR_STOP=1','-At','-U','postgres','-d','moverelay_dev'],
                            input=statement.encode(), capture_output=True, check=True)
    return result.stdout.decode().strip()

def cleanup():
    users = "(SELECT id FROM users WHERE login_name IN('rest-a','rest-b'))"
    statements = [
        "DELETE FROM outbox x USING orders o WHERE x.aggregate_type='order' AND x.aggregate_id=CAST(o.id AS text) AND o.user_id IN " + users,
        "DELETE FROM audit_log WHERE actor_user_id IN " + users,
        "DELETE FROM idempotency WHERE actor_user_id IN " + users,
        "DELETE FROM notifications x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
        "DELETE FROM messages x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
        "DELETE FROM credit_ledger x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
        "DELETE FROM helpers x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
        "DELETE FROM waitlist WHERE user_id IN " + users,
        "DELETE FROM cart_slots x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
        "DELETE FROM user_slots x USING orders o WHERE x.order_id=o.id AND o.user_id IN " + users,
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
                        stderr=None)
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
        sample = dict(loginName='liu', password='test1', role='student')
        status, problem = request('POST', '/api/v1/users', sample)
        assert status == 400 and '密码太短' in problem['error'], (status, problem)
        assert sql("SELECT COUNT(*) FROM users WHERE login_name='liu'").splitlines()[-1] == '0'
    status, _ = request('POST', '/api/v1/users', {'loginName': 'rest-a', 'displayName': 'Rest A',
                                                  'password': 'rest-a-password', 'role': 'student'})
    assert status == 201
    status, _ = request('POST', '/api/v1/users', {'loginName': 'rest-b', 'displayName': 'Rest B',
                                                  'password': 'rest-b-password', 'role': 'volunteer'})
    assert status == 201
    for wrong in ('student','teacher','staff',''):
        status, denied = request('POST','/api/v1/sessions',dict(loginName='rest-b',password='rest-b-password',role=wrong))
        assert status == 403 and 'token' not in denied and '身份' in denied['error'], denied
    status, login_a = request('POST', '/api/v1/sessions', {'loginName': 'rest-a', 'password': 'rest-a-password', 'role': 'student'})
    assert status == 201
    status, login_b = request('POST', '/api/v1/sessions', {'loginName': 'rest-b', 'password': 'rest-b-password', 'role': 'volunteer'})
    assert status == 201
    token_a, token_b = login_a['token'], login_b['token']
    import datetime
    from pathlib import Path
    migration = Path("db/postgres/hunnan.sql").read_text(encoding="utf8")
    sql(migration)
    def call(path,token,body=None,expected=(200,201)):
        status,data=request('GET' if body is None else 'POST','/api/v1/'+path,body,token,uid())
        assert status in expected,(path,status,data)
        return data
    os.environ.update(MOVERELAY_API=f"http://127.0.0.1:{HTTP_PORT}/api/v1",MOVERELAY_EVENTS=f"ws://127.0.0.1:{WS_PORT}/events",MOVERELAY_UI_TEST_USER="rest-a",MOVERELAY_UI_TEST_PASSWORD="rest-a-password")
    day=str(datetime.date.today()+datetime.timedelta(days=1))
    body=dict(date=day,slot=9,to=13,need=True,helperLimit=2,note="A",durationSlots=1,**{'from':0})
    a=call('orders',token_a,dict(body,preferredCart=3))['orderId']
    path='orders/'+a
    call(path+'/withdraw',token_b,{},(403,))
    call(path+'/withdraw',token_a,{})
    kept=call(path,token_a)
    assert kept['state']=='booked' and not kept['needHelper'] and int(kept['cartId'])==3
    call(path+'/helpers',token_b,{'phone':'13800000001'},(409,))
    call(path+'/recruit',token_a,{})
    call(path+'/helpers',token_b,{'phone':'12345678901'},(400,))
    call(path+'/helpers',token_b,{'phone':'13800000001'})
    detail=call(path,token_a)
    assert 'rest-b' in detail['memberNames'] and '13800000001' in str(detail['contacts'])
    call(path+'/withdraw',token_a,{},(409,))
    assert request('DELETE','/api/v1/'+path+'/helpers',{},token_b,uid())[0]==200
    call(path+'/helpers',token_b,{'phone':'13800000001'})
    call(path+'/message',token_b,{'message':'hello'})
    assert 'hello' in call(path,token_a)['messages'][0]
    sql("UPDATE orders SET pickup_deadline=LOCALTIMESTAMP+interval '5 minutes' WHERE id="+str(a))
    code=call(path+'/pass',token_a,{})['code']
    deadline=sql('SELECT expires FROM passes WHERE order_id='+a)
    assert call(path+'/pass',token_a,{})['code']==code
    assert deadline==sql('SELECT expires FROM passes WHERE order_id='+a)
    call(path+'/pass',token_b,{},(403,))
    assert call(path,token_b)['conversation'][-1]['role']=='志愿者'
    assert call(path,token_b)['conversation'][-1]['mine']
    assert not call(path,token_a)['conversation'][-1]['mine']
    sql("UPDATE passes SET expires=LOCALTIMESTAMP-interval '1 second' WHERE order_id="+a)
    fresh=call(path+'/pass',token_a,{})['code']
    assert fresh!=code
    call(path+'/pickup',token_a,{'code':code},(409,))
    code=fresh
    call(path+'/pickup',token_a,{'code':'bad'},(409,))
    call(path+'/pickup',token_a,{'code':code})
    call(path+'/return',token_a,{'code':code},(409,))
    back=call(path+'/pass',token_a,{})
    assert back['code']!=code and back['op']=='return'
    assert back['code']==call(path+'/pass',token_a,{})['code']
    call(path+'/return',token_a,{'code':back['code']})
    completed=next(j for j in call('dashboard',token_b)['jobs'] if str(j['id'])==a)
    assert completed['helping'] and completed['ownerName']=='rest-a'
    assert sql("SELECT count(*) FROM cart_slots WHERE order_id="+a)=="0"
    assert sql("SELECT count(*) FROM user_slots WHERE order_id="+a)=="0"
    call(path+'/rate',token_a,{'target':call('dashboard',token_b)['userId'],'stars':5})
    assert call('dashboard',token_a)['credits']==2
    assert call('dashboard',token_b)['credits']==5
    assert any(n['payload'].get('operation')=='rate' for n in call('notifications',token_a)['notifications'])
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
    sql("UPDATE orders SET pickup_deadline=LOCALTIMESTAMP-interval '1 minutes' WHERE id="+waiting)
    time.sleep(7)
    assert call(q,token_b)['state']=='expired',call(q,token_b)
    assert waiting in call("dashboard",token_b)["appealable"]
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
    sql(migration)
    sql("UPDATE carts SET status='available' WHERE id>=4")
    assert len(call("dashboard",token_a)["fleet"]) == 40
    late = call('orders',token_a,dict(body,slot=27,requiredCart=40,requiredType=37))['orderId']
    assert call('orders/'+late,token_a)['cartId']==40
    moved='orders/'+late
    original_code=call(moved+'/pass',token_a,{})['code']
    call(moved+'/reschedule',token_a,dict(body,slot=27,revision=999,requiredCart=40,requiredType=37),(409,))
    assert call(moved,token_a)['slot']==27 and call(moved+'/pass',token_a,{})['code']==original_code
    newday=str(datetime.date.today()+datetime.timedelta(days=2))
    call(moved+'/reschedule',token_a,dict(body,date=newday,requiredType=33,requiredCart=33,note='changed',confirm=True))
    after=call(moved,token_a)
    assert after['cartId']==33 and after['date']==newday and after['note']=='changed' and after['confirm']
    assert sql('SELECT count(*) FROM passes WHERE order_id='+late)=='0'
    assert sql('SELECT count(*) FROM cart_slots WHERE cart_id=40 AND order_id='+late)=='0'
    call('orders/'+late+'/cancel',token_a,{})
    van = dict(body, slot=16, to=23, requiredCart=17, requiredType=14, durationSlots=2)
    oid = call("orders",token_a,van)["orderId"]
    assert call("orders/"+oid,token_a)["cartId"] == 17
    call("orders",token_b,dict(van,slot=17),(409,))
    call("orders/"+oid+"/cancel",token_a,{})
    other=call("orders",token_b,van)
    assert other["state"] == "booked"
    notes=call("notifications",token_a)["notifications"]
    assert any(n["payload"].get("helperName")=="rest-b" and n["ownerName"]=="rest-a" for n in notes)
    assert len(notes)>=2
    assert any(n["payload"].get("cart")==33 and n["payload"].get("date")==newday for n in notes), notes[:3]
    before=call("dashboard",token_a)["unread"]
    assert before==sum(not n["read"] for n in notes)
    call("orders/"+notes[0]["id"]+"/read",token_a,{"single":True})
    after=call("notifications",token_a)["notifications"]
    assert call("dashboard",token_a)["unread"]==before-1
    assert after[0]["read"] and after[1]["read"]==notes[1]["read"]
    assert waiting not in call("dashboard",token_b)["appealable"]
    if os.environ.get("MR_TEMP_DB") == "1":
        call("orders/"+other["orderId"]+"/helpers",token_a,{"phone":"13800000002"})
        joined=next(j for j in call("dashboard",token_a)["jobs"] if str(j["id"])==other["orderId"])
        assert joined["helping"] and not joined["mine"] and joined["ownerName"]=="rest-b"
        subprocess.run([str(Path(sys.argv[1]).resolve().parent/"MoveRelay.exe"),"--online","--test-ui"],cwd="build",check=True,timeout=60)
    if os.environ.get('MR_TEMP_DB') == '1':
        for identity in ('teacher','staff'):
            extra=dict(loginName='fixture-'+identity,password='fixture-secure-password',role=identity)
            assert request('POST','/api/v1/users',extra)[0]==201
            assert request('POST','/api/v1/sessions',dict(extra,role='student'))[0]==403
            status, session=request('POST','/api/v1/sessions',extra)
            assert status==201 and session['roles']==[identity]
        sample['password'] = 'test12'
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
