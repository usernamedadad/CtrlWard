const {JSDOM,VirtualConsole}=require('../bin/ui-tests/node_modules/jsdom')
const fs=require('fs'),assert=require('assert/strict')
let receive,sent=[],errors=[],v=new VirtualConsole()
v.on('jsdomError',e=>{console.error(e.message);errors.push(e)})
let dom=new JSDOM(fs.readFileSync('src/desk.html','utf8'),{runScripts:'dangerously',virtualConsole:v,beforeParse(w){
 w.chrome={webview:{postMessage:m=>sent.push(m),addEventListener:(e,f)=>receive=f}}
 w.HTMLDialogElement.prototype.showModal=function(){this.open=true}
 w.HTMLDialogElement.prototype.close=function(){this.open=false}
}})
const win=dom.window,doc=win.document,q=s=>doc.querySelector(s),qa=s=>[...doc.querySelectorAll(s)]
const entry=i=>({
  name:i===0?'<script>Unsafe</script>':'Target '+i,
  url:'https://example.org/'+i,
  kind:i%5,
  items:[],
  quote:i===1?'这是一段用于定位的测试原文':'',
  note:'',
  at:52,
  duration:125,
  layout:[100,100,900,700],
  removed:0,
  created:Math.floor(Date.now()/1000)-600,
  expires:Math.floor(Date.now()/1000)+36000
})
let list=Array.from({length:6},(_,i)=>entry(i))
list[5]={...entry(5),kind:5,expires:0,items:[entry(0),entry(2)]}
list.push({...entry(6),kind:6,name:'main.cpp - VS Code',url:'C:\\Apps\\Code.exe',appName:'VS Code',quote:'windowTP()'})
let settings={
  hours:24,keys:[87,71,82,74,86,80],mods:[0,0,0,0,0,0],single:Array(6).fill(false),
  map:0,mapStyle:'glass',size:100,mode:0,cast:true,capture:true,shotDir:'',vfxOnly:false,skinAlpha:96,wardScale:100,
  sound:true,soundMode:'native',theme:'dark',greenPreset:'default',redPreset:'default',
  customSkins:[{id:'c1',name:'摇摆猫猫',file:'c1.gif',red:false}]
}
let customAssets={c1:'data:image/gif;base64,AA=='}
let refresh=()=>receive({data:{list,settings,customAssets,msg:'stale',shotDirResolved:'C:\\Users\\Test\\AppData\\Local\\CtrlWard\\shots'}})

assert.equal(sent[0].op,'ready')
receive({data:{assets:{appLogo:'data:image/png;base64,AA==',ward_default_green:'data:image/png;base64,AA==',control_fixed:'data:image/png;base64,AA=='}}})
refresh()
assert(q('#toast').hidden)
receive({data:{notice:'fresh'}})
assert(!q('#toast').hidden && q('#toast').textContent==='fresh')
refresh()
assert.equal(q('#toast').textContent,'fresh')

// Brand, Streamlined 6-item Sidebar nav, 3-icon toolbar above Pure-VFX bar, clear button ONLY when Pure-VFX is ON!
assert.equal(doc.title,'CtrlWard')
assert.equal(qa('.nav-btn').length,6)
assert.equal(qa('.tool-btn').length,3)
assert.equal(qa('select').length,0)
assert.equal(q('#clearScreenBtn'),null) // hidden when Pure-VFX is OFF even if mode===1!
settings.mode=1;refresh()
assert.equal(q('#clearScreenBtn'),null)
settings.mode=0;refresh()
q('#vfxToggle').click()
assert.equal(sent.at(-1).key,'vfxOnly')
assert.equal(sent.at(-1).value,true)
assert(q('#vfxToggle .mini-sw') && q('#vfxToggle').getAttribute('role')==='switch')
assert(q('#clearScreenBtn') && q('#clearScreenBtn').textContent.trim()==='清屏')
q('#clearScreenBtn').click()
assert.equal(sent.at(-1).op,'clearScreenWards')

// Clean grouped row list + XSS escaping
assert.equal(qa('.ward-row').length,7)
assert.match(q('#canvas').textContent,/Unsafe/)
assert(!q('#canvas script'))

