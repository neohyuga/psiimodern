// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/map_store.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include "platform/posix_files.h"
using namespace psii::win32;
#endif
#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace psii {
namespace {
namespace fs=std::filesystem;
using Map=std::shared_ptr<const Discoveries>;
struct Entry {
    std::string digest;
    Map snapshot; // null explicitly means this record has no trustworthy map
    bool operator==(const Entry&) const = default;
};
using Table=std::array<Entry,4>;
using Identity=std::array<unsigned,3>;
const Map empty=std::make_shared<const Discoveries>();
std::string digest(const Image& bytes,unsigned slot) {
    return sha256(std::span(bytes).subspan(slot*1024,1024));
}
bool paired(const Image& image,unsigned slot) {
    const auto base=image.begin()+1024*slot;
    return valid_slot(image,slot) && std::equal(base,base+1024,base+4096);
}
Identity identity(const fs::path& path) {
    HANDLE f=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION i{};
    const bool ok=GetFileInformationByHandle(f,&i);
    CloseHandle(f);
    if(!ok || (!i.nFileIndexHigh && !i.nFileIndexLow)) return {};
    return {i.dwVolumeSerialNumber,i.nFileIndexHigh,i.nFileIndexLow};
}
void require(bool ok) { if(!ok) throw std::runtime_error("Invalid map metadata"); }

// Version 1 uses explicit little-endian words, never a compiler structure.
// Read counts only after checking the envelope. Reconstruct links from visits.
struct Codec {
    Bytes bytes;
    size_t pos{};
    bool reading{};
    unsigned word(unsigned value=0) {
        if(reading) {
            require(bytes.size()-pos>=4);
            value=0;
            for(unsigned k=0;k<32;k+=8) value|=unsigned(bytes[pos++])<<k;
        } else for(unsigned k=0;k<32;k+=8) bytes.push_back(value>>k);
        return value;
    }
    unsigned count(size_t size,unsigned limit) {
        require(size<=limit);
        auto n=word(unsigned(size));
        require(n<=limit);
        return n;
    }
    Square point(Square p) {
        Square q{word(p.area),word(p.x),word(p.y)};
        require(q.area<112 && q.x<4096 && q.y<4096);
        return q;
    }
    Map snapshot(Map source) {
        auto result=reading?std::make_shared<Discoveries>():nullptr;
        if(reading) source=result;
        std::set<Square> known;
        Square prev{};
        for(unsigned i=0,n=count(source->trail.size(),262144);i<n;++i) {
            Visit v=reading?Visit{}:source->trail[i];
            v.at=point(v.at);
            v.via=Arrival(word(unsigned(v.via)));
            require(v.via<=Arrival::Drop && (i || v.via<=Arrival::Entry));
            if(v.via==Arrival::Walk)
                require(prev.area==v.at.area && std::abs(int(prev.x)-int(v.at.x))+
                        std::abs(int(prev.y)-int(v.at.y))==1);
            prev=v.at;
            known.insert(prev);
            if(reading) result->trail.push_back(v);
        }
        for(bool mark:{false,true}) {
            const auto& list=mark?source->marks:source->hazards;
            for(unsigned i=0,n=count(list.size(),65536);i<n;++i) {
                auto at=point(reading?Square{}:list[i]);
                require(known.contains(at));
                if(reading) (mark?result->marks:result->hazards).push_back(at);
            }
        }
        for(unsigned i=0,n=count(source->chests.size(),1024);i<n;++i) {
            SeenChest chest=reading?SeenChest{}:source->chests[i];
            chest.at=point(chest.at);
            chest.number=word(chest.number);
            require(chest.number>=1 && chest.number<=93);
            if(reading) result->chests.push_back(chest);
        }
        return source;
    }
    Table table(const Table& source) {
        Table result;
        for(unsigned slot=0;slot<4;++slot) {
            auto& e=result[slot];
            const auto& from=source[slot];
            unsigned tag=word(from.digest.empty()?0:from.snapshot?2:1);
            require(tag<=2);
            if(!tag) continue;
            if(reading) {
                require(bytes.size()-pos>=64);
                e.digest.assign(bytes.begin()+pos,bytes.begin()+pos+64);
                pos+=64;
            } else {
                require(from.digest.size()==64);
                bytes.insert(bytes.end(),from.digest.begin(),from.digest.end());
            }
            if(tag==2) e.snapshot=snapshot(from.snapshot);
        }
        return result;
    }
};

struct Journal {
    fs::path file,cartridge;
    Table current,next;
    Identity pending{};
    bool prepared{};
    bool save(MapStore::Hook fault,MapStore::Stage stage,Identity id={}) const {
        if(fault && fault(stage)) return false;
        Codec stream;
        stream.word(0x014d3250);
        stream.table(current);
        for(auto v:id) stream.word(v);
        if(id!=Identity{}) stream.table(next);
        auto& b=stream.bytes;
        auto hash=sha256(b);
        b.insert(b.end(),hash.begin(),hash.end());
        auto tmp=file;
        tmp+=L".tmp-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
        HANDLE f=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f==INVALID_HANDLE_VALUE) return false;
        DWORD written=0;
        bool ok=WriteFile(f,b.data(),DWORD(b.size()),&written,nullptr) && written==b.size() && FlushFileBuffers(f);
        if(CloseHandle(f) && ok && MoveFileExW(tmp.c_str(),file.c_str(),
                         MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(tmp.c_str());
        return false;
    }
    void read() {
        std::ifstream in(file,std::ios::binary|std::ios::ate);
        auto size=in.tellg();
        require(size>=64 && size<=64*1024*1024);
        Codec stream;
        stream.reading=true;
        stream.bytes.resize(size_t(size)-64);
        std::string hash(64,0);
        require(bool(in.seekg(0).read(reinterpret_cast<char*>(stream.bytes.data()),stream.bytes.size())
                        .read(hash.data(),64)) && sha256(stream.bytes)==hash);
        require(stream.word()==0x014d3250);
        auto rows=stream.table({});
        Identity id;
        for(auto& v:id) v=stream.word();
        if(id!=Identity{}) {
            auto candidate=stream.table({});
            if(identity(cartridge)==id) {rows=std::move(candidate);prepared=true;}
        }
        require(stream.pos==stream.bytes.size());
        current=std::move(rows);
    }
};
}

struct MapStore::State {
    Journal main,backup;
    Table ram;
    Discoveries trip;
    bool tracking{},exists{},warn{},missing{},lost{};
    std::uint64_t sequence{};
    struct Operation {
        SlotEvent kind;
        unsigned slot;
        Map before;
        unsigned writes{};
        std::string acknowledged;
        std::uint64_t serial{};
        bool published_missing{};
    };
    std::optional<Operation> op;
    bool enabled() const {return tracking || exists;}
    // RAM holds only the newest completed operation per slot. The first
    // write supersedes it even when a byte happens to have the same value.
    Table for_image(const Image& image) const {
        Table rows=ram;
        for(unsigned i=0;i<4;++i) {
            auto hash=digest(image,i);
            if(rows[i].digest!=hash) {
                // Unchanged prefixes of a redundant save can be published
                // repeatedly before the writer completes. Keep the old map.
                if(rows[i].digest.empty() && main.current[i].digest==hash)
                    rows[i]=main.current[i];
                else rows[i]={hash,image[i*1024+0x39c]?Map{}:empty};
            }
        }
        return rows;
    }
    void acknowledge(const Image& image,const Table& old) {
        if(op && op->writes) op->acknowledged=digest(image,op->slot);
        for(unsigned i=0;i<4;++i) {
            if(main.current[i].snapshot || !image[1024*i+0x39c] || main.current[i]==old[i]) continue;
            if(op && op->slot==i) op->published_missing=true;
            else warn=true;
        }
    }
    void abort_operation() {
        if(op && op->published_missing) warn=true;
        if(op && op->kind==SlotEvent::Load) {trip={};missing=true;warn|=tracking;}
        op.reset();
    }
    void event(SlotEvent kind,unsigned i,const Image& image,Hook hook) {
        if(kind==SlotEvent::Reset || kind==SlotEvent::NewGame) {
            if(op && op->writes && !op->published_missing && paired(image,op->slot) &&
               main.current[op->slot].digest==digest(image,op->slot))
                ram[op->slot]=main.current[op->slot];
            abort_operation();
            trip={};missing=false;
            return;
        }
        if(kind==SlotEvent::Write) {
            if(i>=4) return;
            ram[i]={};
            if(op && op->slot==i) {
                ++op->writes;
                op->acknowledged.clear();
            } else abort_operation();
            return;
        }
        if(kind!=SlotEvent::Return) {
            abort_operation();
            if(i>=4) {
                if(kind==SlotEvent::Load) {trip={};missing=true;warn|=tracking;}
                return;
            }
            Map before;
            if(kind==SlotEvent::Repair) {
                unsigned good=valid_slot(image,i)?i:i+4;
                if(valid_slot(image,good) && ram[i].digest==digest(image,good)) before=ram[i].snapshot;
            }
            op=Operation{kind,i,before,0,{},++sequence};
            return;
        }
        if(!op) return;
        auto done=std::move(*op);
        op.reset();
        i=done.slot;
        const auto hash=digest(image,i);
        if(done.kind==SlotEvent::Load) {
            const auto& row=ram[i];
            missing=!paired(image,i) || hash!=row.digest || !row.snapshot;
            trip=missing?Discoveries{}:*row.snapshot;
            if(missing && tracking) warn=true;
            return;
        }
        if(done.serial!=sequence || !paired(image,i) ||
           done.writes!=(done.kind==SlotEvent::Repair?1024u:2048u)) {
            warn|=done.published_missing;
            return;
        }
        Map snapshot=empty;
        if(done.kind==SlotEvent::Save) {
            if(missing && !tracking) snapshot.reset();
            else snapshot=std::make_shared<const Discoveries>(trip);
        } else if(done.kind==SlotEvent::Repair) snapshot=done.before;
        else if(image[1024*i+0x39c]) snapshot.reset();
        ram[i]={hash,snapshot};
        if(done.published_missing && !snapshot) warn=true;
        if(done.acknowledged==hash) {
            main.current[i]=ram[i];
            if(!main.save(hook,Stage::Identical)) lost=true;
            if(!snapshot) warn=true;
        }
    }
};

MapStore::MapStore():data(std::make_unique<State>()) {}
MapStore::~MapStore()=default;

void MapStore::open(const fs::path& dir,const Image& image,bool recovery) noexcept {
    auto& s=*data;
    try {
        s.main.file=dir/"maps.dat";s.main.cartridge=dir/"psii.sav";
        s.backup.file=dir/"maps.bak";s.backup.cartridge=dir/"psii.sav.bak";
        for(auto* j:{&s.main,&s.backup}) {
            if(!fs::exists(j->file)) continue;
            s.exists=true;
            try {
                j->read();
                if(j->prepared && !j->save(fault,j==&s.main?Stage::Settle:Stage::BackupSettle))
                    s.lost=true;
            } catch(...) {s.warn=true;}
        }
        auto& source=recovery?s.backup:s.main;
        for(unsigned i=0;i<4;++i) {
            unsigned good=valid_slot(image,i)?i:i+4;
            auto hash=digest(image,good);
            if(!valid_slot(image,good) || source.current[i].digest!=hash)
                source.current[i]={hash,{}};
        }
        s.ram=source.current;
    } catch(...) {s.warn=true;}
}

void MapStore::enable(bool on) {
    auto& s=*data;
    if(on && !s.tracking && s.missing) s.warn=true;
    s.tracking=on;
    s.exists|=on;
}
Discoveries* MapStore::active() {return data->tracking?&data->trip:nullptr;}
bool MapStore::warning() {
    bool w=data->warn || data->lost;
    data->warn=data->lost=false;
    return w;
}
bool MapStore::has_metadata() const {return data->enabled();}
bool MapStore::write_failed() const {return data->lost;}

void MapStore::observe(SlotEvent kind,unsigned slot,const Image& image) noexcept {
    auto& s=*data;
    if(!s.enabled()) return;
    try { s.event(kind,slot,image,fault); }
    catch(...) {s.warn=true;s.op.reset();s.trip={};s.ram={};s.missing=true;}
}
void MapStore::prepare(bool backup,const fs::path& tmp,const Image& image) noexcept {
    auto& s=*data;
    if(!s.enabled()) return;
    auto& j=backup?s.backup:s.main;
    j.prepared=false;
    try {
        j.next=backup?s.main.current:s.for_image(image);
        j.pending=identity(tmp);
        j.prepared=j.pending!=Identity{} &&
            j.save(fault,backup?Stage::BackupPrepare:Stage::Prepare,j.pending);
    } catch(...) {}
    if(!j.prepared) s.lost=true;
}
void MapStore::committed(bool backup,const Image& image,bool replaced) noexcept {
    auto& s=*data;
    if(!s.enabled()) return;
    auto& j=backup?s.backup:s.main;
    try {
        const auto old=j.current;
        auto rows=backup?s.main.current:s.for_image(image);
        if(replaced || rows!=j.current) {
            j.current=std::move(rows);
            if(replaced && j.prepared && identity(j.cartridge)!=j.pending) s.warn=true;
            if((!replaced || j.prepared || j.pending==Identity{}) &&
               !j.save(fault,backup?Stage::BackupSettle:replaced?Stage::Settle:Stage::Identical))
                s.lost=true;
        }
        if(!backup) s.acknowledge(image,old);
    } catch(...) {s.warn=true;}
}
} // namespace psii
