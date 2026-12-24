// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/display.h"
#include <algorithm>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <SDL_syswm.h>
#include <commdlg.h>
#else
#include "app/host_ui.h"
#include "platform/platform.h"
#endif

namespace psii {
using namespace app;
namespace {
Key key_for(const SDL_Event& e) {
    if(e.type==SDL_KEYDOWN && !e.key.repeat) {
        const auto& k=e.key.keysym;
        if(k.sym==SDLK_RETURN && (k.mod&KMOD_ALT)) return Key::Fullscreen;
        if(k.mod&(KMOD_ALT|KMOD_GUI|KMOD_CTRL)) return Key::None;
        switch(k.sym) {
            case SDLK_UP: return Key::Up;
            case SDLK_DOWN: return Key::Down;
            case SDLK_LEFT: return Key::Left;
            case SDLK_RIGHT: return Key::Right;
            case SDLK_l: return Key::Language;
            case SDLK_RETURN: return Key::Confirm;
            case SDLK_ESCAPE: return Key::Back;
        }
    } else if(e.type==SDL_CONTROLLERBUTTONDOWN) {
        switch(e.cbutton.button) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP: return Key::Up;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return Key::Down;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return Key::Left;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return Key::Right;
            case SDL_CONTROLLER_BUTTON_A: return Key::Confirm;
            case SDL_CONTROLLER_BUTTON_B: return Key::Back;
            case SDL_CONTROLLER_BUTTON_Y: return Key::Language;
        }
    }
    return Key::None;
}

#ifdef _WIN32
// An empty path means cancellation, nullopt means the dialog itself failed.
std::optional<std::filesystem::path> choose_file(SDL_Window* window,const wchar_t* title,bool pack=false) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if(!SDL_GetWindowWMInfo(window,&info)) return {};
    std::array<wchar_t,32768> name{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof dialog;
    dialog.hwndOwner=info.info.win.window;
    dialog.lpstrTitle=title;
    dialog.lpstrFile=name.data();
    dialog.nMaxFile=name.size();
    dialog.lpstrFilter=pack?L"PSIIModern\0*.psiitext\0*.*\0*.*\0":
                             L"Mega Drive / Genesis\0*.md;*.bin;*.gen\0*.*\0*.*\0";
    dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_EXPLORER;
    if(GetOpenFileNameW(&dialog)) return std::filesystem::path(name.data());
    if(CommDlgExtendedError()) return {};
    return std::filesystem::path{};
}
#endif
}

#ifndef _WIN32
std::optional<std::filesystem::path> Display::choose_file(const wchar_t* wide,bool pack) {
    const auto title=std::filesystem::path(wide).string();
    const std::initializer_list<std::string_view> games{".md",".bin",".gen"},packs{".psiitext"};
    auto folder=settings.path.parent_path();
    if(folder.empty()) folder=platform::home_directory();
#ifndef __SWITCH__
    if(auto chosen=desktop_file_dialog(title,folder,pack?packs:games)) {
        block_held();
        return chosen;
    }
#endif
    if(!renderer || !artwork) return {};
    auto chosen=browse_in_window(window,renderer,*artwork,title,folder,pack?packs:games,
                                 language==Language::Portuguese);
    block_held();
    return chosen;
}
#endif

int Display::ask(const SDL_MessageBoxData& data,int* result) {
#ifndef _WIN32
#ifndef __SWITCH__
    // Steam's gaming mode and bare window managers may show no system box.
    if(!SDL_ShowMessageBox(&data,result)) return 0;
#endif
    if(!renderer || !artwork) return -1;
    std::vector<std::string> labels;
    for(int i=0;i<data.numbuttons;++i) labels.emplace_back(data.buttons[i].text);
    const int chosen=ask_in_window(window,renderer,*artwork,data.message,labels,language==Language::Portuguese);
    *result=chosen<0?0:data.buttons[chosen].buttonid;
    block_held();
    return 0;
#else
    return SDL_ShowMessageBox(&data,result);
#endif
}
void Display::notice(Uint32 kind,const char* message) {
#ifdef __SWITCH__
    if(renderer && artwork) {
        ask_in_window(window,renderer,*artwork,message,{},language==Language::Portuguese);
        block_held();
        return;
    }
#endif
    SDL_ShowSimpleMessageBox(kind,"PSIIModern",message,window);
}

