// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/save_store.h"
#include "check.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>

using namespace psii;
namespace fs=std::filesystem;
namespace {
Image fixture(unsigned tag) {
    Image data{};
    for(unsigned j=0;j<8;j++) {
        auto p=&data[1024*j];
        unsigned sum=0;
        for(unsigned i=0;i<1024;i++) {
            p[i]=(i*29+(i/16)*11+(j%4)*17+tag)&255;
            if(i<0x39e) sum+=p[i];
        }
        p[0x39e]=sum>>8;p[0x39f]=sum;
    }
    CHECK(consistent(data));
    return data;
}
Image disk(const fs::path& path) {
    Image data;
    std::ifstream file(path,std::ios::binary);
    CHECK(file.read(reinterpret_cast<char*>(data.data()),data.size()) && file.peek()==EOF);
    return data;
}
template<class F> void fails(F&& run) {
    bool error=false;
    try {run();} catch(const std::exception&) {error=true;}
    CHECK(error);
}
void write_image(const fs::path& path,const Image& value) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(value.data()),value.size());
    out.close();
    CHECK(out);
}

void recovery(const fs::path& dir) {
    fs::create_directories(dir);
    const auto path=dir/"psii.sav", backup=dir/"psii.sav.bak";
    const auto a=fixture(37), b=fixture(59);
    write_image(path,blank_save());
    {SaveStore fresh(dir); CHECK(fresh.image()==blank_save() && !fresh.used_backup());}
    auto tail=b;
    tail[0x7a0]^=1;
    auto conflict=b;
    std::copy_n(a.begin()+1024,1024,conflict.begin()+1024);
    for(const auto& bad:{tail,conflict}) {
        CHECK(valid_slot(bad,1) && valid_slot(bad,5) && !repairable(bad));
        write_image(path,bad);
        fails([&]{SaveStore store(dir);});
        CHECK(disk(path)==bad && !fs::exists(backup));
    }
    unsigned n=0;
    for(const auto& bad:{blank_save(),Image{},tail,conflict}) {
        write_image(path,bad);
        write_image(backup,a);
        SaveStore store(dir);
        // Reproduce initialization followed by a desk save. With a good
        // backup, there must be no initialization of empty slots.
        if(store.image()==blank_save()) store.store(fixture(73));
        CHECK(store.used_backup() && store.image()==a && disk(path)==a && disk(backup)==a);
        CHECK(disk(dir/("psii.sav.damaged-"+std::to_string(++n)))==bad);
        store.store(b);
        CHECK(disk(path)==b && disk(backup)==a);
    }
    write_image(path,blank_save());
    write_image(backup,tail);
    fails([&]{SaveStore store(dir);});
    CHECK(disk(path)==blank_save() && disk(backup)==tail);
}

