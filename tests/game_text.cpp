// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"
#include "game/game_text.h"
#include "console/machine.h"
#define PSII_NO_MAIN_CPU
#include "frame/fixture.h"
#include <algorithm>
#include <fstream>
#include <set>

namespace {
using namespace frame_tests;

// Independent, offset-based reading of the secondary file. Production
// still uses the native cartridge reader and its queue and clock.
struct Source {
    Bytes data;
    explicit Source(const std::filesystem::path& path):data(786432) {
        std::ifstream file(path,std::ios::binary);
        CHECK(file.read(reinterpret_cast<char*>(data.data()),data.size()));
    }
    unsigned bank(unsigned index) const {
        unsigned value=0;
        for(unsigned i=0;i<4;++i) value=value*256+data.at(0x18be2+4*index+i);
        return value;
    }
};

void run(Fixture& f,unsigned pc,unsigned end=stop) {
    MainRegisters regs{};
    regs.pc=pc;
    regs.ssp=stack;
    regs.sr=0x2700;
    f.put(stack,stop,4);
    f.begin(regs,0);
    for(unsigned n=0;f.w.pc!=end;++n) {
        CHECK(n<100000);
        f.step();
    }
}

void streams(const Cartridge& cart,const Source& source) {
    Fixture f(cart);
    const auto& data=source.data;
    std::set<unsigned> starts;
    unsigned count=0,maximum=0,longest=0;
    const unsigned name=cart.byte(0x1115d),line=cart.byte(0x11235);
    const unsigned clear=cart.byte(0x1124b),page=cart.byte(0x11243),end=cart.byte(0x1125f);
    for(unsigned bank=0;bank<26;++bank) {
        const unsigned table=source.bank(bank);
        unsigned start=table;
        for(unsigned n=1;n<=data.at(table);++n) {
            const unsigned key=bank*256+n;
            ++count;
            start+=data.at(table+n-1);
            starts.insert(start);
            f.ram.fill(0);
            f.put(0xcd00,key,2);
            f.put(0xcd16,1,2);
            f.put(0xde62,1,2);
            f.put(0xde64,1,2);
            f.put(0xde66,1,1);
            f.put(0xde68,1,1);
            f.put(0xde6a,123456,4);
            for(unsigned j=0;j<8;++j) f.put(0xc660+j,11+j,1);
            Bytes out;
            if(data.at(start)!=clear) out={B(line),B(line)};
            auto field=[&](unsigned offset,unsigned width) {
                for(unsigned j=0;j<width && data.at(offset+j)!=end;++j)
                    out.push_back(data.at(offset+j));
            };
            unsigned pos=start;
            for(;;) {
                const unsigned token=data.at(pos++);
                if(token==name || token==name+1) {
                    unsigned offset=token==name?0:4;
                    for(unsigned i=0;i<4;++i) out.push_back(11+offset+i);
                } else if(token==name+2) field(0x1779e + 10,10);
                else if(token==name+3) field(0x13568+8,5);
                else if(token==name+4) field(0x12d68+16,10);
                else if(token==name+5) {
                    for(unsigned digit=1;digit<=6;++digit) out.push_back(1+digit);
                } else {
                    out.push_back(token);
                    if(token==line) out.push_back(line);
                    if(token==page && data.at(pos)!=clear) {
                        out.push_back(line);
                        out.push_back(line);
                    }
                    if(token>=end) break;
                }
            }
            CHECK(out.size()<=0xd000-0xcd40);
            f.put(0xd000,0x12345678,4);
            run(f,0x110ee);
            CHECK(f.get(0xcd10,2)==1 && !f.get(0xcd00,2) && f.get(0xd000,4)==0x12345678);
            CHECK((f.w.a[2]&65535)==0xcd40+out.size());
            CHECK(f.w.a[1]==pos && std::equal(out.begin(),out.end(),f.ram.begin()+0xcd40));
            if(key==0x0d05) CHECK(pos>source.bank(14));
            if(out.size()>maximum) {maximum=out.size();longest=key;}
        }
    }
    CHECK(count==611 && starts.size()==600 && longest==0x1690 && maximum==699);
    std::cout<<"Tec Toy: "<<count<<" indices, "<<starts.size()<<" starts, "<<maximum
             <<" bytes at the longest message with leading break\n";
}

// Use the game routines themselves to write both copies and reload each
// slot. The fixture's synthetic port reads mirror the odd cartridge lane.
void slots(const Cartridge& writer,const Cartridge& reader) {
    Fixture f(writer),g(reader);
    Image image=blank_save();
    for(unsigned slot=0;slot<4;++slot) {
        f.ram.fill(0);
        f.put(0xc69c,1,1);
        f.put(0xc620,7654+slot,4);
        for(unsigned i=0;i<4;++i) f.put(0xc660+i,11+i+slot,1);
        f.put(0xc028,1+slot,1);
        f.put(0xc710,slot,1);
        f.put(stack,stop,4);
        MainRegisters regs{};
        regs.ssp=stack;
        regs.sr=0x2700;
        regs.d[5]=slot;
        regs.pc=0xd610;
        f.begin(regs,0);
        unsigned writes=0;
        for(unsigned steps=0;f.w.pc!=stop;++steps) {
            CHECK(steps<30000);
            f.step();
            for(const auto& e:f.events) {
                const auto& op=e.op;
                if(e.kind!=Observation::Bus || !op.write || op.address>=0x204000 || op.address<0x200000) continue;
                CHECK(op.width==1 && (op.address&1));
                image[(op.address-0x200001)/2]=op.value;
                ++writes;
            }
        }
        CHECK(writes==2048);
    }
    CHECK(consistent(image));
    for(unsigned slot=0;slot<4;++slot) {
        g.ram.fill(0);
        for(unsigned i=0;i<image.size();++i) g.ram[2*i+1]=image[i];
        g.put(stack,stop,4);
        MainRegisters regs{};
        regs.ssp=stack;
        regs.sr=0x2700;
        regs.d[0]=slot;
        regs.pc=0xd71e;
        g.begin(regs,0);
        for(unsigned steps=0;g.w.pc!=stop;++steps) {
            CHECK(steps<20000);
            g.step();
        }
        CHECK(g.get(0xc620,4)==7654+slot && g.get(0xc028,1)==1+slot && g.get(0xc710,1)==slot);
        for(unsigned i=0;i<4;++i) CHECK(g.get(0xc660+i,1)==11+i+slot);
    }
    std::cout<<"All four slots and custom names matched across text editions and US releases\n";
}

void events(const Cartridge& cart,bool portuguese) {
    Fixture f(cart);
    for(unsigned item:{0,4}) {
        f.ram.fill(0);
        f.put(0xc028,item,1);
        run(f,0xc8ca,0xc8d6);
        CHECK(f.get(0xcd00,2)==0xb08);
        run(f,0xc8d6);
        CHECK(f.get(0xcd00,2)==0xb01);
    }
    for(unsigned marker:{0,1}) {
        f.ram.fill(0);
        f.put(0xde6e,0x10c,2);
        f.put(0xc737,marker,1);
        run(f,0xe4f8);
        CHECK(f.get(0xcd00,2)==(marker?(portuguese?0x1696:0x1694):0x160c));
        f.ram.fill(0);
        f.put(0xde90,marker,2);
        run(f,0xe198);
        CHECK(f.get(0xcd00,2)==(marker?0x1818:(portuguese?0x1816:0x1817)));
    }
    f.ram.fill(0);
    for(unsigned i=0;i<8;++i) f.put(0xc028+i,cart.byte(0xcffe + i),1);
    run(f,0xcf44);
    CHECK(f.get(0xcd00,2)==0x1690);
    run(f,0x110ee);
    const auto length=(f.w.a[2]&65535)-0xcd40;
    CHECK(length==(portuguese?697:1056));
    std::cout<<"Directed equipment check, reader wrote "<<length<<" bytes, "
             <<"both inventor and dialogue branches checked\n";
}
} // namespace