// Unified multi-select works on BOTH True Wards and Stealth Wards -> batchTrash & combine!
q('#multiBtn').click()
qa('.ward-row')[0].click() // True Ward!
qa('.ward-row')[1].click() // Stealth Ward!
q('#batchTrashBtn').click()
assert.equal(sent.at(-1).op,'batchTrash')
assert.equal(sent.at(-1).ids.length,2)

// One-click clear scope on True Wards view
q('[data-nav="true"]').click()
q('#clearScopeBtn').click()
assert.equal(sent.at(-1).op,'batchTrash')
assert.equal(sent.at(-1).ids.length,1)

// One-click clear scope on Stealth Wards view
q('[data-nav="ward"]').click()
q('#clearScopeBtn').click()
assert.equal(sent.at(-1).op,'batchTrash')
assert.equal(sent.at(-1).ids.length,6)

// Multi-select combine Stealth Wards
q('[data-nav="all"]').click()
q('#multiBtn').click()
qa('.ward-row')[1].click();qa('.ward-row')[2].click()
q('#combineBtn').click()
assert.equal(sent.at(-1).op,'combine')

// Skins view: scale + alpha live in Headbar right (zero gray .fx-panel, zero duplicate stay toggle, zero 金克丝猴!)
q('[data-nav="skins"]').click()
assert.equal(q('#sheetWrap').hidden,true)
assert.equal(qa('select').length,0)
assert.equal(qa('.fx-panel').length,0)
assert.equal(q('[data-seg="stay"]'),null)
assert.doesNotMatch(q('#canvas').textContent,/隐藏模型/)
assert.doesNotMatch(q('#canvas').textContent,/金克丝猴/)
assert.doesNotMatch(q('#canvas').textContent,/灵魂莲华/)
assert.equal(qa('[data-skin="arcane"]').length,0)
assert.equal(qa('[data-skin="lotus"]').length,0)
assert.equal(qa('[data-skin-group="red"] .skin-card').length,12) // 11 built-in + 1 import = exact 4x3 grid!
assert(q('[data-skin-group="green"] [data-skin="notward"]'))
assert(q('[data-skin-group="green"] [data-skin="bush"]'))
assert(q('[data-skin-group="green"] [data-skin="gamerporo"]'))
assert(q('[data-skin-group="green"] [data-skin="pizza"]'))
assert(q('[data-skin-group="green"] [data-skin="penguin"]'))
assert(q('[data-skin-group="green"] [data-skin="hotdog"]'))
assert(q('[data-skin-group="green"] [data-skin="kkoma"]'))
assert(q('[data-skin-group="red"] [data-skin="notward"]'))
assert(q('[data-skin-group="red"] [data-skin="bush"]'))
assert(q('[data-skin-group="red"] [data-skin="pizza"]'))
assert(q('[data-skin-group="red"] [data-skin="penguin"]'))
assert(q('[data-skin-group="red"] [data-skin="hotdog"]'))
assert(q('[data-skin-group="red"] [data-skin="kkoma"]'))
q('[data-skin-group="green"] [data-skin="notward"]').click()
assert.equal(sent.some(m=>m.op==='preset'&&m.red===false&&m.preset==='notward'),true)
q('[data-skin-group="green"] [data-skin="pizza"]').click()
assert.equal(sent.some(m=>m.op==='preset'&&m.red===false&&m.preset==='pizza'),true)
q('[data-skin-group="red"] [data-skin="kkoma"]').click()
assert.equal(sent.some(m=>m.op==='preset'&&m.red===true&&m.preset==='kkoma'),true)
q('[data-skin-group="red"] [data-skin="bush"]').click()
assert.equal(sent.some(m=>m.op==='preset'&&m.red===true&&m.preset==='bush'),true)
qa('#headbar [data-seg="wardScale"] button')[2].click()
assert.equal(sent.at(-1).key,'wardScale')
assert.equal(sent.at(-1).value,130)
q('#alphaSlider').value='60';q('#alphaSlider').dispatchEvent(new win.Event('change'))
assert.equal(sent.at(-1).key,'skinAlpha')
assert.equal(sent.at(-1).value,60)

