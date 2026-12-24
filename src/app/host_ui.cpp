// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/host_ui.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <system_error>
#if !defined(_WIN32) && !defined(__SWITCH__)
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace psii::app {
namespace fs=std::filesystem;
namespace {
enum class Press { None, Up, Down, PageUp, PageDown, Yes, No };

Press press(const SDL_Event& e) {
    if(e.type==SDL_KEYDOWN) switch(e.key.keysym.sym) {
        case SDLK_UP: return Press::Up;
        case SDLK_DOWN: return Press::Down;
        case SDLK_LEFT: case SDLK_PAGEUP: return Press::PageUp;
        case SDLK_RIGHT: case SDLK_PAGEDOWN: return Press::PageDown;
        case SDLK_RETURN: return Press::Yes;
        case SDLK_ESCAPE: return Press::No;
    }
    if(e.type==SDL_CONTROLLERBUTTONDOWN) switch(e.cbutton.button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return Press::Up;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return Press::Down;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return Press::PageUp;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return Press::PageDown;
        case SDL_CONTROLLER_BUTTON_A: return Press::Yes;
        case SDL_CONTROLLER_BUTTON_B: return Press::No;
    }
    return Press::None;
}

// Cut text to fit, never in the middle of a UTF-8 sequence. Paths keep their end.
std::string fit(std::string text,double size,double width,bool keep_end=false) {
    if(window_width(text,size)<=width) return text;
    while(!text.empty() && window_width(text+"...",size)>width) {
        if(keep_end) {
            text.erase(0,1);
            while(!text.empty() && (text.front()&0xc0)==0x80) text.erase(0,1);
        } else {
            while(!text.empty() && (text.back()&0xc0)==0x80) text.pop_back();
            if(!text.empty()) text.pop_back();
        }
    }
    return keep_end?"..."+text:text+"...";
}

std::vector<std::string> wrap(const std::string& text,double size,double width) {
    std::vector<std::string> lines;
    std::string line,word;
    for(std::size_t i=0;i<=text.size();++i) {
        const char c=i<text.size()?text[i]:'\n';
        if(c!=' ' && c!='\n') {word+=c;continue;}
        const auto joined=line.empty()?word:line+' '+word;
        if(!line.empty() && window_width(joined,size)>width) {lines.push_back(line);line=word;}
        else line=joined;
        word.clear();
        if(c=='\n') {lines.push_back(fit(line,size,width));line.clear();}
    }
    return lines;
}

// Show one window until the player presses something.
Press step(SDL_Window* window,SDL_Renderer* renderer,const Artwork& art,const WindowList& list) {
    for(;;) {
        int w{},h{};
        SDL_GetRendererOutputSize(renderer,&w,&h);
        const int scale=std::max(1,std::min(w/320,h/224));
        const SDL_Rect dest=w>=320 && h>=224?
            SDL_Rect{(w-320*scale)/2,(h-224*scale)/2,320*scale,224*scale}:SDL_Rect{0,0,w,h};
        SDL_SetRenderDrawColor(renderer,0,0,0,255);
        SDL_RenderClear(renderer);
        art.windows(renderer,nullptr,dest,list);
        SDL_RenderPresent(renderer);
        SDL_Event e;
        if(!SDL_WaitEventTimeout(&e,16)) continue;
        if(e.type==SDL_QUIT) {
            // Leave it for the loop that owns the program.
            SDL_PushEvent(&e);
            return Press::No;
        }
        if(const auto p=press(e);p!=Press::None && SDL_GetWindowFromID(SDL_GetWindowID(window))) return p;
    }
}

void row(WindowList& list,int y,const std::string& value,bool chosen) {
    if(chosen) list.push_back({WindowDraw::Highlight,14,double(y-7),292,14});
    list.push_back({WindowDraw::Text,20,double(y),280,10,chosen?0x061633u:0xffffffu,value});
}

bool wanted(const fs::path& file,std::initializer_list<std::string_view> extensions) {
    auto found=file.extension().string();
    for(auto& c:found) if(c>='A' && c<='Z') c+=32;
    return std::find(extensions.begin(),extensions.end(),found)!=extensions.end();
}
}

int ask_in_window(SDL_Window* window,SDL_Renderer* renderer,const Artwork& art,const std::string& text,
                  std::span<const std::string> choices,bool portuguese) {
    const std::vector<std::string> close{portuguese?"Fechar":"Close"};
    const auto options=choices.empty()?std::span<const std::string>(close):choices;
    auto lines=wrap(text,10,284);
    if(lines.size()>9) lines.resize(9);
    int at=0;
    const int count=int(options.size());
    for(;;) {
        WindowList list{{WindowDraw::Panel,8,8,304,208}};
        int y=26;
        for(const auto& line:lines) {list.push_back({WindowDraw::Text,20,double(y),280,10,0xffffff,line});y+=13;}
        const int top=204-15*count;
        for(int i=0;i<count;++i) row(list,top+15*i+7,fit(options[i],10,276),i==at);
        switch(step(window,renderer,art,list)) {
            case Press::Up: at=(at+count-1)%count;break;
            case Press::Down: at=(at+1)%count;break;
            case Press::Yes: return at;
            case Press::No: return -1;
            default: break;
        }
    }
}

fs::path browse_in_window(SDL_Window* window,SDL_Renderer* renderer,const Artwork& art,const std::string& title,
                          fs::path folder,std::initializer_list<std::string_view> extensions,bool portuguese) {
    struct Entry {fs::path path;std::string name;bool directory;};
    constexpr int visible=10;
    std::error_code ec;
    while(!fs::is_directory(folder,ec) && folder.has_relative_path()) folder=folder.parent_path();
    for(;;) {
        std::vector<Entry> entries;
        fs::directory_iterator it(folder,fs::directory_options::skip_permission_denied,ec),end;
        for(;!ec && it!=end;it.increment(ec)) {
            std::error_code kind;
            const bool directory=it->is_directory(kind);
            const auto name=it->path().filename().string();
            if(name.starts_with('.') || (!directory && !wanted(it->path(),extensions))) continue;
            entries.push_back({it->path(),directory?name+"/":name,directory});
        }
        std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b) {
            return a.directory!=b.directory?a.directory:a.name<b.name;
        });
        if(folder.has_relative_path()) entries.insert(entries.begin(),{folder.parent_path(),"../",true});
        int at=0,first=0;
        const int count=int(entries.size());
        for(;;) {
            WindowList list{{WindowDraw::Panel,8,8,304,208},
                            {WindowDraw::Text,20,24,280,11,0x8effee,fit(title,11,280)},
                            {WindowDraw::Text,20,39,280,9,0x9fc4e8,fit(folder.string(),9,276,true)}};
            first=std::clamp(first,std::max(0,at-visible+1),at);
            for(int i=first;i<std::min(count,first+visible);++i)
                row(list,56+14*(i-first),fit(entries[i].name,10,276),i==at);
            if(!count) list.push_back({WindowDraw::Text,20,56,280,10,0xffffff,
                                       portuguese?"Nenhum arquivo aqui.":"No files here."});
            list.push_back({WindowDraw::Text,20,204,280,9,0x9fc4e8,
                            portuguese?"A / Enter: abrir     B / Esc: voltar":"A / Enter: open     B / Esc: back"});
            const auto p=step(window,renderer,art,list);
            if(p==Press::No) return {};
            if(!count) continue;
            if(p==Press::Up) at=(at+count-1)%count;
            if(p==Press::Down) at=(at+1)%count;
            if(p==Press::PageUp) at=std::max(0,at-visible);
            if(p==Press::PageDown) at=std::min(count-1,at+visible);
            if(p==Press::Yes) {
                if(!entries[at].directory) return entries[at].path;
                folder=entries[at].path;
                break;
            }
        }
    }
}