void empty_slot(const fs::path& dir) {
    fs::create_directories(dir);
    const auto path=dir/"psii.sav",backup=dir/"psii.sav.bak";
    auto good=fixture(37);
    for(unsigned slot:{1,5}) {
        auto p=good.begin()+slot*1024;
        const auto sum=std::uint16_t(256*p[926]+p[927]-p[0x39c]);
        p[0x39c]=0;
        p[926]=std::uint8_t(sum>>8);
        p[927]=std::uint8_t(sum);
    }
    CHECK(consistent(good));
    unsigned n=0;
    for(unsigned slot:{1,5}) {
        auto bad=good;
        bad[slot*1024+19]^=1;
        write_image(path,bad);
        fails([&]{SaveStore store(dir);});
        CHECK(disk(path)==bad && !fs::exists(backup));
        write_image(backup,good);
        {
            SaveStore store(dir);
            CHECK(store.used_backup() && store.image()==good);
            CHECK(disk(path)==good && disk(backup)==good);
            CHECK(disk(dir/("psii.sav.damaged-"+std::to_string(++n)))==bad);
        }
        CHECK(fs::remove(backup));
        // A surviving occupied mark still allows the game's own repair.
        bad=good;
        bad[slot*1024+0x39c]=1;
        write_image(path,bad);
        SaveStore store(dir);
        CHECK(!store.used_backup() && store.image()==bad);
    }
}
Discoveries discovered(unsigned x) {
    Square a{37,x,8},b{37,x,9};
    return {{{a,Arrival::Entry},{b,Arrival::Walk},{{21,0,0},Arrival::Drop}},
            {a},{b},{{b,12}}};
}
void event(SaveStore& store,SlotEvent action,unsigned slot,const Image& bytes) {
    store.maps.observe(action,slot,bytes);
    unsigned n=action==SlotEvent::Load?0:action==SlotEvent::Repair?1024:2048;
    while(n--) store.maps.observe(SlotEvent::Write,slot,bytes);
    store.maps.observe(SlotEvent::Return,0,bytes);
}
void mapped(SaveStore& s,const Image& a) {
    s.maps.enable(true);
    for(unsigned i=0;i<4;++i) {
        *s.maps.active()=discovered(i);
        event(s,SlotEvent::Save,i,a);
    }
    s.store(a);
    CHECK(!s.maps.warning());
}
void check_maps(SaveStore& s,unsigned first) {
    s.maps.enable(true);
    for(unsigned i=0;i<4;++i) {
        event(s,SlotEvent::Load,i,s.image());
        CHECK(s.maps.warning()==(!i && first==99));
        CHECK(*s.maps.active()==(!i && first==99?Discoveries{}:discovered(i?i:first)));
    }
}
Image changed(Image a) {
    auto b=fixture(62);
    for(unsigned k:{0,4096}) std::copy_n(b.begin()+k,1024,a.begin()+k);
    return a;
}
using Point=MapStore::Stage;
Point failure;
bool deny(Point p) {return p==failure;}
void maps(const fs::path& dir) {
    const auto a=fixture(37),b=changed(a);
    {
        SaveStore s(dir);
        s.store(a);
        CHECK(!fs::exists(dir/"maps.dat"));
        mapped(s,a);
        *s.maps.active()=discovered(7);
        event(s,SlotEvent::Save,0,a);
        s.store(a);
        CHECK(!fs::exists(dir/"psii.sav.bak"));
    }
    {
        SaveStore s(dir);
        check_maps(s,7);
        s.maps.enable(false);
        CHECK(!s.maps.active());
        event(s,SlotEvent::Load,0,a);
        event(s,SlotEvent::Save,0,b);
        s.store(b);
        check_maps(s,7);
    }
    write_image(dir/"psii.sav",blank_save());
    {SaveStore s(dir);CHECK(s.used_backup());check_maps(s,7);}
    {SaveStore s(dir);check_maps(s,7);}
    for(auto where:{Point::BackupPrepare,Point::BackupSettle,Point::Prepare,Point::Settle,Point::Identical}) {
        auto profile=dir/std::to_string(int(where));
        const auto& next=where==Point::Identical?a:b;
        {
            SaveStore s(profile);
            mapped(s,a);
            failure=where;s.maps.fault=deny;
            *s.maps.active()=discovered(8);
            event(s,SlotEvent::Save,0,next);
            s.store(next);
            CHECK(s.maps.warning() && disk(profile/"psii.sav")==next);
        }
        SaveStore s(profile);
        check_maps(s,where==Point::Prepare?99:where==Point::Identical?0:8);
    }
    for(bool changed_record:{false,true}) {
        const auto profile=dir/(changed_record?"prefix":"same");
        {
            SaveStore s(profile);
            mapped(s,a);
            auto& image=changed_record?b:a;
            auto signal=[&](SlotEvent k){s.maps.observe(k,0,image);};
            signal(SlotEvent::Save);
            for(unsigned i=0;i<(changed_record?2000:1000);++i) signal(SlotEvent::Write);
            s.store(image);
            CHECK(!s.maps.warning());
            if(changed_record) for(unsigned i=0;i<48;++i) signal(SlotEvent::Write);
            signal(SlotEvent::Reset);
            bool warned=s.maps.warning();
            std::cout<<"Intermediate changed="<<changed_record<<" reset warning="<<warned<<std::endl;
            CHECK(warned==changed_record);
            if(!changed_record) check_maps(s,0);
        }
        SaveStore s(profile);
        check_maps(s,changed_record?99:0);
    }
    for(unsigned cut=0;cut<4;++cut) {
        auto path=dir/("cut"+std::to_string(cut));
        {
            SaveStore s(path);
            mapped(s,a);
            *s.maps.active()=discovered(8);
            auto signal=[&](SlotEvent k){s.maps.observe(k,0,b);};
            signal(SlotEvent::Save);
            for(unsigned j=0;j<2048;++j) signal(SlotEvent::Write);
            if(cut==0) signal(SlotEvent::Reset);
            if(cut==1) {signal(SlotEvent::Return);signal(SlotEvent::Reset);}
            s.store(b);
            if(cut==2) signal(SlotEvent::Reset);
            if(cut==3) signal(SlotEvent::Return);
            CHECK(s.maps.warning()==(cut==0 || cut==2));
        }
        SaveStore s(path);
        check_maps(s,cut==0 || cut==2?99:8);
    }
    {
        SaveStore s(dir/"split");
        mapped(s,a);
        auto split=a;std::copy_n(b.begin(),1024,split.begin());
        s.maps.observe(SlotEvent::Save,0,split);
        s.maps.observe(SlotEvent::Write,0,split);
        s.maps.observe(SlotEvent::Reset,0,split);
        *s.maps.active()=discovered(11);
        event(s,SlotEvent::Save,1,split);
        event(s,SlotEvent::Load,0,split);
        CHECK(s.maps.warning() && s.maps.active()->trail.empty());
        event(s,SlotEvent::Load,1,split);
        CHECK(*s.maps.active()==discovered(11));
        event(s,SlotEvent::Save,2,split);
        event(s,SlotEvent::Save,0,b);
        CHECK(disk(dir/"split"/"psii.sav")==a);
        s.store(b);
    }
    {
        SaveStore s(dir/"split");s.maps.enable(true);
        for(unsigned i:{0,1,2}) {
            event(s,SlotEvent::Load,i,b);
            CHECK(*s.maps.active()==discovered(11));
        }
        event(s,SlotEvent::Clear,0,b);
        s.store(b);
        event(s,SlotEvent::Load,0,b);
        CHECK(s.maps.active()->trail.empty());
    }
    std::ofstream(dir/"maps.dat",std::ios::binary|std::ios::trunc)<<"bad";
    SaveStore corrupt(dir);
    corrupt.maps.enable(true);
    event(corrupt,SlotEvent::Load,1,a);
    CHECK(corrupt.maps.warning() && corrupt.maps.active()->trail.empty() && corrupt.image()==a);
    std::cout<<"Map rollback, split, coalescing, recovery, identity and write failures matched\n";
}
using Stage=SaveStore::Stage;
Stage fault;
bool crash;
bool inject(Stage where) {
    if(crash && where==fault) std::_Exit(20);
    return where==fault;
}
}