// Custom skin card equip & delete
q('[data-custom="c1"]').click()
assert.equal(sent.some(m=>m.op==='preset'&&m.red===false&&m.preset==='custom:c1'),true)
q('[data-custom="c1"] .skin-del').click()
assert.equal(sent.at(-1).op,'deleteSkin')

// Circular stay-mode orb toggles 常驻窗口 <-> 短暂显示 in 1 click!
assert(q('#stayOrbBtn'))
q('#stayOrbBtn').click()
assert.equal(sent.at(-1).key,'mode')
assert.equal(sent.at(-1).value,1)
assert(q('#stayOrbBtn').classList.contains('on'))
q('#stayOrbBtn').click()
assert.equal(sent.at(-1).key,'mode')
assert.equal(sent.at(-1).value,0)

// Clicking Settings gear enters Scheme A1 in-page Settings Mode (4 balanced tabs, NO modal popup, NO extension toggle!)
q('#settingsBtn').click()
assert.equal(sent.some(m=>m.op==='hidePreview'),true)
assert(q('#backWorkBtn'))
assert.equal(q('#stayOrbBtn'),null)
assert.equal(qa('[data-set-tab]').length,4)
assert.equal(qa('select').length,0)
assert.doesNotMatch(q('#canvas').textContent,/扫描/)
assert.doesNotMatch(q('#canvas').textContent,/纯特效模式/)
assert.doesNotMatch(q('#canvas').textContent,/浏览器扩展桥接/)

// Settings -> General tab: default stay mode + tpCast + screenshot dir
qa('[data-seg="mode"] button')[1].click()
assert.equal(sent.at(-1).key,'mode')
assert.equal(sent.at(-1).value,1)
qa('[data-seg="tpCast"] button')[1].click()
assert.equal(sent.at(-1).key,'cast')
assert.equal(sent.at(-1).value,false)
assert.match(q('#canvas').textContent,/CtrlWard\\shots/)
q('#pickShotDirBtn').click()
assert.equal(sent.at(-1).op,'pickShotDir')

// Settings -> Keys tab: all 6 keycaps directly visible with clear labels & ZERO <details> folding!
q('[data-set-tab="keys"]').click()
assert.equal(qa('details').length,0)
assert.equal(qa('.keycap').length,6)
assert.match(q('#canvas').textContent,/只记视频进度/)
assert.match(q('#canvas').textContent,/只记整页 \/ 目录/)
qa('[data-mod-idx="0"] button')[1].click() // switch Alt -> Ctrl+Alt
assert.equal(sent.at(-1).key,'mods')
assert.equal(sent.at(-1).value[0],1)
qa('[data-mod-idx="4"] button')[2].click() // 只记视频进度 -> 单键
assert.equal(sent.at(-1).key,'mods')
assert.equal(sent.at(-1).value[4],2)

// Settings -> Desktop & Sound tab: wardScale + alpha + map + sound + theme!
q('[data-set-tab="desktop"]').click()
assert(q('[data-seg="wardScale"]') && q('#setAlphaSlider') && q('[data-seg="map"]') && q('[data-seg="sound"]') && q('[data-seg="theme"]'))
qa('[data-seg="wardScale"] button')[0].click()
assert.equal(sent.at(-1).key,'wardScale')
assert.equal(sent.at(-1).value,75)
q('#setAlphaSlider').value='80';q('#setAlphaSlider').dispatchEvent(new win.Event('change'))
assert.equal(sent.at(-1).key,'skinAlpha')
assert.equal(sent.at(-1).value,80)

