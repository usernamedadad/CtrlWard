"""Exercise the updater with two isolated per-user WiX packages. Run from the repo after building upgrade_runner.cpp."""
from pathlib import Path
import os, subprocess as sp, uuid, time, zipfile, hashlib, json, ctypes, sys
import win32gui, win32process, win32crypt, psutil

root=Path(__file__).resolve().parents[1]
os.chdir(root)
run=uuid.uuid4().hex[:10]
name='CtrlWardUpgradeTest'+run
work=root/'bin'/name
work.mkdir()
target=Path(os.environ['LOCALAPPDATA'])/'Programs'/name/'CtrlWard.exe'
assert not target.parent.exists()
print(work,flush=True)
guid=lambda:str(uuid.uuid4()).upper()
up,component=guid(),guid()
wix=root/'bin/sdk/wix'
runner=root/'bin/upgrade-run.exe'
assert runner.exists()
msiexec=Path(os.environ['WINDIR'])/'System32/msiexec.exe'
versions=['1.0.2','1.0.3']
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
packs=[]
hashes=[]
for ver in versions:
    stage=work/ver
    stage.mkdir()
    archive=root/'dist'/('v'+ver)/'CtrlWard-portable.zip'
    assert sha(archive).upper()+'  '+archive.name in archive.with_name('SHA256.txt').read_text('ascii').splitlines()
    with zipfile.ZipFile(archive) as z:z.extractall(stage)
    hashes.append(sha(stage/'CtrlWard.exe'))
    xml=(root/'scripts/setup.wxs').read_text('utf8')
    if (stage/'README.zh-CN.md').exists():xml=xml.replace('README.en.md','README.zh-CN.md')
    import re
    xml=re.sub('Version="[0-9]+[.][0-9]+[.][0-9]+"','Version="'+ver+'"',xml,count=1)
    xml=xml.replace('21325850-69E6-4129-8EB7-8ED89E019178',up).replace('A5B196EB-9C36-46C9-99D2-BF7056C9C24F',component)
    xml=xml.replace('Name="CtrlWard"','Name="'+name+'"').replace('Software\\CtrlWard','Software\\'+name)
    xml='\n'.join(line for line in xml.splitlines() if '<Shortcut ' not in line)
    assert up in xml and component in xml and 'Id="INSTALLDIR" Name="'+name+'"' in xml and 'Key="Software\\'+name+'"' in xml
    src=work/(ver+'.wxs');src.write_text(xml,encoding='utf8')
    obj=src.with_suffix('.wixobj');msi=src.with_suffix('.msi')
    sp.run([wix/'candle.exe','-nologo','-arch','x64','-dStageDir='+str(stage),'-out',obj,src],check=True)
    sp.run([wix/'light.exe','-nologo','-sval','-spdb','-out',msi,obj],check=True)
    packs.append(msi)
def install(mode,pkg,log):
    return sp.call([msiexec,mode,pkg,'/qn','/norestart','/L*v',work/log])
def wait(f,limit=180):
    end=time.monotonic()+limit
    while time.monotonic()<end:
        value=f()
        if value:return value
        time.sleep(.07)
    raise RuntimeError('Timeout: '+str(f))
def hubs():
    found=[]
    def visit(h,_):
        if win32gui.GetClassName(h)=='WayLabRun':
            pid=win32process.GetWindowThreadProcessId(h)[1]
            if Path(psutil.Process(pid).exe())==target:found.append((h,pid))
    win32gui.EnumWindows(visit,0)
    return found
def stop():
    for h,pid in hubs():
        p=psutil.Process(pid)
        win32gui.PostMessage(h,0x12,0,0)
        p.wait(90)
def gate():
    k=ctypes.windll.kernel32
    k.OpenMutexW.restype=ctypes.c_void_p
    h=k.OpenMutexW(0x100000,False,'Local\\CtrlWard.ApplyUpdate')
    if h:k.CloseHandle(ctypes.c_void_p(h))
    return bool(h)
assert not gate() and not win32gui.FindWindow('WayLabRun',None)
try:
    rc=install('/i',packs[0],'old.log')
    print('old install',rc,flush=True)
    assert rc==0 and sha(target)==hashes[0]
    data={'settings':{'capture':False,'sound':False,'map':2,'keys':[112,113,114,115,116,117],'mods':[1]*6},'list':[]}
    (work/'data.bin').write_bytes(win32crypt.CryptProtectData(json.dumps(data).encode(),'test',None,None,None,1))
    old=sp.Popen([target,'--lab'],cwd=work)
    wait(hubs)
    cmd=[runner,'--apply-update',str(old.pid),'msi',packs[1],target,versions[1]]
    helper=sp.Popen(cmd,cwd=work)
    wait(gate,60)
    second=sp.run(cmd,cwd=work,timeout=20)
    assert second.returncode==1618 and old.poll() is None and not (work/'install.log').exists()
    print('old running, duplicate rejected:',second.returncode,flush=True)
    stop()
    wait(lambda:(work/'install.log').exists(),120)
    if gate():
        third=sp.run(cmd,cwd=work,timeout=20)
        assert third.returncode==1618
        print('MSI active, duplicate rejected:',third.returncode,flush=True)
    rc=helper.wait(timeout=600)
    print('helper result',rc,flush=True)
    assert rc==0 and sha(target)==hashes[1]
    print("installed version matched, waiting for app window",flush=True)
    live=wait(hubs)
    assert len(live)==1 and live[0][1]!=old.pid
    log=(work/'install.log').read_bytes()
    assert b'MainEngineThread is returning 0' in log.replace(b'\0',b'')
    print('PASS 1.0.2 -> 1.0.3, new PID',live[0][1], 'SHA256',hashes[1],flush=True)
finally:
    if not gate():
        stop()
        for pkg in reversed(packs):
            if not target.exists():break
            print('cleanup',pkg.name,install('/x',pkg,pkg.name+'.remove.log'),flush=True)
        assert not target.exists()