#ifdef _WIN32
#define PSII_CHOOSE(title,pack) choose_file(window,title,pack)
#else
#define PSII_CHOOSE(title,pack) choose_file(title,pack)
#endif

void Display::error(const char* pt,const char* en) {
    std::cerr<<en<<'\n';
    notice(SDL_MESSAGEBOX_ERROR,language==Language::Portuguese?pt:en);
}
void Display::profile_error() {
    error("Não foi possível abrir os saves. Feche outra partida e confira os arquivos e as permissões.",
          "Cannot open saves. Close any other session and check the files and permissions.");
}
bool Display::retry(Result reason) {
    const bool pt=language==Language::Portuguese;
    const char* message=reason==Result::Busy?
        (pt?"Perfil em uso. Feche a outra partida.":"Profile in use. Close the other game."):
        (pt?"Não foi possível gravar as preferências. Confira as permissões da pasta.":
            "Could not save preferences. Check folder permissions.");
    SDL_MessageBoxButtonData choices[]{{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,pt?"Tentar novamente":"Retry"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,pt?"Cancelar":"Cancel"}};
    SDL_MessageBoxData data{SDL_MESSAGEBOX_ERROR,window,"PSIIModern",message,2,choices,nullptr};
    int result{};
    return !ask(data,&result) && result==1;
}

bool Display::fullscreen(bool on) {
#ifdef __SWITCH__
    (void)on;
    return true;   // always the whole screen
#endif
    const bool was=SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN;
    if(was==on) return true;
    if(on) SDL_GetWindowSize(window,&window_w,&window_h);
    const auto mode=[](bool value)->Uint32 {return value?SDL_WINDOW_FULLSCREEN_DESKTOP:0;};
    if(SDL_SetWindowFullscreen(window,mode(on)) ||
       bool(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN)!=on) {
        SDL_SetWindowFullscreen(window,mode(was));
        if(!was) SDL_SetWindowSize(window,window_w,window_h);
        error("Não foi possível mudar o modo de exibição.","Cannot switch display mode.");
        return false;
    }
    if(!on) SDL_SetWindowSize(window,window_w,window_h);
    borderless();
    return true;
}
// Full screen is a plain window without a border. When an OpenGL window has
// exactly the size of the monitor, though, the graphics driver can hand it
// the whole screen, and changing to another program blinks. One line more
// than the monitor keeps it a window. viewport() leaves that line out.
void Display::borderless() {
#ifdef _WIN32
    if(!(SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN)) return;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    SDL_Rect screen{};
    const int at=SDL_GetWindowDisplayIndex(window);
    if(!SDL_GetWindowWMInfo(window,&info) || info.subsystem!=SDL_SYSWM_WINDOWS ||
       at<0 || SDL_GetDisplayBounds(at,&screen)) return;
    // Put the line where no other monitor would show it.
    const auto taken=[&](const SDL_Rect& line) {
        for(int i=0;i<SDL_GetNumVideoDisplays();++i) {
            SDL_Rect other{};
            if(!SDL_GetDisplayBounds(i,&other) && SDL_HasIntersection(&other,&line)) return true;
        }
        return false;
    };
    const bool beside=taken({screen.x,screen.y+screen.h,screen.w,1}) && !taken({screen.x+screen.w,screen.y,1,screen.h});
    const int w=screen.w+beside,h=screen.h+!beside;
    const auto handle=info.info.win.window;
    RECT now{};
    if(!GetWindowRect(handle,&now) || (now.left==screen.x && now.top==screen.y &&
       now.right==screen.x+w && now.bottom==screen.y+h)) return;
    SetWindowPos(handle,nullptr,screen.x,screen.y,w,h,SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE);
#endif
}
void Display::configure(const Settings& value) {
    settings=value;
    windows_changed=false;
    window_notice={};
    speed=settings.speed;
    language=settings.language.value_or(system_language());
    if(!fullscreen(settings.fullscreen)) settings.fullscreen=false;
    // Without OpenGL the choices stay in the profile and the picture stays plain.
    change_volume(settings.volume);
    if((settings.battle_3d || settings.field_3d || settings.tube!=Tube::Off) && !shaders && !test) rebuild(true);
}
bool Display::from_controller(const SDL_Event& e) const {
    return controller && e.cbutton.which==SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
}
unsigned Display::stick_direction() const {
    if(!controller) return 0;
    const int x=SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTX);
    const int y=SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTY);
    // One cardinal direction on the walking grid. Ignore small offsets at rest.
    if(std::max(std::abs(x),std::abs(y))<=8000) return 0;
    if(std::abs(x)>std::abs(y)) return x<0?4:8;
    return y<0?1:2;
}
Key Display::navigate(bool suppress) {
    if(!controller) { navigation={};return Key::None; }
    const auto keys=SDL_GetKeyboardState(nullptr);
    bool digital=keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_DOWN] ||
                 keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_RIGHT];
    for(int i=SDL_CONTROLLER_BUTTON_DPAD_UP;i<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;++i)
        digital|=SDL_GameControllerGetButton(controller,SDL_GameControllerButton(i))!=0;
    auto key=navigation.sample(SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTX),
                               SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTY),
                               SDL_GetTicks64(),suppress || !focused || digital);
    if(key!=Key::None) pad=true;
    return key;
}
// Suppression follows physical inputs across edits, never the old action.
void Display::block_held(bool include_keyboard) {
    blocked_stick=stick_direction()!=0;
    cursor={};pulse=panel=0;
    panel_repeat={};
    navigate(true);
    if(include_keyboard) {
        auto down=SDL_GetKeyboardState(nullptr);
        for(unsigned i=0;i<blocked_keys.size();++i) blocked_keys[i]=down[i];
    }
    for(unsigned i=0;i<blocked_pad.size();++i)
        blocked_pad[i]=controller && SDL_GameControllerGetButton(controller,SDL_GameControllerButton(i));
}

