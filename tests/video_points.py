"""Exercise real Edge/SMTC without switching the user's desktop or using a personal profile.
Build with make.cmd regression first. Requires pywin32 and imageio-ffmpeg.
"""
import http.server, pathlib, re, subprocess, tempfile, threading, time, uuid, os
import imageio_ffmpeg
import win32process as proc, win32event, win32gui, win32con as wc, win32api

root = pathlib.Path(__file__).resolve().parents[1]
edge = pathlib.Path(os.environ['ProgramFiles(x86)'])/'Microsoft/Edge/Application/msedge.exe'
if os.getenv('CTRLWARD_BROWSER')=='chrome':
    edge=pathlib.Path(os.environ['ProgramFiles'])/'Google/Chrome/Application/chrome.exe'
tag = 'WardFixture-'+uuid.uuid4().hex[:10]
workspace = tempfile.TemporaryDirectory(prefix='CtrlWardVideo-',ignore_cleanup_errors=True)
tmp = pathlib.Path(workspace.name)
(tmp/'fixture.local').touch()
print('Isolated fixture:', tmp, flush=True)
def launch(args, log=None):
    si=proc.STARTUPINFO()
    si.dwFlags=wc.STARTF_USESHOWWINDOW;si.wShowWindow=wc.SW_SHOWMINNOACTIVE
    if log:
        import msvcrt
        si.dwFlags=wc.STARTF_USESTDHANDLES
        si.hStdOutput=si.hStdError=msvcrt.get_osfhandle(log.fileno())
        os.set_handle_inheritable(si.hStdOutput,True)
    return proc.CreateProcess(None,subprocess.list2cmdline([str(a) for a in args]),None,None,
                              bool(log),wc.CREATE_NO_WINDOW,None,str(tmp),si)[0]
def run(op):
    output=tmp/(op+'.log')
    with output.open('wb') as f:
        p=launch([root/'bin/regression.exe',op,tag],f)
        if win32event.WaitForSingleObject(p,40000)!=0:
            win32api.TerminateProcess(p,1)
            raise TimeoutError(op)
    print(output.read_text(encoding='utf-8',errors='replace'),flush=True)
    code=proc.GetExitCodeProcess(p)
    if code:raise RuntimeError(f'{op} failed: {code}')

movie=tmp/'clip.mp4'
subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-f','lavfi','-i',
    'testsrc2=size=320x192:rate=5','-f','lavfi','-i','aevalsrc=0:s=22050','-t','1500',
    '-g','5','-preset','ultrafast','-crf','36','-c:v','libx264','-c:a','aac','-movflags','+faststart',movie],check=True)
data=movie.read_bytes()
state={'command':'','event':'','seeks':[]}
class Page(http.server.BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def do_GET(self):
        if self.path=='/clip.mp4':
            match=re.fullmatch(r'bytes=(\d+)-(\d*)',self.headers.get('Range',''))
            lo,hi=(int(match[1]),int(match[2] or len(data)-1)) if match else (0,len(data)-1)
            self.send_response(206 if match else 200)
            if match:self.send_header('Content-Range',f'bytes {lo}-{hi}/{len(data)}')
            self.send_header('Content-Type','video/mp4')
            self.send_header('Accept-Ranges','bytes')
            payload=data[lo:hi+1]
        else:
            self.send_response(200)
            self.send_header('Cache-Control','no-store')
            if self.path=='/command':
                payload=state['command'].encode()
            elif self.path.startswith('/event/'):
                state['event']=self.path[7:]
                if state['event'].startswith('seek-'):state['seeks'].append(float(state['event'][5:]))
                payload=b'ok'
            elif self.path in ('/8','/9'):
                name=tag if self.path=='/8' else tag+'-other'
                self.send_header('Content-Type','text/html')
                payload=(f'<title>{name}</title><video id="v" autoplay controls src="/clip.mp4"></video>'+"""
                <script>
                navigator.mediaSession.setActionHandler('seekto',e=>{v.currentTime=e.seekTime})
                v.onloadedmetadata=()=>navigator.mediaSession.setPositionState({duration:v.duration,position:0,playbackRate:1})
                navigator.mediaSession.metadata=new MediaMetadata({title:document.title})
                const emit=x=>fetch('/event/'+x)
                v.onseeked=()=>{v.pause();navigator.mediaSession.playbackState='paused';navigator.mediaSession.setPositionState({duration:v.duration,position:v.currentTime,playbackRate:1});emit('seek-'+v.currentTime)}
                v.onplaying=()=>{navigator.mediaSession.playbackState='playing';emit('ready'+location.pathname)}
                setInterval(async()=>{let cmd=await (await fetch('/command')).text()
                  if(cmd==='skip' && location.pathname==='/8') location.href='/9'
                  if(cmd==='play' && v.paused) v.play()
                },150)
                </script>""").encode()
            else:payload=b''
        self.send_header('Content-Length',str(len(payload)))
        self.end_headers()
        try:self.wfile.write(payload)
        except OSError:pass
def wait(event):
    until=time.monotonic()+24
    while time.monotonic()<until:
        if state['event']==event:return
        time.sleep(.1)
    raise TimeoutError((event,state))
srv=http.server.ThreadingHTTPServer(('127.0.0.1',0),Page)
threading.Thread(target=srv.serve_forever,daemon=True).start()
try:
    for op in ['capture','restore']:
        state.update(command='',event='',seeks=[])
        app=launch([edge,'--user-data-dir='+str(tmp/op),'--start-minimized','--window-position=-31000,-31000','--no-first-run','--no-default-browser-check',
           '--enable-features=HardwareMediaKeyHandling','--disable-renderer-backgrounding','--disable-extensions','--disable-background-networking','--disable-sync','--disable-background-timer-throttling',
           '--disable-backgrounding-occluded-windows','--disable-features=CalculateNativeWinOcclusion',
           '--autoplay-policy=no-user-gesture-required','--app=http://127.0.0.1:'+str(srv.server_port)+'/8'])
        try:
            wait('ready/8')
            time.sleep(2)
            run(op)
            if op=='capture':
                state['command']='play';time.sleep(1.2);state['command']='skip';wait('ready/9')
            else:
                time.sleep(.5)
                print('Player seeked:',state['seeks'])
                assert len(state['seeks'])>=4
                assert all(abs(f-t)<=1 for f,t in zip(state['seeks'][-4:],[1420,920,1420,920]))
        finally:
            try:
                windows=[]
                win32gui.EnumWindows(lambda h,_: windows.append(h) if proc.GetWindowThreadProcessId(h)[1]==proc.GetProcessId(app) else None,None)
            except Exception: windows=[]
            for h in windows:
                if win32gui.IsWindow(h) and win32gui.GetClassName(h)=='Chrome_WidgetWin_1':
                    win32gui.PostMessage(h,wc.WM_CLOSE,0,0)
            if win32event.WaitForSingleObject(app,6000)!=0:win32api.TerminateProcess(app,1)
    print('PASS four independent fixed video points after switching and reopening',edge.name)
finally:
    srv.shutdown();srv.server_close()
    workspace.cleanup()
