#include "../src/waydata.h"
#include "../src/castfx.h"
#include "../src/targetbar.h"
#include <fstream>
#include <iostream>
#include <string>
int main(){
    Gdiplus::GdiplusStartupInput si;ULONG_PTR token=0;
    if(Gdiplus::GdiplusStartup(&token,&si,nullptr)!=Gdiplus::Ok)return 1;
    for(int red=0;red<=1;red++){
        std::string dest=red?"bin/red":"bin/green";
        std::ofstream frames(dest+".raw",std::ios::binary);
        auto wave=castfx::sound(red);
        std::ofstream(dest+".wav",std::ios::binary).write((char*)wave.data(),wave.size());
        int n=640;std::vector<unsigned char> px(n*n*4);
        for(int i=0;i<78;i++){
            Gdiplus::Bitmap bm(n,n,n*4,PixelFormat32bppPARGB,px.data());
            {
                Gdiplus::Graphics g(&bm);g.Clear(Gdiplus::Color(0,0,0,0));
                g.ScaleTransform(2.f,2.f);
                castfx::render(g,i/30.f,red,i>=5);
            }
            frames.write((char*)px.data(),px.size());
        }
        if(!frames)return 2;
    }
    TargetSet s;
    std::ofstream bar("bin/strip.raw",std::ios::binary);
    for(int i=0;i<4;i++){
        Ward w;w.kind=i==0?Quote:i==1?Movie:Folder;
        w.name=i==0?L"2026年的问候":i==1?L"视频   ·   15:20":L"项目文件夹";
        w.url=w.name;
        if(i<3)s.add(w);else s.eraseAt(1);
        int width=ribbon::W*2,height=ribbon::H*2;
        std::vector<unsigned char> px(width*height*4);
        Gdiplus::Bitmap bm(width,height,width*4,PixelFormat32bppPARGB,px.data());
        {
            Gdiplus::Graphics g(&bm);g.ScaleTransform(2.f,2.f);
            auto L=ribbon::measure(s,L"Alt+G",false);
            ribbon::draw(g,s,L"Alt+G",false,i==2?1:i==3?3:-1,(ribbon::W-L.winW)*0.5f);
        }
        bar.write((char*)px.data(),px.size());
    }
    castfx::shutdownGlowCache();
    Gdiplus::GdiplusShutdown(token);return 0;
}