bool Display::event(const SDL_Event& e) {
    if(renderer_event(e)) return false;
    if(e.type==SDL_QUIT) quit=true;
    if(e.type==SDL_WINDOWEVENT) {
        // SDL fits the window to the monitor again when the desktop changes.
        if(e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event==SDL_WINDOWEVENT_MOVED) borderless();
        if(e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) focused=false;
        if(e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) {focused=true;block_held();}
    }
    if(e.type==SDL_CONTROLLERDEVICEADDED || e.type==SDL_CONTROLLERDEVICEREMOVED) {
        if(!controller || !SDL_GameControllerGetAttached(controller)) {
            open_controller();
            block_held(false);
            pad=false;
        }
    }
    if(e.type==SDL_KEYUP) blocked_keys[e.key.keysym.scancode]=false;
    if(e.type==SDL_CONTROLLERBUTTONUP && from_controller(e) && e.cbutton.button<blocked_pad.size())
        blocked_pad[e.cbutton.button]=false;
    if(!focused || quit) return false;
    if(e.type==SDL_KEYDOWN && !e.key.repeat && !blocked_keys[e.key.keysym.scancode]) pad=false;
    else if(e.type==SDL_CONTROLLERBUTTONDOWN && from_controller(e) &&
            e.cbutton.button<blocked_pad.size() && !blocked_pad[e.cbutton.button]) pad=true;
    else return false;
    return true;
}
std::uint8_t Display::buttons(const Machine* game) {
    if(!focused) return 0;
    const Uint8* down=SDL_GetKeyboardState(nullptr);
    auto bits=settings.bindings.sample(
        [&](int k){return down[k] && !blocked_keys[k];},
        [&](int b){return controller && !blocked_pad[b] &&
                          SDL_GameControllerGetButton(controller,SDL_GameControllerButton(b));});
    const auto stick=stick_direction();
    if(!stick) blocked_stick=false;
    // A live cartridge panel reads the same pad as walking. Supply a
    // held direction until the game samples it, then release before a
    // timed repeat. Never synthesize confirm/cancel or edit game RAM.
    unsigned current=game?game->state().word(0xde54):0;
    if(panel!=current) {
        if(panel && stick) blocked_stick=true;
        panel=current;
        pulse=0;cursor={};
    }
    const bool digital=bits&15;
    if(game) bits=panel_repeat.filter(game->state(),bits,speed);
    if(!stick || blocked_stick || digital) {pulse=0;cursor={};}
    else if(!panel) bits|=stick;
    else if(game->state().word(0xde56)==2) {
        auto key=cursor.sample(SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTX),
                               SDL_GameControllerGetAxis(controller,SDL_CONTROLLER_AXIS_LEFTY),
                               SDL_GetTicks64());
        if(pulse && (game->state().byte(0xf602)&pulse)) pulse=0;
        if(key!=Key::None) pulse=1u<<(unsigned(key)-unsigned(Key::Up));
        bits|=pulse;
    }
    return bits;
}