void game_text_cases(const psii::Cartridge& us,const std::filesystem::path& path) {
    using namespace psii;
    GameText text(us);
    text.prepare(Edition::TecToy,path);
    events(us,false);
    text.start(Edition::TecToy);
    const auto& pt=text.cartridge();
    CHECK(pt.id()==us.id());
    Source src(path);
    unsigned sum=0;
    for(unsigned i=0x200;i<786432;i+=2) sum+=pt.word(i);
    CHECK(pt.word(0x18e)==(sum&65535));
    for(unsigned i=0;i<786432;++i) {
        if(i==0x18e || i==0x18f) continue;
        const bool translated=i==0x84ab || i==0xe1a1 || i==0xe6bb ||
            (i>=0x11412 && i<0x1150e) ||
            (i>=0x12d68 && i<0x13568 && (i-0x12d68)%16<10) ||
            (i>=0x13b1e && i<0x16250) || (i>=0x1779e && i<0x17c9e) ||
            (i>=0x18be2 && i<0x23252) || (i>=0x29eb8 && i<0x2ac66) ||
            (i>=0x3838a && i<0x38f22);
        CHECK(pt.byte(i)==(translated?src.data[i]:us.byte(i)));
    }
    if(const auto* other=test_env(L"PSII_OTHER_RELEASE")) {
        auto second=Cartridge::load(other);
        CHECK(second.id()!=us.id());
        slots(pt,second);
        slots(second,pt);
    }
    events(pt,true);
    streams(pt,src);
}