// Settings -> System tab: startup + fullscreen pause + openDataDir (NO browser extension!)
q('[data-set-tab="system"]').click()
assert.match(q('#canvas').textContent,/开机自启/)
assert.match(q('#legalNotice').textContent,/不在 MIT 许可范围内/)
assert.match(q('#legalNotice').textContent,/CtrlWard isn't endorsed by Riot Games/)
assert.match(q('#canvas').textContent,/全屏游戏自动暂停/)
assert.doesNotMatch(q('#canvas').textContent,/浏览器扩展桥接/)
q('#openDataDirBtn').click()
assert.equal(sent.at(-1).op,'openDataDir')

// Back button returns cleanly to previous workbench view (skins)
q('#backWorkBtn').click()
assert(q('#settingsBtn'))
assert(q('[data-skin-group="green"]'))

// Esc inside Settings Mode returns cleanly to previous view without closing Workbench
q('[data-nav="all"]').click()
q('#settingsBtn').click()
assert(q('#backWorkBtn'))
sent.length=0
doc.dispatchEvent(new win.KeyboardEvent('keydown',{key:'Escape'}))
assert(q('#settingsBtn'))
assert(!sent.some(m=>m.op==='close'))

// Theme toggle button flips body.light immediately & sends config
q('#themeBtn').click()
assert.equal(doc.body.classList.contains('light'),true)
assert.equal(sent.at(-1).key,'theme')
assert.equal(sent.at(-1).value,'light')

// Per-ward independent 桌面常驻 toggle inside detail sheet + selectWard IPC jump!
receive({data:{selectWard:2}})
assert.equal(q('#sheetWrap').hidden,false)
assert(q('#d-stay'))
q('#d-stay').click()
assert.equal(sent.at(-1).op,'setStay')
assert.equal(sent.at(-1).i,2)
assert.equal(sent.at(-1).stay,true)

// Trash: multi-select batchDelete + single permanent delete
list[0].removed=Math.floor(Date.now()/1000)
list[1].removed=Math.floor(Date.now()/1000)
refresh()
q('[data-nav="trash"]').click()
assert.equal(qa('.ward-row').length,2)
q('#multiBtn').click()
qa('.ward-row')[0].click()
q('#batchDelBtn').click()
q('#confirmDelete').click()
assert.equal(sent.at(-1).op,'batchDelete')
qa('.ward-row')[0].click()
assert.equal(q('#sheetWrap').hidden,false)
assert.match(q('#sheet').textContent,/彻底删除/)

// A pending insert must not redirect an open sheet or recycle another screenshot.
list=[{...entry(2),uid:'old',name:'clip',at:10,preview:true}];refresh()
receive({data:{selectWard:0}})
list.unshift({...list[0],uid:'new',at:20});refresh()
receive({data:{img:'AQID',i:0,uid:'old'}})
assert(q('#d-shot img').src.endsWith('AQID'))
q('#d-stay').click()
assert.equal(sent.at(-1).uid,'old');assert.equal(sent.at(-1).i,1)
sent.length=0;win.openSheet(0)
assert(!q('#d-shot img'));assert(sent.some(m=>m.op==='preview'&&m.uid==='new'))
receive({data:{uid:'new',img:''}})
assert.match(q('#d-shot').textContent,/不可用/)
const editor=q('#d-note')
editor.focus();editor.value='新增草稿';editor.dispatchEvent(new win.Event('input'))
list.unshift({...entry(2),uid:'insert'});refresh()
assert.equal(q('#d-note').value,'新增草稿')
assert.equal(doc.activeElement.id,'d-note')
assert.equal(sent.filter(x=>x.op==='edit').length,0)
win.saveSheet(0) // stale row position must never determine the saved UID
assert.equal(sent.at(-1).uid,'new')
win.closeSheet()
assert.equal(sent.at(-1).uid,'new')
assert.equal(sent.at(-1).note,'新增草稿')
q('#settingsBtn').click()
sent.length=0
doc.dispatchEvent(new win.KeyboardEvent('keydown',{key:'Enter'}))
assert.equal(sent.length,0)
win.setNav('all')
win.onSearch('clip')
q('#clearScopeBtn').click()
assert.deepEqual([...sent.at(-1).uids],['new','old'])
list[0].removed=123;list[1].removed=123;refresh()
win.setNav('trash')
assert.equal(qa('.ward-row').length,1)
q('#emptyTrashBtn').click();q('#confirmDelete').click()
assert.deepEqual([...sent.at(-1).uids],['new'])
list=[{...entry(5),kind:5,uid:'group',items:[{...entry(0),preview:true},{...entry(1),preview:true}]}]
refresh();win.setNav('all');win.onSearch('');win.openSheet(0)
const firstShot=sent.at(-1)
assert.equal(firstShot.j,0)
q('#d-shot').scrollIntoView=()=>{}
win.showMemberShot(1)
assert.equal(sent.at(-1).j,1)
receive({data:{uid:'group',j:0,request:firstShot.request,img:'STALE'}})
assert(!q('#d-shot img'))
receive({data:{uid:'group',j:1,request:sent.at(-1).request,img:'AQID'}})
assert(q('#d-shot img').src.endsWith('AQID'))
// Integrated frameless titlebar: single large logo in sidebar, zero duplicate logo in empty state, flush window controls!
list=[];refresh()
assert(q('.empty'))
assert(q('.empty-sub').textContent.includes('Alt+W'))
settings.keys[0]=81
refresh()
assert(q('.empty-sub').textContent.includes('Alt+Q'))
settings.keys[0]=87
refresh()
assert.equal(qa('.brand-logo').length,1)
assert.equal(qa('.empty img').length,0)
q('#winMinBtn').click()
assert.equal(sent.at(-1).op,'winMin')
q('#winMaxBtn').click()
assert.equal(sent.at(-1).op,'winToggleMax')
q('#winCloseBtn').click()
assert.equal(sent.at(-1).op,'winClose')
receive({data:{winState:{maximized:true,active:false}}})
assert.equal(doc.body.classList.contains('maximized'),true)
assert.equal(doc.body.classList.contains('inactive'),true)
assert.equal(q('#winMaxBtn').title,'还原')
receive({data:{winState:{maximized:false,active:true}}})
assert.equal(doc.body.classList.contains('maximized'),false)
assert.equal(doc.body.classList.contains('inactive'),false)
assert.equal(q('#winMaxBtn').title,'最大化')
q('[data-edge="top"]').dispatchEvent(new win.MouseEvent('mousedown',{bubbles:true,button:0}))
assert.equal(sent.at(-1).op,'winResize')
assert.equal(sent.at(-1).edge,'top')
q('#headbar').dispatchEvent(new win.MouseEvent('mousedown',{bubbles:true,button:0,detail:2}))
assert.equal(sent.at(-1).op,'winToggleMax')
q('#headbar').dispatchEvent(new win.MouseEvent('contextmenu',{bubbles:true}))
assert.equal(sent.at(-1).op,'winMenu')

// Built-in one-click client auto-updater UI: banner, progress, settings check & auto-check switch
assert.equal(q('#updateBar').hidden,true)
receive({data:{updateState:{current:'1.0.1',status:'available',version:'1.0.2',tag:'v1.0.2',htmlUrl:'https://github.com/usernamedadad/CtrlWard/releases/tag/v1.0.2',progress:0}}})
assert.equal(q('#updateBar').hidden,false)
assert.match(q('#updateBar').textContent,/v1\.0\.2/)
assert(q('#settingsBtn .upd-dot'))
q('#updateInstallBannerBtn').click()
assert.equal(sent.at(-1).op,'installUpdate')
receive({data:{updateState:{current:'1.0.1',status:'downloading',version:'1.0.2',progress:62,downloaded:3800000,total:6100000}}})
assert.equal(q('#updateBar').hidden,false)
assert.match(q('#updateBar').textContent,/62%/)
receive({data:{updateState:{current:'1.0.1',status:'available',version:'1.0.2',progress:0}}})
q('#dismissUpdateBtn').click()
assert.equal(q('#updateBar').hidden,true)
q('#settingsBtn').click()
win.setSettingsTab('system')
assert(q('#installUpdateBtn'))
q('#autoUpdateSw').click()
assert.equal(sent.at(-1).op,'config')
assert.equal(sent.at(-1).key,'autoUpdateCheck')
assert.equal(sent.at(-1).value,false)
receive({data:{updateState:{current:'1.0.2',status:'error',version:'1.0.3',error:'下载中断，请重试',silent:false}}})
assert.equal(q('#updateBar').hidden,false)
assert.match(q('#updateBar').textContent,/下载中断/)
receive({data:{updateState:{current:'1.0.2',status:'idle',version:'',progress:0}}})
q('#checkUpdateBtn').click()
assert.equal(sent.at(-1).op,'checkUpdate')
if(errors.length)throw errors[0]
dom.window.close()
console.log('PASS CtrlWard 100x perf & UX overhaul: single-row skins, screenshot dir, unified multi-select/clear for True+Stealth+Trash, zero <select>, XSS')
