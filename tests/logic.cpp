#include "../waydata.h"
#include "../castfx.h"
#include "../targetbar.h"
#include <cassert>
#include <iostream>
int main(){
    testing=true;
    auto dir=fs::temp_directory_path()/("WayLab-"+to_string(GetCurrentProcessId())+"-"+to_string(GetTickCount64()));
    assert(fs::create_directory(dir));
    auto old=fs::current_path();fs::current_path(dir);
    readDB();assert(book.empty()&&cfg.at("hours")==24);
    Ward a;a.kind=Quote;a.name=L"体验 <test>";a.quote=L"2026年的问候";a.url=L"https://x.com/KhalidKhaleal/status/2117801381105127478";a.pageUrl=L"https://x.com/thread/status/123";a.edge=true;a.expires=100;a.pinned=true;
    a.tabKey="123.123.456:42.768.";
    a.hasContentAnchor=true;a.anchorId=a.url;a.anchorAuthor=L"@KhalidKhaleal";a.anchorContext=L"2026-12-28";a.anchorOffX=42;a.anchorOffY=18;a.anchorW=320;a.anchorH=48;
    Ward oldReply;oldReply.hasContentAnchor=true;oldReply.layout={50,50,1200,1000};
    oldReply.relY=322;oldReply.anchorOffY=12;
    assert(replyViewY(oldReply,{50,50,1200,1000},{64,150,1187,987})==2509);
    assert(replyViewY(Ward{},{},{})==3300);
    oldReply.viewY=4220;
    assert(replyViewY(oldReply,{},{})==4220);
    a.viewY=2500;
    assert(xRoutes(a).thread==a.pageUrl && xRoutes(a).reopen()==a.url);
    assert(xRoutes(a).direct(a.url+L"?s=20") && !xRoutes(a).direct(a.pageUrl));
    assert(capturedViewY({0,100,800,900},{20,300,300,318})==2500);
    assert(targetScrollPercent(30,20,800,320)==40);
    assert(targetScrollPercent(10,20,800,-480)==0);
    assert(targetScrollPercent(15,100,800,40)<0);
    assert(sameReplyPage(a.pageUrl,L"https://x.com/newname/status/123?s=20"));
    assert(!sameReplyPage(a.pageUrl,L"https://x.com/thread/status/1234"));
    assert(sameReplyPage(a.pageUrl,L"https://x.com/i/web/status/123?ref=one"));
    assert(isReplyPermalink(a.url+L"?s=20",a.pageUrl));
    assert(!isReplyPermalink(a.url+L"/photo/1",a.pageUrl));
    assert(!sameReplyPage(a.pageUrl,L"https://other.invalid/thread/status/123"));
    ReplyPages onePage;int launched=0;
    assert(onePage.openOnce([&]{++launched;return true;}));
    assert(!onePage.openOnce([&]{++launched;return true;}) && launched==1);
    Ward bad=a;bad.url=L"https://x.com/someone";bad.anchorId.clear();
    assert(xRoutes(bad).reopen()==a.pageUrl && xRoutes(bad).reply.empty());
    bad.pageUrl=bad.url;assert(xRoutes(bad).reopen().empty());
    assert(xStatus(a.url+L"?s=20")==a.url);

    // Native video URL timestamp injection & canonical video URL matching (Bilibili & YouTube)
    assert(videoUrlAtTime(L"https://www.bilibili.com/video/BV1GJ411x7h7/", 920.8) ==
           L"https://www.bilibili.com/video/BV1GJ411x7h7/?t=920");
    assert(videoUrlAtTime(L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=2&spm_id_from=333&t=12#reply", 920.4) ==
           L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=2&spm_id_from=333&t=920");
    assert(videoUrlAtTime(L"https://www.bilibili.com/bangumi/play/ep123456?from_spmid=666", 75.0) ==
           L"https://www.bilibili.com/bangumi/play/ep123456?from_spmid=666&t=75");
    assert(videoUrlAtTime(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL123&t=10s", 920.9) ==
           L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL123&t=920s");
    assert(videoUrlAtTime(L"https://youtu.be/dQw4w9WgXcQ?si=abc&start=5", 65.2) ==
           L"https://youtu.be/dQw4w9WgXcQ?si=abc&t=65s");
    assert(videoUrlAtTime(L"https://www.bilibili.com/video/BV1GJ411x7h7/", 0.4).empty());
    assert(videoUrlAtTime(L"https://example.org/video/8", 920.0).empty());

    assert(sameWebPageUrl(L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=2&t=920",
                          L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=2&spm_id_from=333.1007", L""));
    assert(sameWebPageUrl(L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=1&t=30",
                          L"https://www.bilibili.com/video/BV1GJ411x7h7/", L""));
    assert(!sameWebPageUrl(L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=3",
                           L"https://www.bilibili.com/video/BV1GJ411x7h7/?p=2", L""));
    assert(!sameWebPageUrl(L"https://www.bilibili.com/video/BV1GJ411x7h7/",
                           L"https://www.bilibili.com/video/BV1GJ411x7h8/", L""));
    assert(sameWebPageUrl(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=920s",
                          L"https://youtu.be/dQw4w9WgXcQ?si=xyz", L""));
    assert(!sameWebPageUrl(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ",
                           L"https://www.youtube.com/watch?v=otherVideoId", L""));

    // SMTC title normalization & video player chrome filter
    assert(normalizeMediaTitle(L"(3) Demo Video - YouTube - Microsoft Edge") == L"demo video");
    assert(normalizeMediaTitle(L"【实测】测试视频_哔哩哔哩_bilibili - Google Chrome") == L"【实测】测试视频");
    assert(normalizeMediaTitle(L"clip.mp4 - PotPlayer") == L"clip.mp4");
    assert(isPlayerChromeText(L"03:12 / 15:40") && isPlayerChromeText(L"1080P") && isPlayerChromeText(L"倍速"));
    assert(!isPlayerChromeText(L"插个眼，明天来看") && !isPlayerChromeText(L"2026年的问候"));
    assert(isCommentMetaNoise(L"2026-12-28 14:20") && isCommentMetaNoise(L"IP属地：北京") && isCommentMetaNoise(L"3小时前") && isCommentMetaNoise(L"查看图片"));
    assert(!isCommentMetaNoise(L"哈哈") && !isCommentMetaNoise(L"草") && !isCommentMetaNoise(L"插个眼，明天来看"));

    // Proactive edge-case guards: non-video embed iframes vs real video embeds & browser internal/local URLs
    assert(isVideoEmbedUrl(L"https://www.youtube.com/embed/dQw4w9WgXcQ"));
    assert(isVideoEmbedUrl(L"https://player.bilibili.com/player.html?bvid=BV123"));
    assert(isVideoEmbedUrl(L"https://player.vimeo.com/video/123456"));
    assert(!isVideoEmbedUrl(L"https://disqus.com/embed/comments/?base=default"));
    assert(!isVideoEmbedUrl(L"https://giscus.app/embed/widget"));
    assert(!isVideoEmbedUrl(L"https://platform.twitter.com/embed/Tweet.html?id=123"));
    assert(isBrowserInternalOrLocalUrl(L"file:///C:/Users/Test/report.pdf"));
    assert(isBrowserInternalOrLocalUrl(L"edge://newtab/"));
    assert(isBrowserInternalOrLocalUrl(L"chrome://settings/"));
    assert(!isBrowserInternalOrLocalUrl(L"") && !isBrowserInternalOrLocalUrl(L"https://example.org"));

    // Built-in animated skin catalog validation & legacy preset migration (deleted "arcane"/"lotus" -> "default", old "poro" -> "gamerporo")
    assert(!assets::isValidBuiltInSkin("arcane", false) && !assets::isValidBuiltInSkin("arcane", true));
    assert(!assets::isValidBuiltInSkin("lotus", false) && !assets::isValidBuiltInSkin("lotus", true));
    assert(assets::isValidBuiltInSkin("notward", false) && assets::isValidBuiltInSkin("notward", true));
    assert(assets::isValidBuiltInSkin("bush", false) && assets::isValidBuiltInSkin("bush", true));
    assert(assets::isValidBuiltInSkin("gamerporo", false) && assets::isValidBuiltInSkin("kitty", true));
    assert(assets::isValidBuiltInSkin("hextech", false) && assets::isValidBuiltInSkin("hextech", true));
    assert(assets::isValidBuiltInSkin("classic", false) && !assets::isValidBuiltInSkin("classic", true));
    assert(!assets::isValidBuiltInSkin("bloodmoon", false) && assets::isValidBuiltInSkin("bloodmoon", true));
    cfg["greenPreset"] = "lotus"; cfg["redPreset"] = "poro";
    writeDB(); readDB();
    assert(cfg.value("greenPreset", "") == "default" && cfg.value("redPreset", "") == "gamerporo");

    // Legacy closed-source client archive records still round-trip safely
    Ward legacyClient; legacyClient.kind = AppWin;
    legacyClient.name = L"哔哩哔哩"; legacyClient.url = L"C:\\Apps\\哔哩哔哩.exe";
    legacyClient.clientKey = L"bili:BV1P5sK6sE4L:43659690934";
    legacyClient.anchorAuthor = L"124"; legacyClient.quote = L"旧评论记录";
    auto savedClient = decode(encode(legacyClient));
    assert(savedClient.clientKey == L"bili:BV1P5sK6sE4L:43659690934" && savedClient.anchorAuthor == L"124" && savedClient.quote == L"旧评论记录");
    cout<<"PASS video URL timestamps, canonical matching, SMTC title normalization, chrome filter and legacy client archive compatibility"<<endl;
    Ward aDiffAuthor=a;aDiffAuthor.url=L"https://x.com/thread/status/123";aDiffAuthor.anchorId=L"aid:comment-2";aDiffAuthor.anchorAuthor=L"@Bob";
    Ward b;b.kind=Movie;b.at=52.1;b.duration=1500;b.name=L"Movie";b.url=L"https://example.org/video/8";b.pageUrl=b.url;b.expires=100;
    Ward b2=b;b2.at=1420.0; // 23:40 on the exact same video must stay independent!
    TargetSet set;
    assert(set.add(a)&&!set.add(a)&&set.add(aDiffAuthor)&&set.add(b)&&set.add(b2)&&!set.add(b2));
    auto c=a;c.quote=L"Second comment";assert(set.add(c));
    c.url=L"https://example.org";assert(set.add(c));assert(set.first==3);
    assert(set.items.front().quote==a.quote&&!set.items.front().expires);
    set.scroll(1);assert(set.first==2);
    set.eraseAt(1);assert(set.items.size()==5&&set.items[2].at==1420.0);
    {
        auto L = ribbon::measure(set, L"Alt+G", false);
        assert(L.visCount == 3 && L.winW <= ribbon::W && L.winH == ribbon::H);
        assert(ribbon::hit(L, L.saveX + L.saveW * 0.5f, L.saveY + L.saveH * 0.5f) == 3);
        assert(ribbon::hit(L, L.closeX + L.closeW * 0.5f, L.closeY + L.closeH * 0.5f) == 4);
        assert(ribbon::hit(L, L.chipX[2] + L.chipW[2] * 0.5f, L.chipY + L.chipH * 0.5f) == 2);
        assert(ribbon::hit(L, 1.f, 1.f) == -1);
    }
    assert(castfx::sound(true)!=castfx::sound(false));
    // Exact URL page identity: /status/123 must NEVER match /status/1234, while pageUrl thread + tp reply URL both match!
    assert(sameWebPageUrl(L"https://x.com/thread/status/123",a.pageUrl,a.url));
    assert(sameWebPageUrl(L"https://x.com/KhalidKhaleal/status/2117801381105127478",a.pageUrl,a.url));
    assert(sameWebPageUrl(L"https://x.com/i/web/status/123?s=20",a.pageUrl,a.url));
    assert(!sameWebPageUrl(L"https://x.com/thread/status/1234",a.pageUrl,a.url));
    assert(!sameWebPageUrl(L"https://example.org/video/89",b.pageUrl,b.url));
    assert(sameWebPageUrl(L"https://EXAMPLE.ORG/video/8/",b.pageUrl,b.url));
    cout<<"PASS immutable targets, duplicate prevention, multi-timestamp video, exact pageUrl identity, audio"<<endl;
    auto g=group({a,b}),single=group({b2});
    assert(g.items.size()==2&&!g.items.at(0).expires&&!g.items.at(0).pinned&&single.items.size()==1&&!single.expires&&single.items[0].at==1420.0);
    g.items.at(1).at=80;g.note=L"进度";g.layout={5,10,90,150};a.shot="test";
    Ward app;app.kind=AppWin;app.name=L"way.cpp - Visual Studio Code";app.url=L"C:\\Apps\\Code.exe";app.appName=L"VS Code";app.winClass=L"Chrome_WidgetWin_1";app.relX=320;app.relY=180;app.maximized=true;app.expires=100;app.quote=L"评论正文";app.mediaTitle=L"正片";
    book={g,single,a,b,app};cfg["hours"]=32;writeDB();book.clear();readDB();
    auto legacyRow=encode(book[2]); legacyRow.erase("uid");
    auto original=book[2].uid;
    book.push_back(decode(legacyRow)); book.push_back(book[2]);
    writeDB();book.clear();readDB();
    assert(book[2].uid==original && !original.empty() && !book[5].uid.empty() &&
        book[5].uid!=original && book[6].uid!=original && book[5].uid!=book[6].uid);
    book.resize(5);
    assert(cfg.at("hours")==32&&book.at(0).items[1].at==80&&book[1].items[0].at==1420.0&&book[3].at==52.1);
    assert(book[0].layout.left==5&&book[2].shot=="test"&&book[2].quote==a.quote&&book[2].pageUrl==a.pageUrl);
    assert(book[2].viewY==a.viewY && book[2].tabKey==a.tabKey && !encode(book[2],true).contains("tabKey"));
    assert(book[2].hasContentAnchor&&book[2].anchorId==a.anchorId&&book[2].anchorAuthor==a.anchorAuthor&&book[2].anchorOffX==42&&book[2].anchorOffY==18&&book[2].anchorW==320&&book[2].anchorH==48);
    assert(book[4].mediaTitle==app.mediaTitle && book[4].quote==app.quote);
    assert(book[4].kind==AppWin&&book[4].appName==L"VS Code"&&book[4].relX==320&&book[4].maximized);
    assert(encode(book[2],true).at("preview")==true&&!encode(book[2],true).contains("shot"));
    assert(!expire(book,99));assert(expire(book,100));assert(book.at(2).removed==100&&book.at(4).removed==100);
    assert(!expire(book,604899));assert(expire(book,604900));assert(book.size()==2);
    assert(!isweb(L"file:///x")&&!isweb(L"https://a/\" --foo")&&isweb(a.url));
    // A promoted reply and its temporary source share the image until the final deletion.
    auto photo=dir/L"shared.png";ofstream(photo,ios::binary)<<"png";
    Ward source=a;source.shot="file:"+u(photo.wstring());source.removed=200;
    book={source,group({source})};writeDB();
    assert(expire(book,605000));writeDB();readDB();
    assert(book.size()==1 && fs::exists(photo) && !loadShotData(book[0].items[0].shot).empty());
    retireShots(book[0]);book.clear();
    assert(fs::exists(photo));
    fs::create_directory(dir/L"data.new");
    bool failed=false;try{writeDB();}catch(...){failed=true;}
    assert(failed && fs::exists(photo));fs::remove(dir/L"data.new");
    readDB();assert(book.size()==1);
    retireShots(book[0]);book.clear();writeDB();assert(!fs::exists(photo));
    assert(fs::remove(dir/L"data.bin"));fs::current_path(old);fs::remove(dir);
    cout<<"PASS data, privacy, settings, permanent groups, expiry, trash, URL"<<endl;
}