void reading_controls() {
    using namespace psii;
    const pt::Page page{{U"ABC"},3};
    pt::Reading r{{page,page}};
    CHECK(!r.turn(4,false,true) && r.visible==2);
    CHECK(!r.turn(1,true,true) && r.complete() && r.page==0);
    CHECK(!r.turn(149,false,true) && r.page==0);
    CHECK(!r.turn(1,true,true) && r.page==1 && !r.visible);
    CHECK(!r.turn(155,false,false) && r.complete());
    CHECK(!r.turn(300,false,false) && r.page==1);
    CHECK(r.turn(1,true,false));
    pt::Reading timed{{page}};
    CHECK(!timed.turn(154,false,true));
    CHECK(timed.turn(1,false,true));
    auto s=std::make_unique<ConsoleState>();
    pt::Book b;
    b.messages[1]=U"{NAME} {NAME2} {number} {o:ITEM} {TECH} {o:ENEMY}";
    b.items[4].name=U"á";
    b.techniques[3]=U"ê";
    b.enemies[2].name=U"ç";
    s->ram[0xde68]=132;
    s->ram[0xde66]=67;
    s->ram[0xde65]=2;
    s->ram[0xde63]=1;
    std::fill_n(s->ram.begin()+0xde6a,4,255);
    std::fill_n(s->ram.begin()+0xc660,4,33);
    s->ram[0xc664]=19;
    s->ram[0xc665]=196;
    CHECK(b.format(1,*s)==U"WWWW I 4294967295 á ê ç");
    b.messages[1]=U"{NAME} {NAME} {HERO}";
    s->ram[0xde61]=8;
    s->ram[0xc60b]=1;
    s->ram[0xc60f]=2;
    s->ram[0xc668]=11;
    s->ram[0xc669]=196;
    CHECK(b.format(1,*s)==U"I A WWWW");
    s->ram[0xc665]=s->ram[0xc666]=0;
    s->ram[0xc667]=12;
    CHECK(b.format(1,*s)==U"I\u00a0\u00a0B A WWWW");
    b.items[4]={U"AB",U"as",{}};
    b.enemies[2]={U"CD",U"o",{}};
    b.messages[1]=U"{O:ITEM} {o:ENEMY} {money} {count}";
    b.labels["money.one"].name=U"X";
    b.labels["money.many"].name=U"XX";
    b.labels["count.one"].name=U"Y";
    b.labels["count.many"].name=U"YY";
    std::fill_n(s->ram.begin()+0xde6a,4,0);
    CHECK(b.format(1,*s)==U"As AB o CD 0 XX 0 YY");
    s->ram[0xde6d]=1;
    CHECK(b.format(1,*s)==U"As AB o CD 1 X 1 Y");
    b.items[4].article.clear();
    s->ram[0xde6d]=2;
    CHECK(b.format(1,*s)==U"AB o CD 2 XX 2 YY");
    // Give CI a complete synthetic book. A malformed row must fail
    // on its own, even when the other 1,051 rows are present.
    std::string sample="psiimodern-text 1\npt-BR from-ja 2\n611 441\n";
    for(unsigned i=1;i<=611;++i) {
        const auto key=(i-1)/90*100+(i-1)%90+1;
        sample+=std::to_string(10000+key).substr(1)+"\t-\t{NAME}\\nX\t\n";
    }
    auto group=[&](std::string prefix,unsigned size,std::string row) {
        for(unsigned i=1;i<=size;++i)
            sample+=prefix+std::to_string(1000+i).substr(1)+row;
    };
    group("item.",127,"\ta\tá\tA\n");
    group("enemy.",126,"\tos\tY\t\n");
    group("technique.",52,"\t-\tZ\t\n");
    group("place.",136,"\t-\tç\t\n");
    auto decoded=pt::decode_book(sample);
    CHECK(decoded.messages.at(1)==U"{NAME}\nX" && decoded.items[127].name==U"á");
    CHECK(decoded.items[1].compact==U"A" && decoded.enemies[126].article==U"os");
    CHECK(decoded.items[1].list_name()==U"A" && decoded.items[1].name==U"á");
    CHECK(decoded.enemies[126].list_name()==decoded.enemies[126].name);
    CHECK(decoded.techniques[52]==U"Z" && decoded.label("place.136").name==U"ç");
    auto reject=[&](const std::string& from,const std::string& to) {
        auto invalid=sample;
        auto pos=invalid.find(from);
        CHECK(pos!=std::string::npos);
        invalid.replace(pos,from.size(),to);
        bool failed=false;
        try { pt::decode_book(invalid); }
        catch(const std::runtime_error&) { failed=true; }
        CHECK(failed);
    };
    reject("pt-BR from-ja 2","pt-BR from-ja 1");
    reject("pt-BR from-ja 2","pt-BR from-ja 3");
    reject("0001\t-\t{NAME}\\nX\t\n","");
    reject("0001","0002");
    reject("0001","0000");
    reject("0001","1A01");
    reject("{NAME}","\xff");
    reject("{NAME}","{X}");
    reject("{NAME}","{NAME");
    reject("\\nX","\\rX");
    reject("item.001","item.128");
    reject("item.001","item.002");
    reject("item.001\ta","item.001\tan");
    reject("place.001\t-\tç","place.001\t-\t{NAME}");
}

