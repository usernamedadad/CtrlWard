"""Observe capability counts on fresh client home screens only.
No clipboard, message sending, sharing, login, text logging, or desktop switching.
"""
import win32api, pathlib, subprocess, os, uuid, time, tempfile, msvcrt, psutil
import win32job as jobs,win32process as proc,win32service as svc,win32event,win32con as wc
root=pathlib.Path(__file__).resolve().parents[1]
def inspect(path):
    if not path.is_file() or any(p.info.get('name')==path.name for p in psutil.process_iter(['name'])):
        print(path.name,'absent or active, skipped');return
    tag='WardClients-'+uuid.uuid4().hex[:10]
    desk=svc.CreateDesktop(tag,0,0x1ff,None)
    with tempfile.TemporaryDirectory(prefix='CtrlWardClient-',ignore_cleanup_errors=True) as work:
        tmp=pathlib.Path(work)
        env=os.environ.copy()
        for field in ('APPDATA','LOCALAPPDATA','TEMP','TMP'):
            (tmp/field).mkdir()
            env[field]=str(tmp/field)
        job=jobs.CreateJobObject(None,tag)
        cls=jobs.JobObjectExtendedLimitInformation
        conf=jobs.QueryInformationJobObject(job,cls)
        conf['BasicLimitInformation']['LimitFlags']|=jobs.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        jobs.SetInformationJobObject(job,cls,conf)
        def launch(args,log=None):
            si=proc.STARTUPINFO()
            si.lpDesktop=tag
            if log:
                si.dwFlags=wc.STARTF_USESTDHANDLES
                si.hStdOutput=si.hStdError=msvcrt.get_osfhandle(log.fileno())
                os.set_handle_inheritable(si.hStdOutput,True)
            ph,th,_,_=proc.CreateProcess(None,subprocess.list2cmdline([str(a) for a in args]),None,None,
                        bool(log),wc.CREATE_NO_WINDOW|wc.CREATE_SUSPENDED,env,work,si)
            try:jobs.AssignProcessToJobObject(job,ph)
            except Exception:
                win32api.TerminateProcess(ph,1);raise
            proc.ResumeThread(th)
            return ph
        try:
            print(path.name,'home screen',flush=True)
            p=launch([path,'--user-data-dir='+str(tmp/'profile'),'--mute-audio','--no-first-run','--force-renderer-accessibility','--disable-backgrounding-occluded-windows','--disable-renderer-backgrounding'])
            time.sleep(8)
            with (tmp/'warm.txt').open('wb') as out:
                warm=launch([root/'bin/probe_ui.exe','inspect'],out)
                win32event.WaitForSingleObject(warm,8000)
            time.sleep(6)
            log=tmp/'capability.txt'
            with log.open('wb') as out:
                helper=launch([root/'bin/probe_ui.exe','inspect'],out)
                if win32event.WaitForSingleObject(helper,16000):raise TimeoutError(path.name)
            print(log.read_text() or 'no readable client window',flush=True)
        finally:
            job.Close()
            time.sleep(1)
            desk.CloseDesktop()
if __name__=='__main__':
    for path in [r'D:\APP\bilibili\哔哩哔哩.exe',r'C:\Program Files (x86)\ByteDance\douyin\douyin.exe']:
        inspect(pathlib.Path(path))
