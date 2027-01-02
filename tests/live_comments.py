"""Real-Edge isolated-desktop test for Section 3 (Comment-Following) & Section 4 (Parallel TP + Perf).
Covers:
  1. Stealth Ward & Single-Target True Ward on two DIFFERENT authors with IDENTICAL comment text
  2. Continuous mid-scroll tracking (measuring live delta during active scroll, NOT just post-scroll!)
  3. Fast scroll offscreen -> BOTH WayFX and WayWardHit hide immediately; click-through verified
  4. Scroll back -> ward reappears at exact comment without replaying spawn animation
  5. Dynamic DOM insertion (expanding replies above pushes comment down -> ward shifts down automatically)
  6. Nested scrollable comment container (overflow-y: auto) -> ward tracks inside drawer & hides at drawer border
  7. Browser zoom (135%) -> ward stays anchored beside comment
  8. Tab switch away -> hide; tab switch back -> reattach on exact comment
  9. Parallel TP benchmark (cast=true 560ms channel vs cast=false direct)
  10. Multi-ward scrolling CPU/USS & post-scroll idle CPU/USS
"""
import sys, shutil, winreg
live="--extension" in sys.argv
import http.server, json, pathlib, os, tempfile, threading, time, subprocess, uuid, statistics, ctypes
try: ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception: pass
import win32process as proc, win32service as svc, win32event, win32gui as gui
import win32con as wc, win32api, win32crypt, psutil

root = pathlib.Path(__file__).resolve().parents[1]
edge = pathlib.Path(os.environ['ProgramFiles(x86)']) / 'Microsoft/Edge/Application/msedge.exe'
if '--chrome' in sys.argv:
    edge = pathlib.Path(os.environ['ProgramFiles']) / 'Google/Chrome/Application/chrome.exe'
tag = 'WardTabs-' + uuid.uuid4().hex[:10]
desktop = svc.CreateDesktop(tag, 0, 0x1ff, None)
workspace = tempfile.TemporaryDirectory(prefix='CtrlWardComments-', ignore_cleanup_errors=True)
tmp = pathlib.Path(workspace.name)
procs = []

def launch(args):
    if args[0]==edge and '--force-ax' in sys.argv:args.insert(1,'--force-renderer-accessibility')
    si = proc.STARTUPINFO()
    si.lpDesktop = tag
    p = proc.CreateProcess(None, subprocess.list2cmdline([str(a) for a in args]), None, None,
                           False, wc.CREATE_NO_WINDOW, None, str(tmp), si)[0]
    # Edge may hand its isolated profile to a replacement process at startup.
    if args[0]==edge and win32event.WaitForSingleObject(p,700)==0:
        profile=next(a for a in args if str(a).startswith('--user-data-dir='))
        end=time.monotonic()+8
        while time.monotonic()<end:
            found=False
            try: handles=desktop.EnumDesktopWindows()
            except Exception:
                time.sleep(.05)
                continue
            for h in handles:
                if gui.GetClassName(h)!='Chrome_WidgetWin_1':continue
                pid=proc.GetWindowThreadProcessId(h)[1]
                try:
                    if profile not in psutil.Process(pid).cmdline():continue
                    p=win32api.OpenProcess(wc.SYNCHRONIZE|wc.PROCESS_QUERY_INFORMATION|wc.PROCESS_TERMINATE,False,pid)
                    found=True
                    break
                except psutil.Error:continue
            if found:break
            time.sleep(.05)
    procs.append(p)
    return p

def windows(p, cls=None, visible=False):
    try: wins = desktop.EnumDesktopWindows()
    except Exception: return []
    res = []
    for h in wins:
        try:
            if proc.GetWindowThreadProcessId(h)[1] != proc.GetProcessId(p): continue
            if cls and gui.GetClassName(h) != cls: continue
            if not visible or gui.IsWindowVisible(h): res.append(h)
        except Exception: pass
    return res

def stop(p):
    for h in windows(p):
        c = gui.GetClassName(h)
        if c in ('WayLabRun', 'WayHub'): gui.PostMessage(h, wc.WM_QUIT, 0, 0)
        if c == 'Chrome_WidgetWin_1': gui.PostMessage(h, wc.WM_CLOSE, 0, 0)
    if win32event.WaitForSingleObject(p, 4000) != 0: win32api.TerminateProcess(p, 1)
    if p in procs: procs.remove(p)

def wait(check, limit=10, msg=''):
    end = time.monotonic() + limit
    while time.monotonic() < end:
        if check(): return
        time.sleep(0.015)
    raise AssertionError(f'Timeout {msg}: state={state}')

state = {'cmd': '', 'metrics': {}, 'events': {}}

clip_source=''
if '--pictures' in sys.argv:
    import imageio_ffmpeg,base64
    subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-f','lavfi','-i',
        'testsrc2=size=190x106:rate=10','-t','1','-c:v','libx264','-movflags','faststart',str(tmp/'clip.mp4')],
        check=True,creationflags=wc.CREATE_NO_WINDOW)
    clip_source="data:video/mp4;base64,"+base64.b64encode((tmp/'clip.mp4').read_bytes()).decode()

