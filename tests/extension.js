const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict'),crypto=require('node:crypto')
let sent=[],target={},manifest=require('../extension/manifest.json')
let id=crypto.createHash('sha256').update(Buffer.from(manifest.key,'base64')).digest('hex').slice(0,32).replace(/./g,c=>String.fromCharCode(97+parseInt(c,16)))
assert(fs.readFileSync('src/waydata.h','utf8').includes(id))
let ctx={navigator:{userAgent:'Edg/159'},chrome:{runtime:{sendNativeMessage:async(_,m)=>{sent.push(m);return {ok:true}}}},document:{querySelectorAll:()=>[target],title:'test'},location:new URL('https://x.com/jack/status/20'),TextEncoder}
vm.runInNewContext(fs.readFileSync('extension/common.js','utf8'),ctx)
const url='https://x.com/KhalidKhaleal/status/2117801381105127478'
ctx.window={devicePixelRatio:1.25};ctx.innerHeight=800
const body={getBoundingClientRect:()=>({width:320,height:40,top:240}),innerText:'2026年的问候',querySelectorAll:()=>[]}
target.closest=k=>k==='article'?{querySelector:s=>s==='time'?{closest:()=>({href:url})}:body}:null
;(async()=>{
 let item=ctx.capturePoint();assert.equal(item.url,url);assert.equal(item.pageUrl,ctx.location.href);assert.equal(item.quote,body.innerText);assert.equal(item.anchorId,url);assert.equal(item.viewY,3000)
 const gif={closest:()=>article,getAttribute:()=> 'GIF',getBoundingClientRect:()=>({width:240,height:140,top:300})}
 const article={querySelector:s=>s==='time'?{closest:()=>({href:url+'?s=20'})}:null,querySelectorAll:()=>[gif]}
 const oldClosest=target.closest
 target.closest=s=>s.includes('article')?article:s.includes('videoPlayer')?{querySelector:()=>gif}:null
 const photo=ctx.capturePoint()
 assert.equal(photo.anchorId,url);assert.equal(photo.picture.slot,1);assert.equal(photo.anchorH,175)
 target.closest=oldClosest
 // Verify generic Shadow DOM boilerplate id="body" is ignored while real comment id & author are captured
 let pTarget={
  innerText:'插个眼，明天来看',
  children:[],
  matches:s=>s.includes('p'),
  getBoundingClientRect:()=>({left:10,top:20,width:260,height:32}),
  closest:s=>{
   if(s.includes('input'))return null
   if(s==='article')return null
   if(s==='video')return null
   return {id:'body',querySelector:()=>({textContent:'-Megumin_'})}
  }
 }
 let ctx2={navigator:{userAgent:'Edg/159'},chrome:{runtime:{sendNativeMessage:async()=>({ok:true})}},document:{querySelectorAll:()=>[pTarget],title:'bili'},location:new URL('https://www.bilibili.com/video/BV1GJ411x7h7/'),window:{devicePixelRatio:1.25},TextEncoder}
 vm.runInNewContext(fs.readFileSync('extension/common.js','utf8'),ctx2)
 let bItem=ctx2.capturePoint()
 assert.equal(bItem.anchorId,undefined);assert.equal(bItem.anchorAuthor,'-Megumin_');assert.equal(bItem.hasContentAnchor,true)
 // Verify hovering transparent video player overlay captures underlying <video> timestamp
 let overlay={closest:()=>null,matches:()=>false,getBoundingClientRect:()=>({left:120,top:100,right:520,bottom:360,width:400,height:260})}
 let videoEl={duration:1500,currentTime:920.5,matches:()=>false,getBoundingClientRect:()=>({left:100,top:80,right:900,bottom:530,width:800,height:450})}
 let ctx3={navigator:{userAgent:'Edg/159',mediaSession:{metadata:{title:'Bili Video'}}},chrome:{runtime:{sendNativeMessage:async()=>({ok:true})}},document:{querySelectorAll:s=>s==='video'?[videoEl]:[overlay],title:'Bili Video_哔哩哔哩_bilibili'},location:new URL('https://www.bilibili.com/video/BV1GJ411x7h7/'),window:{devicePixelRatio:1.25},TextEncoder}
 vm.runInNewContext(fs.readFileSync('extension/common.js','utf8'),ctx3)
 let vItem=ctx3.capturePoint()
 assert.equal(vItem.at,920.5);assert.equal(vItem.duration,1500);assert.equal(vItem.quote,'Bili Video')
 // Verify hovering an image inside a comment card resolves the comment's text body & author
 let imgBody={innerText:'带图评论正文内容',children:[],closest:()=>null,getBoundingClientRect:()=>({width:220,height:24})}
 let imgComment={id:'c-photo-1',querySelector:()=>({textContent:'@PhotoUser'}),querySelectorAll:()=>[imgBody]}
 let imgTarget={matches:()=>false,closest:s=>s.includes('article')?imgComment:null}
 let ctx4={navigator:{userAgent:'Edg/159'},chrome:{runtime:{sendNativeMessage:async()=>({ok:true})}},document:{querySelectorAll:()=>[imgTarget],title:'Thread'},location:new URL('https://example.org/thread/1'),window:{devicePixelRatio:1.25},TextEncoder}
 vm.runInNewContext(fs.readFileSync('extension/common.js','utf8'),ctx4)
 let imgItem=ctx4.capturePoint()
 assert.equal(imgItem.quote,'带图评论正文内容');assert.equal(imgItem.anchorAuthor,'@PhotoUser');assert.equal(imgItem.anchorId,'aid:c-photo-1');assert.equal(imgItem.hasContentAnchor,true)
 imgTarget.getBoundingClientRect=()=>({width:240,height:128,top:150})
 imgTarget.getAttribute=()=>null
 imgTarget.alt='GIF'
 imgTarget.closest=s=>s.includes('article')?imgComment:s.startsWith('img,')?imgTarget:null
 imgComment.querySelectorAll=s=>s.startsWith('img,')?[imgTarget]:[imgBody]
 const mixed=ctx4.capturePoint()
 assert.equal(mixed.picture.slot,1);assert.equal(mixed.picture.name,'GIF');assert.equal(mixed.anchorH,160)
 assert.equal(mixed.quote,imgBody.innerText)
 imgComment.querySelectorAll=s=>s.startsWith('img,')?[imgTarget]:[]
 const pure=ctx4.capturePoint()
 assert.equal(pure.picture.slot,1);assert.equal(pure.anchorId,'aid:c-photo-1');assert.equal(pure.quote,'')
 // Verify tracker.js syntax parses cleanly
 new vm.Script(fs.readFileSync('extension/tracker.js','utf8'))
 await ctx.deliver([item,{url:'https://example.org/'}],true);assert(sent[0].edge&&sent[0].permanent&&sent[0].items.length===2)
 await assert.rejects(ctx.deliver([{url:'file:///abc'}],false))
 console.log('PASS extension ID, hover, generic-ID filter, tracker syntax, group message, URL restrictions')
})()
