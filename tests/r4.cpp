// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/display.h"
#include "app/replay.h"
#include "app/save_store.h"
#include "check.h"
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>

namespace fs=std::filesystem;
namespace psii::app {
void window_profiles(const std::filesystem::path&);
void window_path(Machine&,GameText&,Display&,const Settings&,const std::filesystem::path&,bool);
}
namespace psii { void playback_cases(const Cartridge&,Machine&,const Replay&); }
using namespace psii;
using namespace psii::app;
namespace {
void key(SDL_Keycode sym,Uint16 mod=0) {
    SDL_Event e{};
    e.type=SDL_KEYDOWN;
    e.key.keysym.sym=sym;
    e.key.keysym.scancode=SDL_GetScancodeFromKey(sym);
    e.key.keysym.mod=mod;
    CHECK(SDL_PushEvent(&e)==1);
    e.type=SDL_KEYUP;
    CHECK(SDL_PushEvent(&e)==1);
}
void test_video() {
    CHECK(!SDL_setenv("SDL_VIDEODRIVER","dummy",1));
    CHECK(!SDL_setenv("SDL_AUDIODRIVER","dummy",1));
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,"0x1234/0x5678");
}

void map_logic(const fs::path& dir) {
    auto state=std::make_unique<ConsoleState>();
    Square a{37,4,4},b{37,5,4},c{37,6,4},d{37,6,5},e{37,5,5},f{37,4,5},z{21,3,8};
    Discoveries book;
    book.trail={{a,Arrival::Entry},{b,Arrival::Walk},{c,Arrival::Walk},{d,Arrival::Walk},
                {e,Arrival::Walk},{f,Arrival::Walk},{a,Arrival::Walk}};
    book.hazards={b};
    // Two independent paths around a rectangle. Enumerate all danger
    // subsets, including equal cost and the longer safe detour.
    for(unsigned mask=0;mask<16;++mask) {
        auto graph=book;
        graph.hazards.clear();
        unsigned bit=1;
        for(auto q:{b,d,e,f}) {if(mask&bit) graph.hazards.push_back(q);bit*=2;}
        Atlas check(graph,c,*state);
        unsigned direct=mask&1,around=((mask>>1)&1)+((mask>>2)&1)+((mask>>3)&1);
        CHECK(check.route.damage==std::min(direct,around));
        CHECK(check.route.steps.size()==(direct<=around?3:5));
    }
    Atlas safe(book,c,*state);
    // Parallel walks need no connecting step to look like one open room.
    FloorPlan room{12,12,Bytes(36)};
    safe.survey(37,room);
    CHECK(safe.visible.size()==9*8 && !safe.visible.at(b) && !safe.visible.at(e));
    CHECK(!safe.edges.at(b).contains(e));
    auto before=book;
    safe.cursor={37,7,4};
    safe.mark();
    CHECK(book==before && safe.directions(safe.cursor).steps.empty());
    safe.cursor=safe.here;
    Discoveries single;
    single.trail={{a,Arrival::Entry}};
    Atlas open(single,a,*state);
    open.survey(37,room);
    CHECK(open.visible.size()==49 && !open.visible.at({37,7,7}) && !open.visible.contains({37,8,4}));
    room.blocks[2*6+2]=1;
    room.contact[1]=2; // east of the party
    Atlas narrow(single,a,*state);
    narrow.survey(37,room);
    CHECK(narrow.visible.at(a)==East && !narrow.visible.contains(b) && !narrow.visible.contains(c));
    CHECK(!narrow.visible.contains(e) && narrow.visible.contains(f));
    room.contact[1]=34;
    Atlas exit(single,a,*state);
    exit.survey(37,room);
    CHECK(!exit.visible.at(a) && !exit.visible.contains(b) && !exit.visible.contains(c));
    CHECK(room.terrain(-1,0)==FloorPlan::Wall && room.terrain(12,6)==FloorPlan::Wall);
    single.trail={{{37,0,0},Arrival::Entry}};
    Atlas corner(single,{37,0,0},*state);
    corner.survey(37,room);
    CHECK(corner.visible.size()==16 && corner.visible.at({37,0,0})==(North|West));
    CHECK(safe.route.steps==std::vector<Square>({c,d,e,f,a}) && !safe.route.damage);
    safe.mark();CHECK(book.marks.size()==1);safe.mark();CHECK(book.marks.empty());
    book.hazards.push_back(e);
    Atlas risk(book,c,*state);
    CHECK(risk.route.damage==1 && risk.route.steps==std::vector<Square>({c,b,a}));
    book.trail.push_back({z,Arrival::Drop});
    Atlas fallen(book,z,*state);
    CHECK(fallen.route.steps.empty() && fallen.falls.size()==1 && fallen.floors.size()==2);
    book.trail.push_back({d,Arrival::Passage});
    Atlas stairs(book,z,*state);
    CHECK(!stairs.route.steps.empty() && stairs.route.steps.at(1)==d);
    stairs.change_floor(1);CHECK(stairs.cursor.area==37);
    state->ram[0xe801]=57;state->ram[0xe82d]=4;
    state->ram[0xe80b]=5*16;state->ram[0xe80f]=4*16;
    Atlas blocked(book,c,*state);
    CHECK(!blocked.edges.at(c).contains(b));
    Menu m;
    m.open(Page::Categories);m.press(Key::Confirm);
    CHECK(m.page==Page::Rules && !m.mapping);
    m.press(Key::Up);m.press(Key::Up);m.press(Key::Right);m.press(Key::Back);
    CHECK(!m.draft_mapping);
    m.press(Key::Confirm);m.press(Key::Up);m.press(Key::Up);m.press(Key::Right);
    CHECK(m.press(Key::Confirm)==Intent::ApplyRules);
    m.applied_page();CHECK(m.mapping);
    auto root=dir/"maps";fs::create_directory(root);
    Settings settings;
    settings.mapping=true;
    CHECK(write_settings(root,settings) && read_settings(root)==settings);
    // Version 1.0.0 could also store Transparency. It loads and is dropped.
    std::ofstream(root/"launcher.txt",std::ios::binary)
        <<"psiimodern-launcher 1\nauto\nwindow\n\nreduce-flashes\ntransparent\nmapping\n";
    auto earlier=read_settings(root);
    CHECK(earlier.mapping && earlier.reduce_flashes && write_settings(root,earlier) && read_settings(root)==earlier);
    std::ifstream stored(root/"launcher.txt",std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(stored),{}).find("transparent")==std::string::npos);
    stored.close();
    std::ofstream(root/"launcher.txt",std::ios::binary)
        <<"psiimodern-launcher 1\nen\nwindow\n\ncontrols 2\nkeys 16 5 6 7 8 9 10 11 12 13\npad 9 10 7 8 0 1 2 3 6 4\n";
    auto old=read_settings(root);
    CHECK(old.bindings.keyboard[0]==16 && old.bindings.keyboard[10]!=16 &&
          old.bindings.controller[0]==9 && old.bindings.controller[10]!=9);
    std::cout<<"Dungeon route, hazard, fall, blocked step, marks and legacy controls passed\n";
}

