const {JSDOM}=require('../bin/ui-tests/node_modules/jsdom')
const fs=require('fs'), assert=require('node:assert/strict')
const dom=new JSDOM('<article id="comment-A"><b>Alice</b><span>same text</span></article>',{runScripts:'outside-only',url:'https://example.org/pageA'})
const w=dom.window,d=w.document,post=[],frames=[]
Object.defineProperty(d,'visibilityState',{value:'visible'})
w.ResizeObserver=class{observe(){}disconnect(){}}
w.requestAnimationFrame=cb=>frames.push(cb);w.cancelAnimationFrame=()=>{}
let cb,y=10
w.chrome={runtime:{onMessage:{addListener:f=>cb=f},sendMessage:async data=>post.push(data)}}
w.HTMLElement.prototype.getBoundingClientRect=()=>({left:100,right:200,top:y,bottom:y+20,width:100,height:20})
w.eval(fs.readFileSync('extension/tracker.js','utf8'))
const sync=()=>cb({op:'wards',url:w.location.href,revision:2,wards:[{anchorId:'aid:comment-A',anchorAuthor:'Alice',wardIdx:0,itemIdx:-1,quote:'same text'}]})
function sample(){w.dispatchEvent(new w.Event('scroll'));frames.splice(0).forEach(f=>f());return post.at(-1)}
sync();assert(sample().items[0].vis)
d.querySelector('b').textContent='Bob';d.querySelector('article').id='comment-B';y=130
assert(!sample().items[0].vis)
w.history.pushState(null,'','/pageB');assert.equal(sample().op,'hello')
d.querySelector('article').id='comment-A';d.querySelector('b').textContent='Alice'
d.querySelector('span').textContent='replacement';sync();assert(!sample().items[0].vis)
d.querySelector('span').textContent='same text';sync();assert(sample().items[0].vis)
dom.window.close()
console.log('PASS identity change, stale URL, removed quote and reacquisition')
