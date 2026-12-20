"""Exercise the actual TCP service against a disposable database."""
import concurrent.futures as cf
import datetime, json, math, socket, sqlite3, subprocess, sys, tempfile, time, uuid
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
    started=time.perf_counter()
    s,f,_ = connect(tokens[n])
    with s,f:
        send(s, key=keys[n], **req)
        while True:
            jobs=read(f)['jobs']
            if any(j['mine'] for j in jobs):
                return time.perf_counter()-started

def percentile(values, ratio):
    ordered=sorted(values)
    return ordered[max(0, math.ceil(len(ordered)*ratio)-1)]

with tempfile.TemporaryDirectory() as tmp:
    db=str(Path(tmp)/'test.sqlite')
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0))
        port=probe.getsockname()[1]
    req={'op':'book','from':0,'to':2,'date':str(datetime.date.today()+datetime.timedelta(days=1)),'slot':5}
    tokens=[uid() for _ in range(16)]
    keys=[uid() for _ in tokens]
    legacy=sqlite3.connect(db)
    with legacy:
        legacy.execute('CREATE TABLE seen(actor TEXT,k TEXT,PRIMARY KEY(actor,k))')
        legacy.execute('CREATE TABLE state(id INTEGER PRIMARY KEY,data BLOB)')
    legacy.close()
    p=start()
    try:
        with cf.ThreadPoolExecutor(16) as pool:
            list(pool.map(book,range(16)))
        s,f,jobs=connect(tokens[0])
        assert len(jobs)==16 and sorted(j['cart'] for j in jobs)==[0]*13+[1,2,3]
        send(s,key=keys[0],**req)
        assert read(f)['jobs']==jobs
        send(s,key=keys[0],**{**req,'to':3})
        conflict=read(f)
        assert conflict['code']==409 and 'error' in conflict
        s.close()
        f.close()
        for token in tokens:
            s,f,jobs=connect(token)
            with s,f:
                if jobs[0]['mine']:
                    send(s,op='cancel',id=1,key=uid())
                    assert read(f)['jobs'][3]['cart']==1
                    break
        s,f,jobs=connect(tokens[0])
        with s,f:
            send(s,key=uid(),**{**req,'slot':7,'durationSlots':2})
            jobs=read(f)['jobs']
            assert jobs[-1]['state']=='预约' and jobs[-1]['durationSlots']==2
            send(s,op='reschedule',id=jobs[-1]['id'],key=uid(),
                 **{k:v for k,v in {**req,'slot':9,'durationSlots':2}.items() if k!='op'})
            jobs=read(f)['jobs']
            assert jobs[-1]['state']=='预约' and jobs[-1]['slot']==9
    finally:
        p.terminate()
        p.wait()
    p=start()
    try:
        s,f,jobs=connect(tokens[0])
        assert len(jobs)==17 and jobs[3]['cart']==1 and jobs[0]['cart']==1 and not jobs[0]['state']=='预约'
        assert jobs[-1]['slot']==9 and jobs[-1]['durationSlots']==2 and jobs[-1]['state']=='预约'
        send(s,key=keys[0],**{**req,'to':3})
        assert read(f)['code']==409
        s.close()
        f.close()
        print("16 clients, 3 carts, 13 waitlisted, idempotency conflict, multi-slot reschedule, promotion and restart OK")
    finally:
        p.terminate()
        p.wait()
    db=str(Path(tmp)/'load.sqlite')
    tokens=[uid() for _ in range(100)]
    keys=[uid() for _ in tokens]
    p=start()
    started=time.perf_counter()
    try:
        with cf.ThreadPoolExecutor(16) as pool:
            latencies=list(pool.map(book,range(100)))
        s,f,jobs=connect(tokens[0])
        with s,f:
            assert len(jobs)==100 and sorted(j['cart'] for j in jobs)==[0]*97+[1,2,3]
        elapsed=time.perf_counter()-started
        print(f"100 independent requests, 3 carts, 97 waitlisted, no oversell, errors=0, "
              f"throughput={100/elapsed:.1f}/s, P50={percentile(latencies,.5)*1000:.1f}ms, "
              f"P95={percentile(latencies,.95)*1000:.1f}ms, P99={percentile(latencies,.99)*1000:.1f}ms")
    finally:
        p.terminate()
        p.wait()