Intent Display::menu_event(const SDL_Event& e,Menu& menu) {
    const bool detached=e.type==SDL_CONTROLLERDEVICEREMOVED && controller &&
        e.cdevice.which==SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
    const bool pressed=event(e);
    menu.connected=controller!=nullptr;
    menu.pad=pad;
    if(!focused || (detached && (menu.editing_pad || menu.wait_for_pad_release.value_or(false))))
        menu.capture_time=0;
    // SDL may already report the state at the end of a whole queued batch.
    // Wait for the initiating event's release in order, even on a fast tap.
    if(menu.capture_time && menu.wait_for_pad_release) {
        const bool released=*menu.wait_for_pad_release?
            e.type==SDL_CONTROLLERBUTTONUP && from_controller(e) && e.cbutton.button==SDL_CONTROLLER_BUTTON_A:
            e.type==SDL_KEYUP && e.key.keysym.sym==SDLK_RETURN;
        if(released) menu.wait_for_pad_release.reset();
        if(pressed && !pad && e.key.keysym.sym==SDLK_ESCAPE) menu.capture_time=0;
        return Intent::None;
    }
    if(!pressed) return Intent::None;
    if(menu.capture_time) {
        if(!pad && e.key.keysym.sym==SDLK_ESCAPE) menu.capture_time=0;
        else if(pad==menu.editing_pad) {
            const auto scan=pad?SDL_SCANCODE_UNKNOWN:e.key.keysym.scancode;
            const bool shift=scan==SDL_SCANCODE_LSHIFT || scan==SDL_SCANCODE_RSHIFT;
            if(!pad && (e.key.keysym.mod&(KMOD_ALT|KMOD_CTRL|KMOD_GUI|(shift?0:KMOD_SHIFT))))
                menu.reserved=true;
            else menu.capture(pad?int(e.cbutton.button):int(e.key.keysym.scancode));
        }
        return Intent::None;
    }
    if(menu.paused && !pad && e.key.keysym.sym==SDLK_F12) {
        reset=true;
        return Intent::Resume;
    }
    navigate(true);
    auto intent=menu.press(key_for(e));
    if(menu.capture_time) menu.wait_for_pad_release=pad;
    return intent;
}
void Display::draw_menu(Menu& menu,Clock::time_point& last) {
    if(auto k=navigate(menu.capture_time>0);k!=Key::None) {
        auto page=menu.page;
        menu.pad=true;
        menu.press(k);
        if(menu.page!=page) navigate(true);
    }
    const auto now=Clock::now();
    menu.advance(std::chrono::duration<double>(now-last).count());
    last=now;
    if(!drawable()) return;
    SDL_Texture* game=nullptr;
    if(menu.paused) {
        const auto area=viewport(menu.preview_size);
        game=area?sharp(texture,*area):texture;
    }
    artwork->draw(renderer,menu,game);
    show();
    // Keep the next SDL_PollEvent batch fresh. Waiting with a null event
    // leaves a poll sentinel ahead of input that arrives during the wait.
    const auto deadline=now+std::chrono::milliseconds(8);
    while(Clock::now()<deadline) {
        SDL_Delay(1);
        SDL_PumpEvents();
        if(SDL_HasEvents(SDL_FIRSTEVENT,SDL_LASTEVENT)) break;
    }
}

