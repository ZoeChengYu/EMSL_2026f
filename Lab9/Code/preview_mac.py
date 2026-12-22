"""Mac-only viewer. Start run.sh --headless on TX2 first."""
import subprocess,threading,http.server,time
ssh=['ssh','nvidia@192.168.55.1']
p=subprocess.Popen(ssh+['cd Lab09_08/Code && while test -f live.jpg; do cat live.jpg; sleep .1; done'],stdout=subprocess.PIPE)
frame=b''
class Local(http.server.BaseHTTPRequestHandler):
 def log_message(self,*args):pass
 def do_GET(self):
  img=self.path.startswith('/img')
  self.send_response(200)
  self.send_header('Content-Type','image/jpeg' if img else 'text/html')
  self.send_header('Cache-Control','no-store')
  self.end_headers()
  self.wfile.write(frame if img else b"""<title>Lab09 / TX2</title><body style="margin:0;background:#111;text-align:center"><img style="max-width:100%;height:100%;object-fit:contain" id="v"><script>function next(){v.src='/img?'+Date.now()}v.onload=v.onerror=()=>setTimeout(next,100);next()</script>""")
server=http.server.HTTPServer(('127.0.0.1',19089),Local)
threading.Thread(target=server.serve_forever,daemon=True).start()
buf=b''
while True:
 b=p.stdout.read1(65536)
 if not b:break
 buf+=b
 while b'\xff\xd9' in buf:
  f,buf=buf.split(b'\xff\xd9',1)
  frame=f+b'\xff\xd9'
