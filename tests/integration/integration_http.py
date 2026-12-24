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
import tempfile
from pathlib import Path
logdir = tempfile.TemporaryDirectory()
tracefile = Path(logdir.name) / "http.jsonl"
os.environ["MOVERELAY_HTTP_LOG"] = str(tracefile)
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
    status, live = request("GET", "/health/live")
    assert status == 200 and live["live"] and live["completed"] >= 1
    con = http.client.HTTPConnection("127.0.0.1", HTTP_PORT, timeout=5)
    con.request("GET", "/metrics")
    metrics = con.getresponse().read()
    assert b"moverelay_http_completed_total " in metrics and b"moverelay_http_timeouts_total " in metrics
    con.close()
    trace = "1af7ac4a-2c47-4400-9099-03c1115ed640"
    assert request("GET", "/api/v1/orders/123?token=private-test", key=trace)[0] == 401
    entry = json.loads(tracefile.read_text().splitlines()[-1])
    assert entry["requestId"] == trace and entry["status"] == 401 and entry["route"] == "orders"
    assert "private-test" not in tracefile.read_text()
    for header, expected in [(b"X-Test: " + b"a"*16400,413),
                             (b"Content-Length: 0\r\nContent-Length: 0",400)]:
        with socket.create_connection(("127.0.0.1",HTTP_PORT),5) as stream:
            stream.sendall(b"GET /health/live HTTP/1.1\r\nHost: localhost\r\n"+header+b"\r\n\r\n")
            assert int(stream.recv(512).split()[1])==expected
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
    key = uid()
    order = {'date': DATE, 'from': 0, 'to': 1, 'slot': 3, 'durationSlots': 2, 'need': True}
    status, created = request('POST', '/api/v1/orders', order, token_a, key)
    assert status == 201 and created['state'] == 'booked'
    order_id = created['orderId']
    status, replay = request('POST', '/api/v1/orders', order, token_a, key)
    assert status == 201 and replay['orderId'] == order_id
    status, _ = request('POST', '/api/v1/orders', {**order, 'to': 2}, token_a, key)
    assert status == 409
    status, _ = request('GET', '/api/v1/orders/' + order_id, token=token_b)
    assert status == 404
    status, _ = request('POST', '/api/v1/orders/' + order_id + '/helpers', {'phone':'13800000001'}, token_b, uid())
    assert status == 200
    status, _ = request('GET', '/api/v1/orders/' + order_id, token=token_b)
    assert status == 200
    status, _ = request('POST', '/api/v1/orders/' + order_id + '/helpers', {'phone':'13800000001'}, token_b, uid())
    assert status == 409
    status, _ = request('DELETE', '/api/v1/orders/' + order_id + '/helpers', {}, token_b, uid())
    assert status == 200
    status, changed = request('POST', '/api/v1/orders/' + order_id + '/reschedule',
                              {**order, 'slot': 6, 'durationSlots': 1}, token_a, uid())
    assert status == 200 and changed['revision'] == 4
    sql("UPDATE orders SET pickup_deadline=LOCALTIMESTAMP+interval '5 minutes' WHERE id="+str(order_id))
    status, _ = request('POST', '/api/v1/orders/' + order_id + '/pickup', {}, token_a, uid())
    assert status == 200
    status, _ = request('POST', '/api/v1/orders/' + order_id + '/return', {}, token_a, uid())
    assert status == 200
    status, detail = request('GET', '/api/v1/orders/' + order_id, token=token_a)
    assert status == 200 and detail['state'] == 'completed' and detail['slot'] == 6
    status, events = request('GET', '/api/v1/events?lastEventId=0', token=token_a)
    assert status == 200 and any(event['type'] == 'helper.joined' for event in events['events'])
    status, notifications = request('GET', '/api/v1/notifications', token=token_a)
    assert status == 200 and any(n['orderId']==order_id and not n['read'] for n in notifications['notifications'])

    ws = WebSocket(token_a)
    ws.until(lambda message: message.get('type') == 'ready')
    second = {'date': DATE, 'from': 1, 'to': 2, 'slot': 10, 'durationSlots': 1, 'need': False}
    status, second_order = request('POST', '/api/v1/orders', second, token_a, uid())
    assert status == 201
    ws.until(lambda message: message.get('type') == 'order.updated' and
             message.get('orderId') == second_order['orderId'])
    status, _ = request('POST', '/api/v1/orders/' + second_order['orderId'] + '/cancel', {}, token_a, uid())
    assert status == 200
    ws.until(lambda message: message.get('type') == 'order.updated' and
             message.get('payload', {}).get('order', {}).get('state') == 'cancelled')
    ws.close()
    status, _ = request('DELETE', '/api/v1/sessions/current', token=token_a)
    assert status == 200
    status, _ = request('GET', '/api/v1/orders/' + order_id, token=token_a)
    assert status == 401
finally:
    proc.terminate()
    proc.wait()
    logdir.cleanup()
    cleanup()
print('REST + WebSocket: sessions, ACL, idempotency, reschedule, helper, pickup/return, replay and live events OK')