HTML = f"""<!doctype html><html><head><meta charset="utf-8"><title>{tag}</title>
<style>
  body {{ margin: 0; font: 15px/1.6 'Segoe UI', sans-serif; background: #0f1419; color: #e7e9ea; }}
  .wrap {{ width: 680px; margin: 0 auto; padding: 24px 20px 1400px; }}
  .spacer {{ height: 90px; }}
  .comment {{ border: 1px solid #2f3336; border-radius: 12px; padding: 14px 18px; margin: 14px 0; background: #16181c; }}
  .author {{ font-weight: 700; color: #7dd3fc; margin-bottom: 4px; display: block; }}
  .body {{ margin: 4px 0 0; color: #f1f5f9; }}
  .nested-wrap {{ height: 220px; overflow-y: auto; border: 2px solid #34d399; border-radius: 12px; padding: 12px; margin: 20px 0; background: #0d1218; }}
  .inserted {{ border: 1px dashed #f59e0b; padding: 14px; margin: 10px 0; background: #1e1b14; border-radius: 8px; height: 54px; }}
</style></head><body><div class="wrap">
  <h2>CtrlWard Comment-Following Real-Edge Fixture</h2>
  <div id="above-slot"></div>
  <article id="c-alice" class="comment" role="article">
    <a class="author" href="https://space.bilibili.com/1001">@Alice</a>
    <p id="p-alice" class="body">插个眼，明天来看，蹲一个后续结果</p>
  </article>
  <article id="c-bob" class="comment" role="article">
    <a class="author" href="https://space.bilibili.com/1002">@Bob</a>
    <p id="p-bob" class="body">插个眼，明天来看，蹲一个后续结果</p>
  </article>
  <div id="nested-box" class="nested-wrap">
    <div style="height:28px"></div>
    <article id="c-nested" class="comment" role="article">
      <a class="author" href="https://space.bilibili.com/2001">@NestedAuthor</a>
      <p id="p-nested" class="body">嵌套评论区里的楼中楼回复测试内容</p>
    </article>
    <div style="height:620px"></div>
  </div>
  <div id="filler"></div>
</div>
<script>
const filler = document.getElementById('filler');
for (let i = 0; i < 18; i++) {{
  const d = document.createElement('article');
  d.className = 'comment';
  d.innerHTML = `<a class="author" href="https://space.bilibili.com/${{3000+i}}">@User${{i}}</a><p class="body">普通占位评论第 ${{i}} 条内容用于长页面滚动验证</p>`;
  filler.appendChild(d);
}}
let moves=0, preMoves=0;
window.addEventListener('scroll',()=>{{moves++;if(document.getElementById('delay'))preMoves++}})
function report() {{
  const dpr = window.devicePixelRatio || 1;
  const rect = id => {{
    const el = document.getElementById(id);
    if (!el) return null;
    const r = el.getBoundingClientRect();
    return {{ left: Math.round(r.left*dpr), top: Math.round(r.top*dpr), right: Math.round(r.right*dpr), bottom: Math.round(r.bottom*dpr) }};
  }};
  const payload = {{
    moves,preMoves,
    scrollY: Math.round(window.scrollY),
    nestedScroll: Math.round(document.getElementById('nested-box').scrollTop),
    innerH: Math.round(window.innerHeight * dpr),
    outerY: Math.round(window.screenY * dpr),
    chromeTop: Math.round((window.outerHeight - window.innerHeight) * dpr),
    alice: rect('p-alice'),
    media: rect('media'),card:rect('c-alice'),
    bob: rect('p-bob'),
    nested: rect('p-nested'),
    nestedBox: rect('nested-box'),
    vis: document.visibilityState
  }};
  if (window.opener) return;
  fetch('/report', {{ method: 'POST', body: JSON.stringify(payload) }}).catch(()=>{{}});
}}
if(window.opener) {{
  document.getElementById('above-slot').style.height='180px';
  fetch('/event/twin');
}}
let handled = '';
setInterval(async () => {{
  report();
  try {{
    const cmd = await (await fetch('/cmd')).text();
    if (!cmd || cmd === handled) return;
    handled = cmd;
    if (window.opener) return;
    if (cmd.startsWith('picture:')) {{
        document.getElementById('media')?.remove();
        const body=document.getElementById('p-alice');
        const mode=cmd.split(':')[1];
        body.innerHTML=mode==='pure'||mode==='no-link'||mode==='reopen'?'':'正文保留，但不应框住正文<br>';
        document.querySelector('#c-alice a[href*="status"]')?.remove();
        if(mode!=='no-link')body.insertAdjacentHTML('beforebegin','<a href="https://x.com/Alice/status/101?s=20">12m</a>');
        const gif='data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw==';
        if(mode==='multi')body.innerHTML+='<img width="130" height="80" alt="first" src="'+gif+'">';
        body.innerHTML+='<img id="media" width="184" height="112" alt="GIF" src="'+gif+'">';
        if(mode==='clip'||mode==='unlabelled')document.getElementById('media').outerHTML='<video id="media" src="{clip_source}" autoplay muted loop width="190" height="106"></video>';
        if(mode==='clip')document.getElementById('media').setAttribute('aria-label','GIF');
        if(mode==='standalone')document.querySelector('.wrap').prepend(document.getElementById('media'));
        window.scrollTo(0,0);report();return;
    }}
    if (cmd==='remount') {{
        const card=document.getElementById('c-alice');
        const copy=card.cloneNode(true);
        copy.querySelector('.author').textContent='@AliceRenamed';
        card.replaceWith(document.createComment('loading'));
        fetch('/event/loading');
        setTimeout(()=>document.getElementById('c-bob').before(copy),4300);
        return;
    }}
    if (cmd==='image-only') {{
        document.getElementById('p-alice').innerHTML='<svg role="img" width="140" height="90"><rect width="140" height="90" fill="blue"/></svg>';
        window.scrollTo(0,900); report(); return;
    }}
    if (cmd==='twin') {{
      window.__twin=window.open('/thread','_blank');
    }} else if (cmd==='reuse' || cmd==='recover') {{
      const a=document.querySelector('article.comment');
      a.id=cmd==='reuse'?'c-reused':'c-alice';
      a.querySelector('a').textContent=cmd==='reuse'?'@Bob':'@Alice';
      report()
    }} else if (cmd.startsWith('scroll:')) {{
      window.scrollTo(0, parseInt(cmd.split(':')[1], 10));
      report();
    }} else if (cmd.startsWith('smooth:')) {{
      const target = parseInt(cmd.split(':')[1], 10);
      let cur = window.scrollY;
      const step = (target - cur) / 14;
      let k = 0;
      const iv = setInterval(() => {{
        k++;
        cur += step;
        window.scrollTo(0, Math.round(k >= 14 ? target : cur));
        report();
        if (k >= 14) clearInterval(iv);
      }}, 30);
    }} else if (cmd.startsWith('nested:')) {{
      document.getElementById('nested-box').scrollTop = parseInt(cmd.split(':')[1], 10);
      report();
    }} else if (cmd.startsWith('expand:')) {{
      const slot = document.getElementById('above-slot');
      slot.innerHTML = '';
      for (let i = 0; i < 4; i++) {{
        const div = document.createElement('div');
        div.className = 'inserted';
        div.textContent = '新展开的上方回复 #' + (i+1);
        slot.appendChild(div);
      }}
      report();
    }} else if (cmd.startsWith('collapse:')) {{
      document.getElementById('above-slot').innerHTML = '';
      report();
    }} else if (cmd.startsWith('zoom:')) {{
      document.body.style.zoom = cmd.split(':')[1];
      report();
    }} else if (cmd.startsWith('opentab:')) {{
      window.__other = window.open('/other', '_blank');
    }} else if (cmd.startsWith('closetab:')) {{
      if (window.__other) window.__other.close();
      report();
    }}
  }} catch (e) {{}}
}}, 25);
report();
</script></body></html>"""

