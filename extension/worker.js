'use strict'
importScripts('common.js')

let nativePort = null
let cachedSync = { revision: 0, enabled: false, wards: [] }
let syncTimer = null

function ensurePort() {
  if (nativePort) return nativePort
  try {
    nativePort = chrome.runtime.connectNative('app.wardtheway.bridge')
    nativePort.onMessage.addListener(msg => {
      if (msg && Array.isArray(msg.wards)) {
        cachedSync = msg
        broadcastActiveTab()
      }
    })
    nativePort.onDisconnect.addListener(() => {
      nativePort = null
      cachedSync = {revision:0, enabled:false, wards:[]}
      broadcastActiveTab()
    })
  } catch (_) {
    nativePort = null
  }
  return nativePort
}

function requestSync() {
  const p = ensurePort()
  if (!p) return
  try { p.postMessage({ op: 'sync' }) } catch (_) { nativePort = null }
}

function normalizeUrl(u) {
  try {
    const x = new URL(u)
    let p = x.origin.toLowerCase() + x.pathname + x.search
    if (p.endsWith('/') && !x.search) p = p.slice(0, -1)
    return p
  } catch (_) { return (u || '').trim() }
}

function sendTargets(tabId, url) {
  if (!tabId || !/^https?:\/\//i.test(url || '')) return
  const cur = normalizeUrl(url)
  const matched = cachedSync.enabled
    ? cachedSync.wards.filter(w => normalizeUrl(w.pageUrl) === cur || normalizeUrl(w.url) === cur)
    : []
  chrome.tabs.sendMessage(tabId, {op:'wards', url, revision:cachedSync.revision, wards:matched}).catch(()=>{})
}

async function broadcastActiveTab() {
  try {
    for (const tab of await chrome.tabs.query({ active:true })) {
      if (tab.url) sendTargets(tab.id, tab.url)
      else chrome.tabs.sendMessage(tab.id,{op:'identify'}).catch(()=>{})
    }
  } catch (_) {}
}

chrome.runtime.onMessage.addListener((msg, sender) => {
  if (!sender.tab?.active || sender.frameId !== 0) return
  if (msg.op === 'hello') {
    sendTargets(sender.tab.id, sender.url || msg.url)
  } else if (msg.op === 'pos' && cachedSync.enabled && msg.rev === cachedSync.revision) {
    if (sender.url && normalizeUrl(sender.url) !== normalizeUrl(msg.url)) return
    try { ensurePort()?.postMessage(msg) } catch (_) { nativePort=null }
  }
})

chrome.tabs.onActivated.addListener(() => requestSync())
chrome.tabs.onUpdated.addListener((_id, info) => { if (info.status === 'complete' || info.url) requestSync() })
chrome.windows.onFocusChanged.addListener(() => requestSync())

// Low-frequency sync check (1.2s) only when tabs exist so newly planted desktop wards start 60fps streaming promptly!
setInterval(requestSync, 1200)
requestSync()

chrome.commands.onCommand.addListener(async (command, tab) => {
  if (command !== 'place') return
  let ok = false
  try {
    const active = tab || (await chrome.tabs.query({ active: true, lastFocusedWindow: true }))[0]
    const [{ result }] = await chrome.scripting.executeScript({ target: { tabId: active.id }, func: capturePoint })
    await deliver([result], false)
    ok = true
    setTimeout(requestSync, 180)
  } catch (e) { console.warn(e.message) }
  await chrome.action.setBadgeText({ text: ok ? '✓' : '!' })
  setTimeout(() => chrome.action.setBadgeText({ text: '' }), 2400)
})
