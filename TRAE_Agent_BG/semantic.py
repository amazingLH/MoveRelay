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
    global revision, corpus, frequencies, avg_length
    for section in Path('guide.md').read_text(encoding='utf8').split('## '):
        if section.strip():
            title,body=section.strip().split('\n',1)
            docs.append((title,body))
    from collections import Counter
    revision=hashlib.sha256(("bm25-v1:"+str(docs)).encode()).hexdigest()
    corpus={title:(body,Counter(grams(title+" "+title+" "+body))) for title,body in docs}
    frequencies=Counter(word for _,terms in corpus.values() for word in terms)
    avg_length=sum(sum(terms.values()) for _,terms in corpus.values())/max(len(corpus),1)
    db.run('CREATE EXTENSION IF NOT EXISTS vector')
    db.run('CREATE TABLE IF NOT EXISTS handbook(title text PRIMARY KEY,body text,embedding vector(512),version text)')
    db.run('BEGIN')
    for title,body in docs:
        db.run('INSERT INTO handbook VALUES(:t,:b,CAST(:v AS vector),:r) ON CONFLICT(title) DO UPDATE SET body=excluded.body,embedding=excluded.embedding,version=excluded.version',
               t=title,b=body,v=vector(title+' '+body),r=revision)
    db.run('DELETE FROM handbook WHERE version<>:r',r=revision)
    db.run('COMMIT')
def grams(text):
    for token in re.findall(r'\w+',text.lower()):
        for i in range(len(token)-1):
            yield token[i:i+2]

def bm25(words,terms):
    from math import log
    norm=1.2*(.25+.75*sum(terms.values())/max(avg_length,1))
    return sum(log(1+(len(corpus)-frequencies[w]+.5)/(frequencies[w]+.5))
               *terms[w]*2.2/(terms[w]+norm) for w in words if terms[w])

def search(connect,q):
    key='mr:guide:trace1:'+revision+':'+hashlib.sha256(q.encode()).hexdigest()
    try:
        hit=cache.get(key)
        if hit:
            data=json.loads(hit)
            if not isinstance(data,dict): raise ValueError()
            cached=data.get("hits")
            if isinstance(cached,list) and all(isinstance(v,list) and len(v)==2
                    and v[0] in corpus and corpus[v[0]][0]==v[1] for v in cached):
                return dict(data,source='cache')
    except (redis.RedisError,ValueError,TypeError):
        pass
    words=set(grams(q))
    lexical=sorted(((bm25(words,terms),title) for title,(_,terms) in corpus.items()),reverse=True)
    candidates={title for score,title in lexical[:8] if score>0}
    sims={}
    source='hybrid'
    try:
        embedding=vector('为这个句子生成表示以用于检索相关文章：'+q)
        db=connect()
        try:
            rows=db.run('SELECT title,1-(embedding <=> CAST(:v AS vector)) AS sim FROM handbook WHERE version=:r ORDER BY sim DESC LIMIT 8',v=embedding,r=revision)
            sims={title:float(sim) for title,sim in rows if title in corpus}
            candidates.update(sims)
        finally:
            db.close()
    except Exception:
        source='lexical'
    def score(title):
        terms=corpus[title][1]
        coverage=len(words.intersection(terms))/max(len(words),1)
        exact=title in q or (len(q)>=2 and q in title)
        keyword=min(1,bm25(words,terms)/6)*.27+.45*coverage+.35*exact
        return max(keyword,sims.get(title,0)+.14*coverage+.16*exact)
    hits=[[t,corpus[t][0]] for t in sorted(candidates,key=lambda t:(-score(t),t)) if score(t)>.54][:3]
    trace=[dict(title=t, bm25=round(bm25(words,corpus[t][1]),4),
                cosine=round(sims[t],4) if t in sims else None, score=round(score(t),4))
           for t,_ in hits]
    result=dict(hits=hits, source=source, trace=trace, version=revision[:12])
    if source=='hybrid':
        try:cache.setex(key,600,json.dumps(result))
        except redis.RedisError:pass
    return result
