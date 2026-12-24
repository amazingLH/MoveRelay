import hashlib, secrets, shutil, subprocess as sp, sys
from pathlib import Path
import os
os.chdir(Path(__file__).resolve().parent)
def run(*args):
    sp.run(args,check=True)
if sp.run(['docker','info'],capture_output=True).returncode:
    run('docker','desktop','start','--timeout','120')
env=Path('.env')
existing=env.read_text().splitlines() if env.exists() else []
if not all(any(line.startswith("MR_"+name+"_PASSWORD=") and line.partition("=")[2].strip()
               for line in existing) for name in ("VECTOR","DB","CACHE")):
    volumes=sp.check_output(["docker","volume","ls","--filter","label=com.docker.compose.project=trae_agent_bg","-q"],text=True)
    if volumes.strip():
        sys.exit("检测到已有 MoveRelay 数据卷，当前目录缺少完整凭据。请使用原安装目录或在本机恢复原 TRAE_Agent_BG/.env，勿删除数据卷。")
with env.open('a') as f:
    for name in ['VECTOR','DB','CACHE']:
        key='MR_'+name+'_PASSWORD='
        if not any(row.startswith(key) for row in existing):
            f.write('\n'+key+secrets.token_hex(32)+'\n')
if Path("../MoveRelay.pro").exists():
    run(sys.executable, "pgclient.py")
models=Path('models')
models.mkdir(exist_ok=True)
for file,checksum in [('onnx/model_quantized.onnx','15b717c382bcb518ba457b93ea6850ede7f4f1cd8937454aa06972366cd19bcc'),('tokenizer.json','48cea5d44424912a6fd1ea647bf4fe50b55ab8b1e5879c3275f80e339e8fae26')]:
    dest=models/Path(file).name
    if dest.is_file() and hashlib.sha256(dest.read_bytes()).hexdigest()==checksum:
        continue
    partial=dest.with_suffix(dest.suffix+'.part')
    try:
        for domain in ('huggingface.co','hf-mirror.com'):
            result=sp.run(['curl.exe','-fsSL','--max-time','180',f'https://{domain}/Xenova/bge-small-zh-v1.5/resolve/main/{file}','-o',str(partial)])
            if result.returncode==0 and partial.is_file() and hashlib.sha256(partial.read_bytes()).hexdigest()==checksum:
                partial.replace(dest)
                break
        else:
            sys.exit(f'{file} 下载失败或校验未通过，请检查网络后重试 start.cmd。')
    finally:
        partial.unlink(missing_ok=True)
if not list(Path('wheels').glob('pg8000*.whl')):
    run(sys.executable,'-m','pip','download','--only-binary=:all:','-d','wheels','pg8000==1.31.2')
if not all(list(Path('wheels').glob(n+'-*.whl')) for n in ['onnxruntime','numpy','tokenizers','redis']):
    run(sys.executable,'-m',*'pip download --platform manylinux_2_27_x86_64 --platform manylinux_2_17_x86_64 --platform manylinux2014_x86_64 --python-version 312 --only-binary=:all: -d wheels --no-deps onnxruntime==1.20.1 tokenizers==0.20.3 numpy==2.1.3 redis==5.2.1'.split())
run('docker','compose','up','-d','--build','--wait')
run(sys.executable,'business.py')
run('curl.exe','-fsS','http://127.0.0.1:18763/health')