// Keep the translated letters stationary through several old cycle
// boundaries, with the cursor on and off the same row. The inputs are
// the real cartridge's tiles, including the job title's two margins.
static void steady_names(const psii::Cartridge& cart,const psii::pt::Book& book,
                         const psii::pt::Lettering& font) {
    using namespace psii;
    pt::Captions captions(cart,book,font);
    auto check=[&](unsigned id,unsigned row,unsigned col,const pt::Noun& noun,
                   unsigned left,unsigned length,auto glyph) {
        auto scene=std::make_unique<ConsoleState>();
        auto& s=*scene;
        auto xy=cart.word(0x13768+(id-1)*8);
        const auto x=(xy&126)*4u,y=((xy>>7)&31)*8u;
        const auto plane=(xy>>13)&1;
        auto tile=[&](unsigned i,unsigned j,unsigned code) {
            auto p=(plane?0xe000:0xc000)+128*((y/8+j)&31)+2*((x/8+i)&63);
            s.video.ram[p]=5;
            s.video.ram[p+1]=std::uint8_t(code);
        };
        s.ram[0xde05]=1;
        s.ram[0xdf0f]=s.ram[0xde55]=std::uint8_t(id);
        s.ram[0xde57]=2;
        tile(0,0,0xb8);
        tile(0,1,0xbb);
        for(unsigned i=0;i<10;++i) tile(col+i,row,0x26);
        for(unsigned i=0;i<length;++i) tile(left+i,row,glyph(i));
        CHECK(!noun.compact.empty() && noun.name!=noun.compact && font.width(noun.compact)<=80);
        const auto px=x+col*8,py=y+row*8-8;
        std::vector<std::uint32_t> expected(320*224),actual(320*224);
        font.print(pt::Pixels(expected),px,py,noun.compact,1);
        CHECK(std::count(expected.begin(),expected.end(),1)>0);
        for(unsigned frame=0;frame<=540;frame+=3) {
            s.video.frames=frame;
            s.ram[0xde50]=frame>=300 && frame<360;
            std::fill(actual.begin(),actual.end(),0);
            captions.paint(s,pt::Pixels(actual),1,0,font,book);
            for(unsigned j=py;j<py+16;++j) {
                const auto pos=j*320+px;
                CHECK(std::equal(expected.begin()+pos,expected.begin()+pos+80,actual.begin()+pos));
            }
        }
    };
    for(unsigned job:{1,5}) {
        const auto& title=book.label("job."+std::to_string(job));
        CHECK(font.width(title.name)>80);
        check(23,4,1,title,2,8,[&](unsigned i){return cart.byte(0x11456+8*job+i);});
    }
    for(unsigned item:{43,64}) {
        const auto& entry=book.items[item];
        CHECK((font.width(entry.name)>80)==(item==43));
        bool done=false;
        check(3,2,4,entry,4,10,[&](unsigned i) {
            auto c=cart.byte(0x12d68+16*item+i);
            done|=c==196;
            return done?0x26:cart.byte(0x12bc9+2*c);
        });
    }
}

