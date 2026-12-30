"""CtrlWard --lab on a separate Windows desktop. No global input or user browser data."""
import http.server, json, pathlib, os, tempfile, threading, time, subprocess, uuid, statistics
import win32process as proc, win32service as svc, win32event, win32gui as gui
import win32con as wc, win32api, win32crypt, psutil
root=pathlib.Path(__file__).resolve().parents[1]
edge=pathlib.Path(os.environ['ProgramFiles(x86)'])/'Microsoft/Edge/Application/msedge.exe'
tag='WardTabs-'+uuid.uuid4().hex[:10]
desktop=svc.CreateDesktop(tag,0,0x1ff,None)
workspace=tempfile.TemporaryDirectory(prefix='CtrlWardTabs-',ignore_cleanup_errors=True)
tmp=pathlib.Path(workspace.name)
procs=[]
def launch(args):
    si=proc.STARTUPINFO()
    si.lpDesktop=tag
    p=proc.CreateProcess(None,subprocess.list2cmdline([str(a) for a in args]),None,None,
                         False,wc.CREATE_NO_WINDOW,None,str(tmp),si)[0]
    procs.append(p)
    return p
def windows(p,cls=None,visible=False):
    try: wins=desktop.EnumDesktopWindows()
    except Exception: return []
    result=[]
    for h in wins:
        try:
            if proc.GetWindowThreadProcessId(h)[1]!=proc.GetProcessId(p):continue
            if cls and gui.GetClassName(h)!=cls:continue
            if not visible or gui.IsWindowVisible(h):result.append(h)
        except Exception:pass
    return result
def stop(p):
    for h in windows(p):
        if gui.GetClassName(h)=='WayLabRun':gui.PostMessage(h,wc.WM_QUIT,0,0)
        if gui.GetClassName(h)=='Chrome_WidgetWin_1':gui.PostMessage(h,wc.WM_CLOSE,0,0)
    if win32event.WaitForSingleObject(p,3500)!=0:win32api.TerminateProcess(p,1)
    procs.remove(p)
def wait(check,limit=8):
    end=time.monotonic()+limit
    while time.monotonic()<end:
        if check():return
        time.sleep(.012)
    raise AssertionError((command,events,[(gui.GetClassName(h),gui.GetWindowRect(h)) for p in procs for h in windows(p,visible=True)]))