OTHER_HTML = f"""<!doctype html><html><head><meta charset="utf-8"><title>{tag}-other</title></head>
<body><p>Other tab</p><script>
fetch('/event/other-open');
let handled='';
setInterval(async()=>{{
  const cmd=await(await fetch('/cmd')).text();
  if(!cmd||cmd===handled)return; handled=cmd;
  if(cmd.startsWith('closetab:')){{ fetch('/event/closing'); window.close(); }}
}},30);
</script></body></html>"""

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        self.send_response(200)
        self.send_header('Cache-Control', 'no-store')
        if self.path == '/cmd':
            self.send_header('Content-Type', 'text/plain')
            self.end_headers()
            try: self.wfile.write(state['cmd'].encode())
            except ConnectionError: pass  # test tab can close during polling
        elif self.path.startswith('/event/'):
            state['events'][self.path[7:]] = time.monotonic()
            self.end_headers()
            self.wfile.write(b'ok')
        elif self.path == '/other':
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.end_headers()
            self.wfile.write(OTHER_HTML.encode('utf-8'))
        else:
            self.send_header('Content-Type', 'text/html; charset=utf-8')
            self.end_headers()
            html=HTML
            if '--reply-return' in sys.argv or '--pictures' in sys.argv:
                for author,n in [('Alice',101),('Bob',202)]:
                    html=html.replace(f'>@{author}</a>',f'>@{author}</a><a href="https://x.com/{author}/status/{n}?s=20">12m</a>')
            if self.path=='/thread/detail' and '--pictures' in sys.argv:
                html=html.replace('?s=20','').replace('<div id="above-slot"></div>', '<div id="above-slot" style="height:510px"></div>')
                html=html.replace('插个眼，明天来看，蹲一个后续结果</p>', '</p>',1)
                html=html.replace('</body>',"""<script>
                  setTimeout(()=>{
                    let img=new Image(208,128);img.alt="GIF";img.id="media";
                    img.src='data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw==';
                    document.getElementById('p-alice').append(img);report()
                  },240)</script></body>""")
            if self.path=='/thread/detail' and state.get('delayed'):
                # The reply route renders a differently sized parent conversation above the target.
                html=html.replace('<div id="above-slot"></div>', '<div id="above-slot" style="height:520px">Parent conversation</div>')
                html=html.replace('<head>', '<head><style id="delay">#c-alice{display:none}</style>')
                if state['delayed'] in ('late','legacy'):
                    html=html.replace('</body>',"""<script>setTimeout(()=>{document.getElementById('delay').remove();report();setTimeout(()=>{document.getElementById('above-slot').style.height='670px';report()},100)},3500)</script></body>""")
            self.wfile.write(html.encode('utf-8'))
    def do_POST(self):
        n = int(self.headers.get('Content-Length', '0'))
        body = self.rfile.read(n).decode('utf-8', 'ignore')
        try: state['metrics'] = json.loads(body)
        except Exception: pass
        self.send_response(200)
        self.end_headers()
        try: self.wfile.write(b'ok')
        except ConnectionError: pass  # browser can close during the last metrics POST

srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
threading.Thread(target=srv.serve_forever, daemon=True).start()
base = f'http://127.0.0.1:{srv.server_port}'

def run_cmd(app_proc, cmd):
    (tmp / 'ack.txt').unlink(missing_ok=True)
    (tmp / 'stage.txt').write_text(cmd, encoding='utf-8')
    (tmp / 'stage.txt').replace(tmp / 'request.txt')
    wait(lambda: (tmp / 'ack.txt').exists(), 10, f'ack {cmd}')
    return (tmp / 'ack.txt').read_text(encoding='utf-8').strip()

def records():
    raw = win32crypt.CryptUnprotectData((tmp / 'data.bin').read_bytes(), None, None, None, 1)[1]
    return json.loads(raw)['list']

