// Read only on clients. Tab selection is available only on the isolated test desktop.
#include "../src/targets.h"
#include <oleacc.h>
#include <iostream>
int wmain(int argc,wchar_t** argv) {
    wchar_t desktop[200]{};
    GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),UOI_NAME,desktop,sizeof desktop,nullptr);
    auto desk=wstring(desktop);
    if(argc<2 || (!desk.starts_with(L"WardTabs-") && !desk.starts_with(L"WardClients-")) || !startAX())return 1;
    if(desk.starts_with(L"WardTabs-") && !IsWindow((HWND)_wcstoui64(argv[1],nullptr,10)))return 9;
    for(auto h:topWindows()){
        auto file=fs::path(exe(h)).filename().wstring();
        bool tab=desk.starts_with(L"WardTabs-");
        wchar_t caption[512]{};GetWindowTextW(h,caption,512);
        if(tab && h==(HWND)_wcstoui64(argv[1],nullptr,10) && wstring(caption).find(desk)==wstring::npos)return 10;
        if(tab && (_wcsicmp(file.c_str(),L"msedge.exe") || wstring(caption).find(desk)==wstring::npos || h!=(HWND)_wcstoui64(argv[1],nullptr,10)))continue;
        if(!tab && file!=L"哔哩哔哩.exe" && file!=L"douyin.exe")continue;
        if(!tab)EnumChildWindows(h,[](HWND child,LPARAM)->BOOL{
            wchar_t cls[64]{};GetClassNameW(child,cls,64);
            if(!wcscmp(cls,L"Chrome_RenderWidgetHostHWND")){
                Ptr<IAccessible> acc;
                AccessibleObjectFromWindow(child,OBJID_CLIENT,IID_PPV_ARGS(&acc));
            }
            return TRUE;
        },0);
        if(!tab)Sleep(400);
        Element root;
        if(FAILED(ax->ElementFromHandle(h,&root)) || !root)continue;
        Ptr<IUIAutomationCondition> cond;
        if(tab){
            VARIANT v{};v.vt=VT_I4;v.lVal=UIA_TabItemControlTypeId;
            ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&cond);
        }else ax->CreateTrueCondition(&cond);
        Ptr<IUIAutomationCacheRequest> cache;
        ax->CreateCacheRequest(&cache);
        for(auto id:{UIA_ControlTypePropertyId,UIA_NamePropertyId,UIA_ValueValuePropertyId})cache->AddProperty(id);
        Ptr<IUIAutomationElementArray> nodes;
        if(FAILED(root->FindAllBuildCache(TreeScope_Descendants,cond.Get(),cache.Get(),&nodes))||!nodes)continue;
        int indices[2]{};
        int n=0,tabs=0,docs=0,blank=0,bv=0,uid=0,share=0,copy=0,video=0,links=0,detected=0;
        nodes->get_Length(&n);
        for(int i=0;i<n;++i){
            Element node;nodes->GetElement(i,&node);if(!node)continue;
            auto get=[&](PROPERTYID id){
                VARIANT v{};wstring r;
                if(SUCCEEDED(node->GetCachedPropertyValue(id,&v)) && v.vt==VT_BSTR && v.bstrVal)r=v.bstrVal;
                VariantClear(&v);return r;
            };
            auto name=get(UIA_NamePropertyId);
            if(tab){
                if(name.find(desk)==wstring::npos)continue;
                indices[tabs]=i;
                if(++tabs==2){
                    for(int j=0;j<3;++j){
                        for(int k:{1,0}){
                            Element item;nodes->GetElement(indices[k],&item);
                            if(!item)return 4;
                            Ptr<IUIAutomationSelectionItemPattern> sel;
                            if(FAILED(item->GetCurrentPatternAs(UIA_SelectionItemPatternId,IID_PPV_ARGS(&sel)))||!sel || FAILED(sel->Select()))return 5;
                            Sleep(1100);
                        }
                    }
                    return 0;
                }
                continue;
            }
            auto value=get(UIA_ValueValuePropertyId);
            CONTROLTYPEID t{};node->get_CachedControlType(&t);
            if(t==UIA_DocumentControlTypeId){docs++;blank+=value==L"about:blank";bv+=value.find(L"bvid=BV")!=wstring::npos;}
            if(t==UIA_HyperlinkControlTypeId)links++;
            uid+=value.find(L"space.bilibili.com/")!=wstring::npos || value.find(L"douyin.com/user/")!=wstring::npos;
            share+=name==L"分享";copy+=name.find(L"复制链接")!=wstring::npos;
            video+=value.find(L"douyin.com/video/")!=wstring::npos || value.find(L"modal_id=")!=wstring::npos;
            detected+=value.find(L"rpid=")!=wstring::npos || value.find(L"comment_id=")!=wstring::npos;
        }
        if(tab)return 6;
        cout<<"nodes="<<n<<" docs="<<docs<<" blank="<<blank<<" player-BV="<<bv<<" uid-links="<<uid<<" links="<<links
            <<" share="<<share<<" copy="<<copy<<" video-links="<<video<<" comment-links="<<detected<<endl;
    }
    return desk.starts_with(L"WardTabs-")?8:0;
}