int main(int argc,char** argv) try {
    CHECK(argc>=2);
    const fs::path dir=argv[1];
    const auto path=dir/"psii.sav",backup=dir/"psii.sav.bak";
    const auto a=fixture(37),b=fixture(59);
    if(argc==3) {
        SaveStore store(dir);
        const int index=std::stoi(argv[2]);
        if(index>=7) {
            if(index==7) {mapped(store,a);return 0;}
            if(index==8 || index==9) {
                check_maps(store,index==8?0:8);
                CHECK(store.image()==(index==8?a:changed(a)));
                return 0;
            }
            auto next=changed(a);
            store.maps.enable(true);
            *store.maps.active()=discovered(8);
            event(store,SlotEvent::Save,0,next);
            fault=Stage(index-10);crash=true;
            store.store(next,inject);
            return 1;
        }
        if(index==4) {
            CHECK(store.image()==a || store.image()==blank_save());
            store.store(a);
            return 0;
        }
        if(index==5 || index==6) {
            CHECK(store.image()==(index==5?a:b));
            return 0;
        }
        fault=Stage(index);
        crash=true;
        store.store(b,inject);
        return 1;
    }
    {
        SaveStore store(dir);
        CHECK(store.image()==blank_save() && !fs::exists(path));
        fails([&]{SaveStore other(dir);});
        store.store(a);
        CHECK(disk(path)==a);
        auto bad=b;
        bad[17]^=1;
        fails([&]{store.store(bad);});
        for(auto stage:{Stage::Write,Stage::Flush}) {
            fault=stage;
            fails([&]{store.store(b,inject);});
            CHECK(disk(path)==a && store.image()==a);
        }
#ifdef _WIN32
        // Only Windows refuses to replace a file that someone holds open.
        HANDLE handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        CHECK(handle!=INVALID_HANDLE_VALUE);
        fails([&]{store.store(b);});
        CHECK(CloseHandle(handle));
        CHECK(disk(path)==a && store.image()==a);
#endif
        store.store(b);
        CHECK(disk(path)==b && disk(backup)==a);
    }
    {
        SaveStore store(dir);
        CHECK(store.image()==b && !store.used_backup());
    }
    recovery(dir/"recovery");
    maps(dir/"maps");
    empty_slot(dir/"empty");
    std::ofstream(path,std::ios::binary|std::ios::trunc)<<"damaged";
    {
        SaveStore store(dir);
        CHECK(store.used_backup() && store.image()==a && disk(path)==a && disk(backup)==a);
        CHECK(fs::file_size(dir/"psii.sav.damaged-1")==7);
    }
    std::ofstream(path,std::ios::binary|std::ios::trunc)<<"bad";
    std::ofstream(backup,std::ios::binary|std::ios::trunc)<<"invalid";
    fails([&]{SaveStore store(dir);});
    CHECK(fs::file_size(path)==3 && fs::file_size(backup)==7);
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
