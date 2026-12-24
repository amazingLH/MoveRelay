import json,threading
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import pg8000.native,os
docs=[
 ("我的预约","撤销助搬仅关闭自己的招募并保留推车。已有人接单时应先协商退出。取消预约会释放车位。"),
 ("互助广场","预约时选择助搬人数。其他用户可在互助广场选择订单，点击我来帮忙并填写手机号。时间冲突或已满员不可加入。"),
 ("候补规则","同一时段满车后提交进入候补。原单取消后按顺序尝试分配完整区间。正式端勾选限时确认后应在确认截止前点击确认补位。"),
 ("原地交接","同车相邻时段、前单终点等于下一单起点时有接力机会。前单归还后下一位取车，在我的预约核实交接。"),
 ("用车窗口","正式服务允许开始前10分钟至开始后15分钟取车。取还码有效两分钟，重复查看不延长有效期，可点击复制。"),
 ("信用与工单","信用积分规则：帮别人搬东西，完成助搬后加 5 分，仅加入不加分。预约人归还车辆加 2 分，逾期未取扣 2 分。报修与申诉页用车号报修，用订单号申诉。"),
 ("地图导航","校园路线沿浑南校区示意路网估算距离，现场通行以实际道路为准。先点出发地再点终点。"),
 ("调度复盘","按相邻时段的同车同地点衔接数对比实际与重排理论上限，不代表已经交接。"),
 ("消息","仅订单成员可留言，其他用户不能读消息。在订单详情查看历史，在通知中心查看补位。")]
import semantic
def db():
 return pg8000.native.Connection("postgres",password=os.environ['PGPASSWORD'],database="relay",host="knowledge-db",timeout=4)
c=db()
semantic.index(c,docs)
c.close()
class LimitedServer(ThreadingHTTPServer):
 workers=threading.BoundedSemaphore(8)
 def process_request(self,request,addr):
  request.settimeout(5)
  if not self.workers.acquire(False):
   try:request.sendall(b"HTTP/1.0 503 Busy\r\nContent-Length: 0\r\n\r\n")
   finally:self.shutdown_request(request)
   return
  try:super().process_request(request,addr)
  except Exception:
   self.workers.release()
   raise
 def process_request_thread(self,request,addr):
  try:super().process_request_thread(request,addr)
  finally:self.workers.release()

class Handler(BaseHTTPRequestHandler):
 def log_message(self,*args):pass
 def reply(self,data):
  b=json.dumps(data,ensure_ascii=False).encode()
  self.send_response(200);self.send_header("Content-Type","application/json");self.send_header("Content-Length",str(len(b)));self.end_headers();self.wfile.write(b)
 def do_GET(self):
  if self.path!='/health':return self.send_error(404)
  c=db()
  try:self.reply({'encoder':'bge-small-zh-v1.5','entries':c.run("SELECT COUNT(*) FROM handbook")[0][0]})
  finally:c.close()
 def do_POST(self):
  try:n=int(self.headers.get('Content-Length','0'))
  except ValueError:return self.send_error(400)
  if self.path!='/search' or not 0<n<=8192:return self.send_error(400)
  try:
   payload=json.loads(self.rfile.read(n))
   q=payload['query'].strip()
   if not q or len(q)>1200: raise ValueError()
  except (KeyError,ValueError,TypeError,AttributeError):return self.send_error(400)
  self.reply(semantic.search(db,q))
LimitedServer(('0.0.0.0',8763),Handler).serve_forever()
