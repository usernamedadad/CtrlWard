#define CTRLWARD_ISOLATED_FIXTURE
#include "../src/way.cpp"
#include <iostream>
#include <cassert>

// Compare the direct rasterizer with the GDI+ reference across odd/even DPI sizes.
static void checkRadar(){
    using namespace Gdiplus;
    double refMs=0,fastMs=0,worst=0;
    for(int n:{172,247,310,369,460}){
        vector<uint32_t> ref(n*n),fast(n*n);
        float scale=n/320.f;
        Bitmap surface(n,n,n*4,PixelFormat32bppPARGB,(BYTE*)ref.data());
        Graphics g(&surface);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.ScaleTransform(scale,scale);
        g.TranslateTransform(160,212);
        castfx::Canvas canvas{g};
        for(int i=0;i<=32;++i){
            fill(ref.begin(),ref.end(),0);
            fill(fast.begin(),fast.end(),0);
            float r=34.f+i*92.f/32;
            auto start=nowMsPrecise();
            canvas.arc(0,0,r,.58f,0,360,0x34d399,.22f,2.8f);
            canvas.arc(0,0,r,.58f,0,360,0xe2fce8,.62f,1.30f);
            g.Flush(FlushIntentionSync);
            auto middle=nowMsPrecise();
            castfx::radarRing({fast.data(),n,n,160,212,scale,scale},r,.58f,0x34d399,.22f,0xe2fce8,.62f);
            refMs+=middle-start;fastMs+=nowMsPrecise()-middle;
            double a=0,b=0,delta=0;
            for(int j=0;j<n*n;++j){
                int x=ref[j]>>24,y=fast[j]>>24;
                a+=x;b+=y;delta+=abs(x-y);
                assert(int(fast[j]&255)<=y && int((fast[j]>>8)&255)<=y && int((fast[j]>>16)&255)<=y);
            }
            assert(a>0 && abs(a-b)<.1*a);
            worst=max(worst,delta/a);
        }
    }
    cout<<"radar 165 frames: reference "<<refMs<<" ms, direct "<<fastMs<<" ms, worst relative alpha error "<<worst<<endl;
    assert(worst<.30);
}

