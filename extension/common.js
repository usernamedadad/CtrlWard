'use strict'
async function deliver(items,permanent){
 if(!items.length||items.some(x=>!/^https?:\/\//i.test(x.url)))throw Error('只能记录普通网页')
 const payload={items,permanent,edge:/Edg\//.test(navigator.userAgent)}
 if(new TextEncoder().encode(JSON.stringify(payload)).length>120000)throw Error('请减少本次选择的标签页')
 const reply=await chrome.runtime.sendNativeMessage('app.wardtheway.bridge',payload)
 if(!reply?.ok)throw Error('请先启动桌面端并开启扩展连接，然后重试')
}
function capturePoint(){
 const node=document.querySelectorAll(':hover')
 const target=node[node.length-1]
 const item={name:document.title||location.href,url:location.href}
 if(!target||target.closest('input,textarea,[contenteditable=true]'))return item
 const rectOf=el=>{
  if(!el||!el.getBoundingClientRect)return null
  const r=el.getBoundingClientRect()
  if(!r||r.width<=0||r.height<=0)return null
  const dpr=window.devicePixelRatio||1
  return {w:Math.max(1,Math.round(r.width*dpr)),h:Math.max(1,Math.round(r.height*dpr))}
 }
 const cardSelector='article,[role="article"],[role="comment"],[role="listitem"]'
 const commentBox=target.closest?.(cardSelector)
 const mediaSelector='img,[role="img"],video'
 const media=target.closest?.(mediaSelector)||
  (location.hostname==='x.com'&&target.closest?.('[data-testid="tweetPhoto"],[data-testid="videoPlayer"]')?.querySelector?.('video,img'))
 function withPicture(record,box){
  if(!box?.querySelectorAll||!media)return record
  const images=[...box.querySelectorAll(mediaSelector)].filter(el=>{
   const r=rectOf(el)
   return r&&Math.min(r.w,r.h)>=32&&Math.max(r.w,r.h)>=72&&el.closest(cardSelector)===box
  })
  const slot=images.indexOf(media)+1
  if(!slot||images.length>24)return record
  const dim=rectOf(media),label=(media.getAttribute('aria-label')||media.alt||'').trim()
  const top=media.getBoundingClientRect().top
  if(typeof innerHeight==='number'&&innerHeight>0&&Number.isFinite(top))
   record.viewY=Math.max(0,Math.min(10000,Math.round(top*10000/innerHeight)))
  return {...record,picture:{slot,count:images.length,name:label.length<=160?label:''},
   name:(record.anchorAuthor?record.anchorAuthor+' 的':'')+'图片回复',hasContentAnchor:true,
   anchorOffX:Math.round(dim.w/2),anchorOffY:Math.round(dim.h/2),anchorW:dim.w,anchorH:dim.h}
 }
 const article=target.closest('article')
 if(location.hostname==='x.com'&&article){
  const url=article.querySelector('time')?.closest('a')?.href?.split(/[?#]/)[0]
  const body=article.querySelector('[data-testid="tweetText"]')?.innerText?.trim()
  const author=article.querySelector('[data-testid="User-Name"]')?.innerText?.split('\n')?.find(s=>s.trim().startsWith('@'))?.trim()||''
  if(/^https:\/\/x\.com\/\w+\/status\/\d+$/.test(url||'')){
   item.pageUrl=location.href
   item.url=url
   item.anchorId=url
   if(author)item.anchorAuthor=author
   if(body){item.name=body.slice(0,100);let content=article.querySelector('[data-testid="tweetText"]')
    const parts=Array.from(content.querySelectorAll('span')).filter(s=>!s.children.length).map(s=>s.textContent.trim()).sort((a,b)=>b.length-a.length)
    const quote=parts[0]||body
    if(quote.length<=800)item.quote=quote
    const dim=rectOf(content)
    if(dim && typeof innerHeight==='number' && innerHeight>0){
     const top=content.getBoundingClientRect().top
     if(Number.isFinite(top))item.viewY=Math.max(0,Math.min(10000,Math.round(top*10000/innerHeight)))
    }
    if(dim){item.hasContentAnchor=true;item.anchorOffX=Math.round(dim.w*0.85);item.anchorOffY=Math.round(dim.h*0.5);item.anchorW=dim.w;item.anchorH=dim.h}
   }
   return withPicture(item,article)
  }
 }
 let video=target.closest?.('video')||[...document.querySelectorAll('video')].find(v=>{
  if(v.matches?.(':hover'))return true
  if(!target.getBoundingClientRect||!v.getBoundingClientRect)return false
  const tr=target.getBoundingClientRect(),vr=v.getBoundingClientRect()
  return vr.width>120&&vr.height>80&&tr.width>0&&tr.height>0&&tr.left>=vr.left-8&&tr.right<=vr.right+8&&tr.top>=vr.top-8&&tr.bottom<=vr.bottom+8
 })
 if(!(commentBox&&media)&&video&&Number.isFinite(video.duration)&&video.duration>0){
  return {...item,at:video.currentTime,duration:video.duration,quote:navigator.mediaSession?.metadata?.title||document.title}
 }
 if(target.matches?.('p,span,blockquote,li,pre,code,h1,h2,h3')&&!target.children?.length){
  let quote=target.innerText?.trim()
  if(quote&&quote.length<=800){
   const box=target.closest?.('[id],article,li,[role="article"],[role="listitem"]')
   const extra={}
   if(box){
    const badId=/^(body|contents?|main|header|footer|root|app|wrap(per)?|container|inner|outer|box|text|title|user|author|avatar|reply|replies|comment|comments|item|list|card|panel|view|slot)$/i
    if(box.id&&!badId.test(box.id))extra.anchorId='aid:'+box.id
    const authorEl=box.querySelector?.('[data-author],a[href*="space.bilibili.com/"],.author,.username,strong')
    const authorTxt=authorEl?.textContent?.trim()
    if(authorTxt&&authorTxt!==quote&&authorTxt.length<=64)extra.anchorAuthor=authorTxt
   }
   const dim=rectOf(target)
   if(dim){extra.hasContentAnchor=true;extra.anchorOffX=Math.round(dim.w*0.85);extra.anchorOffY=Math.round(dim.h*0.5);extra.anchorW=dim.w;extra.anchorH=dim.h}
   return {...item,...extra,pageUrl:location.href,name:quote.slice(0,100),quote}
  }
 }
 // Keep the comment identity separate from its attachment geometry.
 if(commentBox&&commentBox.querySelectorAll){
  const authorEl=commentBox.querySelector?.('[data-author],a[href*="space.bilibili.com/"],.author,.username,strong')
  const authorTxt=authorEl?.textContent?.trim()||''
  const texts=[...commentBox.querySelectorAll('p,span,blockquote')].filter(el=>!el.children?.length&&!el.closest?.('button,a'))
  let bestEl=null,bestTxt=''
  for(const el of texts){
   const t=(el.innerText||el.textContent||'').trim()
   if(t&&t.length<=800&&t!==authorTxt&&t.length>bestTxt.length){bestTxt=t;bestEl=el}
  }
  if((bestEl&&bestTxt)||media){
   const extra={}
   const badId=/^(body|contents?|main|header|footer|root|app|wrap(per)?|container|inner|outer|box|text|title|user|author|avatar|reply|replies|comment|comments|item|list|card|panel|view|slot)$/i
   if(commentBox.id&&!badId.test(commentBox.id))extra.anchorId='aid:'+commentBox.id
   if(authorTxt&&authorTxt.length<=64)extra.anchorAuthor=authorTxt
   const dim=rectOf(bestEl)
   if(dim){extra.hasContentAnchor=true;extra.anchorOffX=Math.round(dim.w*0.85);extra.anchorOffY=Math.round(dim.h*0.5);extra.anchorW=dim.w;extra.anchorH=dim.h}
   if(!bestTxt&&!extra.anchorId)return item
   const result=withPicture({...item,...extra,pageUrl:location.href,name:bestTxt.slice(0,100),quote:bestTxt},commentBox)
   return result.picture||bestTxt?result:item
  }
 }
 return item
}
