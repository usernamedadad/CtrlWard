#pragma once
#include <unordered_set>
#include <windows.h>
#include <gdiplus.h>
#include <wrl/event.h>
#include "tp.h"
#include "assets.h"
#include <json.hpp>
#include <thread>
#include <functional>
#include <commdlg.h>
#include <WebView2.h>
using J=nlohmann::json;
using namespace Microsoft::WRL;
string u(const wstring& w){return winrt::to_string(w);}
wstring wide(string s){return winrt::to_hstring(s).c_str();}
fs::path binary(){wchar_t b[32768]{};GetModuleFileNameW(nullptr,b,32768);return b;}
bool testing=false,labMode=false;
fs::path profileDir(const fs::path& root){
    // Keep the entire old profile together, including relative screenshots and skins.
    auto current=root/L"CtrlWard", legacy=root/L"WardTheWay";
    return !fs::exists(current/L"data.bin") && fs::exists(legacy/L"data.bin") ? legacy : current;
}
fs::path home(){
    if(testing||labMode)return fs::current_path();
    auto d=profileDir(datafile().parent_path().parent_path());fs::create_directories(d);return d;
}
J encode(const Ward& w,bool view=false){
    auto& r=w.layout;
    J a={{"name",u(w.name)},{"kind",int(w.kind)},{"url",u(w.url)},{"pageUrl",u(w.pageUrl)},{"at",w.at},{"duration",w.duration},{"quote",u(w.quote)},{"edge",w.edge},{"expires",w.expires},{"created",w.created},{"removed",w.removed},{"note",u(w.note)},{"pinned",w.pinned},{"stay",w.stay},{"layout",{r.left,r.top,r.right,r.bottom}},{"winClass",u(w.winClass)},{"appName",u(w.appName)},{"aumid",u(w.aumid)},{"relX",w.relX},{"relY",w.relY},{"maximized",w.maximized},{"items",J::array()}};
    if(!w.mediaTitle.empty())a["mediaTitle"]=u(w.mediaTitle);
    if(!w.clientKey.empty())a["clientKey"]=u(w.clientKey);
    if(w.picture)a["picture"]={{"slot",w.picture.slot},{"count",w.picture.count},{"name",u(w.picture.name)}};
    if(w.hasContentAnchor || !w.clientKey.empty() || (w.kind==Page && !w.anchorId.empty())){
        a["hasContentAnchor"]=w.hasContentAnchor;
        if(!w.anchorId.empty())a["anchorId"]=u(w.anchorId);
        if(!w.anchorAuthor.empty())a["anchorAuthor"]=u(w.anchorAuthor);
        if(!w.anchorContext.empty())a["anchorContext"]=u(w.anchorContext);
        a["anchorOffX"]=w.anchorOffX;a["anchorOffY"]=w.anchorOffY;
        a["anchorW"]=w.anchorW;a["anchorH"]=w.anchorH;
    }
    a["uid"]=w.uid;
    if(!view && w.viewY>=0)a["viewY"]=w.viewY;
    if(!view && !w.tabLabel.empty())a["tabLabel"]=u(w.tabLabel);
    if(!view && !w.tabKey.empty())a["tabKey"]=w.tabKey;
    if(!view)a["shot"]=w.shot;
    else a["preview"]=!w.shot.empty();
    for(auto& x:w.items)a["items"].push_back(encode(x,view));
    return a;
}
Picture decodePicture(const J& a){
    if(!a.contains("picture") || !a["picture"].is_object())return {};
    const auto& p=a["picture"];
    Picture pic{p.value("slot",0),p.value("count",0),wide(p.value("name",""))};
    return pic && pic.name.size()<=160?pic:Picture{};
}
Ward decode(const J& a,bool defaultStay=false){
    Ward w; w.uid=a.value("uid","");
    w.name=wide(a.at("name"));w.kind=Kind(a.at("kind").get<int>());w.url=wide(a.at("url"));w.pageUrl=wide(a.value("pageUrl",""));w.at=a.at("at");w.duration=a.at("duration");w.quote=wide(a.at("quote"));w.edge=a.at("edge");
    w.tabLabel=wide(a.value("tabLabel",""));
    w.tabKey=a.value("tabKey","");w.viewY=clamp(a.value("viewY",-1),-1,10000);
    w.clientKey=wide(a.value("clientKey",""));
    w.mediaTitle=wide(a.value("mediaTitle",""));
    w.expires=a.at("expires");w.created=a.at("created");w.removed=a.at("removed");w.note=wide(a.at("note"));w.pinned=a.at("pinned");w.shot=a.at("shot");
    w.stay=a.value("stay",defaultStay);
    auto r=a.at("layout");w.layout={r[0],r[1],r[2],r[3]};
    w.winClass=wide(a.value("winClass",""));w.appName=wide(a.value("appName",""));w.aumid=wide(a.value("aumid",""));
    w.relX=a.value("relX",-1);w.relY=a.value("relY",-1);w.maximized=a.value("maximized",false);
    w.hasContentAnchor=a.value("hasContentAnchor",false);
    w.picture=decodePicture(a);
    w.anchorId=wide(a.value("anchorId",""));w.anchorAuthor=wide(a.value("anchorAuthor",""));w.anchorContext=wide(a.value("anchorContext",""));
    w.anchorOffX=a.value("anchorOffX",0);w.anchorOffY=a.value("anchorOffY",0);w.anchorW=a.value("anchorW",0);w.anchorH=a.value("anchorH",0);
    for(auto& x:a.at("items"))w.items.push_back(decode(x,w.stay));return w;
}
Book book;
J cfg={{"hours",24},{"map",0},{"mapStyle","glass"},{"alpha",94},{"skinAlpha",96},{"wardScale",100},{"mode",0},{"vfxOnly",false},{"sound",true},{"soundMode","native"},{"cast",true},{"capture",true},{"shotDir",""},{"fullscreen",true},{"autoUpdateCheck",true},{"layout",true},{"start",false},{"extension",false},{"x",-32000},{"y",-32000},{"size",100},{"keys",{87,71,82,74,86,80}},{"mods",{0,0,0,0,0,0}},{"wardSkin","default"},{"greenPreset","default"},{"redPreset","default"},{"customSkins",J::array()},{"theme","dark"}};
fs::path defaultShotsDir(){
    if(testing)return home()/L"shots";
    if(labMode){auto d=home()/L"shots";fs::create_directories(d);return d;}
    auto d=datafile().parent_path().parent_path()/L"CtrlWard"/L"shots";
    fs::create_directories(d);
    return d;
}
fs::path shotsDir(){
    string custom=cfg.value("shotDir","");
    if(!custom.empty()){
        fs::path p=wide(custom);
        error_code ec;
        if(!PathIsUNC(p.c_str())&&(fs::exists(p)||fs::create_directories(p,ec)))return p;
    }
    return defaultShotsDir();
}
wstring safeFilePart(const wstring& s){
    wstring out;
    for(wchar_t c:s){
        if(out.size()>=20)break;
        if(c==L'\\'||c==L'/'||c==L':'||c==L'*'||c==L'?'||c==L'"'||c==L'<'||c==L'>'||c==L'|'||c<32)continue;
        out.push_back(c);
    }
    while(!out.empty()&&(out.back()==L' '||out.back()==L'.'))out.pop_back();
    return out.empty()?L"ward":out;
}
string saveShotPngBytes(const vector<unsigned char>& pngBytes,const wstring& labelHint=L""){
    if(pngBytes.empty())return {};
    static unsigned seq=0;
    time_t now=time(nullptr);tm lt{};localtime_s(&lt,&now);
    wchar_t stamp[32]{};wcsftime(stamp,32,L"%Y%m%d_%H%M%S",&lt);
    wstring fname=wstring(stamp)+L"_"+to_wstring(++seq)+L"_"+safeFilePart(labelHint)+L".png";
    fs::path p=shotsDir()/fname;
    ofstream f(p,ios::binary);
    f.write((const char*)pngBytes.data(),pngBytes.size());
    f.close();
    return f?("file:"+u(p.wstring())):"";
}
string saveShotFile(const string& b64,const wstring& labelHint=L""){
    if(b64.empty()||b64.starts_with("file:")||b64.starts_with("@"))return b64;
    DWORD n=0;
    if(!CryptStringToBinaryA(b64.data(),DWORD(b64.size()),CRYPT_STRING_BASE64,nullptr,&n,nullptr,nullptr)||!n)return b64;
    vector<unsigned char> raw(n);
    if(!CryptStringToBinaryA(b64.data(),DWORD(b64.size()),CRYPT_STRING_BASE64,raw.data(),&n,nullptr,nullptr))return b64;
    raw.resize(n);
    string saved=saveShotPngBytes(raw,labelHint);
    return saved.empty()?b64:saved;
}
string loadShotData(const string& shot){
    if(shot.empty())return {};
    if(shot.starts_with("file:")){
        fs::path p=wide(shot.substr(5));
        if(!fs::exists(p))return {};
        ifstream f(p,ios::binary);
        vector<unsigned char> raw((istreambuf_iterator<char>(f)),{});
        if(raw.empty())return {};
        DWORD n=0;auto flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
        CryptBinaryToStringA(raw.data(),DWORD(raw.size()),flags,nullptr,&n);
        string b64(n,'\0');
        CryptBinaryToStringA(raw.data(),DWORD(raw.size()),flags,b64.data(),&n);
        b64.resize(n);
        return b64;
    }
    if(!shot.starts_with("@"))return shot;
    auto p=home()/L"shots"/wide(shot.substr(1));
    if(!fs::exists(p))return {};
    ifstream f(p,ios::binary);string bytes((istreambuf_iterator<char>(f)),{});
    if(bytes.empty())return {};
    DATA_BLOB in{DWORD(bytes.size()),(BYTE*)bytes.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))return {};
    string b64((char*)out.pbData,out.cbData);LocalFree(out.pbData);
    return b64;
}
void removeShotFile(const string& shot){
    error_code ec;
    if(shot.starts_with("file:"))fs::remove(wide(shot.substr(5)),ec);
    else if(shot.starts_with("@"))fs::remove(home()/L"shots"/wide(shot.substr(1)),ec);
}
// Groups share screenshot files with the source wards. Only reclaim files
// after the replacement database is durable and the last reference is gone.
unordered_set<string> retiredShots;
void retireShots(const Ward& w){
    if(w.shot.starts_with("file:") || w.shot.starts_with("@")) retiredShots.insert(w.shot);
    for(const auto& x:w.items)retireShots(x);
}
void keepShots(const Ward& w){
    retiredShots.erase(w.shot);
    for(const auto& x:w.items)keepShots(x);
}
void reclaimShots(){
    if(retiredShots.empty())return;
    for(const auto& w:book)keepShots(w);
    for(const auto& shot:retiredShots)removeShotFile(shot);
    retiredShots.clear();
}
void migrateWardShots(Ward& w){
    if(!w.shot.empty()&&!w.shot.starts_with("file:")&&!w.shot.starts_with("@"))w.shot=saveShotFile(w.shot,w.name);
    for(auto& x:w.items)migrateWardShots(x);
}
// Every record, including a copied member, has its own persistent identity.
void ensureWardIds() {
    unordered_set<string> seen;
    auto visit=[&](auto&& self, Ward& w)->void {
        while(w.uid.empty() || !seen.insert(w.uid).second) {
            GUID id{}; wchar_t buf[40]{};
            if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,buf,40)) throw 1;
            w.uid=u(buf);
        }
        for(auto& child:w.items) self(self,child);
    };
    for(auto& w:book) visit(visit,w);
}
int wardIndex(const string& uid){
    if(!uid.empty()) for(int i=0;i<(int)book.size();++i) if(book[i].uid==uid)return i;
    return -1;
}
void writeDB(){
    ensureWardIds();
    for(auto& w:book)migrateWardShots(w);
    J data={{"settings",cfg},{"list",J::array()}};
    for(auto& w:book)data["list"].push_back(encode(w));
    string bytes=data.dump(-1,' ',false,J::error_handler_t::replace);
    if(bytes.size()>512*1024*1024)throw 1;
    DATA_BLOB in{DWORD(bytes.size()),(BYTE*)bytes.data()},out{};
    if(!CryptProtectData(&in,L"CtrlWard",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw 1;
    auto to=home()/L"data.bin",tmp=home()/L"data.new";
    ofstream f(tmp,ios::binary);f.write((char*)out.pbData,out.cbData);LocalFree(out.pbData);f.close();
    if(!f||!MoveFileExW(tmp.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw 1;
    reclaimShots();
}
J readSavedData(const fs::path& from){
    ifstream f(from,ios::binary);string bytes((istreambuf_iterator<char>(f)),{});
    DATA_BLOB in{DWORD(bytes.size()),(BYTE*)bytes.data()},out{};
    if(!CryptUnprotectData(&in,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&out))throw 1;
    string json((char*)out.pbData,out.cbData);LocalFree(out.pbData);
    return J::parse(json);
}
void readDB(){
    retiredShots.clear();
    cfg["single"]=J::array({false,false,false,false,false,false});
    cfg["mods"]=J::array({0,0,0,0,0,0});
    cfg["keys"]=J::array({87,71,82,74,86,80});
    cfg["redSkins"]=J::array();cfg["greenSkins"]=J::array();cfg["customSkins"]=J::array();cfg["shuffle"]=false;cfg["skinAlpha"]=96;cfg["wardScale"]=100;cfg["vfxOnly"]=false;
    cfg["wardSkin"]="default";cfg["greenPreset"]="default";cfg["redPreset"]="default";cfg["theme"]="dark";cfg["soundMode"]="native";cfg["mapStyle"]="glass";cfg["shotDir"]="";
    auto from=home()/L"data.bin";
    if(!fs::exists(from)){
        if(!testing && !labMode)book=loadBook();
        writeDB();return;
    }
    auto data=readSavedData(from);
    auto& loaded=data.at("settings");
    bool hadMods=loaded.contains("mods")&&loaded["mods"].is_array()&&loaded["mods"].size()>=6;
    cfg.update(loaded);
    // Normalize keys & mods to 6 slots (dropped retired scan hotkey) and upgrade legacy Ctrl+Alt default -> ergonomic Alt+Key
    static const int defKeys[6]={87,71,82,74,86,80};
    J normKeys=J::array(),normMods=J::array(),normSingle=J::array();
    for(int i=0;i<6;i++){
        int k=(cfg.contains("keys")&&cfg["keys"].is_array()&&i<(int)cfg["keys"].size())?cfg["keys"][i].get<int>():defKeys[i];
        int m=0;
        if(hadMods&&i<(int)cfg["mods"].size())m=clamp(cfg["mods"][i].get<int>(),0,2);
        else if(cfg.contains("single")&&cfg["single"].is_array()&&i<(int)cfg["single"].size()&&cfg["single"][i].get<bool>())m=2;
        normKeys.push_back(k);
        normMods.push_back(m);
        normSingle.push_back(m==2);
    }
    cfg["keys"]=normKeys;cfg["mods"]=normMods;cfg["single"]=normSingle;
    // Sanitize retired / unknown skin presets cleanly (e.g. deleted "arcane" -> "default", old static "poro" -> 3D "gamerporo")
    auto sanitizePreset=[&](const char* key, bool red){
        string p=cfg.value(key, string("default"));
        if(p=="poro") p="gamerporo";
        else if(p=="arcane" || (red && (p=="classic" || p=="control"))) p="default";
        bool ok=assets::isValidBuiltInSkin(p, red);
        if(!ok && p.starts_with("custom:") && cfg.contains("customSkins") && cfg["customSkins"].is_array()){
            string cid=p.substr(7);
            for(const auto& c:cfg["customSkins"]) if(c.value("id","")==cid){ok=true;break;}
        }
        cfg[key]=ok?p:string("default");
    };
    sanitizePreset("greenPreset", false);
    sanitizePreset("redPreset", true);
    // Retired "隐藏模型" (mode==2) gracefully falls back to 短暂显示 (0)
    if(cfg.value("mode",0)==2)cfg["mode"]=0;
    bool legacyStay=(cfg.value("mode",0)==1);
    book.clear();for(auto& x:data.at("list"))book.push_back(decode(x,legacyStay));
    ensureWardIds();
}
bool expire(Book& b,long long now){
    auto n=b.size();bool dirty=false;
    for(auto& w:b)if(!w.removed&&w.expires&&w.expires<=now){w.removed=w.expires;dirty=true;}
    erase_if(b,[&](auto& w){
        bool gone=w.removed&&w.removed+604800<=now;
        if(gone)retireShots(w);
        return gone;
    });
    return dirty||n!=b.size();
}
wstring label(const Ward& w){
    if(w.kind==Movie || (w.kind==AppWin && w.duration>0)){
        const wstring& title=(w.kind==AppWin && !w.mediaTitle.empty()) ? w.mediaTitle : w.name;
        return to_wstring(int(w.at)/60)+L":"+(int(w.at)%60<10?L"0":L"")+to_wstring(int(w.at)%60)+L"  "+title;
    }
    if(w.kind==Group&&w.items.size()==1&&(w.items[0].kind==Movie||(w.items[0].kind==AppWin&&w.items[0].duration>0)))return label(w.items[0]);
    return w.name;
}
Ward group(Book items){
    if(items.empty())throw wstring(L"没有可保存的目标");
    Ward g;g.kind=Group;g.created=time(nullptr);g.name=items[0].name;
    if(items.size()>1)g.name=g.name.substr(0,22)+L" 等 "+to_wstring(items.size())+L" 项";
    g.stay=any_of(items.begin(),items.end(),[](const Ward& x){return x.stay;});
    for(auto& x:items){x.uid.clear();x.expires=0;x.removed=0;x.pinned=false;}
    g.items=move(items);return g;
}
struct RawCapture{
    int w=0,h=0;
    vector<unsigned char> bgra;
};
RawCapture grabPixels(HWND hwnd,POINT p){
    RawCapture cap;
    RECT r;GetWindowRect(hwnd,&r);
    RECT crop{p.x-240,p.y-110,p.x+240,p.y+110},out;
    if(!IntersectRect(&out,&r,&crop))return cap;
    int width=out.right-out.left,height=out.bottom-out.top;
    if(width<=0||height<=0)return cap;
    BITMAPINFO bi{};auto& bh=bi.bmiHeader;
    bh.biSize=sizeof(bh);bh.biWidth=width;bh.biHeight=-height;bh.biPlanes=1;bh.biBitCount=32;bh.biCompression=BI_RGB;
    auto dc=GetDC(nullptr);auto mem=CreateCompatibleDC(dc);void* bits=nullptr;
    auto bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
    if(bmp&&bits){
        auto old=SelectObject(mem,bmp);
        if(BitBlt(mem,0,0,width,height,dc,out.left,out.top,SRCCOPY)){
            cap.w=width;cap.h=height;
            cap.bgra.assign((unsigned char*)bits,(unsigned char*)bits+size_t(width)*height*4);
            for(size_t i=3;i<cap.bgra.size();i+=4)cap.bgra[i]=255;
        }
        SelectObject(mem,old);DeleteObject(bmp);
    }
    DeleteDC(mem);ReleaseDC(nullptr,dc);
    return cap;
}
vector<unsigned char> encodeCapturePngBytes(const RawCapture& cap){
    vector<unsigned char> bytes;
    if(cap.w<=0||cap.h<=0||cap.bgra.empty())return bytes;
    Gdiplus::Bitmap image(cap.w,cap.h,cap.w*4,PixelFormat32bppARGB,const_cast<BYTE*>(cap.bgra.data()));
    Ptr<IStream> stream;
    CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
    if(SUCCEEDED(CreateStreamOnHGlobal(nullptr,TRUE,&stream))&&image.Save(stream.Get(),&png,nullptr)==Gdiplus::Ok){
        HGLOBAL handle;STATSTG st{};stream->Stat(&st,STATFLAG_NONAME);GetHGlobalFromStream(stream.Get(),&handle);
        auto* data=(unsigned char*)GlobalLock(handle);
        if(data&&st.cbSize.LowPart>0)bytes.assign(data,data+st.cbSize.LowPart);
        GlobalUnlock(handle);
    }
    return bytes;
}
string encodeCapturePng(const RawCapture& cap){
    auto raw=encodeCapturePngBytes(cap);
    if(raw.empty())return {};
    DWORD n=0;auto flags=CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF;
    CryptBinaryToStringA(raw.data(),DWORD(raw.size()),flags,nullptr,&n);
    string s(n,'\0');
    CryptBinaryToStringA(raw.data(),DWORD(raw.size()),flags,s.data(),&n);
    s.resize(n);
    return s;
}
string snapshot(HWND hwnd,POINT p){
    return encodeCapturePng(grabPixels(hwnd,p));
}
const wchar_t* origin=L"chrome-extension://hdaedldlnalfhpnhiipkbcmgoibndkak/";
inline HANDLE hTrackSharedMap = nullptr;
inline wstring trackMapName() {
    return labMode ? L"Local\\CtrlWardTrackTargetsLab" : L"Local\\CtrlWardTrackTargets";
}
inline void writeTrackTargetsSharedMem(const string& utf8Json) {
    constexpr DWORD CAP = 131072;
    if (utf8Json.size() + 4 > CAP) { if(hTrackSharedMap){ CloseHandle(hTrackSharedMap); hTrackSharedMap=nullptr; } return; }
    if (!hTrackSharedMap) {
        hTrackSharedMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, CAP, trackMapName().c_str());
    }
    if (!hTrackSharedMap) return;
    auto* view = static_cast<unsigned char*>(MapViewOfFile(hTrackSharedMap, FILE_MAP_WRITE, 0, 0, CAP));
    if (!view) return;
    DWORD len = DWORD(utf8Json.size());
    memcpy(view, &len, 4);
    if (len) memcpy(view + 4, utf8Json.data(), len);
    UnmapViewOfFile(view);
}
inline void closeTrackTargetsSharedMem() {
    if (hTrackSharedMap) { CloseHandle(hTrackSharedMap); hTrackSharedMap = nullptr; }
}
void registry(const wstring& key,const wchar_t* value,wstring data){
    HKEY k;
    if(RegCreateKeyExW(HKEY_CURRENT_USER,key.c_str(),0,nullptr,0,KEY_SET_VALUE,nullptr,&k,nullptr))throw 1;
    auto e=data.empty()?RegDeleteValueW(k,value):RegSetValueExW(k,value,0,REG_SZ,(BYTE*)data.c_str(),DWORD((data.size()+1)*2));RegCloseKey(k);
    if(e&&e!=ERROR_FILE_NOT_FOUND)throw 1;
}
void startup(bool enable){
    constexpr auto run=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    // Keep Windows' startup approval for an existing entry.
    DWORD size=0;
    bool legacy=RegGetValueW(HKEY_CURRENT_USER,run,L"WardTheWay",RRF_RT_REG_SZ,nullptr,nullptr,&size)==ERROR_SUCCESS;
    registry(run,legacy?L"WardTheWay":L"CtrlWard",enable?L"\""+binary().wstring()+L"\" --tray":L"");
}
void extension(bool enable){
    auto manifest=home()/L"host.json";
    if(enable){
        J m={{"name","app.wardtheway.bridge"},{"description","CtrlWard"},{"type","stdio"},{"path",u(binary().wstring())},{"allowed_origins",{u(origin)}}};
        ofstream f(manifest);f<<m.dump();f.close();if(!f)throw 1;
    }
    for(wstring vendor:{L"Google\\Chrome",L"Microsoft\\Edge"})registry(L"Software\\"+vendor+L"\\NativeMessagingHosts\\app.wardtheway.bridge",nullptr,enable?manifest.wstring():L"");
}
int bridge(bool useLab = false){
    wchar_t labEnv[8]{};
    if (!useLab && GetEnvironmentVariableW(L"CTRLWARD_LAB_BRIDGE", labEnv, 8) && labEnv[0] == L'1') useLab = true;
    auto in=GetStdHandle(STD_INPUT_HANDLE),out=GetStdHandle(STD_OUTPUT_HANDLE);
    auto writeMsg=[&](const string& s){
        DWORD n=(DWORD)s.size(),got=0;
        WriteFile(out,&n,4,&got,nullptr);
        if(n)WriteFile(out,s.data(),n,&got,nullptr);
    };
    const wchar_t* hubCls = useLab ? L"WayLabRun" : L"WayHub";
    const wchar_t* mapNm  = useLab ? L"Local\\CtrlWardTrackTargetsLab" : L"Local\\CtrlWardTrackTargets";
    for(;;){
        DWORD n=0,got=0;
        if(!ReadFile(in,&n,4,&got,nullptr)||got!=4||!n||n>120000)return 0;
        string body(n,' ');DWORD at=0;
        while(at<n){if(!ReadFile(in,body.data()+at,n-at,&got,nullptr)||!got)return 0;at+=got;}
        string op;
        try { auto j=J::parse(body); op=j.value("op",""); } catch(...) {}
        if(op=="sync"){
            string reply="{\"revision\":0,\"enabled\":false,\"wards\":[]}";
            if(auto hm=OpenFileMappingW(FILE_MAP_READ,FALSE,mapNm)){
                if(auto* view=static_cast<const unsigned char*>(MapViewOfFile(hm,FILE_MAP_READ,0,0,131072))){
                    DWORD len=0; memcpy(&len,view,4);
                    if(len>0&&len<=131068) reply.assign((const char*)view+4,len);
                    UnmapViewOfFile(view);
                }
                CloseHandle(hm);
            }
            writeMsg(reply);
            continue;
        }
        if(op=="pos"){
            auto target=FindWindowW(hubCls,nullptr);
            if(target){
                COPYDATASTRUCT msg{513,n,body.data()}; DWORD_PTR ok=0;
                SendMessageTimeout(target,WM_COPYDATA,0,(LPARAM)&msg,SMTO_ABORTIFHUNG,120,&ok);
            }
            continue;
        }
        auto target=FindWindowW(hubCls,nullptr);COPYDATASTRUCT msg{512,n,body.data()};DWORD_PTR ok=0;
        if(target)SendMessageTimeout(target,WM_COPYDATA,0,(LPARAM)&msg,SMTO_ABORTIFHUNG,3500,&ok);
        writeMsg(J{{"ok",ok==1}}.dump());
        return 0;
    }
}