void focus_and_pages() {
    auto state=std::make_unique<ConsoleState>();
    PanelRepeat keys;
    state->ram[0xde55]=1;
    state->ram[0xde57]=2;
    state->ram[0xde05]=1;
    state->ram[0xe001]=2; // Name grid, 16 normal frames per repeat.
    CHECK(keys.filter(*state,8,4)==8);
    CHECK(keys.filter(*state,8,4)==8); // Still waiting for the actual read.
    state->ram[0xf602]=8;
    for(unsigned i=2;i<32;++i) CHECK(keys.filter(*state,8|64,4)==64);
    for(unsigned i=0;i<16;++i) CHECK(keys.filter(*state,8,2)==0);
    CHECK(keys.filter(*state,8,2)==8);
    CHECK(keys.filter(*state,4,4)==4); // Reverse immediately.
    CHECK(keys.filter(*state,0,4)==0 && keys.filter(*state,4,4)==4);
    state->ram[0xde55]=0;
    state->ram[0xf602]=4;
    for(unsigned i=0;i<150;++i) CHECK(keys.filter(*state,4,4)==4);
    CHECK(start_strings(Language::Portuguese).options=="Opções");
    CHECK(start_strings(Language::English).select_rom=="Select ROM");
    Focus focus;
    focus.move(1);
    CHECK(focus.action()==StartAction::SelectRom);
    focus.advance(0.02);
    const double moving=focus.position();
    CHECK(moving>0 && moving<1);
    focus.move(-1);
    CHECK(focus.action()==StartAction::Play);
    focus.advance(0.02);
    CHECK(focus.position()<moving);
    focus.advance(std::numeric_limits<double>::quiet_NaN());
    CHECK(std::isfinite(focus.position()));
    focus.move(-1);
    CHECK(focus.action()==StartAction::Quit);
    for(auto app:{Language::Portuguese,Language::English})
    for(auto selected:{Edition::Original,Edition::TecToy,Edition::NewPortuguese}) {
        Menu m;
        m.language=app;
        m.edition=selected;
        m.open(Page::Categories);
        m.press(Key::Up);
        m.press(Key::Confirm);
        CHECK(m.page==Page::Text && m.draft_edition==selected);
        m.press(Key::Right);
        CHECK(m.draft_edition==Edition((unsigned(selected)+1)%3) && m.edition==selected);
        m.press(Key::Back);
        CHECK(m.draft_edition==selected);
        m.press(Key::Confirm);
        m.press(Key::Left);
        CHECK(m.press(Key::Confirm)==Intent::ApplyText);
        m.applied_page();
        CHECK(m.edition==Edition((unsigned(selected)+2)%3) && m.language==app && m.applied==Options{});
    }
    Navigation nav;
    CHECK(nav.sample(8000,-8000,0)==Key::None);
    CHECK(nav.sample(19000,17000,5)==Key::Right);
    CHECK(nav.sample(17000,19000,340)==Key::None);
    CHECK(nav.sample(17000,19000,345)==Key::Right);
    CHECK(nav.sample(0,-21000,360)==Key::Up);
    CHECK(nav.sample(0,-21000,1000,true)==Key::None);
    CHECK(nav.sample(0,-21000,2000)==Key::None);
    CHECK(nav.sample(0,0,2001)==Key::None);
    CHECK(nav.sample(-32768,0,2002)==Key::Left);
    for(bool apply:{false,true}) {
        Menu m;
        m.mapping=true;
        m.open(Page::Categories);m.press(Key::Confirm);
        m.press(Key::Left);
        CHECK(m.draft_speed==4 && m.differences({})==1);
        m.press(Key::Left);
        CHECK(m.draft_speed==2);
        if(apply) {
            CHECK(m.press(Key::Confirm)==Intent::ApplyRules);
            m.applied_page();
            CHECK(m.speed==2);
            m.press(Key::Confirm);m.press(Key::Up);m.press(Key::Confirm);
            m.press(Key::Right);m.press(Key::Confirm);
            CHECK(m.draft_speed==1 && m.draft_mapping);
        } else {
            m.press(Key::Back);
            CHECK(m.speed==1 && m.draft_speed==1);
        }
    }
    for(unsigned rate:{0,1,2,3,4}) for(unsigned exp:{1,2,4}) for(unsigned money:{1,2,4}) {
        Menu m;
        CHECK(m.press(Key::Language)==Intent::Language && m.press(Key::Confirm)==Intent::Choose);
        m.open(Page::Start);
        m.press(Key::Down); m.advance(.004); m.press(Key::Down); m.press(Key::Confirm);
        CHECK(m.page==Page::Categories);
        m.press(Key::Confirm);
        CHECK(m.page==Page::Rules && m.choice(0)==3);
        m.press(Key::Down);
        m.press(Key::Left);
        CHECK(m.draft.encounters==Options::half);
        m.press(Key::Left);
        CHECK(m.draft.encounters==Options::quarter);
        m.press(Key::Left);
        CHECK(m.draft.encounters==Options::off);
        constexpr unsigned order[]{0,3,2,4,1};
        for(unsigned i=0;i<order[rate];++i) m.press(Key::Right);
        m.press(Key::Down);
        for(unsigned i=1;i<exp;i*=2) m.press(Key::Right);
        m.press(Key::Down);
        for(unsigned i=1;i<money;i*=2) m.press(Key::Right);
        Options choice{rate,exp,money};
        CHECK(m.draft==choice && m.applied==Options{});
        CHECK(m.press(Key::Confirm)==Intent::ApplyRules);
        m.applied_page();
        CHECK(m.applied==choice);
        m.press(Key::Confirm);m.press(Key::Up);m.press(Key::Confirm);
        CHECK(m.page==Page::Restore && m.dialog.selected()==0);
        m.press(Key::Confirm);
        CHECK(m.page==Page::Rules && m.draft==choice);
        m.press(Key::Confirm);m.press(Key::Right);m.press(Key::Confirm);
        CHECK(m.page==Page::Rules && m.draft==Options{} && m.applied==choice);
        m.press(Key::Back);
        CHECK(m.page==Page::Categories && m.draft==choice);
        m.press(Key::Down);m.press(Key::Confirm);m.press(Key::Left);
        CHECK(m.video() && m.preview && !m.fullscreen);
        m.press(Key::Up);m.press(Key::Right);
        CHECK(m.preview_flashes && !m.reduce_flashes);
        m.press(Key::Back);
        CHECK(m.category.selected()==1 && !m.preview && !m.fullscreen && !m.preview_flashes);
        m.press(Key::Confirm);m.press(Key::Up);m.press(Key::Right);
        CHECK(m.press(Key::Confirm)==Intent::ApplyVideo);
        m.applied_page();
        CHECK(m.reduce_flashes && !m.fullscreen && m.applied==choice);
        m.press(Key::Back);
        CHECK(m.start.action()==StartAction::Options);
    }
}