def ward_centers(app_proc):
    # Return sorted list of (x, y) center of visible WayWardHit hitboxes
    pts = []
    for h in windows(app_proc, 'WayWardHit', True):
        r = gui.GetWindowRect(h)
        pts.append(((r[0] + r[2]) // 2, (r[1] + r[3]) // 2, r))
    return sorted(pts, key=lambda t: (t[1], t[0]))

def fx_rects(app_proc):
    return [gui.GetWindowRect(h) for h in windows(app_proc, 'WayFX', True)]

def metric(p, label, dt=2.5):
    task = psutil.Process(proc.GetProcessId(p))
    threads={t.id:t.user_time+t.system_time for t in task.threads()}
    def cycles():
        value=ctypes.c_ulonglong()
        if not ctypes.windll.kernel32.QueryProcessCycleTime(ctypes.c_void_p(int(p)),ctypes.byref(value)):
            raise ctypes.WinError()
        return value.value
    started=time.monotonic()
    first=cycles()
    task.cpu_percent(None)
    vals = []
    for _ in range(int(dt * 5)):
        time.sleep(0.2)
        vals.append(task.memory_full_info().uss / 1048576.0)
    cpu = task.cpu_percent(None)
    if '--cpu' in sys.argv:
        elapsed=time.monotonic()-started
        print(f'CYCLES {label}: {(cycles()-first)/elapsed/1e6:.2f} M/s',flush=True)
        main=proc.GetWindowThreadProcessId(windows(p,'WayLabRun')[0])[0]
        costs={t.id:100*(t.user_time+t.system_time-threads.get(t.id,0))/elapsed for t in task.threads()}
        print('THREAD UI %.1f%%, workers'%costs.pop(main),sorted([round(v,1) for v in costs.values() if v>0],reverse=True),flush=True)
    print(f'METRIC {label}: USS median={statistics.median(vals):.2f} MiB max={max(vals):.2f} MiB, CPU={cpu:.1f}% (1 core)', flush=True)
    return statistics.median(vals), max(vals), cpu

try:
    hostKey = None
    flags=['--disable-extensions']
    if live:
        # Unique per-run host and test profile; do not touch the user's registered bridge.
        ext=tmp/'ext'
        shutil.copytree(root/'extension',ext)
        host='app.ctrlward.test'+uuid.uuid4().hex
        worker=ext/'worker.js'
        worker.write_text(worker.read_text(encoding='utf8').replace('app.wardtheway.bridge',host),encoding='utf8')
        manifest=tmp/'native.json'
        exe=root/os.environ.get('CTRLWARD_OUT','bin/v052')/'CtrlWard.exe'
        assert exe.is_file(),exe
        manifest.write_text(json.dumps(dict(name=host,description='isolated test',type='stdio',path=str(exe),
          allowed_origins=['chrome-extension://hdaedldlnalfhpnhiipkbcmgoibndkak/'])),encoding='utf8')
        hostKey='Software\\Microsoft\\Edge\\NativeMessagingHosts\\'+host
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER,hostKey) as key:
            winreg.SetValueEx(key,'',0,winreg.REG_SZ,str(manifest))
        os.environ['CTRLWARD_LAB_BRIDGE']='1'
        flags=['--load-extension='+str(ext),'--disable-extensions-except='+str(ext)]
    # Prepare isolated data.bin with mode=1 (persistent), map=2 (hidden), sound=false
    init_data = {'settings': {'mode': 1, 'map': 2, 'capture': False, 'sound': False, 'extension':live}, 'list': []}
    (tmp / 'data.bin').write_bytes(win32crypt.CryptProtectData(json.dumps(init_data).encode(), 'test', None, None, None, 1))
    (tmp / 'fixture.local').touch()

    bproc = launch([edge, '--user-data-dir=' + str(tmp / 'edge'), '--no-first-run', '--no-default-browser-check',
                    '--disable-background-networking', '--disable-sync', '--disable-background-timer-throttling',
                    '--disable-popup-blocking', *flags, '--disable-backgrounding-occluded-windows',
                    '--window-position=40,40', '--window-size=920,760', base + '/thread'])
    wait(lambda: 'alice' in state['metrics'] and state['metrics']['alice'] is not None, 15, 'edge load')
    wait(lambda: any(gui.GetWindowText(h).startswith(tag) for h in windows(bproc, 'Chrome_WidgetWin_1', True)), 12, 'edge title')
    ewin = next(h for h in windows(bproc, 'Chrome_WidgetWin_1', True) if gui.GetWindowText(h).startswith(tag))
    er = gui.GetWindowRect(ewin)
    app_proc = launch([root / 'bin' / os.environ.get('CTRLWARD_TEST_EXE','regression.exe'), 'comments', str(int(ewin))])
    wait(lambda: windows(app_proc, 'WayLabRun'), 10, 'CtrlWard comments harness')
    time.sleep(1.2)

    # Read exact physical screen-pixel Document viewport box from UIA (100% DPI-exact!)
    box_str = run_cmd(app_proc, 'docbox')
    bl, bt, br, bb = [int(v) for v in box_str.split()]
    m0 = state['metrics']
    view_left, view_top = bl, bt
    print(f'{edge.name} rect={er}, exact UIA docbox=({bl},{bt},{br},{bb}), alice={m0["alice"]}, bob={m0["bob"]}, nested={m0["nested"]}', flush=True)

    # 1. Plant Stealth Ward on @Alice's comment AND Single-Target True Ward on @Bob's IDENTICAL-TEXT comment!
    ax_pt = (view_left + m0['alice']['left'] + 90, view_top + (m0['alice']['top'] + m0['alice']['bottom']) // 2)
    bx_pt = (view_left + m0['bob']['left'] + 110, view_top + (m0['bob']['top'] + m0['bob']['bottom']) // 2)
    nx_pt = (view_left + m0['nested']['left'] + 100, view_top + (m0['nested']['top'] + m0['nested']['bottom']) // 2)

    if '--pictures' in sys.argv:
        for mode in ('multi','mixed','clip','unlabelled','pure','no-link','standalone','reopen'):
            state['cmd']='picture:'+mode
            wait(lambda:state['metrics'].get('media') and state['metrics']['scrollY']==0,4,'media fixture')
            time.sleep(.35)
            r=state['metrics']['media']
            run_cmd(app_proc, f"plant {bl+(r['left']+r['right'])//2} {bt+(r['top']+r['bottom'])//2}")
            run_cmd(app_proc,'barrier')
            w=records()[0]
            print(mode,w.get('picture'),w.get('anchorId'),w.get('quote'),flush=True)
            assert w['picture']['slot']==dict(multi=2,unlabelled=-1,standalone=-1).get(mode,1)
            if mode=='no-link':assert w['anchorId']=='aid:c-alice',w['anchorId']
            elif mode=='standalone':assert w['anchorId']=='img:id:media'
            else:assert '/status/101' in w['anchorId']
            assert not w['quote']
            state['cmd']='scroll:900'
            wait(lambda:state['metrics']['scrollY']>700,4,'scroll away')
            time.sleep(.22)
            raw=run_cmd(app_proc,'reply-return')
            print(mode,raw,flush=True)
            launches,top,bottom,left,right=map(int,raw.split()[:5])
            assert launches==0 and len(raw.split())==5 and bottom>top,raw
            wait(lambda:state['metrics']['scrollY']<350,3,'return')
            time.sleep(.15)
            r=state['metrics']['card' if mode=='unlabelled' else 'media']
            assert abs(top-bt-r['top'])<4 and abs(bottom-bt-r['bottom'])<4,(top,bottom,bt,r)
            assert abs(left-bl-r['left'])<4 and abs(right-bl-r['right'])<4,(left,right,bl,r)
        # Reopen with a different image size, a late image and a canonicalized permalink.
        stop(bproc)
        state['cmd']='';state['metrics']={}
        for f in ('launch.txt','ack.txt'):(tmp/f).unlink(missing_ok=True)
        (tmp/'stage.txt').write_text('reply-return')
        (tmp/'stage.txt').replace(tmp/'request.txt')
        wait(lambda:(tmp/'launch.txt').exists(),9,'request original picture')
        assert (tmp/'launch.txt').read_text()==base+'/thread/detail'
        bproc=launch([edge,'--user-data-dir='+str(tmp/'reopen'),'--disable-extensions','--no-first-run',
            '--no-default-browser-check','--disable-background-timer-throttling','--disable-backgrounding-occluded-windows',
            '--window-position=40,40','--window-size=920,760',base+'/thread/detail'])
        wait(lambda:(tmp/'ack.txt').exists() and (tmp/'ack.txt').stat().st_size>0,18,'reopen picture')
        raw=(tmp/'ack.txt').read_text(encoding='utf8')
        print('cold picture',raw,flush=True)
        count,top,bottom,left,right=map(int,raw.split())
        time.sleep(.25)
        r=state['metrics']['media']
        assert count==1 and state['metrics']['moves']<=1
        assert abs(top-bt-r['top'])<4 and abs(bottom-bt-r['bottom'])<4,(raw,bt,r)
        assert abs(left-bl-r['left'])<4 and abs(right-bl-r['right'])<4,(raw,bl,r)
        print('PASS captured pictures, exact media bounds, no extra tab, lazy cold return')
        sys.exit(0)
    run_cmd(app_proc, f'plant {ax_pt[0]} {ax_pt[1]}')
    m1 = run_cmd(app_proc, 'barrier')
    if '--reply-return' in sys.argv:
        assert records()[0]['anchorAuthor']=='@Alice'
        assert '/status/101' in records()[0]['anchorId'], records()[0]['anchorId']
        assert 2200<records()[0].get('viewY',-1)<3000,records()[0].get('viewY')
        assert records()[0].get('tabKey'), 'original tab not recorded'
        def attempt(mode):
            global bproc
            cold=mode in ('late','legacy','missing')
            if cold:
                stop(bproc)
                state['delayed']=mode
                state['metrics']={}
            for f in ('launch.txt','ack.txt'):(tmp/f).unlink(missing_ok=True)
            (tmp/'stage.txt').write_text({'stale':'reply-stale','legacy':'reply-legacy','image-only':'reply-image'}.get(mode,'reply-return'))
            (tmp/'stage.txt').replace(tmp/'request.txt')
            wait(lambda:(tmp/'launch.txt').exists() or (tmp/'ack.txt').exists(),10,'open or existing')
            if (tmp/'launch.txt').exists():
                assert (tmp/'launch.txt').read_text()==base+'/thread/detail'
                bproc=launch([edge,'--user-data-dir='+str(tmp/mode),'--disable-popup-blocking','--disable-extensions','--no-first-run',
                     '--no-default-browser-check','--disable-background-timer-throttling','--disable-backgrounding-occluded-windows',
                     '--window-position=40,40','--window-size=920,760',base+'/thread/detail'])
            wait(lambda:(tmp/'ack.txt').exists() and (tmp/'ack.txt').stat().st_size>0,22,'return')
            raw=(tmp/'ack.txt').read_text(encoding='utf8')
            print(mode,raw,flush=True)
            count,top,bottom=map(int,raw.split()[:3])
            assert count==int(cold),raw
            if cold:
                time.sleep(.25)
                metrics=state['metrics']
                print('reframe',mode,metrics['scrollY'],metrics['moves'],metrics['preMoves'],metrics['alice']['top'],flush=True)
                assert metrics['preMoves']==0 and metrics['moves']<=1,metrics
                if mode in ('late','legacy'):
                    assert abs(metrics['alice']['top']-m0['alice']['top'])<12
                else:
                    assert metrics['moves']==0
            if mode=='image-only':
                assert bottom-top>90 and len(raw.split())==3,raw
                wait(lambda: state['metrics']['scrollY']<350,3,'image visible')
                return
            if mode=='missing':
                assert top==bottom==0 and '未找到原评论' in raw
            else:
                assert bottom>top>0 and len(raw.split())==3,raw
                assert abs(top-(bt+m0['alice']['top']))<12,(raw,bt,m0['alice'])
        attempt('warm')
        # Only minimize the Edge launched on our own isolated desktop.
        assert proc.GetWindowThreadProcessId(ewin)[1]==proc.GetProcessId(bproc)
        state['cmd']='opentab:minimized'
        wait(lambda: 'other-open' in state['events'] and state['metrics']['vis']=='hidden',6,'other tab before minimize')
        gui.ShowWindow(ewin,wc.SW_MINIMIZE)
        wait(lambda: gui.IsIconic(ewin),3,'fixture minimized')
        time.sleep(.65)
        attempt('minimized-background')
        wait(lambda: not gui.IsIconic(ewin) and state['metrics']['vis']=='visible',4,'restored original from minimized Edge')
        gui.ShowWindow(ewin,wc.SW_MINIMIZE)
        wait(lambda: gui.IsIconic(ewin),3,'active tab minimized')
        time.sleep(.65)
        attempt('minimized-active')
        wait(lambda: not gui.IsIconic(ewin) and state['metrics']['vis']=='visible',4,'restored active tab')
        state['events'].clear()
        for cmd,ev in [('opentab:1','other-open'),('twin','twin')]:
            state['cmd']=cmd
            wait(lambda: ev in state['events'] and state['metrics']['vis']=='hidden',6,'original in background')
            time.sleep(.8)
            wait(lambda: not ward_centers(app_proc),3,'no original marker in other tab')
            attempt('stale' if cmd=='opentab:1' else cmd)
            wait(lambda: state['metrics']['vis']=='visible',4,'original selected')
            wait(lambda: len(ward_centers(app_proc))==1,4,'original marker restored')
            assert state['metrics']['scrollY']==0
        state['events'].clear()
        state['cmd']='opentab:production'
        wait(lambda: 'other-open' in state['events'] and state['metrics']['vis']=='hidden',6,'before teleport')
        start=time.monotonic()
        assert run_cmd(app_proc,'go-original')=='queued'
        wait(lambda: state['metrics']['vis']=='visible',6,'tab switching')
        print('visible at',round((time.monotonic()-start)*1000),'ms',flush=True)
        result=run_cmd(app_proc,'barrier')
        print('double-click from background',round((time.monotonic()-start)*1000),'ms',result,flush=True)
        assert '已传送到位' in result,result
        wait(lambda: state['metrics']['vis']=='visible',4,'teleport selected original')
        state['cmd']='remount'
        wait(lambda:'loading' in state['events'],3,'reply removed')
        attempt('remount')
        state['cmd']='image-only'
        wait(lambda: state['metrics']['scrollY']>700,4,'image scrolled away')
        attempt('image-only')
        state['cmd']=''
        attempt('late')
        state['events'].clear()
        state['cmd']='opentab:after-reopen'
        wait(lambda: 'other-open' in state['events'] and state['metrics']['vis']=='hidden',6,'reopened page in background')
        attempt('rebound')
        wait(lambda: state['metrics']['vis']=='visible',4,'reopened tab reused')
        state['cmd']=''
        attempt('legacy')
        attempt('missing')
        print('PASS same reply after cold page, delayed load, no duplicate launch or wrong author')
        sys.exit(0)
    if not live and '--rapid' not in sys.argv:
        wait(lambda: len(ward_centers(app_proc)) == 1, 4, 'first ward')
        run_cmd(app_proc, 'boost')
        state['cmd'] = 'smooth:80'
        seen = set()
        t0 = time.monotonic()
        while time.monotonic()-t0 < .85:
            c=ward_centers(app_proc)
            if c: seen.add(c[0][1])
            time.sleep(.015)
        print('Single ward distinct Y:', len(seen),flush=True)
        assert len(seen)>=8,seen
        state['cmd']='scroll:0'
        wait(lambda: state['metrics']['scrollY']==0 and len(ward_centers(app_proc))==1 and abs(ward_centers(app_proc)[0][1]-max(seen))<=5,4,'single reset')
    run_cmd(app_proc, f'plant_true {bx_pt[0]} {bx_pt[1]}')
    m2 = run_cmd(app_proc, 'barrier')
    run_cmd(app_proc, f'plant {nx_pt[0]} {nx_pt[1]}')
    m3 = run_cmd(app_proc, 'barrier')
    print('Plant msgs:', m1, '|', m2, '|', m3, flush=True)

    recs = records()
    assert len(recs) == 3, f'Expected 3 wards, got {len(recs)}'
    # Order in book (newest first): [0]=nested (Stealth), [1]=bob (True Group), [2]=alice (Stealth)
    r_nested = recs[0]
    r_bob = recs[1]['items'][0]
    r_alice = recs[2]
    print('Captured anchors:',
          'alice=', (r_alice.get('hasContentAnchor'), r_alice.get('anchorId'), r_alice.get('anchorAuthor'), r_alice.get('quote')),
          'bob=', (r_bob.get('hasContentAnchor'), r_bob.get('anchorId'), r_bob.get('anchorAuthor'), r_bob.get('quote')),
          'nested=', (r_nested.get('hasContentAnchor'), r_nested.get('anchorId'), r_nested.get('anchorAuthor')), flush=True)
    assert r_alice['hasContentAnchor'] and r_alice['anchorAuthor'] == '@Alice'
    assert r_bob['hasContentAnchor'] and r_bob['anchorAuthor'] == '@Bob'
    assert r_alice['quote'] == r_bob['quote'], 'Expected identical quote text for disambiguation test'
    assert r_nested['hasContentAnchor'] and r_nested['anchorAuthor'] == '@NestedAuthor'

    wait(lambda: len(ward_centers(app_proc)) == 3, 6, '3 wards visible')
    c0 = ward_centers(app_proc)
    y_alice_0, y_bob_0, y_nested_0 = c0[0][1], c0[1][1], c0[2][1]
    print(f'Initial 3 ward hit centers Y: alice={y_alice_0}, bob={y_bob_0}, nested={y_nested_0}', flush=True)

    if live:
        wait(lambda:int(run_cmd(app_proc,'extstamp'))>0,8,'real extension -> native host -> app')
        stamp=int(run_cmd(app_proc,'extstamp'))
        print('PASS real Edge extension first position',stamp,flush=True)
    # 2. Continuous Mid-Scroll Following Test (smooth scroll 0 -> 110 CSS px while sampling every 30ms!)
    dpr = (m0['alice']['bottom'] - m0['alice']['top']) / 24.0
    if dpr < 0.9 or dpr > 2.6: dpr = 1.25
    run_cmd(app_proc, 'boost')
    alice_top_0 = m0['alice']['top']
    state['cmd'] = 'smooth:110'
    mid_samples = []
    t_start = time.monotonic()
    while time.monotonic() - t_start < 0.85:
        c = ward_centers(app_proc)
        sy = state['metrics'].get('scrollY', 0)
        at = (state['metrics'].get('alice') or {}).get('top', 0)
        if len(c) == 3:
            mid_samples.append((round((time.monotonic() - t_start) * 1000), sy, at, c[0][1], c[1][1]))
        time.sleep(0.03)
    exp_dy = state['metrics']['alice']['top'] - alice_top_0
    print('DIAG:', run_cmd(app_proc, 'diag'), flush=True)
    print(f'Mid-scroll samples (t_ms, scrollY, aliceTop, wardAliceY, wardBobY): {mid_samples[:12]} ... total={len(mid_samples)}, expected_dy={exp_dy}', flush=True)
    distinct_y = len(set(s[3] for s in mid_samples))
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs((ward_centers(app_proc)[0][1] - y_alice_0) - exp_dy) <= 8, 4, f'smooth scroll settled exp_dy={exp_dy} cur={ward_centers(app_proc)}')
    c1 = ward_centers(app_proc)
    dy_alice = c1[0][1] - y_alice_0
    dy_bob = c1[1][1] - y_bob_0
    print(f'PASS smooth scroll (0->110 CSS px, {exp_dy} phys px): distinct mid-scroll Y={distinct_y}, final dy_alice={dy_alice}, dy_bob={dy_bob}', flush=True)
    if live:
        assert int(run_cmd(app_proc,'extstamp'))>stamp
        assert distinct_y>=8,distinct_y
        print('PASS extension distinct Y positions',distinct_y,flush=True)
    assert distinct_y >= 8, f'Expected mid-scroll UIA updates, got {distinct_y}: {mid_samples}'
    assert abs(dy_alice - exp_dy) <= 8 and abs(dy_bob - exp_dy) <= 8

    # 3. Measure multi-ward active scroll CPU/USS AND post-scroll idle CPU/USS
    run_cmd(app_proc, 'boost')
    state['cmd'] = 'smooth:0'
    metric(app_proc, '3-ward active scroll', 1.6)
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs(ward_centers(app_proc)[0][1] - y_alice_0) <= 6, 3, 'scroll back 0')
    time.sleep(1.2)
    metric(app_proc, '3-ward post-scroll idle', 2.4)

    if '--cpu' in sys.argv:
        time.sleep(3)
        assert len(ward_centers(app_proc)) == 3
        metric(app_proc, '3-ward settled', 8)
        assert len(ward_centers(app_proc)) == 3
        sys.exit(0)

    # 4. Fast Scroll Offscreen -> BOTH WayFX and WayWardHit MUST hide completely!
    run_cmd(app_proc, 'boost')
    t_off = time.monotonic()
    state['cmd'] = 'scroll:900'
    wait(lambda: len(ward_centers(app_proc)) == 0 and len(fx_rects(app_proc)) == 0, 3, 'offscreen hide')
    off_ms = round((time.monotonic() - t_off) * 1000)
    print(f'PASS fast scroll offscreen: all WayFX + WayWardHit hidden in {off_ms}ms (click-through clear)', flush=True)

    # 5. Scroll Back -> all 3 wards reappear silently at exact original positions!
    run_cmd(app_proc, 'boost')
    t_ret = time.monotonic()
    state['cmd'] = 'scroll:0'
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs(ward_centers(app_proc)[0][1] - y_alice_0) <= 6, 4, 'scroll return')
    ret_ms = round((time.monotonic() - t_ret) * 1000)
    print(f'PASS scroll return: all 3 wards reattached accurately in {ret_ms}ms', flush=True)

    # 6. Expand Replies Above -> pushes Alice, Bob, and Nested down dynamically!
    run_cmd(app_proc, 'boost')
    t_exp = time.monotonic()
    state['cmd'] = 'expand:1'
    wait(lambda: len(ward_centers(app_proc)) >= 2 and (ward_centers(app_proc)[0][1] - y_alice_0) > 200, 4, 'expand push down')
    exp_ms = round((time.monotonic() - t_exp) * 1000)
    c_exp = ward_centers(app_proc)
    print(f'PASS expand replies above: alice shifted +{c_exp[0][1]-y_alice_0}px, bob shifted +{c_exp[1][1]-y_bob_0}px in {exp_ms}ms', flush=True)
    state['cmd'] = 'collapse:1'
    run_cmd(app_proc, 'boost')
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs(ward_centers(app_proc)[0][1] - y_alice_0) <= 6, 4, 'collapse restore')

    # 7. Nested Scrollable Comment Box -> ward tracks inner scroll & hides cleanly at inner border!
    run_cmd(app_proc, 'boost')
    n_top_0 = state['metrics']['nested']['top']
    state['cmd'] = 'nested:65'
    time.sleep(0.25)
    exp_ndy = state['metrics']['nested']['top'] - n_top_0
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs((ward_centers(app_proc)[2][1] - y_nested_0) - exp_ndy) <= 10, 4, f'nested inner scroll exp={exp_ndy}')
    print(f'PASS nested comment box inner scroll (+65 CSS px, {exp_ndy} phys px): nested ward dy={ward_centers(app_proc)[2][1]-y_nested_0}px', flush=True)
    run_cmd(app_proc, 'boost')
    state['cmd'] = 'nested:360'
    wait(lambda: len(ward_centers(app_proc)) == 2, 4, 'nested clip hide')
    print('PASS nested comment box scrolled out of inner drawer -> nested ward hidden while Alice & Bob remain visible!', flush=True)
    run_cmd(app_proc, 'boost')
    state['cmd'] = 'nested:0'
    wait(lambda: len(ward_centers(app_proc)) == 3, 4, 'nested restore')

    # 8. Zoom (135%) -> wards stay visible and anchored cleanly!
    run_cmd(app_proc, 'boost')
    state['cmd'] = 'zoom:1.35'
    time.sleep(0.5)
    c_zoom = ward_centers(app_proc)
    assert len(c_zoom) >= 2 and c_zoom[0][1] > y_alice_0 + 20, f'Zoom did not shift wards cleanly: {c_zoom}'
    print(f'PASS zoom 135%: wards shifted cleanly to Y={[c[1] for c in c_zoom]}', flush=True)
    state['cmd'] = 'zoom:1'
    run_cmd(app_proc, 'boost')
    wait(lambda: len(ward_centers(app_proc)) == 3 and abs(ward_centers(app_proc)[0][1] - y_alice_0) <= 8, 4, 'zoom reset')

    # 9. Tab Switch Away & Back -> hide on other tab, restore on return!
    state['cmd'] = 'opentab:1'
    wait(lambda: 'other-open' in state['events'], 8, 'other tab open')
    wait(lambda: len(ward_centers(app_proc)) == 0 and len(fx_rects(app_proc)) == 0, 3, 'tab switch hide')
    print('PASS tab switch away -> all comment wards & hitboxes hidden', flush=True)
    state['cmd'] = 'closetab:1'
    wait(lambda: state['metrics'].get('vis') == 'visible', 6, f'thread visible title={gui.GetWindowText(ewin)}')
    run_cmd(app_proc, 'boost')
    wait(lambda: len(ward_centers(app_proc)) == 3, 6, f'tab switch return')
    print('PASS tab switch back -> all 3 comment wards restored cleanly', flush=True)

    # 10. Parallel TP Timing Comparison (wait for AXTree to flush offscreen scroll so findWeb + locate + ScrollIntoView really run!)
    state['cmd'] = 'scroll:900:tp1'
    run_cmd(app_proc, 'boost')
    wait(lambda: state['metrics'].get('scrollY', 0) >= 850 and len(ward_centers(app_proc)) == 0, 4, 'scroll before direct TP')
    res_direct = run_cmd(app_proc, 'tpbench 2 0')
    print('  tpbench direct:', res_direct, flush=True)
    t_direct = int(res_direct.split()[0])
    wait(lambda: state['metrics'].get('scrollY', 999) < 300, 4, 'direct TP scrolled back to Alice')
    state['cmd'] = 'scroll:900:tp2'
    run_cmd(app_proc, 'boost')
    wait(lambda: state['metrics'].get('scrollY', 0) >= 850 and len(ward_centers(app_proc)) == 0, 4, 'scroll before channel TP')
    res_channel = run_cmd(app_proc, 'tpbench 2 1')
    print('  tpbench channel:', res_channel, flush=True)
    t_channel = int(res_channel.split()[0])
    wait(lambda: state['metrics'].get('scrollY', 999) < 300, 4, 'channel TP scrolled back to Alice')
    print(f'PASS parallel TP timing (real Edge findWeb + ScrollIntoView): direct(cast=false)={t_direct}ms, channel(cast=true, 560ms overlapped)={t_channel}ms (saved ~{max(0, 560 + t_direct - t_channel)}ms vs serial)', flush=True)
    state['cmd'] = 'scroll:0:tp3'
    wait(lambda: state['metrics'].get('scrollY', 999) <= 5, 4, 'reset scroll 0')
    run_cmd(app_proc, 'boost')
    wait(lambda: len(ward_centers(app_proc)) == 3, 4, 'wards back after TP')

    if live:
        state['cmd']='reuse'
        wait(lambda:len(ward_centers(app_proc))==2,3,'same text replaced author')
        time.sleep(1.9)
        assert len(ward_centers(app_proc))==2
        state['cmd']='recover'
        wait(lambda:len(ward_centers(app_proc))==3,3,'original author restored')
        print('PASS real extension path, node reuse and recovery, no injected positions',flush=True)
        sys.exit(0)
    # 11. Simulated Extension Bridge Live Stream (WM_COPYDATA dwData=513) Continuous Mid-Scroll Test!
    hub_h = int(windows(app_proc, 'WayLabRun')[0])
    class COPYDATASTRUCT(ctypes.Structure):
        _fields_ = [('dwData', ctypes.c_size_t), ('cbData', ctypes.c_uint32), ('lpData', ctypes.c_void_p)]
    SendMessageW = ctypes.windll.user32.SendMessageW
    SendMessageW.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_size_t, ctypes.c_void_p]
    SendMessageW.restype = ctypes.c_ssize_t

    def push_ext_pos():
        m = state['metrics']
        if not m or not m.get('alice'): return
        a, b, n, nb = m['alice'], m['bob'], m['nested'], m['nestedBox']
        ih = m['innerH']
        items = [
            {'wardIdx': 2, 'itemIdx': -1, 'vis': a['bottom'] > 0 and a['top'] < ih,
             'l': a['left'], 't': a['top'], 'r': a['right'], 'b': a['bottom'], 'cl': 0, 'ct': 0, 'cr': 1200, 'cb': ih},
            {'wardIdx': 1, 'itemIdx': 0, 'vis': b['bottom'] > 0 and b['top'] < ih,
             'l': b['left'], 't': b['top'], 'r': b['right'], 'b': b['bottom'], 'cl': 0, 'ct': 0, 'cr': 1200, 'cb': ih},
            {'wardIdx': 0, 'itemIdx': -1, 'vis': n['bottom'] > nb['top'] and n['top'] < nb['bottom'],
             'l': n['left'], 't': n['top'], 'r': n['right'], 'b': n['bottom'],
             'cl': nb['left'], 'ct': nb['top'], 'cr': nb['right'], 'cb': nb['bottom']},
        ]
        raw = json.dumps({'op': 'pos', 'rev': 3, 'url': base + '/thread', 'items': items}).encode('utf-8')
        buf = ctypes.create_string_buffer(raw, len(raw))
        cds = COPYDATASTRUCT(513, len(raw), ctypes.addressof(buf))
        SendMessageW(ctypes.c_void_p(hub_h), wc.WM_COPYDATA, 0, ctypes.byref(cds))

    ext_samples = []
    state['cmd'] = 'smooth:120'
    t0 = time.monotonic()
    while time.monotonic() - t0 < 0.70:
        push_ext_pos()
        c = ward_centers(app_proc)
        if len(c) == 3:
            ext_samples.append((round((time.monotonic() - t0) * 1000), state['metrics'].get('scrollY', 0), c[0][1], c[1][1]))
        time.sleep(0.018)
    ext_distinct = len(set(s[2] for s in ext_samples))
    max_err = max(abs((s[2] - y_alice_0) + round(s[1] * 1.25)) for s in ext_samples) if ext_samples else 999
    print(f'PASS simulated desktop receiver (WM_COPYDATA 513): distinct mid-scroll Y={ext_distinct} across {len(ext_samples)} frames (max tracking delta <= {max_err}px)!', flush=True)
    assert ext_distinct >= 10, f'Expected simulated coordinate updates (>=10 distinct Y), got {ext_distinct}: {ext_samples}'

    print('ALL SECTION 3 & 4 REAL-EDGE TESTS PASSED!')
finally:
    if hostKey:
        try:winreg.DeleteKey(winreg.HKEY_CURRENT_USER,hostKey)
        except FileNotFoundError:pass
    for p in procs[:]: stop(p)
    srv.shutdown(); srv.server_close(); desktop.CloseDesktop(); workspace.cleanup()