// File access is confined to the launcher or a stopped instruction loop.
// Picking another file is explicit. Cancellation never changes the profile.
bool Display::choose_text(Settings& candidate,GameText* session,bool startup) {
    const bool pt=language==Language::Portuguese;
    auto files=candidate;
    while(candidate.edition!=Edition::Original) {
        const bool pack=candidate.edition==Edition::NewPortuguese;
        auto& path=pack?files.pack_path:files.text_path;
#ifndef _WIN32
        // An AppImage mounts somewhere new each time, so a remembered
        // location of the shipped translation goes stale.
        if(pack) if(std::error_code ec;path.empty() || !std::filesystem::is_regular_file(path,ec))
            if(auto shipped=platform::bundled_pack();!shipped.empty()) path=shipped;
#endif
        if(!path.empty()) {
            try {
                if(session) session->prepare(candidate.edition,path);
                else GameText::validate(candidate.edition,path);
                (pack?candidate.pack_path:candidate.text_path)=path;
                return true;
            } catch(const std::runtime_error&) {
                const char* issue=pack?
                    (pt?"Pacote ausente ou incompatível. Use a versão 1 da tradução do japonês.":
                        "Missing or incompatible text pack. Use version 1 of the translation from Japanese."):
                    (pt?"Não foi possível validar a ROM brasileira. Use a original da TecToy.":
                        "Cannot verify the Brazilian ROM. Use the original TecToy cartridge.");
                SDL_MessageBoxButtonData choices[]{
                    {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,pt?"Outro arquivo":"Another file"},
                    {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,pt?"Cancelar":"Cancel"},
                    {0,2,pt?"Inglês original":"Original English"},
                    {0,3,pack?"TecToy":(pt?"Tradução do japonês":"Translation from Japanese")}};
                SDL_MessageBoxData data{SDL_MESSAGEBOX_ERROR,window,"PSIIModern",issue,startup?4:2,choices,nullptr};
                int answer{};
                if(ask(data,&answer) || answer<=0) return false;
                if(answer==2) {candidate.edition=Edition::Original;return true;}
                if(answer==3) {
                    candidate.edition=pack?Edition::TecToy:Edition::NewPortuguese;
                    continue;
                }
            }
        }
        auto title=pack?(pt?L"Texto do jogo · Tradução do japonês":L"Game text · Translation from Japanese"):
                        (pt?L"Texto do jogo · ROM da TecToy":L"Game text · TecToy ROM");
        auto file=PSII_CHOOSE(title,pack);
        if(!file) error("Não foi possível abrir o seletor de arquivo.","Cannot open the file picker.");
        if(!file || file->empty()) return false;
        path=*file;
    }
    return true;
}

bool Display::start_text(GameText& session,const std::filesystem::path& profile) {
    text=&session;
    auto next=settings;
    if(!choose_text(next,text,true)) return false;
    if(next!=settings) {
        while(!write_settings(profile,next)) if(!retry(Result::Failed)) return false;
        settings=next;
    }
    text->start(settings.edition);
    return true;
}

void Display::map_warning(bool failed) {
    hold();
    if(failed) error("Não foi possível gravar os dados do mapa. Confira o espaço disponível.",
                     "Could not store map data. Check free space.");
    else {
        const char* msg=language==Language::Portuguese?
            "Este save está sem mapa correspondente. Você pode continuar jogando e explorar de novo.":
            "No matching map is available for this save. You can keep playing and explore again.";
        std::cerr<<msg<<'\n';
        notice(SDL_MESSAGEBOX_INFORMATION,msg);
    }
}
// This inspection panel has no counterpart in the game. Like the map,
// hold the host between steps. No synthetic actions or writes to the party.
void Display::open_bags(const Machine& machine) {
    hold();
    navigate(true);
    int page=0;
    const auto& state=machine.state();
    auto flip=[&](Key key) {
        if(key==Key::Up || key==Key::Left) page=0;
        if(key==Key::Down || key==Key::Right) page=1;
    };
    while(!quit && !reset) {
        flip(navigate());
        if(!drawable()) break;
        const auto dest=viewport().value_or(SDL_Rect{0,0,320,224});
        SDL_SetRenderDrawColor(renderer,0,0,0,255);
        SDL_RenderClear(renderer);
        const auto& panes=windows.compose(state,*text,page);
        if(!picture(dest,&panes)) SDL_RenderCopy(renderer,texture,nullptr,&dest);
        artwork->windows(renderer,sharp(texture,dest),dest,panes);
        show();
        SDL_Event e;
        if(!SDL_WaitEventTimeout(&e,12) || !event(e)) continue;
        if(!pad && e.key.keysym.sym==SDLK_F12) {reset=true;break;}
        auto key=key_for(e);
        if(key==Key::Fullscreen) {
            if(fullscreen(!settings.fullscreen)) {settings.fullscreen=!settings.fullscreen;display_changed=true;}
            continue;
        }
        const auto& map=settings.bindings.device(pad);
        int code=pad?int(e.cbutton.button):int(e.key.keysym.scancode);
        if(code==map[WindowsKey] && (pad || !(e.key.keysym.mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI)))) {
            settings.enhanced=false;
            display_changed=true;
            break;
        }
        if(code==map[BagsKey] || key==Key::Back || key==Key::Confirm) break;
        flip(key);
    }
    skip_upload=0;
    block_held();
}

