RECT stripWork{};
bool stripAtTop = false;
float stripScale = 1.f;

wstring stripKeyLabel() {
    int m1 = cfg.contains("mods") && cfg["mods"].is_array() && cfg["mods"].size() > 1 ? cfg["mods"][1].get<int>() : 0;
    wstring key = m1 == 2 ? L"" : (m1 == 1 ? L"Ctrl+Alt+" : L"Alt+");
    key += wchar_t(cfg["keys"][1].get<int>());
    return key;
}

void renderStrip(bool showNow = false) {
    if (!strip || !collecting) return;
    UINT dpi = dpiForPoint({(stripWork.left + stripWork.right) / 2, (stripWork.top + stripWork.bottom) / 2});
    stripScale = max(1.f, dpi / 96.f);
    wstring key = stripKeyLabel();
    auto L = ribbon::measure(staged, key, busy);
    int maxW = max(240, int(stripWork.right - stripWork.left - 16));
    int winW = int(ceilf(L.winW * stripScale));
    if (winW > maxW) {
        stripScale = float(maxW) / float(max(1, L.winW));
        winW = maxW;
    }
    int winH = max(1, int(ceilf(L.winH * stripScale)));
    int x = (stripWork.left + stripWork.right - winW) / 2;
    int y = stripAtTop ? (stripWork.top + 8) : (stripWork.bottom - winH - 6);
    POINT pos{x, y};
    presentLayered(strip, winW, winH, &pos, 255, [&](Gdiplus::Graphics& g) {
        g.ScaleTransform(stripScale, stripScale);
        ribbon::draw(g, staged, key, busy, stripHover);
    });
    if (showNow) ShowWindow(strip, SW_SHOWNA);
}

void refreshStrip() {
    if (collecting) renderStrip(false);
}

void cancelBatch(bool drop=true){
    holding=false;KillTimer(hub,21);
    if(escapeBound){UnregisterHotKey(hub,88);escapeBound=false;}
    ShowWindow(strip,SW_HIDE);collecting=false;editGroup=-1;staged={};++batch;
    if(drop)hideArt();
}
void confirmBatch(){
    if(!collecting||busy||staged.items.empty())return;
    auto count=staged.items.size();bool ok=false;
    if(editGroup>=0){
        int ix=wardIndex(editingUid);
        if(ix<0 || book[ix].removed){cancelBatch();return;}
        auto& items=book.at(ix).items;
        items.insert(items.end(),staged.items.begin(),staged.items.end());ok=commit();
    }else ok=insertWard(group(staged.items),true);
    if(ok){for(auto& s:fxPool)if(s.active()&&s.persistent&&!s.pureVfx&&s.savedWardIdx<0)s.hide();cancelBatch(false);notifyUser(L"真眼已保存   ·   "+to_wstring(count)+L" 个目标");}
}
void selectMode(int edit){
    if(collecting||busy||action)return;
    editingUid=edit>=0 ? book.at(edit).uid : string{};
    collecting=true;++batch;editGroup=edit;staged={};stripHover=-1;
    POINT p;GetCursorPos(&p);MONITORINFO info{sizeof(info)};
    GetMonitorInfo(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&info);
    stripWork=info.rcWork;
    int estH=MulDiv(ribbon::H,(int)GetDpiForSystem(),96);
    // Put the dynamic island pill opposite the cursor. Do not activate it or intercept clicks elsewhere.
    stripAtTop = p.y > stripWork.bottom - estH - 40;
    renderStrip(true);
    escapeBound=!!RegisterHotKey(hub,88,MOD_NOREPEAT,VK_ESCAPE);
}
void trueDown(POINT p){
    if(holding)return;
    if(tpBusy||activeCasts>=6){notifyUser(L"正在处理上一项，请稍候");return;}
    auto h=realWindowAtPoint(p,false);
    if(collecting){plant({h,p,0},true);return;}
    pressedOrigin=rememberOrigin(h);
    pressedWindow=h;pressedAt=p;pressed=GetTickCount64();holding=true;
    SetTimer(hub,21,12,nullptr);
}
void trueTick(){
    if(!holding)return;
    auto key=cfg["keys"][1].get<int>();
    bool longPress=GetTickCount64()-pressed>=320;
    if(!longPress&&(GetAsyncKeyState(key)&0x8000))return;
    holding=false;KillTimer(hub,21);
    if(tpBusy||activeCasts>=6||action||paused)return;
    if(longPress)selectMode();
    plant({pressedWindow,pressedAt,0},true,move(pressedOrigin));
}
LRESULT barEvent(HWND h,UINT m,WPARAM a,LPARAM b){
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(m==WM_MOUSELEAVE){stripHover=-1;refreshStrip();return 0;}
    if(m==WM_MOUSEMOVE){
        float sc=max(0.5f,stripScale);
        int idx=ribbon::hit(staged,stripKeyLabel(),busy,short(LOWORD(b))/sc,short(HIWORD(b))/sc);
        if(idx!=stripHover){stripHover=idx;refreshStrip();}
        TRACKMOUSEEVENT te{sizeof(te),TME_LEAVE,h,0};TrackMouseEvent(&te);return 0;
    }
    if(m==WM_MOUSEWHEEL){staged.scroll(short(HIWORD(a)));refreshStrip();return 0;}
    if(m==WM_LBUTTONUP){
        float sc=max(0.5f,stripScale);
        int idx=ribbon::hit(staged,stripKeyLabel(),busy,short(LOWORD(b))/sc,short(HIWORD(b))/sc);
        if(idx==4)cancelBatch();
        else if(idx==3)confirmBatch();
        else if(idx>=0&&idx<3){staged.eraseAt(staged.first+idx);stripHover=-1;refreshStrip();}
        return 0;
    }
    if(m==WM_CLOSE){cancelBatch();return 0;}
    return DefWindowProc(h,m,a,b);
}