command=''
events={}
class Page(http.server.BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def do_GET(self):
        self.send_response(200)
        self.send_header('Cache-Control','no-store')
        self.send_header('Content-type','text/html')
        self.end_headers()
        if self.path.startswith('/event/'):
            events[self.path[7:]]=time.monotonic()
        elif self.path.startswith('/cmd'):
            try:self.wfile.write(command.encode())
            except ConnectionError:pass
        else:
            self.wfile.write((f'<title>{tag}</title>'+"""
            <p>Local fixture page</p><script>
            const emit=()=>fetch('/event/'+location.pathname.slice(1)+'-'+document.visibilityState)
            document.onvisibilitychange=emit; emit()
            let handled=''
            setInterval(async()=>{
              const cmd=await(await fetch('/cmd')).text()
              if(!cmd || cmd===handled)return
              handled=cmd
              if(cmd.startsWith('open') && location.pathname==='/123')window.open('/1234','_blank')
              if(cmd.startsWith('close') && location.pathname==='/1234')window.close()
            },60)
            </script>""").encode())
srv=http.server.ThreadingHTTPServer(('127.0.0.1',0),Page)
threading.Thread(target=srv.serve_forever,daemon=True).start()
base='http://127.0.0.1:'+str(srv.server_port)
def ward(path):
    return dict(name=tag,url=base+path,pageUrl=base+path,kind=0,appName=str(edge),edge=True,
                at=0,duration=0,quote='',expires=int(time.time())+86400,created=int(time.time()),
                removed=0,note='',pinned=False,shot='',items=[],layout=[0,0,0,0],relX=145,relY=275)
def app(rows):
    data={'settings':dict(mode=int(bool(rows)),map=2,capture=False,sound=False),'list':rows}
    (tmp/'data.bin').write_bytes(win32crypt.CryptProtectData(json.dumps(data).encode(),'test',None,None,None,1))
    p=launch([root/os.environ.get('CTRLWARD_OUT','bin/v052')/'CtrlWard.exe','--lab'])
    wait(lambda:windows(p,'WayLabRun'))
    return p
def metric(p,label,dt=4):
    task=psutil.Process(proc.GetProcessId(p))
    task.cpu_percent(None)
    vals=[]
    for _ in range(dt*4):
        time.sleep(.25)
        vals.append(task.memory_full_info().uss/1048576)
    print(label,'private MiB median/max',round(statistics.median(vals),2),round(max(vals),2),
        'CPU % of one core',task.cpu_percent(None),flush=True)
def browser(path,x):
    p=launch([edge,'--user-data-dir='+str(tmp/path[1:]),'--no-first-run','--no-default-browser-check',
            '--disable-background-networking','--disable-sync','--disable-background-timer-throttling',
            '--disable-popup-blocking','--disable-extensions','--disable-backgrounding-occluded-windows',
            '--window-position='+str(x)+',50','--window-size=640,610',base+path])
    wait(lambda:windows(p,'Chrome_WidgetWin_1',True),12)
    h=windows(p,'Chrome_WidgetWin_1',True)[0]
    gui.SetWindowPos(h,0,x,50,600,600,wc.SWP_NOACTIVATE)
    return p
try:
    p=app([])
    time.sleep(1);metric(p,'tray');stop(p)
    a=browser('/123',5)
    wait(lambda:'123-visible' in events)
    def mainwin(p):
        for h in windows(p,'Chrome_WidgetWin_1',True):
            if gui.GetWindowText(h).startswith(tag) and gui.GetWindowRect(h)[2]-gui.GetWindowRect(h)[0]>500:return h
        raise ValueError('no test window')
    wait(lambda:any(gui.GetWindowText(h).startswith(tag) for h in windows(a,'Chrome_WidgetWin_1',True)))
    time.sleep(.5)
    (tmp/'fixture.local').touch()
    p=launch([root/'bin/regression.exe','tabs',str(int(mainwin(a)))])
    wait(lambda:windows(p,'WayLabRun'))
    def cast(cmd):
        (tmp/'ack.txt').unlink(missing_ok=True)
        (tmp/'stage.txt').write_text(cmd)
        (tmp/'stage.txt').replace(tmp/'request.txt')
        wait(lambda:(tmp/'ack.txt').exists())
    def records():
        raw=win32crypt.CryptUnprotectData((tmp/'data.bin').read_bytes(),None,None,None,1)[1]
        return json.loads(raw)['list']
    def switch(cmd,expected):
        global command
        events.clear();command=cmd
        wait(lambda:expected in events)
    for i,key in enumerate(('temporary','permanent')):
        cast(key);cast('barrier')
        assert len(records())==i+1, (key,records())
        row=records()[0]
        assert (row['kind']==5)==bool(i)
        assert (row['items'][0] if i else row)['url']==base+'/123'
        assert windows(p,'WayFX',True)
        switch('open-transient'+str(i),'1234-visible')
        wait(lambda:not windows(p,'WayFX',True),1)
        assert not windows(p,'WayWardHit',True)
        switch('close-transient'+str(i),'123-visible')
        time.sleep(.25)
        assert not windows(p,'WayFX',True)
    cast('press')
    switch('open-held','1234-visible')
    cast('release');cast('barrier')
    assert len(records())==2
    switch('close-held','123-visible')
    print('PASS temporary/permanent transient, no replay, delayed release on B rejected',flush=True)
    stop(p)
    p=app([ward('/123'),ward('/right')])
    def hits():
        return sorted(gui.GetWindowRect(h)[0] for h in windows(p,'WayWardHit',True))
    def count(n):
        return len(hits())==n and len(windows(p,'WayFX',True))==n
    wait(lambda:count(1));metric(p,'persistent',2)
    b=browser('/right',615)
    wait(lambda:count(2));metric(p,'two windows',2)
    xs=hits();assert xs[1]-xs[0]>400
    for i in range(3):
        for name,event,want in [('open','1234-visible',xs[1:]),('close','123-visible',xs)]:
            events.clear()
            command=name+str(i)
            wait(lambda:event in events)
            wait(lambda:hits()==want and count(len(want)))
            print(command,'delay ms',round(1000*(time.monotonic()-events[event])),hits(),flush=True)
            time.sleep(.15)
            assert hits()==want
    command='open-existing'
    wait(lambda:'1234-visible' in events and hits()==xs[1:])
    right=mainwin(b)
    time.sleep(.2)
    switcher=launch([root/'bin/probe_ui.exe',str(int(mainwin(a)))])
    try:
        for i in range(5):
            event,want=('123-visible',xs) if not i%2 else ('1234-visible',xs[1:])
            events.clear()
            wait(lambda:event in events or win32event.WaitForSingleObject(switcher,0)==0,9)
            assert event in events,(events,proc.GetExitCodeProcess(switcher))
            wait(lambda:hits()==want and count(len(want)),1)
            print('existing',i,'delay ms',round(1000*(time.monotonic()-events[event])),hits(),flush=True)
        assert win32event.WaitForSingleObject(switcher,3500)==0 and proc.GetExitCodeProcess(switcher)==0
    finally:stop(switcher)
    gui.ShowWindow(right,wc.SW_MINIMIZE)
    wait(lambda:hits()==xs[:1])
    gui.ShowWindow(right,wc.SW_RESTORE)
    wait(lambda:hits()==xs)
    print('PASS same title, /123 vs /1234, right window minimize and restore')
finally:
    for p in procs[:]:stop(p)
    srv.shutdown();srv.server_close();desktop.CloseDesktop();workspace.cleanup()