void Display::open_map(const Machine& machine) {
    hold();
    navigate(true);
    Menu menu;
    menu.language=language;
    auto& state=machine.state();
    auto& book=*maps->active();
    auto here=leader(state);
    if(state.word(0xe428) && !book.trail.empty() && book.trail.back().at.area==here.area)
        here=book.trail.back().at;
    Atlas view(book,here,state,text?&text->cartridge():nullptr);
    auto move=[&](Key key) {
        auto& q=view.cursor;
        if(key==Key::Left && q.x) --q.x;
        if(key==Key::Right && q.x<239) ++q.x;
        if(key==Key::Up && q.y) --q.y;
        if(key==Key::Down && q.y<239) ++q.y;
    };
    while(!quit && !reset) {
        move(navigate());
        menu.pad=pad;
        if(!drawable()) break;
        artwork->map(renderer,menu,view,state);
        show();
        SDL_Event e;
        if(!SDL_WaitEventTimeout(&e,12)) continue;
        // Holding a direction pans. Keep all other actions edge-triggered.
        if(e.type==SDL_KEYDOWN && e.key.repeat &&
           e.key.keysym.sym>=SDLK_RIGHT && e.key.keysym.sym<=SDLK_UP) e.key.repeat=0;
        if(!event(e)) continue;
        auto k=pad?SDLK_UNKNOWN:e.key.keysym.sym;
        auto b=pad?int(e.cbutton.button):-1;
        if(k==SDLK_ESCAPE || b==SDL_CONTROLLER_BUTTON_B) break;
        if(k==SDLK_F12) {reset=true;break;}
        if(key_for(e)==Key::Fullscreen) {
            if(fullscreen(!settings.fullscreen)) {settings.fullscreen=!settings.fullscreen;display_changed=true;}
            continue;
        }
        if(k==SDLK_q || b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER) view.change_floor(-1);
        if(k==SDLK_e || b==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) view.change_floor(1);
        if(k==SDLK_EQUALS || k==SDLK_PLUS || k==SDLK_KP_PLUS || b==SDL_CONTROLLER_BUTTON_Y)
            view.zoom=view.zoom==4?1:view.zoom*2;
        if(k==SDLK_MINUS || k==SDLK_KP_MINUS) view.zoom=view.zoom==1?4:view.zoom/2;
        if(k==SDLK_h || b==SDL_CONTROLLER_BUTTON_X) view.mode=view.mode==Atlas::History?Atlas::Overview:Atlas::History;
        if(k==SDLK_r || b==SDL_CONTROLLER_BUTTON_START) {
            view.mode=view.mode==Atlas::Return?Atlas::Overview:Atlas::Return;
            view.cursor=here;
        }
        if(k==SDLK_RETURN || b==SDL_CONTROLLER_BUTTON_A) view.mark();
        navigate(true);
        move(key_for(e));
    }
    block_held();
}

void Display::pause(Options& selection) {
    hold();
    navigate(true);
    if(running && speed>1) upload(running->live_video());
    Menu menu;
    menu.paused=true;
    menu.bindings=pending_controls.value_or(settings.bindings);
    menu.pad=pad;
    menu.language=language;
    menu.applied=selection;
    menu.speed=speed;
    menu.edition=settings.edition;
    menu.adopt(settings);
    menu.mapping=settings.mapping;
    menu.open(Page::Categories);
    auto last=Clock::now();
    while(!quit) {
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            switch(menu_event(e,menu)) {
                case Intent::Resume: block_held();return;
                case Intent::ApplyRules:
                    selection=menu.draft;
                    change_speed(menu.draft_speed);
                    display_changed|=settings.mapping!=menu.draft_mapping;
                    if(settings.mapping!=menu.draft_mapping) trail={};
                    settings.mapping=menu.draft_mapping;
                    if(maps) maps->enable(settings.mapping);
                    menu.applied_page();
                    break;
                case Intent::ApplyControls:
                    pending_controls=menu.edited;
                    menu.applied_page();
                    break;
                case Intent::ApplyText:
                    if(menu.draft_edition!=settings.edition && running && text) {
                        block_held();
                        switch_pending=menu.draft_edition;
                        return;
                    }
                    menu.applied_page();
                    break;
                case Intent::ApplyVideo:
                    if(fullscreen(menu.preview)) {
                        settings.battle_light=menu.preview_light;
                        prepare_video(menu);
                        settings.battle_3d=menu.preview_battle;
                        settings.field_3d=menu.preview_field;
                        if(quit) return;
                        display_changed|=menu.video_changes()!=0;
                        settings.size=menu.preview_size;
                        settings.tube=menu.preview_tube;
                        change_volume(menu.preview_volume);
                        settings.enhanced=menu.preview_enhanced;
                        settings.reduce_flashes=menu.preview_flashes;
                        settings.fullscreen=menu.preview;
                        menu.applied_page();
                    }
                    break;
                default: break;
            }
        }
        if(!quit) draw_menu(menu,last);
    }
}

