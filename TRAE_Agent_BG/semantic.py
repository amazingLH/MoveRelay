import os, json, hashlib, threading, re
import numpy as np
import onnxruntime as ort
from tokenizers import Tokenizer
import redis
from pathlib import Path

tokenizer=Tokenizer.from_file('models/tokenizer.json')
tokenizer.enable_truncation(max_length=480)
options=ort.SessionOptions()
options.intra_op_num_threads=2
model=ort.InferenceSession('models/model_quantized.onnx',options,providers=['CPUExecutionProvider'])
cache=redis.Redis(host='redis',password=os.environ['CACHE_PASSWORD'],socket_timeout=.3,socket_connect_timeout=.3)
lock=threading.Lock()
def vector(text):
    with lock:
        data=tokenizer.encode(text)
        fields={'input_ids':data.ids,'attention_mask':data.attention_mask,'token_type_ids':data.type_ids}
        batch={i.name:np.array([fields[i.name]],dtype=np.int64) for i in model.get_inputs()}
        output=model.run(None,batch)[0]
        v=output[0,0] if output.ndim==3 else output[0]
        return json.dumps((v/max(np.linalg.norm(v),1e-8)).tolist())
def index(db,docs):
    global revision
    for section in Path('guide.md').read_text(encoding='utf8').split('## '):
        if section.strip():
            title,body=section.strip().split('\n',1)
            docs.append((title,body))
    revision=hashlib.sha256(str(docs).encode()).hexdigest()
    db.run('CREATE EXTENSION IF NOT EXISTS vector')
    db.run('CREATE TABLE IF NOT EXISTS handbook(title text PRIMARY KEY,body text,embedding vector(512),version text)')
    db.run('BEGIN')
    for title,body in docs:
        db.run('INSERT INTO handbook VALUES(:t,:b,CAST(:v AS vector),:r) ON CONFLICT(title) DO UPDATE SET body=excluded.body,embedding=excluded.embedding,version=excluded.version',
               t=title,b=body,v=vector(title+' '+body),r=revision)
    db.run('DELETE FROM handbook WHERE version<>:r',r=revision)
    db.run('COMMIT')
def grams(text):
    s=re.sub(r'\W','',text)
    return {s[i:i+2] for i in range(len(s)-1)}
def search(db,q):
    key='mr:guide:'+revision+':'+hashlib.sha256(q.encode()).hexdigest()
    try:
        hit=cache.get(key)
        if hit:return json.loads(hit)
    except redis.RedisError:pass
    rows=db.run('SELECT title,body,1-(embedding <=> CAST(:v AS vector)) AS sim FROM handbook ORDER BY sim DESC LIMIT 8',v=vector('为这个句子生成表示以用于检索相关文章：'+q))
    words=grams(q)
    def score(row):
        title,body,sim=row
        return sim+.25*len(words&grams(title+body))/max(1,len(words))+.15*len(words&grams(title))/max(1,len(words))
    hits=[r[:2] for r in sorted(rows,key=score,reverse=True) if score(r)>.54][:3]
    try:cache.setex(key,600,json.dumps(hits))
    except redis.RedisError:pass
    return hits
