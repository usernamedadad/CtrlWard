#pragma once
// Read only browser chrome. In-page ARIA tablists must never be activated.
namespace browsertabs {
struct Entry {
    Element element;
    string id;
    bool active=false;
};
inline string processKey(HWND h){
    DWORD pid=0;GetWindowThreadProcessId(h,&pid);
    HANDLE p=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!p)return {};
    FILETIME start{},ended{},kernel{},user{};
    bool ok=GetProcessTimes(p,&start,&ended,&kernel,&user);
    CloseHandle(p);
    if(!ok)return {};
    return to_string(pid)+"."+to_string(start.dwHighDateTime)+"."+to_string(start.dwLowDateTime)+":";
}
inline string runtimeKey(IUIAutomationElement* e,const string& prefix){
    SAFEARRAY* a=nullptr;
    if(prefix.empty()||FAILED(e->GetRuntimeId(&a))||!a)return {};
    string out;
    LONG lo=0,hi=-1;
    if(SafeArrayGetDim(a)==1 && SafeArrayGetElemsize(a)==sizeof(int) &&
       SUCCEEDED(SafeArrayGetLBound(a,1,&lo)) && SUCCEEDED(SafeArrayGetUBound(a,1,&hi)) &&
       hi>=lo && hi-lo<32){
        out=prefix;
        for(LONG i=lo;i<=hi;++i){
            int x=0;
            if(FAILED(SafeArrayGetElement(a,&i,&x))){out.clear();break;}
            out+=to_string(x)+".";
        }
    }
    SafeArrayDestroy(a);return out;
}
inline bool chromeElement(Element e,Element root){
    Ptr<IUIAutomationTreeWalker> walker;
    if(FAILED(ax->get_RawViewWalker(&walker))||!walker)return false;
    for(int i=0;e&&i<24;i++){
        BOOL equal=FALSE;
        if(SUCCEEDED(ax->CompareElements(e.Get(),root.Get(),&equal))&&equal)return true;
        CONTROLTYPEID type{};
        if(FAILED(e->get_CurrentControlType(&type))||type==UIA_DocumentControlTypeId)return false;
        Element parent;
        if(FAILED(walker->GetParentElement(e.Get(),&parent)))return false;
        e=move(parent);
    }
    return false;
}
inline vector<Entry> entries(HWND h,bool selectedOnly=false){
    vector<Entry> r;
    Element root,bar;
    Ptr<IUIAutomationCondition> bars,tabs,selected,both;
    if(!ax||FAILED(ax->ElementFromHandle(h,&root))||!root)return r;
    VARIANT v{};v.vt=VT_I4;v.lVal=UIA_TabControlTypeId;
    if(FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&bars))||
       FAILED(root->FindFirst(TreeScope_Descendants,bars.Get(),&bar))||!bar ||
       !chromeElement(bar,root))return r;
    v.lVal=UIA_TabItemControlTypeId;
    if(FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&tabs)))return r;
    if(selectedOnly){
        v.vt=VT_BOOL;v.boolVal=VARIANT_TRUE;
        if(FAILED(ax->CreatePropertyCondition(UIA_SelectionItemIsSelectedPropertyId,v,&selected))||
           FAILED(ax->CreateAndCondition(tabs.Get(),selected.Get(),&both)))return r;
    }
    Ptr<IUIAutomationElementArray> list;
    if(FAILED(bar->FindAll(TreeScope_Descendants,selectedOnly?both.Get():tabs.Get(),&list))||!list)return r;
    int count=0;list->get_Length(&count);
    auto prefix=processKey(h);
    for(int i=0;i<count && !tpwork::cancelled();i++){
        Element tab;
        if(FAILED(list->GetElement(i,&tab))||!tab)continue;
        VARIANT b{};
        tab->GetCurrentPropertyValue(UIA_SelectionItemIsSelectedPropertyId,&b);
        bool active=b.vt==VT_BOOL&&b.boolVal;VariantClear(&b);
        r.push_back({tab,runtimeKey(tab.Get(),prefix),active});
    }
    return r;
}
inline void remember(HWND h,Ward& w){
    auto tabs=entries(h,true);
    if(tabs.empty()){
        tabs=entries(h);
        erase_if(tabs,[](const Entry& t){return !t.active;});
    }
    if(tabs.size()==1 && tabs[0].active){
        w.tabLabel=trim(prop(tabs[0].element.Get(),UIA_NamePropertyId));
        w.tabKey=tabs[0].id;
    }
}
inline bool select(const Entry& t){
    if(t.active)return true;
    // Chromium may block SelectionItem.Select for two seconds after switching.
    // Use the tab's own default action, then verify selection and document in recall().
    Ptr<IUIAutomationLegacyIAccessiblePattern> legacy;
    if(SUCCEEDED(t.element->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId,IID_PPV_ARGS(&legacy))) && legacy &&
       !tpwork::cancelled() && SUCCEEDED(legacy->DoDefaultAction()))return true;
    Ptr<IUIAutomationSelectionItemPattern> control;
    return SUCCEEDED(t.element->GetCurrentPatternAs(UIA_SelectionItemPatternId,IID_PPV_ARGS(&control))) &&
           control && !tpwork::cancelled() && SUCCEEDED(control->Select());
}
// Never select by name or index. Browser process restarts invalidate runtime IDs.
inline bool matchesBrowser(HWND h,const Ward& w){
    bool edge=false;wstring path;
    if(!browser(h,edge,&path))return false;
    if(!w.appName.empty() && fs::path(w.appName).extension()==L".exe")
        return !_wcsicmp(fs::path(path).filename().c_str(),fs::path(w.appName).filename().c_str());
    return edge==w.edge;
}
struct Recall { HWND window=nullptr; wstring failure; };
inline bool linked(const Ward& w,const wstring& url){
    return (!w.pageUrl.empty() && sameReplyPage(w.pageUrl,url)) ||
           sameReplyPage(w.url,url) || sameWebPageUrl(url,w.pageUrl,w.url);
}
inline void landing(HWND h,const Ward& w,string* key){
    if(!key || tpwork::cancelled())return;
    auto selected=entries(h,true);
    if(selected.size()!=1 || selected.front().id.empty())return;
    Document d;
    if(d.read(h,false) && linked(w,d.url))*key=selected.front().id;
}
// A minimized Edge window can expose its document and an empty tab strip.
// Restore only the original browser window. A matching process alone is not
// enough: multiple Edge windows share one process.
inline bool ownsTab(HWND h,const string& prefix,const string& tabKey){
    Element root;
    if(!ax || prefix.empty() || FAILED(ax->ElementFromHandle(h,&root)) || !root)return false;
    auto windowKey=runtimeKey(root.Get(),prefix);
    return !windowKey.empty() && tabKey.size()>windowKey.size() && tabKey.starts_with(windowKey);
}
inline bool restoreForRecall(HWND h){
    if(!IsIconic(h))return true;
    if(tpwork::cancelled() || !ShowWindowAsync(h,SW_RESTORE))return false;
    auto until=GetTickCount64()+1800;
    while(IsWindow(h) && IsIconic(h) && GetTickCount64()<until && tpwork::wait(45)){}
    return IsWindow(h) && !IsIconic(h) && !tpwork::cancelled();
}
inline Recall recall(const Ward& w,const vector<HWND>& windows){
    if(w.tabKey.empty())return {};
    HWND unreadable=nullptr;
    for(auto h:windows){
        if(tpwork::cancelled())break;
        DWORD pid=0;GetWindowThreadProcessId(h,&pid);
        if(!w.tabKey.starts_with(to_string(pid)+"."))continue;
        auto prefix=processKey(h);
        if(prefix.empty() || !w.tabKey.starts_with(prefix) || !matchesBrowser(h,w))continue;
        const bool wasMinimized=IsIconic(h)!=FALSE;
        if(wasMinimized){
            if(!ownsTab(h,prefix,w.tabKey))continue;
            if(!restoreForRecall(h))return {nullptr,L"原浏览器窗口未能恢复"};
        }
        auto tabs=entries(h,true);
        if(tabs.size()!=1 || tabs.front().id!=w.tabKey)tabs=entries(h);
        if(tabs.empty() && (wasMinimized || ownsTab(h,prefix,w.tabKey))){
            auto until=GetTickCount64()+(wasMinimized?1600:550);
            while(tabs.empty() && GetTickCount64()<until && tpwork::wait(90))tabs=entries(h);
            if(tabs.empty())unreadable=h;
        }
        for(const auto& tab:tabs){
            if(tab.id!=w.tabKey)continue;
            if(!select(tab))return {nullptr,L"原标签页仍在，暂时无法切换"};
            auto end=GetTickCount64()+(tab.active?1600:2600);
            wstring settledOtherUrl;
            ULONGLONG otherSince=0;
            do{
                if(tpwork::cancelled())break;
                Document doc;
                bool readOk=doc.read(h,false);
                if(readOk && linked(w,doc.url)){
                    // Same URL in two tabs: selection must settle before using coordinates.
                    if(!tab.active){
                        auto now=entries(h,true);
                        if(now.size()!=1 || now.front().id!=w.tabKey)continue;
                    }
                    return {h,{}};
                }
                if(readOk && isweb(doc.url) && !linked(w,doc.url)){
                    bool tabSelected=tab.active;
                    if(!tabSelected){
                        auto now=entries(h,true);
                        tabSelected=(now.size()==1 && now.front().id==w.tabKey);
                    }
                    if(tabSelected){
                        if(settledOtherUrl!=doc.url){settledOtherUrl=doc.url;otherSince=GetTickCount64();}
                        else if(GetTickCount64()-otherSince>=450){
                            // A background switch can expose the previous document
                            // long after the tab strip reports the new selection.
                            if(!tab.active && (!xId(w.anchorId).empty() || w.pageUrl.starts_with(L"https://x.com/")))continue;
                            // The original tab has clearly navigated to a different loaded webpage
                            // (e.g. clicked another video in the same tab): fall through so TP can reopen cleanly!
                            return {};
                        }
                    }
                }
            }while(tpwork::wait(90)&&GetTickCount64()<end);
            // A known tab can be navigating. Do not create a duplicate on a slow switch.
            return {nullptr,L"原标签页内容已变化或仍在加载"};
        }
    }
    if(unreadable && !tpwork::cancelled()){
        // An unreadable strip must not veto an already displayed, verified page.
        for(auto h:windows){
            if(!matchesBrowser(h,w))continue;
            Document d;
            if(d.read(h,false) && linked(w,d.url))return {h,{}};
        }
        return {nullptr,L"原窗口已恢复，仍无法确认后台标签页"};
    }
    return {};
}
}
