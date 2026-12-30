#pragma once
#include "targets.h"
#include <wincrypt.h>
#include <ctime>
#include <sstream>
using Book=vector<Ward>;
inline fs::path datafile(){
    PWSTR p=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&p)))throw wstring(L"无法读取本地目录");
    fs::path dir=fs::path(p)/L"WardP1";CoTaskMemFree(p);
#ifdef WARD_TEST
    dir=fs::current_path();
#endif
    fs::create_directories(dir);return dir/L"wards.dat";
}
struct Buffer{
    string data;
    size_t at=0;
    template<class T> void add(T x){data.append((char*)&x,sizeof x);}
    void put(const wstring& s){if(s.size()>65536)throw 1;add(uint32_t(s.size()));data.append((char*)s.data(),s.size()*2);}
    void write(const Book& book){
        if(book.size()>20000)throw 1;
        add(uint32_t(book.size()));
        for(auto& w:book){add(int(w.kind));put(w.name);put(w.url);put(w.quote);add(int(w.edge));add(w.at);add(w.duration);add(w.expires);write(w.items);}
    }
    template<class T> T get(){
        if(at+sizeof(T)>data.size())throw 1;
        T v;memcpy(&v,data.data()+at,sizeof v);at+=sizeof v;return v;
    }
    wstring str(){
        auto n=get<uint32_t>();if(n>65536||at+2*n>data.size())throw 1;
        wstring s(n,L'\0');memcpy(s.data(),data.data()+at,n*2);at+=n*2;return s;
    }
    Book read(int depth=0){
        auto n=get<uint32_t>();if(n>20000||(depth>1&&n))throw 1;
        Book v;
        for(unsigned i=0;i<n;i++){
            Ward w;auto k=get<int>();if(k<0||k>AppWin)throw 1;
            w.kind=(Kind)k;w.name=str();w.url=str();w.quote=str();w.edge=get<int>()!=0;
            w.at=get<double>();w.duration=get<double>();w.expires=get<long long>();w.items=read(depth+1);
            if(!w.expires||w.expires>time(nullptr))v.push_back(move(w));
        }return v;
    }
};
inline void save(const Book& b){
    auto dst=datafile(),tmp=dst;tmp+=L".tmp";
    Buffer v;v.add(101);v.write(b);
    DATA_BLOB in{DWORD(v.data.size()),(BYTE*)v.data.data()},out{};
    if(!CryptProtectData(&in,L"Ward",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw 1;
    if(out.cbData>64*1024*1024){LocalFree(out.pbData);throw 1;}
    ofstream f(tmp,ios::binary);f.write((char*)out.pbData,out.cbData);LocalFree(out.pbData);f.close();
    if(!f||!MoveFileExW(tmp.c_str(),dst.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw 1;
}
inline Book loadBook(){
    auto path=datafile();if(!fs::exists(path))return {};
    if(fs::file_size(path)>64*1024*1024)throw 1;
    ifstream f(path,ios::binary);string data((istreambuf_iterator<char>(f)),{});
    DATA_BLOB in{DWORD(data.size()),(BYTE*)data.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw 1;
    Buffer v;v.data.assign((char*)out.pbData,out.cbData);LocalFree(out.pbData);
    if(v.get<int>()!=101)throw 1;
    return v.read();
}
