import http.server,threading,os,sys,subprocess,time,pathlib
import win32gui,win32con
base=pathlib.Path(__file__).resolve().parents[1]
tmp=base/'bin'/'lab2'
tmp.mkdir(exist_ok=True)
public=tmp/'public'
public.mkdir(exist_ok=True)
os.chdir(public)
if not pathlib.Path("sample.mp4").exists():
 import imageio_ffmpeg
 subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-f','lavfi','-i','testsrc2=size=320x192:rate=10','-f','lavfi','-i','anullsrc=r=22050:cl=mono','-t','125','-c:v','libx264','-c:a','aac','sample.mp4'],check=True)
def page(moved):
 body='<meta charset=utf-8><title>WardFixture Text</title><style>body{margin:0;padding:0 30px;font:20px/50px Arial}</style>'
 lines=['Before the target','A distinctive paragraph for WardFixture','This is another line','中文测试：重新打开后，回到这段文字。']+[f'Paragraph {i} of the long article' for i in range(95)]
 if moved: lines=lines[8:]+lines[:8]
 pathlib.Path('index.html').write_text(body+''.join('<div>'+l+'</div>' for l in lines),encoding='utf8')
page(False)
pathlib.Path('movie.html').write_text('<title>WardFixture Clip</title><video src="sample.mp4" autoplay loop controls></video><script>navigator.mediaSession.metadata=new MediaMetadata({title:"WardFixture Clip"});</script>')
class Handler(http.server.SimpleHTTPRequestHandler):
 def do_GET(self):
  if self.path!='/sample.mp4':return super().do_GET()
  data=pathlib.Path('sample.mp4').read_bytes()
  import re
  r=re.fullmatch(r'bytes=(\d+)-(\d*)',self.headers.get('Range',''))
  start,end=(int(r[1]),int(r[2] or len(data)-1)) if r else (0,len(data)-1)
  self.send_response(206 if r else 200)
  self.send_header('Content-Type','video/mp4')
  self.send_header('Accept-Ranges','bytes')
  if r:self.send_header('Content-Range',f'bytes {start}-{end}/{len(data)}')
  self.send_header('Content-Length',str(end-start+1))
  self.end_headers()
  try:self.wfile.write(data[start:end+1])
  except ConnectionError:pass
server=http.server.ThreadingHTTPServer(('127.0.0.1',18762),Handler)
threading.Thread(target=server.serve_forever,daemon=True).start()
browser='edge' if 'edge' in sys.argv else 'chrome'
exe=r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe' if browser=='edge' else r'C:\Program Files\Google\Chrome\Application\chrome.exe'
def launch(url):
 import ctypes
 si=subprocess.STARTUPINFO();si.dwFlags|=1;si.wShowWindow=0
 proc=subprocess.Popen([exe,'--user-data-dir='+str(tmp/browser),'--no-first-run','--no-default-browser-check','--disable-background-networking','--disable-extensions','--disable-sync','--autoplay-policy=no-user-gesture-required','--window-size=760,540','--window-position=30,30','--app=http://127.0.0.1:18762/'+url],startupinfo=si,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
 for i in range(40):
  time.sleep(.1)
  if find():break
 for h in find():
  win32gui.ShowWindow(h,win32con.SW_SHOWNOACTIVATE)
  win32gui.SetWindowPos(h,win32con.HWND_TOPMOST,30,30,760,540,win32con.SWP_NOACTIVATE)
 return proc
def find():
 wins=[]
 win32gui.EnumWindows(lambda h,p: wins.append(h) if win32gui.GetWindowText(h).startswith(('WardFixture Text','WardFixture Clip')) and win32gui.GetClassName(h)=='Chrome_WidgetWin_1' else None,0)
 return wins
def close():
 for h in find(): win32gui.PostMessage(h,win32con.WM_CLOSE,0,0)
 time.sleep(1)
def run(*args):
 result=subprocess.run([base/'bin/probe.exe',*args],cwd=tmp,capture_output=True,timeout=40)
 print(args,result.returncode,result.stdout.decode('utf8','replace'),result.stderr[:250],flush=True)
 result.check_returncode()
if __name__=='__main__':
 try:
  launch('index.html');time.sleep(2);run('text');close()
  page(True);run('restore');close()
  with open('index.html','a') as f:f.write('<div>A distinctive paragraph for WardFixture</div>')
  run('duplicate');close()
  launch('movie.html');time.sleep(4);run('video');close()
  run('restore');close()
  run('file')
 finally: close();server.shutdown()



