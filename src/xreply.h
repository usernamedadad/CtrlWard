#pragma once
// X replies keep the original conversation separate from the reply permalink.
struct ReplyRoutes {
    wstring thread,reply;
    wstring reopen()const{return reply.empty()?thread:reply;}
    bool direct(const wstring& url)const{return !reply.empty() && sameReplyPage(reply,url);}
};
inline ReplyRoutes xRoutes(const Ward& w) {
    auto reply=xStatus(w.anchorId);
    if(reply.empty())reply=xStatus(w.url);
    return {xStatus(w.pageUrl),reply};
}
// Old records stored a physical cursor offset from the window and the text.
// Estimate the original viewport from the current browser frame, never a
// different tab's coordinates. Missing geometry gets a readable default.
inline int replyViewY(const Ward& w,RECT window,RECT view){
    if(w.viewY>=0 && w.viewY<=10000)return w.viewY;
    const auto oldHeight=static_cast<long long>(w.layout.bottom)-w.layout.top;
    const auto chromeTop=static_cast<long long>(view.top)-window.top;
    const auto chromeBottom=static_cast<long long>(window.bottom)-view.bottom;
    const auto height=oldHeight-chromeTop-chromeBottom;
    const auto top=static_cast<long long>(w.relY)-w.anchorOffY-chromeTop;
    if(w.hasContentAnchor && w.relY>=0 && chromeTop>=0 && chromeBottom>=0 &&
       height>=180 && top>=0 && top<height)
        return int(lround(10000.0*top/height));
    return 3300;
}
inline bool expandReplies(Document& d) {
    VARIANT v{}; v.vt=VT_I4;v.lVal=UIA_ButtonControlTypeId;
    Ptr<IUIAutomationCondition> buttons;
    Ptr<IUIAutomationElementArray> list;
    if(FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&buttons)) ||
       FAILED(d.e->FindAll(TreeScope_Descendants,buttons.Get(),&list))||!list)return false;
    int n=0;list->get_Length(&n);
    Element one;
    for(int i=0;i<n;i++){
        Element a;list->GetElement(i,&a);if(!a)continue;
        auto label=trim(prop(a.Get(),UIA_NamePropertyId));
        if(label!=L"显示更多回复" && label!=L"查看回复" && label!=L"显示回复" && label!=L"展开回复" &&
           label!=L"Show replies" && label!=L"Show more replies" && label!=L"View replies")continue;
        if(one)return false;
        one=a;
    }
    Ptr<IUIAutomationInvokePattern> inv;
    return one && SUCCEEDED(one->GetCurrentPatternAs(UIA_InvokePatternId,IID_PPV_ARGS(&inv))) && inv && !tpwork::cancelled() && SUCCEEDED(inv->Invoke());
}
// A lookup may reuse a second *existing* tab, but owns at most one new page.
struct ReplyPages {
    bool requested=false;
    template<class Launch> bool openOnce(Launch launch){
        if(requested || tpwork::cancelled())return false;
        requested=true;
        return launch();
    }
};
inline bool xDocument(HWND h,const Ward& w,Document& d){
    return browsertabs::matchesBrowser(h,w) && d.read(h,false);
}
inline bool xPageDown(Document& d){
    Ptr<IUIAutomationScrollPattern> scroll;
    BOOL can=FALSE;
    if(!d.e || FAILED(d.e->GetCurrentPatternAs(UIA_ScrollPatternId,IID_PPV_ARGS(&scroll))) ||
       !scroll || FAILED(scroll->get_CurrentVerticallyScrollable(&can)) || !can || tpwork::cancelled())return false;
    return SUCCEEDED(scroll->Scroll(ScrollAmount_NoAmount,ScrollAmount_LargeIncrement));
}
template<class Launch>
inline wstring returnToReply(const Ward& w,const ReplyRoutes& routes,RECT& mark,Launch launch,string* landing=nullptr){
    mark={};
    auto source=browsertabs::recall(w,topWindows());
    if(!source.failure.empty())return source.failure;
    auto reopen=routes.reopen();
    if(reopen.empty() && !source.window)return L"未找到原评论";
    ReplyPages pages;
    HWND original=source.window,detail=nullptr;
    wstring originUrl=w.pageUrl;
    if(original){
        Document d;
        if(!xDocument(original,w,d) || !browsertabs::linked(w,d.url))return L"原标签页已切换";
        originUrl=d.url;
    }
    auto find=[&](){
        for(auto h:topWindows()){
            if(tpwork::cancelled())break;
            Document d;
            if(!xDocument(h,w,d))continue;
            if(pages.requested){
                // After launch follow only the requested status. Never switch to
                // another tab that happened to load the parent during navigation.
                if(sameReplyPage(d.url,reopen)){original=h;originUrl=d.url;break;}
            }else if(!w.pageUrl.empty() && sameReplyPage(d.url,w.pageUrl)){
                original=h;originUrl=d.url;break;
            }else if(routes.direct(d.url))detail=h;
        }
    };
    if(!original)find();
    if(!original && !detail && tpwork::wait(150))find();
    // If Chromium recreated the tab object, its runtime ID changed.
    // A unique label in the original process is only a candidate. Require
    // verified selection AND matching URL before using any page coordinates.
    if(!original && !detail && !w.tabLabel.empty()){
        Ward candidate=w;
        HWND window=nullptr;
        browsertabs::Entry previous;
        for(auto h:topWindows()){
            if(!browsertabs::matchesBrowser(h,w))continue;
            auto prefix=browsertabs::processKey(h);
            if(prefix.empty() || (!w.tabKey.empty() && !w.tabKey.starts_with(prefix)))continue;
            auto tabs=browsertabs::entries(h);
            for(auto& t:tabs){
                if(t.active || trim(prop(t.element.Get(),UIA_NamePropertyId))!=w.tabLabel)continue;
                if(window || t.id.empty())return L"有同名标签页，请切回原页再传送";
                window=h;candidate.tabKey=t.id;
                for(auto& old:tabs)if(old.active)previous=old;
            }
        }
        if(window){
            auto recovered=browsertabs::recall(candidate,{window});
            if(!recovered.window){
                auto selected=browsertabs::entries(window,true);
                if(previous.element && selected.size()==1 && selected.front().id==candidate.tabKey){
                    previous.active=false;browsertabs::select(previous);
                }
                return L"无法确认原标签页，请切回原页再传送";
            }
            original=window;
            Document d;
            if(!xDocument(window,w,d) || !browsertabs::linked(w,d.url))return L"原标签页已切换";
            originUrl=d.url;
        }
    }
    auto end=GetTickCount64()+11500;
    if(!original && !detail){
        Ward target=w;target.url=reopen;
        if(!pages.openOnce([&]{return launch(target);}))return L"浏览器启动失败";
        auto until=GetTickCount64()+6500;
        while(!original && GetTickCount64()<until && tpwork::wait(120))find();
    }
    auto locate=[&](HWND h,const wstring& url,bool expand,DWORD budget)->int{
        auto started=GetTickCount64(),until=min(end,started+budget);
        auto scrollAt=started+2300;
        tpwork::ReplyWatch watch(h);
        bool direct=routes.direct(url);
        unsigned steps=0;
        bool expanded=false, seen=false;
        while(!tpwork::cancelled() && GetTickCount64()<until){
            if(!IsWindow(h))return -1;
            Document d;
            if(!xDocument(h,w,d)){tpwork::wait(180);continue;}
            if(tpwork::cancelled() || !sameReplyPage(d.url,url))return -1;
#ifndef CTRLWARD_ISOLATED_FIXTURE
            if(IsIconic(h)){
                ShowWindowAsync(h,SW_RESTORE);
                tpwork::wait(200);continue;
            }
#endif
            if(expand && !expanded){
                if(!expandReplies(d))return 0;
                expanded=true;tpwork::wait(250);continue;
            }
            RECT found{};
            bool frame=direct && pages.requested;
            RECT window{};
            if(frame && w.viewY<0)GetWindowRect(h,&window);
            auto reason=d.locate(w.quote,found,w.anchorId,w.anchorAuthor,w.anchorContext,
                                 frame?replyViewY(w,window,d.box):w.viewY,frame,w.picture);
            if(tpwork::cancelled())return -1;
            if(reason.empty()){
                Document current;
                if(!xDocument(h,w,current) || !sameReplyPage(current.url,url))return -1;
                if(!source.window)browsertabs::landing(h,w,landing);
#ifdef CTRLWARD_ISOLATED_FIXTURE
                mark=found;return 1;
#else
                if(tpwork::cancelled())return -1;
                if(!focusWindow(h) && GetForegroundWindow()!=h)return 2;
                mark=found;return 1;
#endif
            }
            // Once the identity is known, never page past it or fall through to another thread.
            if(reason==L"未确认原文可见"){
                // A virtualized list may replace the node during ScrollIntoView.
                seen=true;
                if(!tpwork::wait(120))return -1;
                continue;
            }
            if(reason.starts_with(L"有重复"))return 4;
            if(!seen && !direct && pages.requested && !expand && steps<4 && GetTickCount64()>=scrollAt){
                // Only scroll the new thread once it has rendered posts.
                VARIANT v{};v.vt=VT_I4;v.lVal=UIA_HyperlinkControlTypeId;
                Ptr<IUIAutomationCondition> links;Element link;
                if(SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&links)) &&
                   SUCCEEDED(d.e->FindFirst(TreeScope_Descendants,links.Get(),&link)) && link && xPageDown(d))++steps;
                scrollAt=GetTickCount64()+850;
            }
            tpwork::wait(direct && GetTickCount64()-started<1500?100:260);
        }
        return seen?3:0;
    };
    int result=original?locate(original,originUrl,false,pages.requested?7900:6200):0;
    if(!result && !source.window && detail && !tpwork::cancelled())
        result=locate(detail,routes.reply,false,2300);
    if(!result && original && !routes.direct(originUrl) && !tpwork::cancelled())
        result=locate(original,originUrl,true,2100);
    if(result==3)return L"已找到原评论，未能滚动到可见位置";
    if(result==4)return L"有重复原文，无法确认落点";
    if(result==2)return L"已定位，请切换到目标窗口";
    if(result==1)return {};
    if(result<0)return L"目标页面已关闭或切换";
    return L"未找到原评论";
}
inline wstring xReplyTP(const Ward& w,RECT& mark,string* landing=nullptr){
    return returnToReply(w,xRoutes(w),mark,[](const Ward& target){return openWeb(target);},landing);
}