void reading_cartridge(const psii::Cartridge& us) {
    using namespace psii;
    pt::Lettering font(us);
    auto spaced=font.wrap(U"WW A\u00a0B",font.width(U"WW A"),2);
    CHECK(spaced.size()==1 && spaced[0].lines.size()==2 && spaced[0].lines[1]==U"A\u00a0B");
    CHECK(font.width(U"A\u00a0B")==font.width(U"A B"));
    const auto balanced=font.wrap(U"A\nB\n\nC\nD\nE",192,4);
    CHECK(balanced.size()==2 && balanced[0].lines.size()==2 && balanced[1].lines.size()==3);
    CHECK(spaced[0].breaks.empty() && balanced[0].breaks==std::vector<unsigned>{1});
    CHECK(balanced[1].breaks.size()==2 && balanced[1].breaks[0]==1 && balanced[1].breaks[1]==2);
    const auto three=font.wrap(U"AAA AAA AAA AAA AAA",font.width(U"AAA"),4);
    CHECK(three.size()==2 && three[0].lines.size()==3 && three[1].lines.size()==2);
    for(auto pair:{U"cç",U"CÇ"}) {
        std::array<std::uint32_t,320*224> pixels{};
        font.print(pixels,0,208,pt::View(pair,1),1);
        font.print(pixels,10,208,pt::View(pair+1,1),1);
        CHECK(font.width(pt::View(pair,1))==font.width(pt::View(pair+1,1)));
        for(int y=208;y<=221;++y)
            for(int x=0;x<8;++x) CHECK(pixels[y*320+x]==pixels[y*320+x+10]);
        for(int y:{222,223}) CHECK(std::count(pixels.begin()+320*y+10,pixels.begin()+320*y+18,1)>0);
    }
    for(auto c:pt::View(U"áàâãéêíóôõúüçÁÀÂÃÉÊÍÓÔÕÚÜÇ“”…")) {
        CHECK(font.supports(c));
        std::array<std::uint32_t,320*224> pixels{};
        pt::Text letter(1,c);
        auto width=font.width(letter);
        CHECK(width>1 && width<12);
        font.print(pixels,10,1,letter,1);
        unsigned count=0;
        for(unsigned i=0;i<pixels.size();++i) if(pixels[i]) {
            CHECK(i/320>=1 && i/320<17 && i%320>=10 && i%320<10+width);
            ++count;
        }
        CHECK(count);
    }
    pt::Text input;
    for(unsigned i=0;i<300;++i) input+=U"ABC 123 é ";
    for(auto [width,rows]:{std::pair{192u,4u},{192u,2u},{160u,1u},{128u,7u}}) {
        auto pages=font.wrap(input,width,rows);
        pt::Text copy;
        for(auto& p:pages) {
            CHECK(p.characters && p.lines.size()<=rows);
            for(auto& line:p.lines) {
                CHECK(font.width(line)<=width);
                copy+=line+U" ";
            }
        }
        CHECK(copy==input && pages.size()>1);
    }
    pt::Book book;
    for(unsigned i=0;i<26;++i)
        for(unsigned j=1;j<=us.byte(us.pointer(0x18be2+4*i));++j)
            book.messages[i*256+j]=input;
    CHECK(book.messages.size()==611);
    if(const auto* file=test_env(L"PSII_PT_BR")) {
        steady_names(us,pt::load_book(file),font);
        GameText edition(us);
        edition.prepare(Edition::NewPortuguese,file);
        CHECK(!edition.translation() && edition.edition()==Edition::Original);
        edition.start(Edition::NewPortuguese);
        CHECK(edition.translation() && edition.cartridge().id()==us.id());
        slots(edition.cartridge(),us);
        slots(us,edition.cartridge());
        if(const auto* other=test_env(L"PSII_OTHER_RELEASE")) {
            auto second=Cartridge::load(other);
            slots(edition.cartridge(),second);
            slots(second,edition.cartridge());
        }
        if(const auto* toy=test_env(L"PSII_TECTOY")) {
            GameText original(us);
            original.prepare(Edition::TecToy,toy);
            original.start(Edition::TecToy);
            slots(edition.cartridge(),original.cartridge());
            slots(original.cartridge(),edition.cartridge());
        }
        edition.start(Edition::Original);
        CHECK(!edition.translation());
        for(unsigned i=0;i<786432;++i) CHECK(edition.cartridge().byte(i)==us.byte(i));
    }
    GameText text(us);
    text.prepare_book(std::move(book));
    text.start(Edition::NewPortuguese);
    Fixture f(text.cartridge());
    for(unsigned bank=0;bank<26;++bank) {
        auto start=us.pointer(0x18be2+4*bank);
        for(unsigned n=1;n<=us.byte(start);++n) {
            f.ram.fill(0);
            f.put(0xcd00,bank*256+n,2);
            f.put(0xcd02,1,2);
            f.put(0xcd16,2,2);
            f.put(0xd000,0x12345678,4);
            run(f,0x110ee);
            CHECK(f.get(0xcd00,2)==1 && f.get(0xcd10,2)==1);
            CHECK(f.get(0xd000,4)==0x12345678 && (f.w.a[2]&65535)==0xcd43);
        }
    }
}