#if !defined(_WIN32) && !defined(__SWITCH__)
namespace {
// No shell, so a title or a folder name is only ever one argument. Nothing
// when the program cannot run or fails for a reason other than Cancel.
std::optional<std::string> capture(std::vector<std::string> command) {
    int pipe_ends[2];
    if(pipe(pipe_ends)) return {};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions,pipe_ends[1],STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions,pipe_ends[0]);
    posix_spawn_file_actions_addclose(&actions,pipe_ends[1]);
    std::vector<char*> arguments;
    for(auto& a:command) arguments.push_back(a.data());
    arguments.push_back(nullptr);
    pid_t child{};
    const int failed=posix_spawnp(&child,arguments[0],&actions,nullptr,arguments.data(),environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_ends[1]);
    std::string out;
    char block[512];
    for(ssize_t n;!failed && (n=read(pipe_ends[0],block,sizeof block))!=0;) {
        if(n>0) out.append(block,std::size_t(n));
        else if(errno!=EINTR) break;
    }
    close(pipe_ends[0]);
    int status{};
    if(failed || waitpid(child,&status,0)!=child || !WIFEXITED(status) || WEXITSTATUS(status)>1) return {};
    if(WEXITSTATUS(status)==1) return std::string{};
    while(out.ends_with('\n')) out.pop_back();
    return out;
}
}

std::optional<fs::path> desktop_file_dialog(const std::string& title,const fs::path& folder,
                                            std::initializer_list<std::string_view> extensions) {
    if(std::getenv("PSII_BUILTIN_PICKER")) return {};
    std::string patterns;
    for(auto e:extensions) patterns+=(patterns.empty()?"*":" *")+std::string(e);
    const auto start=(folder/"").string();
    if(auto out=capture({"zenity","--file-selection","--title="+title,"--filename="+start,
                         "--file-filter="+patterns,"--file-filter=*"})) return fs::path(*out);
    if(auto out=capture({"kdialog","--title",title,"--getopenfilename",start,patterns+"|"+title})) return fs::path(*out);
    return {};
}
#endif
} // namespace psii::app