static void checkState() {
    cfg["map"]=2; cfg["sound"]=false; cfg["mode"]=0;
    TpSelection requests;
    assert(requests.request("one"));
    assert(!requests.request("one") && !tpwork::stop.load());
    assert(!requests.request("two") && tpwork::stop.load());
    tpwork::active=true;
    assert(!tpwork::wait(2000));
    ReplyPages cancelled;
    assert(!cancelled.openOnce([]{assert(false);return true;}));
    tpwork::active=false;
    assert(!tpwork::cancelled());
    assert(!requests.request("three") && requests.finish()=="three");
    tpwork::stop=false;
    assert(requests.request("four"));requests.canCancel=true;
    assert(!requests.request("four") && tpwork::stop && requests.finish().empty());
    tpwork::stop=false;
    auto window=[](const wchar_t* title){
        return CreateWindowExW(0,L"STATIC",title,0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    };
    hub=window(L"hub");
    auto h=window(L"SameTitle");
    assert(cueInterrupted(RI_MOUSE_WHEEL,false) && cueInterrupted(RI_MOUSE_HWHEEL,false));
    assert(cueInterrupted(0,true) && !cueInterrupted(0,false));
    flash=window(L"flash");
    cueOwner=h; cueUntil=0; checkCue(); assert(!cueOwner);
    DestroyWindow(flash); flash=nullptr;
    Ward imageReply;
    imageReply.kind=Page; imageReply.pageUrl=L"https://x.com/a/status/123";
    imageReply.url=L"https://x.com/b/status/456";
    assert(!isXReplyTarget(imageReply));
    imageReply.anchorId=imageReply.url;
    assert(isXReplyTarget(imageReply) && xRoutes(imageReply).reopen()==imageReply.url);
    assert(isXReplyTarget(decode(encode(imageReply))));
    assert(!decode(encode(imageReply)).picture);
    imageReply.hasContentAnchor=true;
    imageReply.picture={2,3,L"GIF"};
    auto restored=decode(encode(imageReply));
    assert(restored.picture==imageReply.picture);
    J invalid=encode(imageReply);invalid["picture"]["slot"]=5;
    assert(!decode(invalid).picture);
    imageReply.picture={};
    imageReply.anchorId=L"https://x.com/b/status/4567"; assert(!isXReplyTarget(imageReply));
    {
        tpwork::ReplyWatch watch(h);
        tpwork::active=true;
        tpwork::userScroll(hub);assert(!tpwork::cancelled());
        tpwork::userScroll(h);assert(tpwork::cancelled() && !tpwork::wait(500));
        tpwork::active=false;tpwork::stop=false;
    }
    tpwork::userScroll(h);assert(!tpwork::stop && !tpwork::replyWindow);
    auto& a=fxPool[0]; auto& b=fxPool[1];
    a.hwnd=window(L"fx1"); b.hwnd=window(L"fx2");
    assert(h && hub && a.hwnd && b.hwnd);
    auto& st=winStates[h];
    const wstring A=L"https://test.invalid/status/123", B=A+L"4";
    auto reset=[&](bool stay=false) {
        a.hide(); b.hide(); book.clear();
        st=WinPageState{}; st.lastTitle=L"SameTitle"; st.confirmedUrl=A; st.urlKnown=true;
        a.kind=0; a.boundWin=h; a.persistent=stay; a.isBrowserBound=true;
        a.until=GetTickCount64()+2500; a.savedWardIdx=0;
        cfg["mode"]=stay ? 1 : 0;
    };
    auto probe=[&](wstring url) {
        auto* p=new PersistentProbeResult;
        p->hwnd=h; p->ver=st.version; p->revision=bookRevision; p->snapTitle=L"SameTitle";
        p->isBrowser=true; p->urlKnown=!url.empty(); p->url=url;
        route(hub,WM_APP+39,0,(LPARAM)p);
    };
    auto result=[&](const wstring& url, FxSlot& slot) {
        Ward w; w.kind=Page; w.name=L"SameTitle"; w.url=w.pageUrl=url;
        Result r; r.target=h; r.targetTitle=st.lastTitle; r.targetVer=st.version;
        r.castId=slot.castId=++nextCastId; r.startUrl=url; r.added.push_back(w);
        return r;
    };
    reset(); probe(B); assert(!a.active());
    for(bool stay:{false,true}) {
        reset(stay); probe(L""); assert(!a.active()); probe(B); assert(!a.active() && st.confirmedUrl==B);
    }
    reset(); auto stale=result(B,a); probe(B); assert(st.version!=stale.targetVer);
    // Suppress the toast in this message-only test.
    tip=window(L"toast");
    Gdiplus::GdiplusStartupInput in; ULONG_PTR token{};
    Gdiplus::GdiplusStartup(&token,&in,nullptr);
    checkRadar();
    tpBusy=true;syncBusyState();
    assert(tpSelection.request("cancel-me"));
    tpSelection.canCancel=true;
    assert(!tpSelection.request("cancel-me"));
    Result oldTp;oldTp.isTp=true;oldTp.msg=L"stale failure";
    complete(oldTp);
    assert(!busy && !tpBusy && !tpwork::stop && tpSelection.active.empty());
    assert(message==L"已取消传送");
    complete(stale); assert(book.empty());
    reset(); auto mixed=result(B,a); mixed.startUrl=A; complete(mixed); assert(book.empty());
    reset(true); auto saved=result(A,a); complete(saved);
    auto revision=bookRevision;
    Ward file; file.kind=File;file.url=L"sample.txt";file.name=file.url;
    st.lastExtTrackMs=GetTickCount64();
    insertWard(file,true);
    assert(st.lastExtTrackMs==0); // old extension sample cannot suppress the new ward list
    assert(revision!=bookRevision && a.savedWardIdx==1 && book.at(a.savedWardIdx).url==A);
    auto* late = new PersistentProbeResult;
    late->revision=revision; late->hwnd=h; late->snapTitle=st.lastTitle;
    late->ver=st.version; late->isBrowser=late->urlKnown=true; late->url=B;
    late->hits.push_back({h,{100,100},false,0,true});
    route(hub,WM_APP+39,0,(LPARAM)late);
    assert(a.active() && a.savedWardIdx==1 && st.confirmedUrl==A);
    Ward grouped;grouped.kind=Group;grouped.items={book[0],book[1]};
    grouped.items[0].relX=17;grouped.items[0].relY=15;
    book.push_back(grouped);
    onWardMoved(int(book.size())-1,120,174,1);
    assert(book.back().items[0].relX==17 && book.back().items[0].relY==15);
    assert(book.back().items[1].relX==120 && book.back().items[1].relY==174);
    book.pop_back();
    onWardMoved(a.savedWardIdx,321,234);
    assert(book.at(1).relX==321 && book.at(0).relX==-1);
    handleWardHitMsg(0,a.hwnd,WM_RBUTTONUP,0,0);
    assert(book[1].removed && !book[0].removed);
    book.clear(); readDB();
    assert(book[1].removed && book[1].relY==234 && !book[0].removed && book[0].url==file.url);
    reset(); b.kind=0; b.boundWin=h; b.isBrowserBound=true;
    auto next=result(B,b); complete(next); probe(B);
    assert(!a.active() && b.active() && b.savedWardIdx==0);
    reset(); b.kind=0; b.boundWin=h; b.isBrowserBound=true;
    auto firstB=result(B,b); promise<wstring> ready; ready.set_value(B);
    st.pendingUrl=ready.get_future().share(); st.pendingCast=firstB.castId;
    st.pendingCasts.push_back({firstB.castId,st.pendingUrl,st.version});
    probe(B); complete(firstB);
    assert(!a.active() && b.active() && book.size()==1 && book[0].url==B);
    reset(true); b.kind=0; b.boundWin=h; b.isBrowserBound=true; b.persistent=true;
    auto B1=result(B,a),B2=result(B,b);
    promise<wstring> active;active.set_value(B);auto urlB=active.get_future().share();
    st.pendingCasts={{B1.castId,urlB,st.version},{B2.castId,urlB,st.version}};
    complete(B2);complete(B1);
    assert(book.size()==2 && !book[0].uid.empty() && book[0].uid!=book[1].uid);
    reset(); auto recycled=result(A,a); a.castId=++nextCastId; a.savedWardIdx=-1;
    complete(recycled); assert(a.active() && a.savedWardIdx==-1);
    reset(); b.kind=0;b.boundWin=h; auto same=result(A,b);complete(same);assert(a.active()&&b.active());

    // Concurrent 3-ward rapid multi-cast completing OUT OF ORDER (3 -> 1 -> 2),
    // verifying independent binding, offset-only drag, right-click clear, reload, and live content tracking!
    auto& cslot=fxPool[2];
    cslot.hwnd=window(L"fx3");
    a.hitHwnd=window(L"hit1"); b.hitHwnd=window(L"hit2"); cslot.hitHwnd=window(L"hit3");
    reset(true); cslot.hide(); a.hide(); b.hide();
    st=WinPageState{}; st.lastTitle=L"SameTitle"; st.urlKnown=false;
    auto makeAnchorCast=[&](FxSlot& slot, const wstring& author, const wstring& cid, int ox, int oy){
        slot.kind=0; slot.boundWin=h; slot.persistent=true; slot.isBrowserBound=true;
        slot.until=ULLONG_MAX; slot.savedWardIdx=-1; slot.savedItemIdx=-1;
        Ward w; w.kind=Quote; w.name=L"Same comment"; w.quote=L"插个眼，明天来看";
        w.url=w.pageUrl=A; w.hasContentAnchor=true; w.anchorId=cid; w.anchorAuthor=author;
        w.anchorOffX=ox; w.anchorOffY=oy; w.anchorW=260; w.anchorH=40;
        Result r; r.target=h; r.targetTitle=st.lastTitle; r.targetVer=st.version;
        r.castId=slot.castId=++nextCastId; r.startUrl=A;
        r.anchorRect={100,200,360,240}; r.added.push_back(w);
        ++activeCasts; syncBusyState();
        return r;
    };
    auto r1=makeAnchorCast(a, L"@Alice", L"aid:c1", 20, 12);
    auto r2=makeAnchorCast(b, L"@Bob",   L"aid:c2", 40, 16);
    auto r3=makeAnchorCast(cslot, L"@Carol", L"aid:c3", 60, 20);
    // Deliberately complete out of order: #3 -> #1 -> #2!
    complete(r3); complete(r1); complete(r2);
    assert(!busy && activeCasts==0 && book.size()==3);
    assert(a.active() && b.active() && cslot.active());
    assert(book.at(b.savedWardIdx).anchorAuthor==L"@Bob");
    assert(book.at(a.savedWardIdx).anchorAuthor==L"@Alice");
    assert(book.at(cslot.savedWardIdx).anchorAuthor==L"@Carol");
    // Drag slot #1 (@Alice): ONLY offset changes, target/quote/author untouched!
    onWardOffsetMoved(a.savedWardIdx, a.savedItemIdx, 88, 25, 260, 40, 188, 225);
    assert(book.at(a.savedWardIdx).anchorOffX==88 && book.at(a.savedWardIdx).anchorOffY==25);
    assert(book.at(a.savedWardIdx).anchorAuthor==L"@Alice" && book.at(a.savedWardIdx).quote==L"插个眼，明天来看");
    assert(book.at(b.savedWardIdx).anchorOffX==40 && book.at(cslot.savedWardIdx).anchorOffX==60);
    // Right-click slot #3 (@Carol): ONLY @Carol cleared (slot either hidden or recycled for kind==4 clear VFX)!
    handleWardHitMsg(2, cslot.hitHwnd, WM_RBUTTONUP, 0, 0);
    assert((!cslot.active() || cslot.kind==4) && !cslot.persistent && book.at(2).removed && !book.at(0).removed && !book.at(1).removed);
    // Content-tracking update: reject stale bookRevision, then verify offscreen hide!
    auto* staleUpd=new ContentTrackUpdate;
    staleUpd->bookRevision=bookRevision-1; staleUpd->hwnd=h; staleUpd->winVer=st.version; staleUpd->snapTitle=L"SameTitle";
    staleUpd->url=A; staleUpd->urlKnown=true;
    staleUpd->items.push_back({a.savedWardIdx, -1, false, false, {100,200,360,240}, {0,0,800,600}, {188,225}, 88, 25, 260, 40});
    route(hub, content_tracker::WM_TRACK_UPDATE, 0, (LPARAM)staleUpd);
    assert(a.active()); // stale update ignored!
    auto* offUpd=new ContentTrackUpdate;
    offUpd->bookRevision=bookRevision; offUpd->hwnd=h; offUpd->winVer=st.version; offUpd->snapTitle=L"SameTitle";
    offUpd->url=A; offUpd->urlKnown=true;
    offUpd->items.push_back({a.savedWardIdx, -1, false, false, {100,-200,360,-160}, {0,0,800,600}, {188,-175}, 88, 25, 260, 40});
    route(hub, content_tracker::WM_TRACK_UPDATE, 0, (LPARAM)offUpd);
    assert(!a.active() && !book.at(1).removed); // hidden on scroll-out, record preserved!
    // Reload archive and verify all 3 casts persisted cleanly
    book.clear(); readDB();
    assert(book.size()==3 && book[1].anchorAuthor==L"@Alice" && book[1].anchorOffX==88 && book[2].removed && !book[0].removed);
    // Verify custom Riot ward-select cursor loads cleanly
    assert(getWardSelectCursor(hub) != nullptr);

    // Verify per-ward independent `stay`, non-destructive global mode toggle, single-slot skin preview, and left-click wardPop!
    {
        // 1. Toggle global mode 1 -> 0 via command(): existing stay==true wards stay untouched!
        assert(book.size() >= 2 && book[0].stay && book[1].stay);
        a.hide(); b.hide();
        a.kind = 0; a.boundWin = h; a.persistent = true; a.savedWardIdx = 0; a.center = {200, 200};
        b.kind = 0; b.boundWin = h; b.persistent = true; b.savedWardIdx = 1; b.center = {320, 200};
        command(J{{"op", "config"}, {"key", "mode"}, {"value", 0}});
        assert(cfg.value("mode", -1) == 0 && book[0].stay && book[1].stay && a.active() && b.active());

        // 2. Per-ward hide (`setWardStay(0, false)`): hides ONLY ward #0 while keeping #1 staying and #0 record intact!
        setWardStay(0, false, false);
        assert(!a.active() && b.active() && !book[0].stay && !book[0].removed && book[1].stay);
        book.clear(); readDB();
        assert(!book[0].stay && !book[0].removed && book[1].stay);

        // 3. Legacy mode==2 gracefully falls back to 0 on readDB()
        cfg["mode"] = 2; writeDB();
        readDB();
        assert(cfg.value("mode", -1) == 0);

        // 4. Single-slot skin preview replacement + uniform crisp 2.8s preview duration across ALL skins!
        cfg["greenPreset"] = "bush"; cfg["redPreset"] = "gamerporo";
        spawnPreviewFX(0, {300, 300});
        for (auto& s : fxPool) if (s.active() && s.isPreview) assert(s.untilMs - s.startedMs >= 2700.0 && s.untilMs - s.startedMs <= 2900.0);
        spawnPreviewFX(1, {300, 300});
        for (auto& s : fxPool) if (s.active() && s.isPreview) assert(s.untilMs - s.startedMs >= 2700.0 && s.untilMs - s.startedMs <= 2900.0);
        spawnPreviewFX(0, {300, 300});
        int prevCnt = 0;
        for (auto& s : fxPool) if (s.active() && s.isPreview) prevCnt++;
        assert(prevCnt == 1);
        hidePreviewFX();
        cfg["greenPreset"] = "default"; cfg["redPreset"] = "default";
        prevCnt = 0;
        for (auto& s : fxPool) if (s.active() && s.isPreview) prevCnt++;
        assert(prevCnt == 0);

        // 5. Left-click popover (`wardPop`) renders cleanly and clicking [0] 隐藏 hides only that ward!
        DWORD popEx = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
        wardPop = CreateWindowExW(popEx, L"STATIC", L"", WS_POPUP, -4000, -4000, 186, 36, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        assert(wardPop != nullptr);
        b.kind = 0; b.boundWin = h; b.persistent = true; b.savedWardIdx = 1; b.center = {320, 200}; b.w = b.h = 248;
        onWardClicked(1);
        assert(IsWindowVisible(wardPop) && wardPopWardIdx == 1 && !wardPopPureVfx);
        handleWardPopMsg(wardPop, WM_LBUTTONUP, 0, MAKELPARAM(20, 18)); // button 0 = 隐藏
        assert(!IsWindowVisible(wardPop) && !b.active() && !book[1].stay && !book[1].removed);
        setWardStay(1,true,false);
        b.kind=0;b.boundWin=h;b.persistent=true;b.savedWardIdx=1;
        auto originalUid=book[1].uid;
        onWardClicked(1);insertWard(file,true);
        handleWardPopMsg(wardPop,WM_LBUTTONUP,0,MAKELPARAM(wardPopW-12,wardPopH/2));
        book.clear();readDB();
        assert(wardIndex(originalUid)==2 && book[2].removed && !book[1].removed && !book[0].removed);
        // Moving #0 to trash must not reassign the still-live slot for #1.
        b.hide(); b.kind=0; b.boundWin=h; b.persistent=true; b.savedWardIdx=1;
        auto survivor=book[1].uid;
        retire(0);
        assert(book[0].removed && b.active() && b.savedWardIdx==1 && book.at(b.savedWardIdx).uid==survivor);
        b.hide();
        DestroyWindow(wardPop); wardPop = nullptr;
        uiSurfaces.clear();

        // 6. Studio-clean 48kHz official Riot SFX assets + 48kHz stereo float parser verification
        fs::path assetDir = binary().parent_path().parent_path() / L"assets";
        for (const wchar_t* fn : {L"sfx_ward_green.wav", L"sfx_ward_red.wav", L"sfx_clear.wav", L"sfx_tp.wav"}) {
            ifstream sf(assetDir / fn, ios::binary);
            vector<unsigned char> raw((istreambuf_iterator<char>(sf)), {});
            auto clip = sfxmix::parseWavTo48k(raw);
            assert(clip && clip->frames() >= 48000);
            float pk = 0.f;
            for (float v : clip->lr) pk = max(pk, fabsf(v));
            assert(pk > 0.10f && pk < 0.24f); // warm, gentle non-ear-blasting desktop volume guardrail
        }
        auto synthClip = sfxmix::parseWavTo48k(castfx::sound(false));
        assert(synthClip && synthClip->frames() >= 10000);

        // 7. Verify ALL built-in animated 3D ward skins decode cleanly, composite-key multi-DPI never thrashes, & background cache stays LRU-bounded!
        {
            const char* allSkins[] = {"default", "classic", "notward", "bush", "gamerporo", "kitty", "hextech", "pizza", "penguin", "hotdog", "kkoma", "bloodmoon"};
            for (const char* sn : allSkins) {
                bool red = (string(sn) == "bloodmoon");
                auto sp = assets::skinAnimSpec(sn, red);
                assert(sp.stripResId != 0 && sp.spawnFrames > 0 && sp.spawnDur > 0.f && sp.idlePeriod > 0.f);
                auto stp = getScaledStripByRes(sp.stripResId, 128, false, sp.gridCols, sp.totalFrames);
                assert(stp != nullptr && stp->frameCount == sp.totalFrames && stp->frameCount >= sp.spawnFrames && !stp->px.empty());
                assert(scaledStrips.scaled.size() <= ScaledStripCache::MAX_SCALED);
                assert(scaledStrips.sources.size() <= ScaledStripCache::MAX_SOURCES);
            }
            // Verify composite key (resId, framePx) holds two DPI scales simultaneously without evicting each other!
            auto spNW = assets::skinAnimSpec("notward", false);
            auto s128 = getScaledStripByRes(spNW.stripResId, 128, true, spNW.gridCols, spNW.totalFrames);
            auto s180 = getScaledStripByRes(spNW.stripResId, 180, true, spNW.gridCols, spNW.totalFrames);
            assert(s128 && s180 && s128->framePx == 128 && s180->framePx == 180);
            releaseRawStripSources();
            assert(scaledStrips.scaled.size() <= ScaledStripCache::MAX_SCALED && scaledStrips.sources.empty());
            // Exercise the real PNG decoder at 125% scaling, independent of the host monitor.
            scaledStrips.clear();
            auto bytes = [] {
                size_t total=0;
                for (auto& [_,entry]:scaledStrips.sources) total+=entry.src->px.capacity()*sizeof(uint32_t);
                for (auto& [_,entry]:scaledStrips.scaled) total+=entry.strip->px.capacity()*sizeof(uint32_t);
                return total;
            };
            auto oldCfg=cfg;
            cfg["greenPreset"]="bush";cfg["redPreset"]="bloodmoon";
            for (int pass=0;pass<2;pass++) {
                size_t peak=0;
                for (auto sp:assets::allBuiltInAnimSpecs()) {
                    auto strip=getScaledStripByRes(sp.stripResId,int(sp.drawSz*310/320+.5f),true,sp.gridCols,sp.totalFrames);
                    assert(strip && !strip->px.empty());
                    peak=max(peak,bytes());
                    assert(scaledStrips.scaled.size()<=4 && scaledStrips.sources.size()<=2);
                }
                releaseRawStripSources();
                cout<<"preview cache bytes: peak "<<peak<<" closed "<<bytes()<<endl;
                assert(scaledStrips.sources.empty() && scaledStrips.scaled.size()<=2);
                for (auto& [_,entry]:scaledStrips.scaled)
                    assert(entry.resId==assets::StripBush || entry.resId==assets::StripBlood);
            }
            cfg=oldCfg;
            // Verify retired "arcane" & "lotus" presets are rejected by command("preset")
            cfg["greenPreset"] = "notward";
            command(J{{"op", "preset"}, {"red", false}, {"preset", "arcane"}});
            command(J{{"op", "preset"}, {"red", false}, {"preset", "lotus"}});
            assert(cfg.value("greenPreset", "") == "notward");
            command(J{{"op", "preset"}, {"red", false}, {"preset", "bush"}});
            assert(cfg.value("greenPreset", "") == "bush");

            // Verify per-skin official placement SFX mapping, default/custom fallback, and non-ear-blasting WAV headroom!
            assert(assets::wardSfxResId("hextech", false)   == assets::SfxSkinHextech);
            assert(assets::wardSfxResId("notward", true)    == assets::SfxSkinNotWard);
            assert(assets::wardSfxResId("bloodmoon", true)  == assets::SfxSkinBloodMoon);
            assert(assets::wardSfxResId("kitty", false)     == assets::SfxSkinKitty);
            assert(assets::wardSfxResId("bush", false)      == assets::SfxSkinBush);
            assert(assets::wardSfxResId("gamerporo", true)  == assets::SfxSkinGamerPoro);
            assert(assets::wardSfxResId("pizza", false)     == assets::SfxSkinPizza);
            assert(assets::wardSfxResId("penguin", true)    == assets::SfxSkinPenguin);
            assert(assets::wardSfxResId("hotdog", false)    == assets::SfxSkinHotdog);
            assert(assets::wardSfxResId("kkoma", true)      == assets::SfxSkinKkoma);
            assert(assets::wardSfxResId("default", false)   == assets::SfxWardGreen);
            assert(assets::wardSfxResId("default", true)    == assets::SfxWardRed);
            assert(assets::wardSfxResId("classic", false)   == assets::SfxWardGreen);
            assert(assets::wardSfxResId("custom:u1", false) == assets::SfxWardGreen);
            assert(assets::wardSfxResId("custom:u1", true)  == assets::SfxWardRed);
            for (int sid : {assets::SfxSkinHextech, assets::SfxSkinNotWard, assets::SfxSkinBloodMoon,
                            assets::SfxSkinKitty, assets::SfxSkinBush, assets::SfxSkinGamerPoro,
                            assets::SfxSkinPizza, assets::SfxSkinPenguin, assets::SfxSkinHotdog, assets::SfxSkinKkoma,
                            assets::SfxDeathHextech, assets::SfxDeathNotWard, assets::SfxDeathBloodMoon,
                            assets::SfxDeathKitty, assets::SfxDeathBush, assets::SfxDeathGamerPoro,
                            assets::SfxDeathPizza, assets::SfxDeathPenguin, assets::SfxDeathHotdog, assets::SfxDeathKkoma}) {
                const auto& wav = assets::soundBytes(sid);
                assert(wav.size() > 44 && memcmp(wav.data(), "RIFF", 4) == 0 && memcmp(wav.data() + 8, "WAVE", 4) == 0);
                uint16_t ch = 0, bits = 0; uint32_t sr = 0;
                memcpy(&ch, wav.data() + 22, 2); memcpy(&sr, wav.data() + 24, 4); memcpy(&bits, wav.data() + 34, 2);
                assert(ch == 1 && sr == 48000 && bits == 16);
                int maxAbs = 0;
                for (size_t off = 44; off + 1 < wav.size(); off += 2) {
                    int16_t s = 0; memcpy(&s, wav.data() + off, 2);
                    int a = s < 0 ? -int(s) : int(s);
                    if (a > maxAbs) maxAbs = a;
                }
                assert(maxAbs > 1000 && maxAbs <= 7000); // audible, yet strictly polite headroom (< -13.4 dB)!
            }

            // Verify ALL 13 built-in official 3D ward death animation strips decode cleanly + death SFX mapping!
            for (const char* sn : allSkins) {
                bool red = (string(sn) == "bloodmoon");
                auto dsp = assets::skinDeathSpec(sn, red);
                assert(dsp.stripResId != 0 && dsp.totalFrames > 0 && dsp.dur > 0.f);
                auto dstp = getScaledStripByRes(dsp.stripResId, 128, false, dsp.gridCols, dsp.totalFrames);
                assert(dstp != nullptr && dstp->frameCount == dsp.totalFrames && !dstp->px.empty());
            }
            // Exercise the actual clear transition for both ward types.
            for (auto name : {"pizza","penguin","hotdog","kkoma"}) for(bool red : {false,true}){
                auto key=red?"redPreset":"greenPreset";
                auto prior=cfg.at(key);
                cfg[key]=name;
                a.hide();a.kind=red?1:0;a.persistent=true;a.pureVfx=true;
                a.w=a.h=248; a.center={-4000,-4000}; a.pos=a.center;
                bindSkinToSlot(a,red);
                assert(a.use3dStrip && killWardSlot(0,false));
                assert(a.kind==4 && !a.persistent && !a.pureVfx && a.savedWardIdx==-1);
                assert(a.deathRed==red && a.deathSpec.stripResId==assets::skinDeathSpec(name,red).stripResId);
                a.hide();cfg[key]=prior;
            }
            auto dspRed = assets::skinDeathSpec("default", true);
            assert(dspRed.stripResId == assets::DeathRed && getScaledStripByRes(dspRed.stripResId, 128, false, dspRed.gridCols, dspRed.totalFrames) != nullptr);
            assert(assets::wardDeathSfxResId("pizza") == assets::SfxDeathPizza);
            assert(assets::wardDeathSfxResId("kkoma") == assets::SfxDeathKkoma);
            assert(assets::wardDeathSfxResId("default") == assets::SfxClear);
            assert(assets::wardDeathSfxResId("custom:u1") == assets::SfxClear);
            releaseRawStripSources();
        }

        // 8. Verify VSync idle sleep during fullscreen pause, zero-deadlock shutdown cycles, FxSlot::hide() reset,
        //    and ZERO use-after-free when deleting a custom skin while a preview/pureVfx slot holds s.custom!
        {
            hideFX();
            // 8a. FxSlot::hide() resets all high-res timestamps and custom pointers
            auto& slot = fxPool[0];
            slot.kind = 0; slot.started = 123; slot.until = 456; slot.lastDraw = 789;
            slot.startedMs = 12.3; slot.untilMs = 45.6; slot.lastDrawMs = 78.9;
            slot.hide();
            assert(!slot.active() && slot.started == 0 && slot.until == 0 && slot.lastDraw == 0 &&
                   slot.startedMs == 0.0 && slot.untilMs == 0.0 && slot.lastDrawMs == 0.0 && slot.custom == nullptr);

            // 8b. When paused == true (fullscreen game), an active persistent ward MUST put fxvsync to sleep (0 DwmFlush wakeups!)
            slot.kind = 0; slot.persistent = true; slot.pureVfx = true; slot.boundWin = nullptr;
            slot.center = {200, 200}; slot.w = slot.h = 200;
            paused = true;
            tickFX();
            assert(!fxvsync::active.load() && fxTimerMs == 1000);
            paused = false;
            slot.startedMs=nowMsPrecise()-10000;
            slot.lastDrawMs=nowMsPrecise();
            tickFX();
            assert(!fxvsync::active.load() && fxTimerMs==idleWardMs);
            slot.startedMs=nowMsPrecise();
            tickFX();
            assert(fxvsync::active.load() && fxTimerMs==0);
            slot.hide();
            tickFX();
            assert(!fxvsync::active.load() && fxTimerMs == 0);

            // 8c. Rapid start/stop/shutdown stress on fxvsync (verifies zero condition_variable lost-wakeup deadlock!)
            for (int r = 0; r < 5; r++) {
                fxvsync::setActive(hub, true);
                Sleep(8);
                fxvsync::setActive(hub, false);
                fxvsync::shutdown();
                assert(!fxvsync::active.load() && !fxvsync::started.load());
            }

            // 8d. Deleting a custom skin while BOTH a preview slot AND a pureVfx slot reference it MUST NOT UAF crash!
            CachedCustomSkin dummyCs;
            dummyCs.frames.push_back(make_unique<Gdiplus::Bitmap>(32, 32, PixelFormat32bppPARGB));
            dummyCs.delays.push_back(80);
            customSkinMem["test_uaf_skin"] = move(dummyCs);
            cfg["customSkins"] = J::array({J{{"id", "test_uaf_skin"}, {"name", "uaf"}, {"file", "nonexistent_uaf.png"}, {"red", false}}});
            cfg["greenPreset"] = "custom:test_uaf_skin";
            fxPool[0].kind = 0; fxPool[0].isPreview = true; fxPool[0].persistent = false;
            fxPool[0].started = GetTickCount64(); fxPool[0].until = fxPool[0].started + 5000;
            fxPool[0].startedMs = nowMsPrecise(); fxPool[0].untilMs = fxPool[0].startedMs + 5000.0;
            fxPool[0].custom = &customSkinMem["test_uaf_skin"];
            fxPool[1].kind = 0; fxPool[1].isPreview = false; fxPool[1].persistent = true; fxPool[1].pureVfx = true;
            fxPool[1].center = {-3000, -3000}; fxPool[1].w = fxPool[1].h = 200;
            fxPool[1].started = GetTickCount64(); fxPool[1].until = ULLONG_MAX;
            fxPool[1].startedMs = nowMsPrecise(); fxPool[1].untilMs = 0.0;
            fxPool[1].custom = &customSkinMem["test_uaf_skin"];
            command(J{{"op", "deleteSkin"}, {"id", "test_uaf_skin"}});
            assert(!fxPool[0].active());
            assert(fxPool[1].active() && fxPool[1].custom == nullptr && fxPool[1].use3dStrip);
            assert(cfg.value("greenPreset", "") == "default");
            assert(!customSkinMem.count("test_uaf_skin"));
            fxPool[1].hide();
            tickFX();
            cfg["customSkins"] = J::array();
        }
    }

    DestroyWindow(cslot.hwnd); DestroyWindow(a.hitHwnd); DestroyWindow(b.hitHwnd); DestroyWindow(cslot.hitHwnd);
    cslot.hwnd = a.hitHwnd = b.hitHwnd = cslot.hitHwnd = nullptr;

    // Verify Minimap Hover Preview: thumbnail+video-time card, fast switch to text-only fallback, immediate hide on mouse-leave
    {
        auto pngShot = [&]() -> string {
            Gdiplus::Bitmap bmp(160, 90, PixelFormat32bppPARGB);
            Gdiplus::Graphics gg(&bmp);
            Gdiplus::LinearGradientBrush br(Gdiplus::Point(0, 0), Gdiplus::Point(160, 90),
                Gdiplus::Color(255, 22, 62, 88), Gdiplus::Color(255, 16, 24, 38));
            gg.FillRectangle(&br, 0, 0, 160, 90);
            CLSID clsid{}; UINT num = 0, sz = 0;
            Gdiplus::GetImageEncodersSize(&num, &sz);
            vector<BYTE> buf(sz);
            auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
            Gdiplus::GetImageEncoders(num, sz, enc);
            for (UINT i = 0; i < num; i++) if (wcscmp(enc[i].MimeType, L"image/png") == 0) { clsid = enc[i].Clsid; break; }
            fs::path p = fs::current_path() / L"test_shot.png";
            bmp.Save(p.c_str(), &clsid, nullptr);
            return "file:" + u(p.wstring());
        }();
        DWORD popEx = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
        mapWin = CreateWindowExW(popEx, L"STATIC", L"", WS_POPUP, -4000, -4000, 188, 188, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        mapPreview = CreateWindowExW(popEx | WS_EX_TRANSPARENT, L"STATIC", L"", WS_POPUP, -4000, -4000, 248, 196, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        assert(mapWin && mapPreview);
        cfg["map"] = 0; cfg["size"] = 100; paused = false; action = false; dragging = false; hover = -1;
        book.clear();
        Ward vw; vw.kind = Movie; vw.name = L"B站 2026 关键节点测试视频"; vw.at = 920.0; vw.duration = 1500.0;
        vw.created = time(nullptr); vw.expires = vw.created + 9300; vw.shot = pngShot;
        Ward tw; tw.kind = Quote; tw.name = L"无截图纯文字真眼卡片"; tw.quote = L"插个眼，明天来看";
        tw.created = time(nullptr);
        book.push_back(vw);
        book.push_back(group({tw}));
        recent.clear(); for (int i = 0; i < (int)book.size() && recent.size() < 5; i++) if (!book[i].removed) recent.push_back(i);
        ShowWindow(mapWin, SW_SHOWNA);
        int lastPrevH = 0;
        onPresentLayered = [&](HWND hh, Gdiplus::Bitmap& surf) { if (hh == mapPreview) lastPrevH = (int)surf.GetHeight(); };
        // Hover ward #0 (with screenshot + 15:20 badge)
        route(mapWin, WM_MOUSEMOVE, 0, MAKELPARAM(mapPoints[0].x, mapPoints[0].y));
        assert(hover == 0 && IsWindowVisible(mapPreview) && lastPrevH == 196);
        // Fast switch to ward #1 (no screenshot -> text-only fallback)
        route(mapWin, WM_MOUSEMOVE, 0, MAKELPARAM(mapPoints[1].x, mapPoints[1].y));
        assert(hover == 1 && IsWindowVisible(mapPreview) && lastPrevH == 86);
        // Mouse leave -> immediate hide
        route(mapWin, WM_MOUSELEAVE, 0, 0);
        assert(hover == -1 && !IsWindowVisible(mapPreview));
        onPresentLayered = nullptr;
        DestroyWindow(mapPreview); DestroyWindow(mapWin);
        mapPreview = mapWin = nullptr;
        previewShotCache.clear();
        fs::remove(fs::current_path() / L"test_shot.png");
    }

    cout<<"PASS same-title switches, temporary unknown URL, rapid 3-ward out-of-order multi-cast, content tracking, minimap hover preview, stale capture, slot reuse, file insertion, late index, drag, right-click, cursor and reload"<<endl;
    KillTimer(hub,15); KillTimer(hub,2);
    DestroyWindow(a.hwnd);DestroyWindow(b.hwnd);DestroyWindow(h);DestroyWindow(tip);DestroyWindow(hub);
    shutdownSkinCaches(); assets::shutdown(); Gdiplus::GdiplusShutdown(token);
}

static int video(const string& op, const wstring& tag) {
    if (!tag.starts_with(L"WardFixture-") || !startAX()) return 2;
    cfg["map"]=2;cfg["sound"]=false;
    for (auto h:topWindows()) if (getWindowTitle(h).starts_with(tag)) fixtureWindow=h;
    if (!fixtureWindow) return 14;
    if (op=="restore") {
        readDB(); if(book.size()!=4)return 3;
        for(int i:{2,1,3,0}) {
            auto& row=book[i];auto& w=row.kind==Group?row.items.at(0):row;
            if (i==2) {
                // Same browser, exact duration, different title. A seek would hit the wrong tab.
                assert(!mediaForApp(w.edge?L"edge":L"chrome",tag,L"Different episode",333,w.duration,true).valid);
            }
            if(w.quote!=tag || w.url.substr(w.url.size()-2)!=L"/8" || !w.url.starts_with(L"http://127.0.0.1:") || w.kind!=Movie || row.kind!=(i%2?Group:Movie))return 4;
            double expected = i<2?920:1420;
            RECT r{};auto error=teleport(w,r);
            if(!error.empty()&&!error.starts_with(L"已定位")) {cerr<<u(error)<<endl;return 5;}
            auto m=media(w.edge,tag,tag,-1,w.duration);
            cout<<"TP "<<i<<" expected="<<expected<<" stored="<<w.at<<" read="<<m.time<<endl;
            if(m.title!=tag || abs(w.at-expected)>1 || abs(m.time-w.at)>1)return 6;
        }
        return 0;
    }
    for(auto h:topWindows()) {
        if(!getWindowTitle(h).starts_with(tag))continue;
        Document d; if(!d.read(h)||!d.url.starts_with(L"http://127.0.0.1:"))continue;
        for(double t:{920.,1420.}){
            bool edge; if(!browser(h,edge))return 13;
            auto m=media(edge,tag,tag,t);
            if(m.title.empty()) {cerr<<"Cannot seek fixture"<<endl;return 7;}
            for(bool permanent:{false,true}) {
                auto w=capture(h,{d.box.left+50,d.box.top+50},true);
                if(w.kind!=Movie||w.quote!=tag||abs(w.at-t)>1||w.duration<1499)return 8;
                w.created=time(nullptr);w.expires=w.created+86400;
                book.push_back(permanent?group({w}):w);
                cout<<"capture "<<permanent<<" @"<<w.at<<endl;
            }
        }
        writeDB();return 0;
    }
    cerr<<"No fixture document on this desktop"<<endl;return 9;
}
// Run the actual tray event loop on the fixture desktop. Inject only the chosen
// point and press/release timing; do not synthesize user input or move the mouse.
static HWND testPage;
static CastOrigin press;
static void CALLBACK castCommand(HWND,UINT,UINT_PTR,DWORD) {
    if (!hub || !fs::exists("request.txt"))return;
    string cmd; {ifstream f("request.txt"); getline(f, cmd);}
    if (cmd.empty())return;
    if ((cmd=="barrier" || cmd=="press" || cmd=="release" || cmd=="temporary" || cmd=="permanent") && busy) return;
    fs::remove("request.txt");
    RECT r{};GetWindowRect(testPage,&r);
    if(cmd=="barrier"){ ofstream("ack.txt")<<u(message); return; }
    if(cmd=="docbox"){
        RECT b{};
        thread([&]{ if(startAX()){ Document d; if(d.read(testPage)) b=d.box; ax.Reset(); winrt::uninit_apartment(); } }).join();
        ofstream("ack.txt")<<b.left<<" "<<b.top<<" "<<b.right<<" "<<b.bottom;
        return;
    }
    if(cmd=="extstamp"){ ofstream("ack.txt")<<winStates[testPage].lastExtTrackMs; return; }
    if(cmd=="diag"){
        ostringstream os;
        {
            lock_guard<mutex> lk(content_tracker::mtx);
            os<<"enabled="<<content_tracker::sharedSnap.enabled<<" wins="<<content_tracker::sharedSnap.windows.size()
              <<" wards="<<content_tracker::sharedSnap.wards.size()<<" rev="<<content_tracker::sharedSnap.bookRevision
              <<" curRev="<<bookRevision<<" run="<<content_tracker::running.load()
              <<" ticks="<<content_tracker::dbgTicks.load()<<" docMs="<<content_tracker::dbgDocMs.load()
              <<" loopMs="<<content_tracker::dbgLoopMs.load()<<" fast="<<content_tracker::dbgFastHits.load()
              <<" reacq="<<content_tracker::dbgReacqHits.load()<<" ";
        }
        for(int i=0;i<FX_SLOTS;i++){
            auto& s=fxPool[i];
            if(s.active()) os<<"S"<<i<<"(w="<<s.savedWardIdx<<",it="<<s.savedItemIdx<<",ca="<<s.hasContentAnchor<<",vis="<<s.contentVisible<<",cy="<<s.center.y<<",nr="<<s.contentRect.top<<") ";
        }
        ofstream("ack.txt")<<os.str();
        return;
    }
    if(cmd.starts_with("plant ") || cmd.starts_with("plant_true ")){
        bool perm = cmd.starts_with("plant_true ");
        int x=0, y=0;
        sscanf_s(cmd.c_str() + (perm ? 11 : 6), "%d %d", &x, &y);
        Pick t={testPage,{x,y},0};
        plant(t, perm);
        ofstream("ack.txt")<<cmd;
        return;
    }
    if(cmd=="boost"){
        content_tracker::scrolling(testPage);
        ofstream("ack.txt")<<cmd;
        return;
    }
    if(cmd.starts_with("scrollpct ")){
        double pct=0; sscanf_s(cmd.c_str()+10, "%lf", &pct);
        double cur=-1;
        thread([&]{
            if(!startAX()) return;
            Document d;
            if(d.read(testPage)){
                Ptr<IUIAutomationScrollPattern> sp;
                if(SUCCEEDED(d.e->GetCurrentPatternAs(UIA_ScrollPatternId, IID_PPV_ARGS(&sp))) && sp){
                    if(pct >= 0) sp->SetScrollPercent(UIA_ScrollPatternNoScroll, pct);
                    sp->get_CurrentVerticalScrollPercent(&cur);
                }
            }
            ax.Reset(); winrt::uninit_apartment();
        }).join();
        content_tracker::boost(1200);
        ofstream("ack.txt")<<cur;
        return;
    }
    if(cmd=="go-quote"){
        if(book.empty() || book[0].kind!=Quote || book[0].quote.empty()){
            ofstream("ack.txt")<<"no quote";
            return;
        }
        go(0);
        ofstream("ack.txt")<<"queued";
        return;
    }
    if(cmd=="go-original"){
        if(book.empty() || !book[0].pageUrl.starts_with(L"http://127.0.0.1:") ||
           !book[0].url.starts_with(L"https://x.com/Alice/status/101"))return;
        go(0);go(0); // simulate double-click through the normal asynchronous TP entry
        ofstream("ack.txt")<<"queued";
        return;
    }
    if(cmd=="reply-stale" || cmd=="reply-return" || cmd=="reply-legacy" || cmd=="reply-image"){
        auto w=book.at(0);
        if(cmd=="reply-stale"){w.tabKey+="999.";assert(!w.tabLabel.empty());}
        if(cmd=="reply-legacy")w.viewY=-1;
        if(cmd=="reply-image"){
            w.quote.clear(); w.kind=Page;
            assert(isXReplyTarget(w));
        }
        if(!w.pageUrl.starts_with(L"http://127.0.0.1:") || !w.pageUrl.ends_with(L"/thread"))return;
        wstring err;RECT mark{};int launches=0;
        Result tp;tp.isTp=true;tp.tpRevision=bookRevision;tp.landedTabs.resize(1);
        assert(tpSelection.request(w.uid));tpBusy=true;syncBusyState();
        thread([&]{
            if(!startAX()){err=L"noax";return;}
            // Substitute only the destinations; keep the original X anchor, author and body.
            w.url=w.pageUrl+L"/detail";
            err=returnToReply(w,{w.pageUrl,w.url},mark,[&](const Ward& t){
                ++launches;ofstream("launch.txt")<<u(t.url);
                return t.url==w.url;
            },&tp.landedTabs[0]);
            ax.Reset();winrt::uninit_apartment();
        }).join();
        complete(tp);
        ofstream response("ack.txt");
        response<<launches<<" "<<mark.top<<" "<<mark.bottom<<" ";
        if(w.picture)response<<mark.left<<" "<<mark.right<<" ";
        response<<u(err);
        return;
    }
    if(cmd.starts_with("tpbench ")){
        int idx=0, castFlag=1;
        sscanf_s(cmd.c_str()+8, "%d %d", &idx, &castFlag);
        auto w = book.at(idx);
        ULONGLONG total = 0;
        wstring err;
        thread([&]{
            if(!startAX()){ err=L"noax"; return; }
            auto t0 = GetTickCount64();
            RECT mark{};
            if (castFlag) {
                PreparedTarget prep = prepareTeleport(w);
                auto el = GetTickCount64() - t0;
                if (el < 560) Sleep(DWORD(560 - el));
                err = teleport(w, mark, &prep);
            } else {
                err = teleport(w, mark, nullptr);
            }
            total = GetTickCount64() - t0;
            ax.Reset(); winrt::uninit_apartment();
        }).join();
        ofstream("ack.txt") << total << " " << u(err);
        return;
    }
    Pick t={testPage,{r.left+160,r.top+240},3};
    if(cmd=="press"){
        press=rememberOrigin(testPage);
        if(!press.url.valid() || press.url.wait_for(chrono::seconds(2))!=future_status::ready ||
            !press.url.get().ends_with(L"/123")){ofstream("failed.txt")<<"origin";return;}
    }else if(cmd=="release")plant(t,true,move(press));
    else if(cmd=="temporary"||cmd=="permanent")plant(t,cmd=="permanent");
    ofstream("ack.txt")<<cmd;
}
// One-shot observation. Never launch, focus, select, scroll or write user data.
// Compare the newest saved X reply against the exposed Edge documents.
static int checkX() {
    if (!startAX()) return 2;
    vector<HWND> pages;
    for (auto h : topWindows()) {
        bool edge=false;
        if (!IsIconic(h) && browser(h,edge) && edge &&
            !xId(Document::readRawUrl(h)).empty()) pages.push_back(h);
    }
    if (pages.empty()) { cout<<"NO_VISIBLE_EDGE_X_THREAD"<<endl; return 3; }
    wchar_t local[32768]{};
    auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
    if (!n || n>=32768) return 6;
    auto data=readSavedData(profileDir(fs::path(local))/L"data.bin");
    Ward saved; bool found=false;
    auto consider=[&](const Ward& w) {
        if (!w.removed && (!w.expires || w.expires>time(nullptr)) &&
            isXReplyTarget(w) && !xId(w.anchorId).empty() && (!found || w.created>saved.created)) {
            saved=w; found=true;
        }
    };
    for (auto& entry:data.at("list")) {
        auto w=decode(entry);
        if (w.removed || (w.expires && w.expires<=time(nullptr))) continue;
        consider(w);
        for (auto& item:w.items) consider(item);
    }
    if (!found) { cout<<"NO_SAVED_X_REPLY"<<endl; return 4; }
    int matched=0, visible=0;
    for (auto h:pages) {
        Document d;
        if (!d.read(h,false) || !browsertabs::linked(saved,d.url)) continue;
        ++matched;
        Element node,container,scroll;
        if (!d.findAnchorReadOnly(saved.quote,saved.anchorId,saved.anchorAuthor,saved.anchorContext,node,container,scroll)) continue;
        RECT r{},intersection{}; BOOL off=TRUE;
        if (SUCCEEDED(node->get_CurrentIsOffscreen(&off)) && !off &&
            SUCCEEDED(node->get_CurrentBoundingRectangle(&r)) && IntersectRect(&intersection,&r,&d.box) &&
            sameReplyPage(d.url,Document::readRawUrl(h))) ++visible;
    }
    cout<<"MATCHING_WINDOWS="<<matched<<" VISIBLE_REPLY="<<visible<<endl;
    return visible==1?0:5;
}
int main(int argc,char** argv) {
    testing=true; SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        if (argc==2 && string(argv[1])=="check-x") {
            try { return checkX(); } catch (...) { cerr<<"CHECK_UNAVAILABLE"<<endl; return 6; }
        }
        if(argc==3 && (string(argv[1])=="tabs" || string(argv[1])=="comments" || string(argv[1])=="comments_live")){
            wchar_t desk[200]{};
            GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desk,sizeof desk,nullptr);
            if(!wstring(desk).starts_with(L"WardTabs-") || !fs::exists("fixture.local"))return 21;
            testPage=(HWND)_strtoui64(argv[2],nullptr,10);
            fixtureWindow=testPage;
            if(string(argv[1])!="comments_live" && !getWindowTitle(testPage).starts_with(desk))return 22;
            if(string(argv[1])!="tabs") { testing=false; labMode=true; }
            SetTimer(nullptr,0,20,castCommand);
            wchar_t arg[]=L"--lab";
            return wWinMain(GetModuleHandle(nullptr),nullptr,arg,0);
        }
        if(argc==3 && string(argv[1])=="mapproof"){
            Gdiplus::GdiplusStartupInput in; ULONG_PTR token{};
            Gdiplus::GdiplusStartup(&token,&in,nullptr);
            CLSID pngClsid{}; UINT num=0, sz=0;
            Gdiplus::GetImageEncodersSize(&num,&sz);
            vector<BYTE> buf(sz);
            auto* enc=(Gdiplus::ImageCodecInfo*)buf.data();
            Gdiplus::GetImageEncoders(num,sz,enc);
            for(UINT i=0;i<num;i++) if(wcscmp(enc[i].MimeType,L"image/png")==0){ pngClsid=enc[i].Clsid; break; }
            fs::path outDir = wide(argv[2]);
            fs::create_directories(outDir);
            fs::path shotPath = outDir / L"sample_video_shot.png";
            {
                Gdiplus::Bitmap thumb(320, 180, PixelFormat32bppPARGB);
                Gdiplus::Graphics gg(&thumb);
                gg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                Gdiplus::LinearGradientBrush bg(Gdiplus::Point(0,0), Gdiplus::Point(320,180),
                    Gdiplus::Color(255,15,29,48), Gdiplus::Color(255,22,18,38));
                gg.FillRectangle(&bg, 0, 0, 320, 180);
                Gdiplus::SolidBrush glow(Gdiplus::Color(90, 52, 211, 153));
                gg.FillEllipse(&glow, 96, 22, 128, 108);
                Gdiplus::SolidBrush playBg(Gdiplus::Color(180, 11, 15, 23));
                gg.FillEllipse(&playBg, 134, 54, 52, 52);
                Gdiplus::Point tri[3]={{154,68},{154,92},{174,80}};
                Gdiplus::SolidBrush white(Gdiplus::Color(240, 241, 245, 249));
                gg.FillPolygon(&white, tri, 3);
                Gdiplus::SolidBrush barBg(Gdiplus::Color(120, 255, 255, 255));
                gg.FillRectangle(&barBg, 16, 156, 288, 5);
                Gdiplus::SolidBrush barFg(Gdiplus::Color(255, 56, 189, 248));
                gg.FillRectangle(&barFg, 16, 156, 178, 5);
                thumb.Save(shotPath.c_str(), &pngClsid, nullptr);
            }
            DWORD popEx = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
            mapWin = CreateWindowExW(popEx, L"STATIC", L"", WS_POPUP, -4000, -4000, 188, 188, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            mapPreview = CreateWindowExW(popEx | WS_EX_TRANSPARENT, L"STATIC", L"", WS_POPUP, -4000, -4000, 248, 196, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            cfg["map"]=0; cfg["size"]=100; cfg["mapStyle"]="rift"; paused=false; action=false; dragging=false;
            book.clear();
            Ward w0; w0.kind=Movie; w0.name=L"LOL 2026 视野控制教学 · 河道真假眼详解"; w0.at=920.0; w0.duration=1500.0;
            w0.created=time(nullptr); w0.expires=w0.created+8100; w0.shot="file:"+u(shotPath.wstring());
            Ward w1; w1.kind=Quote; w1.name=L"@Alice：插个眼，明天来看后续"; w1.quote=L"插个眼，明天来看后续"; w1.created=time(nullptr);
            Ward w2; w2.kind=Page; w2.name=L"GitHub PR #42"; w2.created=time(nullptr); w2.expires=w2.created+3600;
            book.push_back(w0); book.push_back(group({w1})); book.push_back(w2);
            recent.clear(); for (int i = 0; i < (int)book.size() && recent.size() < 5; i++) if (!book[i].removed) recent.push_back(i);
            ShowWindow(mapWin, SW_SHOWNA);
            wstring saveTarget;
            onPresentLayered = [&](HWND, Gdiplus::Bitmap& surf){ if(!saveTarget.empty()) surf.Save(saveTarget.c_str(), &pngClsid, nullptr); };
            hover=0; saveTarget=(outDir/L"map_h0.png").wstring(); renderMapWin();
            saveTarget=(outDir/L"prev_shot.png").wstring(); renderMapPreview(0);
            hover=1; saveTarget=(outDir/L"map_h1.png").wstring(); renderMapWin();
            saveTarget=(outDir/L"prev_text.png").wstring(); renderMapPreview(1);
            onPresentLayered=nullptr;
            DestroyWindow(mapPreview); DestroyWindow(mapWin); previewShotCache.clear();
            shutdownSkinCaches(); assets::shutdown(); Gdiplus::GdiplusShutdown(token);
            return 0;
        }
        if(argc==3 && (string(argv[1])=="capture"||string(argv[1])=="restore")){
            if (!fs::exists("fixture.local"))return 11;
            return video(argv[1],wide(argv[2]));
        }
        auto dir=fs::temp_directory_path()/("CtrlWardChecks-"+to_string(GetCurrentProcessId())+"-"+to_string(GetTickCount64()));
        auto old=fs::current_path(); if(!fs::create_directory(dir))return 10;
        fs::current_path(dir);
        auto legacy=dir/L"WardTheWay", current=dir/L"CtrlWard";
        assert(profileDir(dir)==current);
        fs::create_directory(legacy);
        ofstream(legacy/L"data.bin")<<"previous";
        fs::create_directories(current/L"shots");
        assert(profileDir(dir)==legacy);
        ofstream(current/L"data.bin")<<"current";
        assert(profileDir(dir)==current);
        fs::remove(current/L"data.bin");fs::remove(current/L"shots");fs::remove(current);
        fs::remove(legacy/L"data.bin");fs::remove(legacy);
        cout<<"PASS new and legacy profile selection"<<endl;
        checkState();
        fs::remove("data.bin");fs::current_path(old);fs::remove(dir);
        return 0;
    } catch(const wstring& s){cerr<<u(s)<<endl;return 12;}
}