std::uint8_t Display::poll(Options& options,const Machine* machine) {
    SDL_Event e;
    while(SDL_PollEvent(&e)) {
        if(test) {if(e.type==SDL_QUIT) quit=true;else renderer_event(e);continue;}
        if(!event(e)) continue;
        if(!pad) {
            auto k=e.key.keysym;
            if(k.sym==SDLK_ESCAPE) quit=true;
            if(k.sym==SDLK_F12) reset=true;
            if(key_for(e)==Key::Fullscreen) {
                blocked_keys[SDL_SCANCODE_RETURN]=true;
                hold();
                if(fullscreen(!settings.fullscreen)) {
                    settings.fullscreen=!settings.fullscreen;
                    display_changed=true;
                }
                continue;
            }
            const bool shift=k.scancode==SDL_SCANCODE_LSHIFT || k.scancode==SDL_SCANCODE_RSHIFT;
            if(k.mod&(KMOD_ALT|KMOD_CTRL|KMOD_GUI|(shift?0:KMOD_SHIFT))) continue;
            auto cycle=[](unsigned n){return n==4?1:2*n;};
            switch(k.sym) {
                case SDLK_F2: {
                    constexpr unsigned next[]{Options::quarter,Options::half,Options::twice,
                                              Options::off,Options::normal};
                    options.encounters=next[options.encounters];
                    break;
                }
                case SDLK_F3: options.experience=cycle(options.experience); break;
                case SDLK_F4: options.meseta=cycle(options.meseta); break;
                case SDLK_F5: options={};change_speed(1);break;
            }
        }
        const auto& map=settings.bindings;
        auto pressed=[&](HostAction key) {
            return pad?e.cbutton.button==map.controller[key]:e.key.keysym.scancode==map.keyboard[key];
        };
        if(pressed(WindowsKey) && !reset && machine) {
            settings.enhanced=!settings.enhanced;
            windows_changed=true;
            view_notice=false;
            if(app::free_exploration(*machine))
                window_notice=Clock::now()+std::chrono::milliseconds(1500);
            skip_upload=0;
            continue;
        }
        if(pressed(ViewKey) && !reset && machine && artwork) {
            // Change what is on the screen now.
            const bool fight=app::BattleReader::recognizes(machine->state());
            auto& view=fight?settings.battle_3d:settings.field_3d;
            view=!(view && shaders) && choose_3d();
            windows_changed=true;
            view_notice=true;
            if(app::free_exploration(*machine))
                window_notice=Clock::now()+std::chrono::milliseconds(1500);
            skip_upload=0;
            continue;
        }
        if(pressed(BagsKey) && settings.enhanced && !reset && machine && text && artwork &&
           !switch_pending && (app::GameWindows::can_inspect(machine->state()) || app::free_exploration(*machine))) {
            open_bags(*machine);
            continue;
        }
        const bool cycle_speed=pressed(SpeedKey);
        if(cycle_speed && !reset) {change_speed(speed==4?1:speed*2);continue;}
        const bool request=pressed(OptionsKey);
        const bool atlas=pressed(MapKey);
        if(atlas && maps && maps->active() && machine && !switch_pending && !reset &&
           free_exploration(*machine) && dungeon(machine->state().word(0xc640))) open_map(*machine);
        if(request && !switch_pending && !reset && machine && free_exploration(*machine)) pause(options);
    }
    return test?0:buttons(machine);
}

