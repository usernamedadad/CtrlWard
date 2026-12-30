'use strict'
// CtrlWard 60 FPS Read-Only Live Content-Following Bridge (zero scroll/focus/selection interference!)
;(() => {
  if (window !== window.top) return
  let revision = 0
  let wards = []
  let resolved = new Map() // key -> { el, container }
  let rafId = 0
  let listenersBound = false
  let mo = null
  let ro = null
  let lastPayload = ''
  let boundUrl = "", dirty = true

  function deepWalk(root, visitor) {
    if (!root) return
    const stack = [root]
    let visited = 0
    while (stack.length && visited < 6000) {
      const node = stack.pop()
      visited++
      if (visitor(node) === true) return
      if (node.shadowRoot) stack.push(node.shadowRoot)
      const kids = node.children
      if (kids) {
        for (let i = kids.length - 1; i >= 0; i--) stack.push(kids[i])
      }
    }
  }

  function findByIdDeep(id) {
    const direct = document.getElementById(id)
    if (direct) return direct
    let found = null
    deepWalk(document.body, el => {
      if (el.id === id) { found = el; return true }
      return false
    })
    return found
  }

  function getHostParent(el) {
    if (!el) return null
    if (el.parentElement) return el.parentElement
    const root = el.getRootNode && el.getRootNode()
    return root && root.host ? root.host : null
  }

  function findContainer(el) {
    let cur = el
    for (let i = 0; i < 10 && cur; i++) {
      const tag = (cur.tagName || '').toLowerCase()
      const role = cur.getAttribute && cur.getAttribute('role')
      if (tag === 'article' || tag === 'li' || role === 'article' || role === 'listitem' || role === 'comment' ||
          tag.includes('comment-renderer') || tag.includes('reply-renderer') ||
          (cur.id && /comment|reply|post|item|floor|c-|c_/i.test(cur.id))) {
        return cur
      }
      cur = getHostParent(cur)
    }
    return getHostParent(el)
  }

  function containerMatches(cont, w) {
    if (!w.anchorId && !w.anchorAuthor) return true
    if (!cont) return false
    if (w.anchorId) {
      if (w.anchorId.startsWith('aid:')) {
        if (cont.id !== w.anchorId.slice(4)) return false
      } else if (/^https?:\/\//i.test(w.anchorId)) {
        let hit = false
        deepWalk(cont, n => {
          if (n.tagName === 'A' && n.href && n.href.replace(/\/$/, '') === w.anchorId.replace(/\/$/, '')) { hit = true; return true }
          return false
        })
        if (!hit) return false
      }
    }
    if (w.anchorAuthor) {
      const txt = cont.innerText || cont.textContent || ''
      let exact = false
      deepWalk(cont, n => {
        if (n.children?.length && !n.matches?.('a,strong,[data-author],.author,.username')) return false
        if ((n.textContent || '').trim() === w.anchorAuthor) { exact = true; return true }
        return false
      })
      if (!exact) return false
    }
    return true
  }

  function findQuoteElIn(scope, quote) {
    if (!scope || !quote) return null
    const matches = []
    deepWalk(scope, el => {
      if (el.nodeType !== 1) return false
      if (el.tagName === 'SCRIPT' || el.tagName === 'STYLE') return false
      const own = (el.textContent || '').trim()
      if (own !== quote) return false
      // Prefer innermost leaf-most element matching exact quote text
      let childMatch = false
      for (const ch of el.children || []) {
        if ((ch.textContent || '').trim() === quote) { childMatch = true; break }
      }
      if (!childMatch) matches.push(el)
      return false
    })
    return matches.length === 1 ? matches[0] : null
  }

  function resolveWard(w) {
    if (w.anchorId && w.anchorId.startsWith('aid:')) {
      const cont = findByIdDeep(w.anchorId.slice(4))
      if (cont && containerMatches(cont, w)) {
        const el = findQuoteElIn(cont, w.quote)
        if (el) return { el, container: cont }
      }
    }
    if (!w.quote) return null
    const cands = []
    deepWalk(document.body, el => {
      if (el.nodeType !== 1 || el.tagName === 'SCRIPT' || el.tagName === 'STYLE') return false
      const txt = (el.textContent || '').trim()
      if (txt !== w.quote) return false
      let childMatch = false
      for (const ch of el.children || []) {
        if ((ch.textContent || '').trim() === w.quote) { childMatch = true; break }
      }
      if (childMatch) return false
      const cont = findContainer(el)
      if (containerMatches(cont, w)) cands.push({ el, container: cont })
      return false
    })
    return cands.length === 1 ? cands[0] : null
  }

  function computeClipRect(el) {
    let cl = 0, ct = 0, cr = window.innerWidth, cb = window.innerHeight
    let cur = getHostParent(el)
    for (let i = 0; i < 20 && cur && cur !== document.documentElement; i++) {
      try {
        const cs = getComputedStyle(cur)
        const ov = (cs.overflowY || cs.overflow || '').toLowerCase()
        if (ov === 'auto' || ov === 'scroll' || ov === 'hidden' || ov === 'clip') {
          const r = cur.getBoundingClientRect()
          if (r.width > 0 && r.height > 0) {
            cl = Math.max(cl, r.left)
            ct = Math.max(ct, r.top)
            cr = Math.min(cr, r.right)
            cb = Math.min(cb, r.bottom)
          }
        }
      } catch (_) {}
      cur = getHostParent(cur)
    }
    return { cl, ct, cr, cb }
  }

  function tick() {
    rafId = 0
    if (!wards.length || document.visibilityState !== 'visible') return
    const dpr = window.devicePixelRatio || 1
    if (boundUrl !== location.href) { hello(); return }
    const recheck = dirty
    dirty = false
    const items = []
    for (const w of wards) {
      const key = `${w.wardIdx}:${w.itemIdx}`
      let entry = resolved.get(key)
      if (entry && (!entry.el.isConnected || (entry.el.textContent || '').trim() !== w.quote ||
          !entry.container?.isConnected || !containerMatches(entry.container, w))) {
        resolved.delete(key)
        entry = null
      }
      if (recheck || (!entry && !resolved.has(key))) {
        entry = resolveWard(w)
        if (entry) resolved.set(key, entry)
        else resolved.set(key, null)
      }
      if (!entry || !entry.el) {
        items.push({ uid:w.uid, wardIdx: w.wardIdx, itemIdx: w.itemIdx, vis: false })
        continue
      }
      const r = entry.el.getBoundingClientRect()
      const clip = computeClipRect(entry.el)
      const vis = r.width > 0 && r.height > 0 && r.bottom > clip.ct && r.top < clip.cb && r.right > clip.cl && r.left < clip.cr
      items.push({
        uid:w.uid, wardIdx: w.wardIdx,
        itemIdx: w.itemIdx,
        vis,
        l: Math.round(r.left * dpr),
        t: Math.round(r.top * dpr),
        r: Math.round(r.right * dpr),
        b: Math.round(r.bottom * dpr),
        cl: Math.round(clip.cl * dpr),
        ct: Math.round(clip.ct * dpr),
        cr: Math.round(clip.cr * dpr),
        cb: Math.round(clip.cb * dpr)
      })
    }

    const payload = { op: 'pos', rev: revision, url: location.href, items }
    const sig = JSON.stringify(payload)
    if (sig !== lastPayload) {
      lastPayload = sig
      chrome.runtime.sendMessage(payload).catch(() => {})
    }
  }

  function schedule() {
    if (!wards.length || rafId) return
    rafId = requestAnimationFrame(tick)
  }

  function bindListeners() {
    if (listenersBound) return
    listenersBound = true
    window.addEventListener('scroll', schedule, { capture: true, passive: true })
    window.addEventListener('resize', schedule, { passive: true })
    if (window.visualViewport) {
      window.visualViewport.addEventListener('resize', schedule, { passive: true })
      window.visualViewport.addEventListener('scroll', schedule, { passive: true })
    }
    mo = new MutationObserver(() => { dirty = true; schedule() })
    mo.observe(document.documentElement, { childList: true, subtree: true, characterData:true,
      attributes:true, attributeFilter:['href','id','data-author'] })
    ro = new ResizeObserver(() => schedule())
    if (document.body) ro.observe(document.body)
  }

  function unbindListeners() {
    if (!listenersBound) return
    listenersBound = false
    window.removeEventListener('scroll', schedule, { capture: true })
    window.removeEventListener('resize', schedule)
    if (window.visualViewport) {
      window.visualViewport.removeEventListener('resize', schedule)
      window.visualViewport.removeEventListener('scroll', schedule)
    }
    if (mo) { mo.disconnect(); mo = null }
    if (ro) { ro.disconnect(); ro = null }
    if (rafId) { cancelAnimationFrame(rafId); rafId = 0 }
  }

  const hello = () => chrome.runtime.sendMessage({op:'hello', url:location.href}).catch(()=>{})
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible') { dirty=true; lastPayload=''; hello() }
  })
  chrome.runtime.onMessage.addListener(msg => {
    if (msg?.op === 'identify') { hello(); return }
    if (msg?.op !== 'wards' || msg.url !== location.href) return
    const same = boundUrl === msg.url && revision === msg.revision && wards.length === msg.wards.length
    boundUrl = msg.url
    revision = msg.revision
    wards = msg.wards
    if (!same) { resolved.clear(); dirty=true; lastPayload='' }
    if (wards.length) {
      lastPayload=''
      bindListeners()
      // Periodic sync also covers mutations inside a shadow tree.
      dirty=true
      schedule()
    } else unbindListeners()
  })
  hello()
})()
