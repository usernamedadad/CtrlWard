const el=s=>document.querySelector(s),selection=new Map()
let current
function add(t){
  if(!t||!/^https?:\/\//.test(t.url))return
  const entry={name:t.title||t.url,url:t.url}
  let line=document.createElement('label'),c=document.createElement('input'),name=document.createElement('span')
  name.textContent=entry.name;line.title=t.url;c.type='checkbox';c.checked=t.active
  c.onchange=()=>{
    if(c.checked)selection.set(t.id,entry);else selection.delete(t.id)
    el('#save').textContent='新建真眼 · '+selection.size
  }
  c.onchange();line.append(c,name);el('section').append(line)
  if(t.active)current=entry
}
chrome.tabs.query({currentWindow:true,active:true}).then(t=>add(t[0]))
el('#expand').onclick=async()=>{
  if(!await chrome.permissions.request({permissions:['tabs']}))return
  for(let t of await chrome.tabs.query({currentWindow:true}))if(!t.active)add(t)
  el('#expand').hidden=true
}
async function run(group){
  const h=el('#hint')
  h.className=''
  try{
    if(!group&&!current)throw Error('请打开普通网页')
    if(group&&!selection.size)throw Error('请至少选择一个标签页')
    await deliver(group?[...selection.values()]:[current],group)
    h.className='ok'
    h.textContent=group?'已作为永久真眼保存到桌面端':'已保存并同步至桌面端'
  }catch(e){
    h.className='err'
    h.textContent=/[\u4e00-\u9fa5]/.test(e.message)?e.message:'请在桌面端设置中开启「浏览器扩展桥接」。'
  }
}
el('#save').onclick=()=>run(true)
el('#one').onclick=()=>run(false)
