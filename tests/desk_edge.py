from playwright.sync_api import sync_playwright
import pathlib,os
P=pathlib.Path
os.chdir(P(__file__).resolve().parents[1])
assets={}
with sync_playwright() as pw:
 b=pw.chromium.launch(channel='msedge',headless=True)
 pg=b.new_page(viewport={'width':1040,'height':640})
 pg.on("pageerror",lambda e:print("ERR",e))
 pg.add_init_script("window.sent=[];window.chrome.webview={postMessage:m=>sent.push(m),addEventListener:(e,f)=>window.rx=d=>f({data:d})}")
 pg.goto(P('src/desk.html').resolve().as_uri())
 pg.evaluate("a=>rx({assets:a})",assets)
 pg.evaluate('''()=>{const list=['让网页记住上次阅读的位置','下一期视频有更新吗？','第 9 集 · 雨夜','研究资料整理.pdf','设计素材','项目现场'].map((name,i)=>({name,url:i===1?'https://x.com/test/status/111':'https://example.org/'+i,uid:'k'+i,kind:i,items:[],quote:i==1?'下一期视频有更新吗？':'',note:'',at:920,duration:1450,layout:[100,100,900,700],removed:0,created:Date.now()/1000-600,expires:i===5?0:Date.now()/1000+36000}));list[5].items=list.slice(0,2); window.data={list,settings:{theme:'dark',mode:1}};rx(data)}''')
 pg.set_viewport_size({'width':688,'height':445})
 pg.locator('.ward-row').first.dblclick(position={'x':85,'y':20})
 assert pg.evaluate("sent.filter(x=>x.op==='tp').map(x=>x.uid)")==['k5']
 pg.wait_for_timeout(300)
 assert not pg.evaluate('sheetOpen')
 pg.locator('.ward-row').first.click(position={'x':85,'y':20})
 pg.locator('#d-note').wait_for(timeout=1600)
 pg.locator('#d-note').fill('草稿不应丢失')
 pg.evaluate("()=>{data.list.unshift({...data.list[0],uid:'new'});rx(data)}")
 assert pg.locator('#d-note').input_value()=='草稿不应丢失'
 assert pg.evaluate('document.activeElement.id')=='d-note'
 assert not pg.evaluate("sent.some(x=>x.op==='edit')")
 pg.locator('#d-name').click()
 pg.keyboard.press('Escape')
 assert pg.evaluate("sent.filter(x=>x.op==='edit').at(-1).uid")=='k5'
 print('PASS single click, draft, position remap, Esc')
 pg.evaluate("()=>{data.list[2].removed=1;data.list[3].removed=1;rx(data);setNav('trash')}")
 pg.locator('#search').fill('雨夜')
 pg.locator('#emptyTrashBtn').click()
 pg.locator('#cancelDelete').click()
 assert not pg.evaluate("sent.some(x=>x.op==='batchDelete')")
 pg.locator('#emptyTrashBtn').click()
 pg.locator('#confirmDelete').click()
 assert pg.evaluate('sent.at(-1).uids')==['k2']
 print('PASS trash cancel and confirm filtered id')
 b.close()
if P('bin/release/CtrlWard.exe').exists():
 assert P('src/desk.html').read_bytes() in P('bin/release/CtrlWard.exe').read_bytes()
 print('PASS embedded workbench byte match')