void remap(const fs::path& root) {
    Menu m;
    m.open(Page::Categories);
    for(int i=0;i<3;++i) m.press(Key::Down);
    m.press(Key::Confirm);
    CHECK(m.page==Page::Controls);
    m.press(Key::Confirm);m.press(Key::Down);CHECK(m.expanded);
    m.press(Key::Confirm);
    m.capture(SDL_SCANCODE_ESCAPE);
    CHECK(m.reserved && m.capture_time>0);
    m.advance(11);
    CHECK(!m.capture_time && m.edited==Bindings{});
    m.press(Key::Confirm);
    m.capture(SDL_SCANCODE_DOWN);
    CHECK(m.conflict==1 && !m.dialog.selected());
    m.press(Key::Confirm);
    CHECK(!m.conflict && m.edited==Bindings{});
    m.press(Key::Confirm);m.capture(SDL_SCANCODE_DOWN);
    m.press(Key::Right);m.press(Key::Confirm);
    CHECK(m.edited.keyboard[0]==SDL_SCANCODE_DOWN && m.edited.keyboard[1]==SDL_SCANCODE_UP);
    m.press(Key::Right);m.press(Key::Confirm);
    CHECK(!m.capture_time);
    m.connected=true;
    m.press(Key::Confirm);m.capture(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    CHECK(m.conflict==ViewKey);
    m.press(Key::Right);m.press(Key::Confirm);
    CHECK(m.edited.controller[0]==SDL_CONTROLLER_BUTTON_LEFTSTICK);
    m.press(Key::Up);m.press(Key::Up);m.press(Key::Up);m.press(Key::Confirm);
    CHECK(m.edited.controller==Bindings{}.controller && m.edited.keyboard!=Bindings{}.keyboard);
    m.press(Key::Back);
    CHECK(m.edited==Bindings{});

    const auto dir=root/"remap";
    fs::create_directory(dir);
    Settings original,next;
    next.language=Language::Portuguese;
    next.bindings.keyboard={4,5,6,7,8,9,10,11,12,SDL_SCANCODE_TAB,SDL_SCANCODE_M,SDL_SCANCODE_V,SDL_SCANCODE_Z,SDL_SCANCODE_Y};
    next.bindings.controller={9,10,7,8,0,1,2,3,6,4,14,13,12,11};
    CHECK(publish(dir,original,next)==Result::Saved && read_settings(dir)==next);
    auto bad=next;
    bad.bindings.keyboard[0]=SDL_SCANCODE_F12;
    CHECK(!write_settings(dir,bad) && read_settings(dir)==next);
    auto other=next;
    other.bindings={};
    CHECK(publish(dir,other,{})==Result::Conflict && other==next);
    for(auto line:{"","keys 4 5","keys 4 5 6 7 8 9 10 11 4","keys 4 5 6 7 8 9 10 11 41",
                   "keys 4 5 6 7 8 9 10 11 99999","keys 4 5 6 7 8 9 10 11 12 extra"}) {
        std::ofstream(dir/"launcher.txt",std::ios::binary)<<"psiimodern-launcher 1\npt-BR\nwindow\n\ncontrols 1\n"
            <<line<<"\npad 9 10 7 8 0 1 2 3 6\n";
        auto recovered=next;
        recovered.bindings.keyboard=Bindings{}.keyboard;
        CHECK(read_settings(dir)==recovered);
    }
    std::ofstream(dir/"launcher.txt",std::ios::binary)
        <<"psiimodern-launcher 1\npt-BR\nwindow\n\ncontrols 1\n"
          "keys 4 5 6 7 8 9 10 11 12\npad 9 10 7 8 0 1 2 3 6\n";
    CHECK(read_settings(dir)==next);
    const auto& b=next.bindings;
    for(unsigned mask=0;mask<=255;++mask) {
        auto expected=mask;
        if((mask&3)==3) expected&=~3u;
        if((mask&12)==12) expected&=~12u;
        for(unsigned devices:{0u,85u,255u}) {
            auto held=[&](const Mapping& map,int code,unsigned bits) {
                for(unsigned i=0;i<8;++i) if(map[i]==code && (bits&mask&(1u<<i))) return true;
                return false;
            };
            CHECK(b.sample([&](int k){return held(b.keyboard,k,devices);},
                           [&](int p){return held(b.controller,p,~devices);})==expected);
        }
    }
    std::cout<<"R4 remap: 768 masks, conflicts, cancellation and device recovery passed\n";
}

void profiles(const fs::path& root) {
    fs::path dir=root/"launcher";
    fs::create_directory(dir);
    Settings baseline,next;
    CHECK(read_settings(dir)==baseline);
    next.language=Language::Portuguese;
    next.reduce_flashes=true;
    next.fullscreen=true;
    next.path=fs::absolute(dir/L"Cartão 日本"/L"jogo.md");
    CHECK(publish(dir,baseline,next)==Result::Saved && baseline==next);
    CHECK(read_settings(dir)==next);
    auto original=next;
    next.edition=Edition::TecToy;
    CHECK(!write_settings(dir,next) && read_settings(dir)==original);
    next.text_path=dir/L"Português 日本.bin";
    CHECK(publish(dir,baseline,next)==Result::Saved && read_settings(dir)==next);
    CHECK(publish(dir,original,{})==Result::Conflict && original==next);
    Settings stale;
    CHECK(publish(dir,stale,{})==Result::Conflict && stale==next);
    CHECK(read_settings(dir)==next);
    Options other,modified{2,2,4};
    CHECK(publish(dir,other,modified)==Result::Saved);
    Options old;
    CHECK(publish(dir,old,{})==Result::Conflict && old==modified);
    {
        SaveStore player(dir);
        CHECK(publish(dir,baseline,{})==Result::Busy);
        CHECK(publish(dir,other,{})==Result::Busy);
    }
    CHECK(read_settings(dir)==next && read_options(dir)==modified);
    auto merged=read_profile(dir);
    CHECK(merged.speed==1 && merged.gameplay==modified);
    auto unified=merged;
    unified.speed=4;
    unified.mapping=unified.field_3d=true;
    CHECK(write_options(dir,Options{4,2,2,4,true}));
    CHECK(publish_profile(dir,merged,unified)==Result::Conflict);
    CHECK((merged.gameplay==Options{4,2,2}) && merged.speed==1);
    CHECK(publish_profile(dir,merged,unified)==Result::Saved);
    CHECK(write_options(dir,{}) && read_profile(dir)==unified);
    auto invalid_speed=unified;
    invalid_speed.speed=3;
    CHECK(!write_settings(dir,invalid_speed) && read_profile(dir)==unified);
    auto expanded=unified;
    expanded.edition=Edition::NewPortuguese;
    CHECK(!write_settings(dir,expanded) && read_profile(dir)==unified);
    expanded.pack_path=dir/L"Tradução 日本.psiitext";
    auto old_copy=unified;
    CHECK(publish_profile(dir,unified,expanded)==Result::Saved && read_profile(dir)==expanded);
    CHECK(publish_profile(dir,old_copy,next)==Result::Conflict && old_copy==expanded);
    for(auto e:{Edition::TecToy,Edition::Original,Edition::NewPortuguese}) {
        expanded.edition=e;
        CHECK(write_settings(dir,expanded) && read_settings(dir)==expanded);
    }
    expanded.text_path.clear();
    CHECK(write_settings(dir,expanded) && read_profile(dir)==expanded);
    expanded.gameplay.reset();
    expanded.speed=1;
    CHECK(write_settings(dir,expanded) && read_settings(dir)==expanded);
    expanded.pack_path="relative.psiitext";
    CHECK(!write_settings(dir,expanded));
    for(auto invalid:{"","psiimodern-launcher 2\nen\nwindow\n\n","psiimodern-launcher 1\npt-BR\nfull\n\n",
        "psiimodern-launcher 1\nen\nwindow\nrelative.md\n","psiimodern-launcher 1\nen\nwindow\nC:/\xff\n",
        "psiimodern-launcher 1\nen\nwindow\nC:/test\nextra\n",
        "psiimodern-launcher 4\nbasic\nen\nwindow\n\npt-BR-ja\n\n\n",
        "psiimodern-launcher 4\nbasic\nen\nwindow\n\ntec-toy\n\nC:/pack\n",
        "psiimodern-launcher 4\nbasic\nen\nwindow\n\nunknown\n\nC:/pack\n"}) {
        std::ofstream(dir/"launcher.txt",std::ios::binary)<<invalid;
        CHECK(read_settings(dir)==Settings{});
    }
    auto blocked=dir/"readonly";
    fs::create_directories(blocked/"launcher.txt");
    fs::create_directory(blocked/"options.txt");
    baseline={};old={};
    CHECK(publish(blocked,baseline,next)==Result::Failed);
    expanded.pack_path=dir/"test.psiitext";
    CHECK(publish(blocked,baseline,expanded)==Result::Failed);
    CHECK(publish(blocked,old,modified)==Result::Failed);
    CHECK(baseline==Settings{} && old==Options{});
    CHECK(fs::remove(blocked/"launcher.txt") && fs::remove(blocked/"options.txt"));
    CHECK(publish(blocked,baseline,next)==Result::Saved);
    CHECK(publish(blocked,old,modified)==Result::Saved);
}

void setup(const fs::path& dir) {
    test_video();
    Display display(false);
    key(SDLK_l);key(SDLK_ESCAPE);
    CHECK(!display.launch(dir));
    CHECK(read_settings(dir).language.has_value());
    CHECK(!fs::exists(dir/"psii.sav"));
    Options selection;
    auto window=SDL_GetWindowFromID(1);
    CHECK(window);
    SDL_SetWindowSize(window,796,448);
    CHECK(!display.poll(selection)); // drain launcher event batch
    for(int i=0;i<6;i++) {
        key(SDLK_RETURN,KMOD_ALT);
        CHECK(!display.poll(selection));
        display.flush(dir,selection,false);
        if(read_settings(dir).fullscreen!=(i%2==0)) std::cerr<<"Toggle "<<i<<" flags "<<SDL_GetWindowFlags(window)<<"\n";
        CHECK(read_settings(dir).fullscreen==(i%2==0));
    }
    int w,h;
    SDL_GetWindowSize(window,&w,&h);
    CHECK(w==796 && h==448);
    SDL_Event event{};
    event.type=SDL_WINDOWEVENT;
    event.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
    CHECK(SDL_PushEvent(&event)==1);
    key(SDLK_F2);
    CHECK(!display.poll(selection) && selection==Options{});
    event.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;
    CHECK(SDL_PushEvent(&event)==1);
    key(SDLK_F2);
    CHECK(!display.poll(selection) && selection.encounters==Options::half);
    auto* s=SDL_CreateRGBSurfaceWithFormat(0,320,224,32,SDL_PIXELFORMAT_ARGB8888);
    CHECK(s);
    auto* r=SDL_CreateSoftwareRenderer(s);
    CHECK(r);
    {
        Artwork art(r);
        Menu m;
        for(auto language:{Language::Portuguese,Language::English}) {
            m.language=language;
            for(auto page:{Page::Setup,Page::Rejected,Page::Start,Page::Categories,Page::Rules,Page::Restore,Page::Video,Page::Interface,Page::Controls,Page::Text}) {
                m.open(page);
                m.advance(.25);
                art.draw(r,m);
                SDL_RenderPresent(r);
                if(page==Page::Text) for(unsigned i=0;i<2;++i) {
                    m.press(Key::Right);
                    art.draw(r,m);
                    SDL_RenderPresent(r);
                }
            }
        }
    }
    SDL_DestroyRenderer(r);
    SDL_FreeSurface(s);
    for(int width:{320,1194}) {
        auto* surface=SDL_CreateRGBSurfaceWithFormat(0,width,width==320?224:672,32,SDL_PIXELFORMAT_ARGB8888);
        CHECK(surface);
        auto* renderer=SDL_CreateSoftwareRenderer(surface);
        CHECK(renderer);
        {
            Menu m;m.language=Language::Portuguese;
            Artwork art(renderer);
            if(std::getenv("PSII_UI_SHOTS")) {
                for(auto language:{Language::Portuguese,Language::English}) {
                    for(unsigned screen=0;screen<11;++screen) {
                        Menu page;
                        page.language=language;
                        page.open(Page::Categories);
                        if(screen>=6) for(unsigned i=0;i<(screen==6 || screen==10?2u:1u);++i) page.press(Key::Down);
                        else if(screen>=3) page.press(Key::Up);
                        else if(screen) for(int i=0;i<3;++i) page.press(Key::Down);
                        if(screen!=10) page.press(Key::Confirm);
                        if(!screen) page.press(Key::Right);
                        if(screen==2) {page.press(Key::Confirm);page.press(Key::Down);}
                        if(screen==4) page.press(Key::Right);
                        if(screen==5) page.press(Key::Left);
                        if(screen==6) {page.press(Key::Up);page.press(Key::Up);page.press(Key::Right);}
                        if(screen>=7 && screen<10) {
                            // Size, tube and volume, each away from its default.
                            for(unsigned i=6;i<screen;++i) page.press(Key::Down);
                            for(unsigned i=7;i<=screen;++i) page.press(screen==9?Key::Left:Key::Right);
                        }
                        page.advance(1);
                        art.draw(renderer,page);
                        SDL_RenderPresent(renderer);
                        auto name=std::to_string(width)+(language==Language::English?"en":"pt")+std::to_string(screen)+".bmp";
                        CHECK(!SDL_SaveBMP(surface,name.c_str()));
                    }
                }
            }
            auto state=std::make_unique<ConsoleState>();
            Discoveries trip;
            for(unsigned i=0;i<20;++i) trip.trail.push_back({{37,8+i,10},i?Arrival::Walk:Arrival::Entry});
            for(unsigned i=1;i<8;++i) trip.trail.push_back({{37,27,10+i},Arrival::Walk});
            trip.marks={{37,15,10}};trip.hazards={{37,23,10}};trip.chests={{{37,18,9},2}};
            Atlas view(trip,{37,27,17},*state);
            FloorPlan room{40,30,Bytes(300)};
            for(unsigned x=0;x<20;++x) room.blocks[3*20+x]=1;
            room.contact[1]=15;
            view.survey(37,room);
            view.mode=Atlas::Return;
            view.cursor={37,18,13};
            for(bool options:{false,true}) {
                if(options) {m.open(Page::Categories);m.press(Key::Confirm);m.advance(1);art.draw(renderer,m);}
                else art.map(renderer,m,view,*state);
                SDL_RenderPresent(renderer);
                if(std::getenv("PSII_MAP_SHOTS"))
                    CHECK(!SDL_SaveBMP(surface,((options?"settings-":"map-")+std::to_string(width)+".bmp").c_str()));
            }
        }
        SDL_DestroyRenderer(renderer);
        SDL_FreeSurface(surface);
    }
}

// Exercise the real host event loop inside Output::frame with dummy devices.
// The recorded pad is independent of the injected host commands.
enum class Action { Reopen, Remap, Plain, Cancel, Apply, Shortcuts, Blocked, Translate, Move, DiscardMove, DirectMove };
struct Probe final : Output {
    Display& display;
    Replay tape;
    bool text_left{};
    unsigned frames{},target{};
    Action action{};
    bool pipes{};
    unsigned changed{};
    FieldReader field_reader;
    FieldPicture scene;
    std::array<std::uint32_t,320*224> scene_pixels{};
    Trail walk;
    MapStore* atlas_store{};
    bool opened{},chest_probe{},present_field{};
    unsigned left_frame=4756;
    Discoveries book;
    SDL_JoystickID controller{};
    void button(SDL_GameControllerButton b) {
        SDL_Event event{};
        event.type=SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.button=b;
        event.cbutton.which=controller;
        CHECK(SDL_PushEvent(&event)==1);
        event.type=SDL_CONTROLLERBUTTONUP;
        CHECK(SDL_PushEvent(&event)==1);
    }
    Options selection;
    std::vector<Stereo> samples;
    std::vector<Image> saves;
    Probe(Display& d,Replay input):display(d),tape(std::move(input)) {}
    void sample(Stereo v) override {samples.push_back(v);}
    void save(const Image& v) override {saves.push_back(v);}
    Options settings(Options) override {return selection;}
    std::uint8_t frame(const Machine& machine,unsigned index) override {
        CHECK(index==frames);
        ++frames;
        if(present_field) {
            display.present(machine.state().video,{});
            return frames<4660?0:frames<4756?1:4;
        }
        if(pipes) {
            walk.sample(machine,book);
            if(chest_probe) {
                if(frames==4649) {
                    const auto& s=machine.state();
                    for(unsigned p=0xe800;p<0xf000;p+=64) if(s.word(p+46)>0x200)
                        std::cout<<"Chest "<<s.word(p+46)<<" "<<s.word(p+32)<<","<<s.word(p+30)<<" at "
                                 <<s.word(p+10)<<","<<s.word(p+14)<<" flags "<<+s.byte(p+2)<<std::endl;
                }
                return 0;
            }
            if(free_exploration(machine)) {
                auto& s=machine.state();
                std::array<std::uint32_t,320*224> rgb{};
                for(size_t i=0;i<rgb.size();++i) {
                    const unsigned v=s.video.image[i];
                    const unsigned levels[]{0,49,87,119,146,174,206,255};
                    rgb[i]=0xff000000|(levels[(v>>1)&7]<<16)|(levels[(v>>5)&7]<<8)|levels[(v>>9)&7];
                }
                // Taken apart for the 3D view and put together again, the
                // picture is the same. The console draws its last line
                // while the next frame is being prepared.
                CHECK(field_reader.read(s,scene) && scene.kind==FieldPicture::Pipes && !scene.plates.empty());
                auto& made=scene_pixels;
                flatten(scene,made);
                CHECK(std::equal(rgb.begin(),rgb.end()-320,made.begin()));
                ++changed;
                if(frames==4768 && atlas_store) {
                    auto at=machine.time();
                    *atlas_store->active()=book;
                    key(SDLK_m);key(SDLK_h);key(SDLK_EQUALS);key(SDLK_RETURN);key(SDLK_r);key(SDLK_ESCAPE);
                    Options opt;
                    CHECK(!display.poll(opt,&machine) && !display.quit && display.needs_flush());
                    CHECK(atlas_store->active()->marks.size()==1 && at==machine.time());
                    const auto rate=display.speed;
                    button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
                    button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
                    button(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
                    button(SDL_CONTROLLER_BUTTON_A);
                    button(SDL_CONTROLLER_BUTTON_B);
                    CHECK(!display.poll(opt,&machine) && !display.quit && atlas_store->active()->marks.empty());
                    CHECK(at==machine.time() && display.speed==rate);
                    opened=true;
                }
                if(frames==4800) std::cout<<"Pipe "<<frames<<" "<<s.word(0xe40a)<<","<<s.word(0xe40e)
                    <<" visits "<<book.trail.size()<<" changed "<<changed<<std::endl;
            }
            return frames<4660?0:frames<left_frame?1:4;
        }
        if(frames==target) {
            const auto now=machine.time();
            if(action==Action::Move || action==Action::DiscardMove) {
                key(SDLK_F1);key(SDLK_RETURN);key(SDLK_RIGHT);
                key(action==Action::Move?SDLK_RETURN:SDLK_ESCAPE);key(SDLK_ESCAPE);
            } else if(action==Action::DirectMove) {
                display.speed=2;
            } else if(action==Action::Remap) {
                key(SDLK_F1);key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RETURN);
                for(int i=0;i<8;++i) key(SDLK_UP);
                key(SDLK_RETURN);
                key(SDLK_F2);key(SDLK_o);
                key(SDLK_RIGHT);key(SDLK_RETURN);
                button(SDL_CONTROLLER_BUTTON_Y);
                // Y belongs to the interface shortcut. Accept the swap.
                key(SDLK_RIGHT);key(SDLK_RETURN);
                for(int i=0;i<7;++i) key(SDLK_DOWN);
                key(SDLK_RETURN);key(SDLK_ESCAPE);
            } else if(action==Action::Shortcuts) {
                key(SDLK_F2);key(SDLK_F3);key(SDLK_F4);
            } else if(action==Action::Blocked) {
                CHECK(!free_exploration(machine));
                key(SDLK_F1);
            } else if(action==Action::Translate) {
                CHECK(free_exploration(machine));
                key(SDLK_F1);key(SDLK_UP);key(SDLK_RETURN);
                key(text_left?SDLK_LEFT:SDLK_RIGHT);key(SDLK_RETURN);
            } else if(action!=Action::Plain && action!=Action::Reopen) {
                CHECK(free_exploration(machine));
                if(frames==4650) {
                    button(SDL_CONTROLLER_BUTTON_BACK);button(SDL_CONTROLLER_BUTTON_A);button(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
                    button(SDL_CONTROLLER_BUTTON_DPAD_LEFT);button(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
                    button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);button(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
                    button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
                    button(action==Action::Apply?SDL_CONTROLLER_BUTTON_A:SDL_CONTROLLER_BUTTON_B);
                    button(SDL_CONTROLLER_BUTTON_B);
                } else {
                    key(SDLK_F1);key(SDLK_RETURN);key(SDLK_DOWN);key(SDLK_LEFT);key(SDLK_DOWN);
                    key(SDLK_RIGHT);key(SDLK_DOWN);key(SDLK_RIGHT);
                    key(action==Action::Apply?SDLK_RETURN:SDLK_ESCAPE);key(SDLK_ESCAPE);
                }
            }
            CHECK(!display.poll(selection,&machine) && !display.quit && !display.reset);
            CHECK(display.needs_flush()==(action==Action::Cancel || action==Action::Apply || action==Action::Translate || action==Action::Reopen || action==Action::Remap ||
                   action==Action::Move || action==Action::DirectMove || action==Action::DiscardMove));
            CHECK(now==machine.time());
        }
        auto input=tape.at(frames);
        if(action!=Action::Remap) return input;
        Bindings alternate;
        alternate.keyboard={4,5,6,7,8,9,10,11,12,SDL_SCANCODE_LSHIFT,SDL_SCANCODE_M,SDL_SCANCODE_V,SDL_SCANCODE_Z};
        alternate.controller={9,10,7,8,0,1,2,3,6,4,14,13,12};
        const auto sampled=alternate.sample([&](int k){return frames%2 && (input&(1u<<(k-4)));},
            [&](int b){
                constexpr unsigned bit[]{4,5,6,7,0,0,0,2,3,0,1};
                return !(frames%2) && (input&(1u<<bit[b]));
            });
        CHECK(sampled==input);
        return sampled;
    }
};

void round_trip(Machine& machine,Probe& probe,const fs::path& dir,GameText& text,Edition target) {
    auto start=std::make_unique<Snapshot>();
    machine.checkpoint(*start);
    const auto at=probe.frames;
    const auto saved=read_settings(dir);
    auto run=[&](bool switch_twice) {
        probe.frames=at;
        probe.samples.clear();
        probe.saves.clear();
        probe.action=switch_twice?Action::Translate:Action::Plain;
        for(unsigned i=1;i<=3;++i) {
            probe.target=i<=2?at+i:0;
            const auto edition=switch_twice && i==1?target:saved.edition;
            probe.text_left=(unsigned(text.edition())+2)%3==unsigned(edition);
            while(probe.frames<at+i) {
                if(text.translation()) text.before(machine);
                machine.step();
            }
            if(probe.display.needs_flush()) probe.display.flush(dir,{},false);
            CHECK(text.edition()==edition);
            auto current=saved;
            current.edition=edition;
            CHECK(read_settings(dir)==current);
            if(switch_twice && i==1) {
                auto changed=std::make_unique<Snapshot>();
                machine.checkpoint(*changed);
                CHECK(changed->state.image==start->state.image);
                unsigned labels=0;
                for(unsigned j=0;j<3072;++j) {
                    const auto value=changed->state.byte(0x8000+j);
                    if(value==start->state.byte(0x8000+j)) continue;
                    CHECK(text.cartridge().byte(0x15650+j)==value);
                    ++labels;
                }
                const bool toy=edition==Edition::TecToy || saved.edition==Edition::TecToy;
                CHECK(labels==(toy?75:0));
                CHECK(toy!=std::equal(&start->state.video.ram[0xada0],&start->state.video.ram[0xadc0],
                                      &changed->state.video.ram[0xada0]));
            }
        }
        auto end=std::make_unique<Snapshot>();
        machine.checkpoint(*end);
        return end;
    };
    const auto control=run(false);
    auto sound=probe.samples;
    auto saves=probe.saves;
    machine.restore(*start);
    const auto back=run(true);
    CHECK(back->state==control->state && back->cpu==control->cpu && back->progress==control->progress);
    CHECK(!sound.empty() && sound==probe.samples && saves==probe.saves);
    std::cout<<"R4 language round trip "<<unsigned(saved.edition)<<" -> "<<unsigned(target)
             <<" matched at "<<at+1<<" in area "<<start->state.word(0xc640)
             <<" with "<<sound.size()<<" samples"<<std::endl;
    machine.restore(*start);
    probe.target=0;
    probe.frames=at;
    probe.action=Action::Plain;
}

void languages(Machine& machine,Probe& probe,const fs::path& dir,GameText& text) {
    auto saved=read_settings(dir);
    CHECK(saved.edition==Edition::Original);
    std::vector<Edition> sources{Edition::Original};
    if(!saved.text_path.empty()) sources.push_back(Edition::TecToy);
    if(!saved.pack_path.empty()) sources.push_back(Edition::NewPortuguese);
    auto choose=[&](Edition edition) {
        auto next=saved;
        next.edition=edition;
        if(edition!=text.edition()) {
            text.prepare(edition,edition==Edition::TecToy?next.text_path:next.pack_path);
            text.switch_field(machine,edition);
        }
        CHECK(write_settings(dir,next));
        probe.display.configure(next);
    };
    for(auto from:sources) {
        choose(from);
        for(auto to:sources) if(from!=to) round_trip(machine,probe,dir,text,to);
    }
    choose(Edition::Original);
}

// Fork the recorded encounter before the reveal. Keep the same first
// confirmation so both accelerated modes start the round together.
void battle_speed(Machine& machine,Probe& probe) {
    auto start=std::make_unique<Snapshot>(),point=std::make_unique<Snapshot>();
    machine.checkpoint(*start);
    auto advance=[&](unsigned frame) {
        while(probe.frames<frame) machine.step();
        machine.checkpoint(*point);
    };
    std::vector<Stereo> sound;
    std::array<unsigned,3> ready{},repeat{},last{};
    for(unsigned speed:{0,1,2}) for(bool quiet:{false,true}) {
        machine.restore(*start);
        probe.frames=5800;
        probe.selection.battle=speed;
        probe.selection.reduce_flashes=quiet;
        probe.samples.clear();
        unsigned first=0,impact=0,next=0;
        auto end=std::make_unique<Snapshot>();
        bool saw_red=false;
        for(unsigned frame=5801;frame<=6600;++frame) {
            advance(frame);
            const auto& s=point->state;
            if(!first && s.word(0xde54)==96 && s.byte(0xf600)==20) first=frame;
            if(frame==6545 && speed==Options::fast) *end=*point;
            if(frame<6132) continue;
            if(s.video.palette[0]==14) saw_red=true;
            if(s.word(0xcc90)==5 && (s.word(0xe830)==47 || s.word(0xe8b0)==23)) impact=frame;
            if(frame>6140 && !next && s.word(0xde58)==1) next=frame;
        }
        CHECK(first && impact && next>impact && saw_red!=quiet);
        if(!quiet) {
            ready[speed]=first;repeat[speed]=next;last[speed]=impact;
            sound=probe.samples;
        } else {
            CHECK(first==ready[speed] && next==repeat[speed] && impact==last[speed]);
            CHECK(sound==probe.samples);
        }
        if(speed==Options::fast) {
            // The last poll before the repeat decision belongs to this
            // round. The following press cannot undo a decision already made.
            for(unsigned tap:{next-2,next-1}) {
                machine.restore(*end);
                probe.frames=6545;
                advance(tap);
                point->state.ports.buttons=32;
                machine.restore(*point);
                advance(next);
                CHECK((point->state.byte(0xcc00)==0)==(tap==next-2));
                if(tap==next-2) {
                    advance(next+15);
                    CHECK(point->state.word(0xde54)==96 && !point->state.word(0xcc04));
                }
            }
        }
    }
    CHECK(ready[1]==ready[2] && ready[1]<ready[0]);
    CHECK(repeat[0]==repeat[1] && repeat[2]<repeat[0]);
    CHECK(repeat[2]-last[2]>=repeat[0]-last[0]);
    // The special palette in formation $103 is also an input to $6812.
    // Replay the first hit from one constructed battle entry in both modes.
    machine.restore(*start);
    probe.frames=5800;
    probe.selection={};
    while(machine.main().getPC()!=0x84cc && probe.frames<5900) machine.step();
    CHECK(probe.frames<5900);
    auto boss=std::make_unique<Snapshot>();
    machine.checkpoint(*boss);
    const auto entry=probe.frames;
    boss->state.ram[0xcb00]=1;
    boss->state.ram[0xcb01]=3;
    for(bool quiet:{false,true}) {
        probe.frames=entry;
        probe.selection.battle=Options::fast;
        probe.selection.reduce_flashes=quiet;
        boss->progress.selected=probe.selection;
        machine.restore(*boss);
        probe.samples.clear();
        bool hit=false;
        while(probe.frames<6360) {
            hit|=machine.main().getPC()==0x332e;
            machine.step();
        }
        CHECK(hit);
        if(!quiet) sound=probe.samples;
        else CHECK(sound==probe.samples);
    }
    std::cout<<"Battle menu "<<ready[0]<<" -> "<<ready[1]<<", repeat "<<repeat[0]
             <<" -> "<<repeat[2]<<", last impact "<<last[0]<<" -> "<<last[2]<<std::endl;
    machine.restore(*start);
    probe.selection={};probe.frames=5800;
}

void compare(Machine& machine,Probe& probe,const fs::path& dir,Action a,Action b) {
    auto start=std::make_unique<Snapshot>();
    machine.checkpoint(*start);
    const unsigned at=probe.frames;
    const auto profile=read_settings(dir);
    auto run=[&](Action action) {
        probe.frames=at;
        probe.target=at+1;
        probe.selection={};
        probe.action=action;
        probe.display.configure(profile);
        probe.samples.clear();
        probe.saves.clear();
        std::vector<std::unique_ptr<Snapshot>> trace;
        for(unsigned i=0;i<6;++i) {
            while(probe.frames<=at+i) machine.step();
            if(probe.display.needs_flush()) probe.display.flush(dir,probe.selection,false);
            trace.push_back(std::make_unique<Snapshot>());
            machine.checkpoint(*trace.back());
        }
        return trace;
    };
    auto reference=run(a);
    auto samples=probe.samples;
    auto saves=probe.saves;
    machine.restore(*start);
    auto actual=run(b);
    CHECK(!samples.empty() && probe.samples==samples && saves==probe.saves);
    if(b==Action::Move || b==Action::DiscardMove) CHECK(probe.display.speed==(b==Action::Move?2:1));
    if(b==Action::Move) {
        CHECK(read_profile(dir).speed==2);
        CHECK(write_settings(dir,profile));
        probe.display.configure(profile);
    }
    CHECK((probe.selection==(b==Action::Apply?Options{2,2,2}:Options{})));
    for(unsigned j=0;j<actual.size();++j) {
        CHECK(reference[j]->state==actual[j]->state);
        CHECK(reference[j]->cpu==actual[j]->cpu);
        CHECK(reference[j]->progress==actual[j]->progress);
    }
    std::cout<<"Matched "<<at+1<<" mode "<<unsigned(start->state.byte(0xf600))<<" area "<<start->state.word(0xc640)
             <<" action "<<int(b)<<" samples "<<samples.size()<<std::endl;
    machine.restore(*start);
    probe.selection={};
    probe.target=0;
    probe.frames=at;
    probe.action=Action::Plain;
}

// Use the live field menu and measure the displayed row, not just pad bits.
void panel_keys(Machine& source,const Cartridge& cart) {
    struct Input final : Output {
        PanelRepeat repeat;
        Bindings bindings;
        unsigned rate{},n{},first{},row{};
        std::vector<unsigned> moves;
        std::uint8_t frame(const Machine& m,unsigned) override {
            const auto& s=m.state();
            ++n;
            if(n==1) return 64;
            if(!first && s.word(0xde54)==1 && s.word(0xde56)==2) first=n;
            if(!first) return 0;
            if(row!=s.byte(0xde50)) {
                row=s.byte(0xde50);
                moves.push_back(n-first);
            }
            const bool down=n-first<48*rate;
            auto bits=bindings.sample([&](int key){return key==(down?SDL_SCANCODE_DOWN:SDL_SCANCODE_UP);},
                                      [](int){return false;});
            return repeat.filter(s,bits,rate);
        }
    };
    auto snap=std::make_unique<Snapshot>();
    source.checkpoint(*snap);
    for(unsigned rate:{1,2,4}) {
        Input input;
        input.rate=rate;
        auto game=std::make_unique<Machine>(cart,blank_save(),input);
        game->pipeline(nullptr,WorkerConfig{.synchronous=true});
        game->restore(*snap);
        while(input.n<500 && (!input.first || input.n-input.first<96*rate)) game->step();
        CHECK(input.first);
        std::cout<<"Field menu "<<rate<<"x, row changes";
        for(auto t:input.moves) std::cout<<" "<<t;
        std::cout<<std::endl;
        CHECK(input.moves==std::vector<unsigned>({1,32*rate+1,48*rate+1,80*rate+1}));
    }
}

// Start an actual translated session from power-on. The first sentence
// gives us a live window to test before a field menu can be opened.
void reading_reset(GameText& text,Display& display,Settings config) {
    struct Start final : Output {
        unsigned frames{};
        std::uint8_t frame(const Machine&,unsigned) override {
            return ++frames==1300?128:0;
        }
    } input;
    auto game=std::make_unique<Machine>(text.cartridge(),blank_save(),input);
    game->pipeline(nullptr,WorkerConfig{.synchronous=true});
    config.bindings.keyboard[8]=SDL_SCANCODE_O;
    config.bindings.keyboard[9]=SDL_SCANCODE_LSHIFT;
    display.configure(config);
    display.bind(*game);
    const auto& reader=*text.translation();
    auto frame=[&] {
        const auto before=input.frames;
        while(input.frames==before) {
            text.before(*game);
            game->step();
        }
        game->synchronize();
    };
    Options options;
    while(input.frames<1500 && reader.progress().visible<4) {
        frame();
        CHECK(!display.poll(options,game.get()) && !display.reset && !display.quit);
    }
    const auto& page=reader.progress();
    CHECK(reader.message()==0x130b && page.visible>=4 && !page.complete());
    CHECK(!free_exploration(*game));
    const auto at=game->time();
    const auto visible=page.visible;
    GameWindows windows;
    for(bool enabled:{true,false}) {
        key(SDLK_v);
        CHECK(!display.poll(options,game.get()) && display.enhanced()==enabled);
        display.present(game->state().video,{});
        CHECK(!windows.compose(game->state(),text).empty());
        CHECK(page.visible==visible && game->time()==at);
    }
    for(unsigned rate:{2,4,1}) {
        display.present(game->state().video,{},display.speed);
        key(SDLK_o); // Remapped options remain unavailable during the message.
        key(SDLK_LSHIFT,KMOD_LSHIFT);
        CHECK(!display.poll(options,game.get()) && !display.reset && !display.quit);
        CHECK(display.speed==rate && text.translation()==&reader);
        CHECK(game->time()==at && page.visible==visible);
    }
    key(SDLK_F12);
    CHECK(!display.poll(options,game.get()) && display.reset);
    game->reset();
    display.reset=false;
    for(unsigned i=0;i<3;++i) frame();
    CHECK(game->state().resets==1 && !reader.message() && page.pages.empty());
    CHECK(text.edition()==Edition::NewPortuguese);
    std::cout<<"Translated startup, blocked options, remapped speed and reset verified\n";
}

void panel_stick(Machine& game,Probe& probe) {
    auto original=std::make_unique<Snapshot>();
    game.checkpoint(*original);
    auto view=std::make_unique<Snapshot>(*original);
    auto* pad=SDL_JoystickFromInstanceID(probe.controller);
    CHECK(pad);
    auto& display=probe.display;
    const auto speed=display.speed;
    auto tilt=[&](int y,unsigned expected) {
        game.restore(*view);
        CHECK(!SDL_JoystickSetVirtualAxis(pad,SDL_CONTROLLER_AXIS_LEFTY,y));
        SDL_JoystickUpdate();
        CHECK(SDL_JoystickGetAxis(pad,SDL_CONTROLLER_AXIS_LEFTY)==y);
        CHECK(display.poll(probe.selection,&game)==expected);
    };
    // Directed states at the pad boundary. The frame tests separately
    // exercise the real cursor, cancellation and nested dialogue.
    for(auto rate:{1,2,4}) for(unsigned mode:{12,20}) {
        display.speed=rate;
        auto& ram=view->state.ram;
        ram[0xf600]=mode;
        ram[0xde54]=ram[0xde56]=0;
        ram[0xde55]=2;ram[0xde57]=2;
        ram[0xf602]=0;
        CHECK(!SDL_JoystickSetVirtualButton(pad,SDL_CONTROLLER_BUTTON_DPAD_DOWN,1));
        const bool previous=display.enhanced();
        CHECK(!SDL_JoystickSetVirtualButton(pad,SDL_CONTROLLER_BUTTON_Y,1));
        tilt(0,2);
        CHECK(display.enhanced()!=previous);
        ram[0xf602]=2;
        tilt(-26000,rate==1?2:0); // Digital wins even during a suppressed repeat.
        CHECK(display.enhanced()!=previous); // Holding Y cannot toggle again.
        CHECK(!SDL_JoystickSetVirtualButton(pad,SDL_CONTROLLER_BUTTON_Y,0));
        CHECK(!SDL_JoystickSetVirtualButton(pad,SDL_CONTROLLER_BUTTON_DPAD_DOWN,0));
        ram[0xf602]=0;
        tilt(0,0);
        key(SDLK_v);
        tilt(24000,2);
        CHECK(display.enhanced()==previous && display.speed==unsigned(rate));
        ram[0xf602]=2;
        tilt(24000,0);
        ram[0xde55]=0;
        tilt(24000,0);
        tilt(0,0);tilt(-22000,1);tilt(0,0);
    }
    display.speed=speed;
    game.restore(*original);
}
} // namespace

void r4_controls(const fs::path& dir) {
    window_profiles(dir);
    map_logic(dir);
    focus_and_pages();
    profiles(dir);
    remap(dir);
    setup(dir/"first");
    std::cout<<"R4 drafts, lock, restart, compact UI, focus and display passed\n";
}

void game_text_cases(const Cartridge&,const fs::path&);
void reading_cartridge(const Cartridge&);

void r4_cartridge(const fs::path& dir,const fs::path& input,const fs::path& tape) {
    test_video();
    const auto path=dir/L"edição 日本.md";
    fs::copy_file(input,path);
    CartridgeChoice choice;
    auto selected=choice.validate(path);
    CHECK(selected && choice.revised==(selected->id()==rev_a));
    reading_cartridge(*selected);
    const auto* source=test_env(L"PSII_TECTOY");
    const auto* pack=test_env(L"PSII_PT_BR");
    if(source) game_text_cases(*selected,source);
    CHECK(!choice.validate({}) && choice.path==path);
    CHECK(!choice.validate(dir/"missing.md") && choice.problem==Problem::Missing && choice.path==path);
    std::ofstream(dir/"bad.md")<<"not a cartridge";
    CHECK(!choice.validate(dir/"bad.md") && choice.problem==Problem::Invalid && choice.path==path);
    Settings config{path,Language::English,false};
    if(source) {
        const auto file=dir/L"Português.bin";
        fs::copy_file(source,file);
        fs::resize_file(file,786432);
        GameText::validate(Edition::TecToy,file);
        CHECK(!choice.validate(file) && choice.problem==Problem::Brazilian && choice.path==path);
        for(auto language:{Language::English,Language::Portuguese}) {
            config.language=language;
            config.text_path=file;
            config.edition=Edition::Original;
            CHECK(write_settings(dir,config));
            Display display(false);
            key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RETURN);key(SDLK_UP);key(SDLK_RETURN);
            key(SDLK_RIGHT);key(SDLK_RETURN);key(SDLK_ESCAPE);key(SDLK_UP);key(SDLK_UP);key(SDLK_RETURN);
            auto rom=display.launch(dir);
            config.edition=Edition::TecToy;
            config.gameplay=Options{};
            CHECK(rom && read_settings(dir)==config);
            GameText text(*rom);
            CHECK(display.start_text(text,dir) && text.edition()==Edition::TecToy && text.cartridge().id()==selected->id());
            display.configure(read_settings(dir));
            GameText cold(*rom);
            CHECK(display.start_text(cold,dir) && cold.edition()==Edition::TecToy);
        }
        std::fstream changed(file,std::ios::in|std::ios::out|std::ios::binary);
        const auto first=changed.get();
        changed.seekp(0);
        changed.put(char(first^1));
        changed.close();
        for(auto bad:{file,path,dir/"missing"}) {
            bool failed=false;
            try { GameText::validate(Edition::TecToy,bad); }
            catch(const std::runtime_error&) { failed=true; }
            CHECK(failed && read_settings(dir)==config);
        }
        config={path,Language::English,false};
    }
    if(pack) {
        const auto file=dir/L"Edição 日本.psiitext";
        fs::copy_file(pack,file);
        for(auto language:{Language::English,Language::Portuguese}) {
            config={path,language,false};
            config.pack_path=file;
            CHECK(write_settings(dir,config));
            Display display(false);
            key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RETURN);key(SDLK_UP);key(SDLK_RETURN);
            key(SDLK_LEFT);key(SDLK_RETURN);key(SDLK_ESCAPE);key(SDLK_UP);key(SDLK_UP);key(SDLK_RETURN);
            auto rom=display.launch(dir);
            config.edition=Edition::NewPortuguese;
            config.gameplay=Options{};
            CHECK(rom && read_settings(dir)==config && config.text_path.empty());
            GameText fresh(*rom);
            CHECK(display.start_text(fresh,dir) && fresh.translation());
            display.configure(read_profile(dir));
            GameText cold(*rom);
            CHECK(display.start_text(cold,dir) && cold.translation());
            CHECK(cold.cartridge().id()==selected->id());
            if(language==Language::Portuguese) reading_reset(cold,display,config);
        }
        fs::resize_file(file,24);
        for(auto bad:{file,path,dir/"missing"}) {
            GameText unchanged(*selected);
            bool failed=false;
            try { unchanged.prepare(Edition::NewPortuguese,bad); }
            catch(const std::runtime_error&) { failed=true; }
            CHECK(failed && !unchanged.translation() && unchanged.edition()==Edition::Original);
            CHECK(read_settings(dir)==config);
        }
        config={path,Language::English,false};
    }
    CHECK(write_settings(dir,config));
    {
        Display display(false);
        key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RETURN);
        key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_DOWN);key(SDLK_RETURN);
        key(SDLK_RETURN);key(SDLK_DOWN); // expand movement and select Up
        key(SDLK_RETURN);key(SDLK_ESCAPE); // cancel a capture
        SDL_Event opening{};
        opening.type=SDL_KEYDOWN;
        opening.key.keysym.sym=SDLK_RETURN;
        opening.key.keysym.scancode=SDL_SCANCODE_RETURN;
        CHECK(SDL_PushEvent(&opening)==1);
        key(SDLK_q); // held Enter still owns capture
        opening.type=SDL_KEYUP;
        CHECK(SDL_PushEvent(&opening)==1);
        key(SDLK_w);
        for(int i=0;i<7;++i) key(SDLK_UP);
        key(SDLK_RETURN);
        key(SDLK_q,KMOD_LSHIFT); // modified letters stay unavailable
        key(SDLK_RSHIFT,KMOD_RSHIFT);
        for(int i=0;i<5;++i) key(SDLK_DOWN);
        key(SDLK_RETURN); // apply, then return to Game
        key(SDLK_UP);key(SDLK_UP);key(SDLK_UP);key(SDLK_RETURN);
        key(SDLK_DOWN);key(SDLK_RIGHT);key(SDLK_RETURN);key(SDLK_ESCAPE);key(SDLK_UP);key(SDLK_UP);key(SDLK_RETURN);
        auto rom=display.launch(dir);
        CHECK(rom && rom->id()==selected->id() && read_profile(dir).gameplay->encounters==Options::twice);
        CHECK(read_settings(dir).bindings.keyboard[0]==SDL_SCANCODE_W);
        CHECK(read_settings(dir).bindings.keyboard[9]==SDL_SCANCODE_RSHIFT);
        CHECK(write_settings(dir,config));
    }
    std::ofstream(path,std::ios::trunc)<<"changed";
    CHECK(!choice.validate(path));
    {
        Display display(false);
        key(SDLK_ESCAPE);
        CHECK(!display.launch(dir));
        CHECK(!fs::exists(dir/"psii.sav.damaged-1") && fs::file_size(dir/"psii.sav")==3);
        Probe probe(display,Replay::load(tape,blank_save(),selected->id()));
        SDL_VirtualJoystickDesc desc{};
        desc.version=SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        desc.type=SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        desc.vendor_id=0x1234;
        desc.product_id=0x5678;
        desc.nbuttons=SDL_CONTROLLER_BUTTON_MAX;
        desc.naxes=SDL_CONTROLLER_AXIS_MAX;
        int id=SDL_JoystickAttachVirtualEx(&desc);
        CHECK(id>=0 && SDL_IsGameController(id));
        probe.controller=SDL_JoystickGetDeviceInstanceID(id);
        GameText text(*selected);
        if(source || pack) {
            if(source) config.text_path=source;
            if(pack) config.pack_path=pack;
            CHECK(write_settings(dir,config));
            display.configure(config);
            CHECK(display.start_text(text,dir));
        } else {
            display.configure(config);
            CHECK(display.start_text(text,dir));
        }
        auto machine=std::make_unique<Machine>(text.cartridge(),blank_save(),probe);
        display.bind(*machine);
        machine->pipeline(nullptr,WorkerConfig{.synchronous=true});
        for(unsigned frame:{2800,3700,3900,4300,4700,5400,6100}) {
            if(frame==4700) {
                // Directed dungeon case. Redirect a normal area load to the
                // pipe map, then let the player load it and reach free movement.
                while(probe.frames<4463) machine->step();
                auto entry=std::make_unique<Snapshot>();
                machine->checkpoint(*entry);
                CHECK(entry->state.word(0xc640)==13);
                const auto original=probe.frames;
                auto dungeon=std::make_unique<Snapshot>(*entry);
                dungeon->state.ram[0xc641]=37;
                machine->restore(*dungeon);
                while(probe.frames<4649) machine->step();
                machine->checkpoint(*dungeon);
                CHECK(dungeon->state.word(0xc640)==37);
                if(source || pack) languages(*machine,probe,dir,text);
                compare(*machine,probe,dir,Action::Plain,Action::Cancel);
                compare(*machine,probe,dir,Action::Shortcuts,Action::Apply);
                compare(*machine,probe,dir,Action::Plain,Action::DiscardMove);
                compare(*machine,probe,dir,Action::DirectMove,Action::Move);
                // Reuse the recorded area 37 straight walk and left turn
                // from a directed arrival. Keep the ordinary comparison above.
                auto pipes=std::make_unique<Snapshot>(*entry);
                auto& s=pipes->state;
                s.ram[0xc641]=37;
                s.ram[0xc642]=1;s.ram[0xc643]=96;
                s.ram[0xc644]=2;s.ram[0xc645]=64;
                auto previous=read_settings(dir);
                // The real renderer and recorder must leave identical raw
                // frames, controller state, draws, cartridge and sound.
                std::vector<std::unique_ptr<Snapshot>> original_frames;
                std::vector<Stereo> sound;
                probe.present_field=true;
                for(unsigned mask=0;mask<4;++mask) {
                    MapStore data;
                    Settings options=previous;
                    options.field_3d=mask&1;
                    options.mapping=mask&2;
                    display.configure(options);
                    display.bind(*machine,&data);
                    display.reset_trail();
                    machine->restore(*pipes);
                    probe.frames=original;
                    probe.samples.clear();
                    unsigned n=0;
                    for(unsigned frame:{4650,4682,4700,4736,4768,4790}) {
                        while(probe.frames<frame) machine->step();
                        auto point=std::make_unique<Snapshot>();
                        machine->checkpoint(*point);
                        if(!mask) original_frames.push_back(std::move(point));
                        else CHECK(point->state==original_frames[n]->state &&
                                   point->progress==original_frames[n]->progress &&
                                   point->cpu==original_frames[n]->cpu);
                        ++n;
                    }
                    if(!mask) sound=probe.samples;
                    CHECK(!sound.empty() && sound==probe.samples);
                    if(mask&2) CHECK(data.active() && data.active()->trail.size()>=8);
                    else CHECK(!data.active());
                    display.bind(*machine);
                }
                probe.present_field=false;
                std::cout<<"Four exploration combinations matched six frame states and digital sound"<<std::endl;
                Settings enabled=previous;
                enabled.mapping=true;
                MapStore atlas;
                display.configure(enabled);
                display.bind(*machine,&atlas);
                probe.atlas_store=&atlas;
                machine->restore(*pipes);
                probe.frames=original;probe.pipes=true;
                while(probe.frames<4800) machine->step();
                CHECK(probe.changed && probe.book.trail.size()>=6 && probe.opened);
                for(unsigned area=13;area<=100;++area) {
                    auto plan=FloorPlan::read(*selected,area);
                    CHECK(!plan.blocks.empty() && plan.blocks.size()==plan.width*plan.height/4);
                    if(area!=37) continue;
                    const auto& field=original_frames.back()->state;
                    CHECK(field.word(0xc640)==area);
                    for(unsigned i=0;i<plan.blocks.size();++i)
                        CHECK(plan.blocks[i]==field.byte(field.word(0xf732)+i));
                    Atlas live(probe.book,probe.book.trail.back().at,field,&*selected);
                    Atlas restored(probe.book,live.here,entry->state,&*selected);
                    CHECK(live.visible.size()>live.ground.size() && live.visible==restored.visible);
                    if(std::getenv("PSII_MAP_SHOTS")) {
                        auto* shot=SDL_CreateRGBSurfaceWithFormat(0,960,672,32,SDL_PIXELFORMAT_ARGB8888);
                        CHECK(shot);
                        auto* renderer=SDL_CreateSoftwareRenderer(shot);
                        CHECK(renderer);
                        {
                            Artwork art(renderer);
                            Menu menu;
                            menu.language=Language::Portuguese;
                            art.map(renderer,menu,live,field);
                            SDL_RenderPresent(renderer);
                            CHECK(!SDL_SaveBMP(shot,"survey.bmp"));
                        }
                        SDL_DestroyRenderer(renderer);
                        SDL_FreeSurface(shot);
                    }
                }
                display.flush(dir,probe.selection,false);
                display.bind(*machine);
                display.configure(previous);
                probe.atlas_store=nullptr;
                CHECK(probe.book.chests.empty());
                const auto regular=probe.book.trail;
                for(unsigned speed:{3,4,2}) {
                    machine->restore(*pipes);
                    probe.frames=original;
                    probe.walk={};probe.book={};probe.changed=0;
                    probe.selection.walking=speed;
                    probe.selection.run=probe.selection.held=speed==2;
                    probe.left_frame=4660+(speed==3?64:48);
                    while(probe.frames<4800) machine->step();
                    CHECK(probe.changed && probe.book.trail.size()>=regular.size());
                    CHECK(std::equal(regular.begin(),regular.end(),probe.book.trail.begin()));
                }
                probe.selection={};
                // Pick the first chest from the supplied cartridge's area list.
                unsigned p=0xc34+selected->word(0xc34+2*37);
                while(selected->word(p) && (selected->word(p)&1023)<=0x200) p+=6;
                CHECK(selected->word(p));
                auto place=[&](unsigned reg,unsigned pos){s.ram[reg]=pos>>8;s.ram[reg+1]=pos;};
                place(0xc642,selected->word(p+4)+8);
                place(0xc644,selected->word(p+2)-8);
                machine->restore(*pipes);
                probe.frames=original;probe.chest_probe=true;probe.walk={};probe.book={};
                while(probe.frames<4650) machine->step();
                CHECK(probe.book.chests.size()==1 && probe.book.chests[0].number==(selected->word(p)&255));
                std::cout<<"Four party speeds, visible chest and obscured turn verified"<<std::endl;
                probe.pipes=probe.chest_probe=false;
                machine->restore(*entry);
                probe.frames=original;
            }
            if(frame==6100) {
                while(probe.frames<5800) machine->step();
                panel_stick(*machine,probe);
                playback_cases(text.cartridge(),*machine,probe.tape);
                battle_speed(*machine,probe);
            }
            while(probe.frames+1<frame) machine->step();
            if(frame==3900 || frame==6100)
                window_path(*machine,text,display,read_settings(dir),dir,frame==6100);
            if(frame==3900) {
                panel_keys(*machine,text.cartridge());
                auto previous=read_settings(dir);
                compare(*machine,probe,dir,Action::Plain,Action::Remap);
                const auto changed=read_settings(dir);
                CHECK(changed.bindings.keyboard[8]==SDL_SCANCODE_O);
                CHECK(changed.bindings.controller[8]==SDL_CONTROLLER_BUTTON_Y);
                CHECK(changed.bindings.controller[WindowsKey]==SDL_CONTROLLER_BUTTON_BACK);
                // The menu can only run inside a frame callback. Exercise
                // both new opening buttons on the same known free frame.
                for(bool pad:{false,true}) {
                    auto snap=std::make_unique<Snapshot>();
                    machine->checkpoint(*snap);
                    auto at=probe.frames;
                    if(pad) probe.button(SDL_CONTROLLER_BUTTON_Y);
                    else key(SDLK_o);
                    key(SDLK_ESCAPE);
                    probe.target=at+1;
                    probe.action=Action::Reopen;
                    while(probe.frames==at) machine->step();
                    display.flush(dir,probe.selection,false);
                    machine->restore(*snap);
                    probe.frames=at;
                    probe.target=0;
                }
                CHECK(write_settings(dir,previous));
                display.configure(previous);
                probe.action=Action::Plain;
            }
            if(frame==3900 || frame==4700 || frame==5400) {
                if(source || pack) languages(*machine,probe,dir,text);
                compare(*machine,probe,dir,Action::Plain,Action::Cancel);
                compare(*machine,probe,dir,Action::Shortcuts,Action::Apply);
                compare(*machine,probe,dir,Action::Plain,Action::DiscardMove);
                compare(*machine,probe,dir,Action::DirectMove,Action::Move);
            } else compare(*machine,probe,dir,Action::Plain,Action::Blocked);
        }
        // A replacement controller sends a new instance ID. Ignore
        // stale events, then allow the new Y button and a keyboard return.
        auto before=display.enhanced();
        CHECK(!SDL_JoystickDetachVirtual(id));
        CHECK(!display.poll(probe.selection,machine.get()));
        id=SDL_JoystickAttachVirtualEx(&desc);
        CHECK(id>=0 && SDL_IsGameController(id));
        probe.button(SDL_CONTROLLER_BUTTON_Y);
        CHECK(!display.poll(probe.selection,machine.get()) && display.enhanced()==before);
        probe.controller=SDL_JoystickGetDeviceInstanceID(id);
        probe.button(SDL_CONTROLLER_BUTTON_Y);
        CHECK(!display.poll(probe.selection,machine.get()) && display.enhanced()!=before);
        key(SDLK_v);
        CHECK(!display.poll(probe.selection,machine.get()) && display.enhanced()==before);
        CHECK(!SDL_JoystickDetachVirtual(id));
    }
}