std::optional<Cartridge> Display::launch(const std::filesystem::path& profile) {
    Settings baseline;
    Menu menu;
    auto reload=[&] {
        baseline=read_profile(profile);
        configure(baseline);
        menu={};
        menu.language=language;
        menu.pad=pad;
        menu.bindings=baseline.bindings;
        menu.applied=*baseline.gameplay;
        menu.speed=speed;
        menu.draft_edition=menu.edition=settings.edition;
        menu.adopt(settings);
        menu.mapping=settings.mapping;
        if(!settings.path.empty())
            menu.open(menu.cartridge.validate(settings.path)?Page::Start:Page::Rejected);
    };
    auto conflict=[&] {
        error("Outra janela mudou o perfil. As preferências serão recarregadas.",
              "Another window changed the profile. Reloading preferences.");
        reload();
    };
    auto save=[&](auto& old,const auto& next) {
        for(;;) {
            auto result=publish_profile(profile,old,next);
            if(result==Result::Saved) return true;
            if(result==Result::Conflict) {conflict();return false;}
            if(!retry(result)) return false;
        }
    };
    reload();
    auto last=Clock::now();
    while(!quit) {
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            Intent action=menu_event(e,menu);
            switch(action) {
            case Intent::Quit: return {};
            case Intent::Choose: {
                auto file=PSII_CHOOSE(language==Language::Portuguese?L"Selecionar ROM":L"Select ROM",false);
                if(!file) {
                    menu.cartridge.problem=Problem::Picker;
                    menu.open(Page::Rejected);
                    break;
                }
                if(file->empty()) break;
                auto candidate=menu.cartridge;
                if(!candidate.validate(*file)) {
                    menu.cartridge.problem=candidate.problem;
                    menu.open(Page::Rejected);
                    break;
                }
                Settings next=settings;
                next.path=*file;
                if(save(baseline,next)) {
                    settings=next;
                    menu.cartridge=candidate;
                    menu.start.reset();
                    menu.open(Page::Start);
                }
                break;
            }
            case Intent::Play: {
                if(read_profile(profile)!=baseline) {
                    conflict(); break;
                }
                // Return the bytes just validated, never reopen by path after recovery.
                auto rom=menu.cartridge.validate(menu.cartridge.path);
                if(rom) {block_held();return rom;}
                menu.cartridge.path.clear();
                menu.open(Page::Rejected);
                break;
            }
            case Intent::Language: {
                Settings next=settings;
                next.language=language==Language::Portuguese?Language::English:Language::Portuguese;
                if(save(baseline,next)) {
                    settings=next;
                    menu.language=language=*next.language;
                }
                break;
            }
            case Intent::ApplyRules: {
                Settings next=settings;
                next.gameplay=menu.draft;
                next.speed=menu.draft_speed;
                next.mapping=menu.draft_mapping;
                if(next==settings || save(baseline,next)) {
                    settings=next;
                    speed=next.speed;
                    menu.applied_page();
                }
                break;
            }
            case Intent::ApplyControls: {
                Settings next=settings;
                next.bindings=menu.edited;
                if(next==settings || save(baseline,next)) {
                    settings=next;
                    menu.applied_page();
                }
                break;
            }
            case Intent::ApplyText: {
                Settings next=settings;
                next.edition=menu.draft_edition;
                if(choose_text(next,nullptr) && (next==settings || save(baseline,next))) {
                    settings=next;
                    menu.applied_page();
                }
                break;
            }
            case Intent::ApplyVideo: case Intent::Toggle: {
                Settings next=settings;
                if(action==Intent::ApplyVideo) {
                    next.reduce_flashes=menu.preview_flashes;
                    next.enhanced=menu.preview_enhanced;
                    next.battle_light=menu.preview_light;
                    prepare_video(menu);
                    next.size=menu.preview_size;
                    next.tube=menu.preview_tube;
                    next.volume=menu.preview_volume;
                    next.battle_3d=menu.preview_battle;
                    next.field_3d=menu.preview_field;
                    if(quit) break;
                }
                next.fullscreen=action==Intent::Toggle?!settings.fullscreen:menu.preview;
                if(!fullscreen(next.fullscreen)) break;
                if(next==settings || save(baseline,next)) {
                    settings=next;
                    change_volume(settings.volume);
                    menu.preview=menu.fullscreen=next.fullscreen;
                    if(action==Intent::ApplyVideo) menu.applied_page();
                } else fullscreen(settings.fullscreen);
                break;
            }
            default: break;
            }
        }
        if(!quit) draw_menu(menu,last);
    }
    return {};
}
} // namespace psii
