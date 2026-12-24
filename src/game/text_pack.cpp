// SPDX-License-Identifier: GPL-3.0-or-later
#include "game/reading.h"
#include <charconv>
#include <fstream>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include "platform/platform.h"
#endif

namespace psii::pt {
namespace {
// A pack is an edition, not a patch language. No paths or executable
// operations are read from it. Only the reviewed revision is selectable.
constexpr std::string_view edition_hash="7e37d72a12e8d94d78b573d541daebf19a4ffe7992913293df252e3681b29ab9";
constexpr std::string_view header="psiimodern-text 1\npt-BR from-ja 2\n611 441\n";
using Field=std::string_view;
void require(bool ok) {
    if(!ok) throw std::runtime_error("Invalid Brazilian Portuguese text pack");
}
Field take(Field& row,char end) {
    auto n=row.find(end);
    require(n!=Field::npos);
    auto part=row.substr(0,n);
    row.remove_prefix(n+1);
    return part;
}
unsigned number(Field key,int base) {
    unsigned n{};
    auto result=std::from_chars(key.data(),key.data()+key.size(),n,base);
    require(result.ec==std::errc{} && result.ptr==key.data()+key.size());
    return n;
}
Text lettering(Field value,bool message,bool multiline) {
    require(!value.empty() && value.size()<=16384 && value.front()!=' ' && value.back()!=' ');
#ifdef _WIN32
    std::wstring decoded(value.size(),0);
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),
                              decoded.data(),int(decoded.size()));
#else
    const auto decoded=platform::decode_utf8(value);
    const int n=int(decoded.size());
#endif
    require(n>0);
    Text result;
    for(int i=0;i<n;++i) {
        const auto c=decoded[i];
        require(c>=32 && c!=127 && c<0xd800);
        if(c==L'\\') {
            require(multiline && ++i<n && decoded[i]==L'n');
            result+=U'\n';
        } else result+=c;
    }
    require(result.front()!=U'\n' && result.back()!=U'\n');
    View rest=result;
    while(!rest.empty()) {
        auto i=rest.find_first_of(U"{}");
        if(i==View::npos) break;
        require(message && rest[i]==U'{');
        rest.remove_prefix(i+1);
        auto j=rest.find(U'}');
        require(j!=View::npos);
        View tag=rest.substr(0,j);
        require(tag==U"NAME" || tag==U"NAME2" || tag==U"HERO" || tag==U"TECH" ||
                tag==U"o:ITEM" || tag==U"O:ITEM" || tag==U"o:ENEMY" || tag==U"O:ENEMY" ||
                tag==U"number" || tag==U"money" || tag==U"count");
        rest.remove_prefix(j+1);
    }
    return result;
}
}

const Noun& Book::label(std::string_view id) const {
    auto i=labels.find(id);
    if(i==labels.end()) throw std::logic_error("Missing game label: "+std::string(id));
    return i->second;
}

Book decode_book(std::string_view data) {
    require(data.starts_with(header));
    data.remove_prefix(header.size());
    Book result;
    std::set<Field> seen;
    unsigned items=0,enemies=0,techniques=0;
    while(!data.empty()) {
        Field row=take(data,'\n');
        Field id=take(row,'\t'),article=take(row,'\t'),full=take(row,'\t');
        require(id.size() && id.size()<=32 && seen.size()<1052 && seen.insert(id).second);
        bool message=id.size()==4 && id.find_first_not_of("0123456789ABCDEF")==Field::npos;
        bool noun=id.starts_with("item.") || id.starts_with("enemy.");
        Noun entry;
        if(article!="-") {
            require(noun && (article=="a" || article=="o" || article=="as" || article=="os"));
            entry.article.assign(article.begin(),article.end());
        }
        entry.name=lettering(full,message,message || id.starts_with("profile."));
        if(!row.empty()) {
            require(!message);
            entry.compact=lettering(row,false,false);
        }
        if(message) {
            unsigned key=number(id,16);
            require(key<0x1a00 && (key&255));
            result.messages.emplace(key,std::move(entry.name));
        } else if(noun || id.starts_with("technique.")) {
            Field suffix=id.substr(id.find('.')+1);
            require(suffix.size()==3);
            unsigned index=number(suffix,10);
            require(index!=0);
            if(id.starts_with("item.")) {
                require(index<result.items.size());
                result.items[index]=std::move(entry);
                ++items;
            } else if(noun) {
                require(index<result.enemies.size());
                result.enemies[index]=std::move(entry);
                ++enemies;
            } else {
                require(index<=52 && entry.compact.empty());
                result.techniques[index]=std::move(entry.name);
                ++techniques;
            }
        } else {
            require(id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.")==Field::npos);
            result.labels.emplace(id,std::move(entry));
        }
    }
    require(seen.size()==1052 && result.messages.size()==611 && items==127 &&
            enemies==126 && techniques==52 && result.labels.size()==136);
    return result;
}

Book load_book(const std::filesystem::path& file) {
    std::ifstream input(file,std::ios::binary);
    require(bool(input));
    Bytes bytes(256*1024);
    input.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
    require(input.eof() && !input.bad() && input.gcount()>0);
    bytes.resize(input.gcount());
    require(sha256(bytes)==edition_hash);
    return decode_book({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
}
} // namespace psii::pt
