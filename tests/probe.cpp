#define WARD_TEST
#include "../src/tp.h"
#include <iostream>
int main(int argc,char** argv){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(!startAX()||argc<2)return 2;
    string op=argv[1];
    auto t=GetTickCount64();
    try{
        if(op=="restore"||op=="duplicate"){
            auto b=loadBook();if(b.empty())return 3;
            auto w=b.front();RECT mark{};
            auto err=teleport(w,mark);
            cout<<"restore "<<winrt::to_string(err)<<" y="<<mark.top<<" ms="<<GetTickCount64()-t<<endl;
            if(op=="duplicate")return err.starts_with(L"有重复")?0:5;
            if(!err.empty()&&!err.starts_with(L"已定位"))return 4;
            if(w.kind==Movie){
                auto m=media(w.edge,w.name,w.quote,-1,w.duration);
                cout<<"target "<<w.at<<" read "<<m.time<<endl;
                if(m.title.empty()||abs(w.at-m.time)>1.5)return 7;
            }
            return 0;
        }
        if(op=="file"){
            auto w=local((fs::current_path()/L"public"/L"index.html").wstring());
            Ward g;g.kind=Group;g.items.push_back(w);auto old=w;old.expires=1;
            save({g,old});auto b=loadBook();if(b.size()!=1||b.front().items.at(0).url!=w.url)return 8;
            if(!fileTP(w).empty())return 10;
            for(int i=0;i<25;i++){
                Sleep(100);
                for(auto h:topWindows()){
                    wchar_t c[64]{};GetClassNameW(h,c,64);
                    if(!wcscmp(c,L"CabinetWClass")&&explorerPath(h,true)==w.url){
                        cout<<"Explorer verified "<<GetTickCount64()-t<<"ms"<<endl;
                        if(explorerPath(h,false)==fs::path(w.url).parent_path().wstring())PostMessage(h,WM_CLOSE,0,0);
                        return 0;
                    }
                }
            }return 11;
        }
        for(auto h:topWindows()){
            wchar_t title[256]{};GetWindowTextW(h,title,256);
            if(!wstring(title).starts_with(L"WardFixture"))continue;
            Document d;if(!d.read(h)||!d.url.starts_with(L"http://127.0.0.1:18762/"))continue;
            bool clip=op=="video";
            if(clip){
                bool edge=false;browser(h,edge);auto m=media(edge,d.title,L"",52);
                if(m.title.empty()){cout<<"seek failed"<<endl;return 9;}
            }
            auto w=capture(h,{d.box.left+110,d.box.top+MulDiv(75,GetDpiForWindow(h),96)},clip);
            cout<<"hit "<<winrt::to_string(w.quote)<<" box "<<d.box.left<<" "<<d.box.top<<endl; if(!clip&&w.quote!=L"A distinctive paragraph for WardFixture")return 12;
            save({w});cout<<"stored "<<winrt::to_string(w.name)<<" "<<w.at<<" ms="<<GetTickCount64()-t<<endl;
            return 0;
        }
    }catch(wstring& err){cout<<winrt::to_string(err)<<endl;}catch(...){return 13;}
    return 1;
}


