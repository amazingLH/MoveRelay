"""Exercise the actual TCP service against a disposable database."""
import concurrent.futures as cf
import datetime, json, socket, subprocess, sys, tempfile, time, uuid
from pathlib import Path

def uid():
    return str(uuid.uuid4())

def send(sock, **fields):
    sock.sendall(json.dumps(fields).encode()+b'\n')

def read(stream):
    return json.loads(stream.readline())

def start():
    proc = subprocess.Popen([sys.argv[1], db, str(port)])
    for _ in range(100):
        try:
            socket.create_connection(('127.0.0.1', port),1).close()
            return proc
        except OSError:
            time.sleep(.04)
    proc.kill()
    raise RuntimeError("startup failed")

def connect(token):
    s = socket.create_connection(('127.0.0.1',port),5)
    send(s, token=token)
    f = s.makefile('rb')
    return s, f, read(f)['jobs']

def book(n):
    s,f,_ = connect(tokens[n])
    with s,f:
        send(s, key=keys[n], **req)
        while True:
            jobs=read(f)['jobs']
            if any(j['mine'] for j in jobs):
                return

with tempfile.TemporaryDirectory() as tmp:
    db=str(Path(tmp)/'test.sqlite')
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0))
        port=probe.getsockname()[1]
    req={'op':'book','from':0,'to':2,'date':str(datetime.date.today()+datetime.timedelta(days=1)),'slot':5}
    tokens=[uid() for _ in range(16)]
    keys=[uid() for _ in tokens]
    p=start()
    try:
        with cf.ThreadPoolExecutor(16) as pool:
            list(pool.map(book,range(16)))
        s,f,jobs=connect(tokens[0])
        assert len(jobs)==16 and sorted(j['cart'] for j in jobs)==[0]*13+[1,2,3]
        send(s,key=keys[0],**req)
        assert read(f)['jobs']==jobs
        s.close()
        f.close()
        for token in tokens:
            s,f,jobs=connect(token)
            with s,f:
                if jobs[0]['mine']:
                    send(s,op='cancel',id=1,key=uid())
                    assert read(f)['jobs'][3]['cart']==1
                    break
    finally:
        p.terminate()
        p.wait()
    p=start()
    try:
        s,f,jobs=connect(tokens[0])
        assert len(jobs)==16 and jobs[3]['cart']==1 and jobs[0]['cart']==1 and not jobs[0]['state']=='预约'
        s.close()
        f.close()
        print("16 clients, 3 carts, 13 waitlisted, replay, promotion and restart OK")
    finally:
        p.terminate()
        p.wait()
