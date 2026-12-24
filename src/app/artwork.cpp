// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/r4.h"
#include "app/dungeon.h"
#include "app/windows.h"
#include <algorithm>
#include <cmath>
#include <span>
#include <vector>
#include <stdexcept>

namespace psii::app {
namespace {
// Offline application artwork and glyphs. No cartridge pixels or font service.
// Build with the project's GCC toolchain. The replay path never decodes this.
constexpr unsigned char atlas[]{
#ifdef PSII_ATLAS_INC
#include PSII_ATLAS_INC
#else
#embed "art/r4.bmp"
#endif
};
using Color=unsigned;
using Text=std::string_view;
constexpr Color white=0xf6faff,cyan=0x81ffeb,ice=0xbadcfb,ink=0x041833,warning=0xff88a4;
SDL_Color rgb(Color c,Uint8 a=255) {return {Uint8(c>>16),Uint8(c>>8),Uint8(c),a};}

// Jersey 20, 40 px. Latin-1 cells 32..127 and 160..255, baseline 31.
constexpr unsigned char widths[]{
    8,8,14,26,20,26,25,8,12,12,15,19,8,18,8,15,18,12,19,19,18,19,19,18,19,19,8,8,18,19,18,18,
    28,19,19,19,19,18,16,19,19,8,18,18,15,26,21,19,19,19,19,20,18,19,19,25,19,20,20,13,15,13,20,19,
    9,19,19,18,19,18,13,19,19,8,9,16,8,25,19,19,19,19,14,19,14,19,19,25,19,19,18,12,14,12,22,20,
    8,8,19,20,20,20,8,18,14,29,19,21,23,0,21,12,14,22,12,12,9,23,19,8,9,12,19,21,30,30,30,18,
    19,19,19,19,19,19,27,19,18,18,18,18,8,8,8,8,20,21,19,19,19,19,19,18,24,19,19,19,19,20,19,19,
    19,19,19,19,19,19,29,18,18,18,18,18,8,8,8,8,19,19,19,19,19,19,19,20,19,19,19,19,19,19,19,19
};
unsigned glyph(Text& s) {
    unsigned c=static_cast<unsigned char>(s.front());
    s.remove_prefix(1);
    if((c==194 || c==195) && !s.empty()) {
        c=(c-192)*64+(s.front()&63);
        s.remove_prefix(1);
    }
    if(c>=160 && c<=255) return c-64;
    if(c>=32 && c<127) return c-32;
    throw std::logic_error("Missing R4 glyph");
}
double measure(Text s,double size) {
    int w=0;
    while(!s.empty()) w+=widths[glyph(s)];
    return w*size/40;
}

struct Canvas {
    SDL_Renderer* r;
    SDL_Texture* art;
    const Menu& m;
    SDL_Texture* game;
    int w{},h{};
    bool small{};
    double scale{},ox{},oy{};
    double narrow=1;                // width of a pixel against its height
    Text t(Text pt,Text en) const {return m.language==Language::Portuguese?pt:en;}
    SDL_Rect rect(double x,double y,double dx,double dy) const {
        const double across=scale*narrow;
        int l=std::lround(ox+x*across),top=std::lround(oy+y*scale);
        return {l,top,int(std::lround(ox+(x+dx)*across))-l,int(std::lround(oy+(y+dy)*scale))-top};
    }
    void fill(SDL_Rect dest,Color c,Uint8 alpha=255) {
        auto a=rgb(c,alpha);
        SDL_SetRenderDrawColor(r,a.r,a.g,a.b,a.a);
        SDL_RenderFillRect(r,&dest);
    }
    void box(double x,double y,double dx,double dy,Color c) {fill(rect(x,y,dx,dy),c);}
    void sprite(SDL_Rect src,double x,double y,double dx,double dy) {
        auto d=rect(x,y,dx,dy);
        SDL_RenderCopy(r,art,&src,&d);
    }
    // Center on the capital height. Reserve space for accents and descenders.
    double text(Text s,double x,double y,double size,Color c,double max,int align=0) {
        const double sy=size/40, width=measure(s,size);
        double sx=sy;
        if(width>max) sx*=max/width;
        x-=align*std::min(width,max)*.5;
        auto tint=rgb(c);
        SDL_SetTextureColorMod(art,tint.r,tint.g,tint.b);
        while(!s.empty()) {
            int i=glyph(s);
            SDL_Rect source=i<90?SDL_Rect{296+i%15*33,704+i/15*44,33,44}:
                                 SDL_Rect{(i-90)%24*33,968+(i-90)/24*44,33,44};
            if(i) sprite(source,x-sx,y-19*sy,33*sx,44*sy);
            x+=widths[i]*sx;
        }
        SDL_SetTextureColorMod(art,255,255,255);
        return x;
    }
    void line(double x,double y,double u,double v,Color c,double size=1) {
        auto a=rgb(c);
        SDL_SetRenderDrawColor(r,a.r,a.g,a.b,255);
        int n=std::max(1,int(std::lround(size*scale)));
        auto p=rect(x,y,0,0),q=rect(u,v,0,0);
        for(int i=-n/2;i<n-n/2;++i) {
            int dx=x==u?i:0,dy=x==u?0:i;
            SDL_RenderDrawLine(r,p.x+dx,p.y+dy,q.x+dx,q.y+dy);
        }
    }
    void shape(double x,double y,double dx,double dy,double cut,Color top,Color bottom,Color edge,bool across=false) {
        double a[]{cut,dx-cut,dx,dx,dx-cut,cut,0,0},b[]{0,0,cut,dy-cut,dy,dy,dy-cut,cut};
        SDL_Vertex vertices[8]{};
        constexpr int indices[]{0,1,2,0,2,3,0,3,4,0,4,5,0,5,6,0,6,7};
        for(int i=0;i<8;++i) {
            vertices[i].position={float(ox+(x+a[i])*scale*narrow),float(oy+(y+b[i])*scale)};
            vertices[i].color=rgb((across?a[i]>dx/2:b[i]>dy/2)?bottom:top);
        }
        SDL_RenderGeometry(r,nullptr,vertices,8,indices,18);
        for(int i=0;i<8;i++) line(x+a[i],y+b[i],x+a[(i+1)%8],y+b[(i+1)%8],edge);
    }
    void panel(double x,double y,double dx,double dy) {
        shape(x+2,y+4,dx,dy,8,0x020921,0x020921,0x020921);
        shape(x,y,dx,dy,8,0x0a2c59,0x061432,0x5384b9);
        line(x+10,y,x+dx-10,y,0xa0dfff);
        for(int i:{1,-1}) for(int j:{1,-1}) {
            double a=x+(i<0?dx:0),b=y+(j<0?dy:0);
            line(a+22*i,b,a+8*i,b,cyan,2);
            line(a+8*i,b,a,b+8*j,cyan,2);
            line(a,b+8*j,a,b+16*j,cyan,2);
            box(a+6*i-1,b+6*j-1,2,2,white);
        }
    }
    void jewel(double x,double y) {
        for(int i:{5,4,3}) {
            Color c=i==4?ink:cyan;
            line(x-i,y,x,y-i,c);line(x,y-i,x+i,y,c);
            line(x+i,y,x,y+i,c);line(x,y+i,x-i,y,c);
        }
        box(x-1,y-1,2,2,cyan);
    }
    void tab(double x,double y,Text s,double width) {
        shape(x,y-12,width,24,6,0x0e4060,0x0e4060,cyan);
        jewel(x+14,y);
        text(s,x+26,y,18,white,width-32);
    }
    void select(double x,double y,double width,double height) {
        double top=y-height/2;
        shape(x,top,width,height,6,0x036074,0x12305e,0x3998bf,true);
        line(x+7,top,x,top+7,cyan,2);
        line(x,top+7,x,top+height-7,cyan,2);
        line(x,top+height-7,x+7,top+height,cyan,2);
    }
    void lamp(double x,double y,bool active) {
        sprite({418,active?630:662,32,20},x,y-5,16,10);
    }
    void pill(double x,double y,double width,Text s,bool selected) {
        auto c=selected?cyan:ink;
        shape(x,y-13,width,26,4,c,c,selected?white:0x5180ad);
        text(s,x+width/2,y,17,selected?ink:ice,width-8,1);
    }
    // A new selection lights immediately, independent of the moving bar.
    void hint(double x,double y,Text key,Text label,double width) {
        double d=std::max(16.,measure(key,15)+8);
        shape(x,y-8,d,16,6,0xc6e6ff,0xc6e6ff,0xc6e6ff);
        text(key,x+d/2,y,15,ink,d-4,1);
        text(label,x+d+6,y,17,white,width-d-7);
    }
    void start();
    void options();
    void controls();
    void map(const Atlas&,const ConsoleState&);
    void restore();
    void draw();
};
void Canvas::start() {
    const auto& s=start_strings(m.language);
    const bool ready=m.page==Page::Start,bad=m.page==Page::Rejected;
    const bool previous=bad && !m.cartridge.path.empty();
    const Text edition=m.cartridge.revised?t("EUA / Europa  ·  Rev. A","US / Europe  ·  Rev. A"):
                                           t("EUA / Europa  ·  Original","US / Europe  ·  Original");
    const Text actions[]{s.play,s.select_rom,s.options,s.quit};
    Text note,go,back=previous?t("Voltar","Back"):s.quit;
    if(ready) {
        const Text notes[]{t("Iniciar com o cartucho verificado.","Start with the verified cartridge."),
            t("Escolher outro cartucho.","Choose another cartridge."),
            t("Ajustar regras, imagem e texto.","Change rules, display and text."),
            t("Fechar o aplicativo.","Close the application.")};
        unsigned i=m.start.selected();
        note=notes[i]; go=actions[i];
        if(small) {panel(9,51,170,121);tab(18,51,s.title,83);}
        else {panel(44,149,316,175);tab(58,149,s.title,90);}
        double dy=small?25:38,y=small?78:184;
        select(small?16:57,y+dy*m.start.position(),small?156:289,small?22:30);
        for(unsigned j=0;j<4;j++,y+=dy) {
            if(small || i==j) lamp(small?22:66,y,i==j);
            else {
                constexpr int icons[]{0,3,2,4};
                sprite({468+40*icons[j],648,22,18},69,y-4,11,9);
            }
            text(actions[j],small?43:91,y,small?18:20,i==j?cyan:white,small?125:242);
        }
        if(!small) {
            panel(44,339,316,74);tab(56,339,t("CARTUCHO","CARTRIDGE"),117);
            sprite({298,624,94,74},59,363,47,37);
            text("Phantasy Star II",118,363,20,white,225);
            text(edition,118,383,16,ice,225);
            box(119,397,5,5,cyan);
            text(t("Verificado","Verified"),131,399,15,cyan,206);
        }
    } else {
        Text label="Mega Drive / Genesis";
        if(bad) switch(m.cartridge.problem) {
            case Problem::Brazilian: label=t("Edição brasileira","Brazilian edition"); break;
            case Problem::Japanese: label=t("Edição japonesa","Japanese edition"); break;
            case Problem::Picker: label=t("Falha ao abrir o seletor","File picker unavailable"); break;
            case Problem::Missing: label=t("Arquivo inacessível","File unavailable"); break;
            default: label=t("ROM incompatível","Unsupported ROM");
        }
        Text title=bad?t("ARQUIVO INCOMPATÍVEL","FILE NOT ACCEPTED"):t("PRIMEIRO ACESSO","FIRST LAUNCH");
        Text choose=bad?t("Escolher outro arquivo","Choose another file"):s.select_rom;
        note=bad?t("Nenhum save foi aberto ou alterado.","No saves were opened or changed."):
                 t("O caminho da ROM será lembrado.","The ROM path will be remembered.");
        if(bad && m.cartridge.problem==Problem::Brazilian)
            note=t("Depois, use Opções > Texto para a TecToy.","Then use Options > Text for TecToy.");
        go=t("Escolher","Choose");
        if(small) {
            panel(8,51,304,122);tab(17,51,title,bad?211:167);
            text(label,23,79,19,bad?warning:white,270);
            text(t("Use uma ROM sem compactação.","Use an uncompressed ROM."),23,102,17,ice,270);
            text(t("EUA / Europa, original ou Rev. A.","US / Europe, original or Rev. A."),23,122,17,ice,270);
            select(17,150,286,26);lamp(24,150,true);text(choose,48,150,18,white,247);
        } else {
            panel(44,139,320,242);tab(57,139,title,bad?224:184);
            sprite({298,624,94,74},64,168,69,54);
            text("Phantasy Star II",148,181,25,white,201);
            text(label,148,208,18,bad?warning:ice,202);
            box(62,233,282,1,0x315886);
            text(bad?t("Escolha outro arquivo para jogar.","Choose another file to play."):
                     t("Selecione uma ROM sem compactação.","Select an uncompressed ROM."),63,255,18,white,285);
            text(t("Use a edição americana ou europeia,","Use the US or European release,"),63,278,18,ice,288);
            text(t("original ou Rev. A.","original or Rev. A."),63,299,18,ice,284);
            select(60,345,286,30);lamp(69,345,true);text(choose,94,345,20,white,242);
        }
    }
    if(small) {
        box(0,183,320,41,0x041331);
        text(ready?t("Cartucho verificado","Cartridge verified"):note,10,195,16,ready?cyan:ice,156);
        text(ready?edition:std::string(m.pad?"B  ":"Esc  ")+std::string(back),10,213,16,ice,150);
        text(std::string(m.pad?"A  ":"Enter  ")+std::string(go),309,195,16,white,135,2);
        text(std::string(m.pad?"Y  ":"L  ")+std::string(s.language),309,213,16,cyan,143,2);
    } else {
        box(0,420,796,28,0x020719);box(0,420,796,1,0x315886);
        text(note,44,435,17,ice,312);
        hint(376,435,m.pad?"Y":"L",s.language,163);
        hint(552,435,m.pad?"A":"Enter",ready?t("Abrir","Open"):go,118);
        hint(685,435,m.pad?"B":"Esc",back,97);
    }
}
void Canvas::controls() {
    const Text actions[]{t("Cima","Up"),t("Baixo","Down"),t("Esquerda","Left"),t("Direita","Right"),
        t("Botão A","Button A"),t("Botão B","Button B"),t("Botão C","Button C"),"Start",
        t("Abrir opções","Open options"),t("Velocidade","Speed"),t("Abrir mapa","Open map"),
        t("Trocar interface","Switch interface"),t("Ver bolsas","View bags"),t("Trocar visão 3D","Switch 3D view"),t("Restaurar padrões","Restore defaults"),t("Aplicar alterações","Apply changes"),t("Movimento","Movement")};
    const Text pads[]{"A","B","X","Y","Back","Guide","Start","L3","R3","LB","RB",
        t("Direcional cima","D-pad up"),t("Direcional baixo","D-pad down"),
        t("Direcional esq.","D-pad left"),t("Direcional dir.","D-pad right")};
    const auto name=[&](bool pad,int code)->std::string {
        if(pad) return std::string(pads[code]);
        switch(code) {
            case SDL_SCANCODE_UP:return std::string(actions[0]);
            case SDL_SCANCODE_DOWN:return std::string(actions[1]);
            case SDL_SCANCODE_LEFT:return std::string(actions[2]);
            case SDL_SCANCODE_RIGHT:return std::string(actions[3]);
            case SDL_SCANCODE_RETURN:return "Enter";
            case SDL_SCANCODE_LSHIFT:return std::string(t("Shift esq.","Left Shift"));
            case SDL_SCANCODE_RSHIFT:return std::string(t("Shift dir.","Right Shift"));
            case SDL_SCANCODE_SPACE:return std::string(t("Espaço","Space"));
        }
        const auto scan=SDL_Scancode(code);
        std::string label=SDL_GetKeyName(SDL_GetKeyFromScancode(scan));
        // The atlas only covers Latin-1. Fall back to physical key names.
        if(label.empty() || std::any_of(label.begin(),label.end(),[](unsigned char c){return c<32 || c>=127;}))
            label=SDL_GetScancodeName(scan);
        return label.empty()?"#"+std::to_string(code):label;
    };
    const bool list=m.page==Page::Categories,pad=m.editing_pad;
    const auto& map=m.edited.device(pad);
    const unsigned row=m.action(m.row.selected());
    const double mid=small?160:482, left=small?14:214, right=2*mid-left;
    const auto enter=m.pad?"A":"Enter",esc=m.pad?"B":"Esc";
    const auto device=pad?t("Controle","Gamepad"):t("Teclado","Keyboard");
    std::string help;
    Text detail=t("Voltar descarta as alterações nos dois dispositivos.","Back discards changes on both devices.");
    Text command=t("Alterar","Change");
    if(list) {
        command=t("Abrir","Open");
        help=std::string(actions[8])+"   "+name(false,m.bindings.keyboard[8])+"  /  "+name(true,m.bindings.controller[8]);
        detail=t("A navegação nos menus continua igual.","Menu navigation stays the same.");
        if(!small) {
            text(actions[8],mid,92,25,white,460,1);
            for(bool p:{false,true}) {
                const int x=p?610:354;
                text(p?t("Controle","Gamepad"):t("Teclado","Keyboard"),x,146,20,ice,230,1);
                pill(x-96,185,192,name(p,m.bindings.device(p)[8]),true);
            }
            text(t("Disponível durante a exploração livre.","Available during free exploration."),mid,252,19,ice,492,1);
        }
    } else if(m.conflict) {
        const unsigned other=*m.conflict;
        text(t("Trocar comandos?","Swap bindings?"),mid,small?44:86,23,white,270,1);
        for(unsigned i:{row,other}) {
            const auto y=(small?77:141)+(i==row?0:small?25:39);
            text(actions[i],left+14,y,19,white,small?114:204);
            text(name(pad,map[i])+"  >  "+name(pad,map[i==row?other:row]),right-14,y,18,cyan,small?142:274,2);
        }
        pill(mid-126,small?143:253,120,t("Cancelar","Cancel"),!m.dialog.selected());
        pill(mid+6,small?143:253,120,t("Trocar","Swap"),m.dialog.selected());
        help=t("Esse comando já está em uso.","That input is already in use.");
        command=t("Confirmar","Confirm");
        detail=t("A troca só vale depois de aplicar.","Apply changes to keep the swap.");
    } else if(m.capture_time) {
        text(actions[row],mid,small?53:91,24,white,254,1);
        text(m.wait_for_pad_release?t("Solte para começar","Release to start"):
             pad?t("Pressione um botão","Press a button"):t("Pressione uma tecla","Press a key"),
             mid,small?88:161,23,cyan,274,1);
        text(std::to_string(int(std::ceil(m.capture_time)))+" s",mid,small?125:223,22,ice,100,1);
        text(m.reserved?t("Entrada indisponível. Tente outra.","Unavailable input. Try another."):
             t("Aguarde para cancelar.","Wait to cancel."),left,small?190:355,17,m.reserved?warning:ice,290);
        hint(left,small?211:393,"Esc",t("Cancelar","Cancel"),146);
        return;
    } else {
        const unsigned visible=small?5:10;
        const auto position=m.row.selected();
        const unsigned first=std::clamp(int(position)-int(visible/2),0,int(m.control_count()-visible));
        if(small) text("<   "+std::string(device)+"   >",mid,39,18,cyan,200,1);
        for(unsigned j=first;j<first+visible;++j) {
            const auto i=m.action(j);
            const int y=(small?63:62)+(j-first)*(small?23:26);
            bool active=j==position;
            if(active) {select(left,y,right-left,small?22:25);lamp(left+5,y,true);}
            text(actions[i],left+24,y,small?17:18,active?cyan:white,
                 i<BindingCount || i==Menu::Movement?(small?112:166):260);
            if(i==Menu::Movement) {
                text(m.expanded?t("- Recolher","- Collapse"):t("+ Direções","+ Directions"),
                     small?right-8:469,y,17,ice,116,small?2:1);
                if(!small) text(t("Direcional + analógico esq.","D-pad + left stick"),636,y,17,ice,208,1);
            } else if(i<BindingCount) {
                for(bool p:{false,true}) {
                    if(small && p!=pad) continue;
                    const auto code=m.edited.device(p)[i];
                    const auto label=name(p,code);
                    if(small) text(label,right-8,y,17,active?cyan:white,132,2);
                    else {
                        int x=p?540:409,w=p?198:123;
                        bool chosen=active && p==pad;
                        shape(x,y-11,w,22,4,chosen?cyan:ink,chosen?cyan:ink,chosen?white:0x5180ad);
                        text(label,x+w*.5,y,17,chosen?ink:ice,w-8,1);
                    }
                }
            }
        }
        if(row==Menu::Movement) command=m.expanded?t("Recolher","Collapse"):t("Abrir","Open");
        if(row==Menu::ApplyDevice) command=t("Aplicar","Apply");
        if(row==Menu::RestoreDevice) command=t("Restaurar","Restore");
        help=row==WindowsKey?t("Alterna a interface durante o jogo.","Switch game windows during play."):
             row==ViewKey?t("Alterna o 3D da cena que está na tela.","Switch the scene on screen to 3D and back."):
             row==BagsKey?t("Na interface nova, consulte as bolsas.","Inspect bags in Enhanced."):
             row==9?t("Um toque alterna entre 1×, 2× e 4×.","Press once to cycle through 1×, 2× and 4×."):
             row==Menu::Movement?t("O analógico esquerdo também move o grupo.","The left stick also moves the party."):
             row==Menu::ApplyDevice?t("Salvar teclado e controle.","Save keyboard and gamepad."):
             row==Menu::RestoreDevice?t("Restaurar apenas este dispositivo.","Restore just this device."):
             pad && !m.connected?t("Conecte um controle para alterar.","Connect a gamepad to edit."):
             t("Use < > para trocar de dispositivo.","Use < > to switch devices.");
    }
    text(help,left,small?190:353,small?16:18,white,right-left);
    if(!small) text(detail,left,375,16,ice,520);
    hint(left,small?211:395,enter,command,142);
    hint(small?172:410,small?211:395,esc,t("Voltar","Back"),118);
}

void Canvas::options() {
    const bool video=m.video(),categories=m.page==Page::Categories;
    const bool edition=m.page==Page::Text || (categories && m.category.selected()==4);
    const bool controls_page=m.page==Page::Controls || (categories && m.category.selected()==3);
    const unsigned section=m.section();
    const Text headings[]{t("JOGABILIDADE","GAMEPLAY"),t("IMAGEM E SOM","PICTURE AND SOUND"),t("INTERFACE E 3D","WINDOWS AND 3D"),t("CONTROLES","CONTROLS"),t("TEXTO","TEXT")};
    const Text labels[]{t("Jogabilidade","Gameplay"),t("Imagem e som","Picture and sound"),t("Interface e 3D","Windows and 3D"),t("Controles","Controls"),t("Texto","Text")};
    const Text names[]{t("Velocidade","Speed"),t("Encontros","Encounters"),t("Experiência","Experience"),
        t("Mesetas","Meseta"),t("Mapa da dungeon","Dungeon map"),
        t("Restaurar regras originais","Restore original rules")};
    const Text descriptions[]{
        t("Acelera o jogo e mantém o ritmo da música.","Speed up play while keeping the music at normal tempo."),
        t("Afeta só os encontros aleatórios.","Affects random encounters only."),
        t("Multiplica a experiência nas próximas vitórias.","Multiply experience earned in future victories."),
        t("Multiplica as mesetas nas próximas vitórias.","Multiply meseta earned in future victories."),
        t("Consulte o mapa dos caminhos explorados.","View the map of explored routes."),
        t("Mantém o mapa e os ganhos anteriores.","Keep the map and previous earnings.")};
    const Text rates[]{t("Off","Off"),"25%","50%","100%","200%"};
    const Text toggles[]{t("Desligado","Off"),t("Ligado","On")};
    const Text gains[]{"1×","2×","4×"};
    const Text modes[]{t("Janela","Windowed"),t("Tela cheia","Fullscreen")};
    const Text change=t("Mudar","Change"),apply=t("Aplicar","Apply"),back=t("Voltar","Back");
    const Text enter=m.pad?"A":"Enter",esc=m.pad?"B":"Esc";
    const unsigned pending=edition?unsigned(m.draft_edition!=m.edition):video?m.video_changes():
                           m.differences(m.applied);
    auto shortcut=[&](unsigned index) {
        const auto key=SDL_GetScancodeName(SDL_Scancode(m.bindings.keyboard[index]));
        auto code=m.bindings.controller[index];
        const char* button=code==SDL_CONTROLLER_BUTTON_LEFTSHOULDER?"LB / L1":
                           code==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER?"RB / R1":
                           code==SDL_CONTROLLER_BUTTON_LEFTSTICK?"L3":
                           code==SDL_CONTROLLER_BUTTON_RIGHTSTICK?"R3":
                           SDL_GameControllerGetStringForButton(SDL_GameControllerButton(code));
        return std::string(*key?key:"?")+"  /  "+(button?button:"?");
    };
    std::string badge;
    if(controls_page) {
        badge=categories?t("Teclado e controle","Keyboard and gamepad"):
              m.editing_pad?t("< Controle >","< Gamepad >"):t("< Teclado >","< Keyboard >");
        if(m.bindings!=m.edited) badge+=" *";
    }
    else if(pending) badge=std::to_string(pending)+std::string(pending==1?t(" alteração pendente"," pending change"):
                                                                    t(" alterações pendentes"," pending changes"));
    else if(edition) badge=m.edition==Edition::NewPortuguese?"PT-BR · JP":m.edition==Edition::TecToy?"TecToy":"US / Europe";
    else if(video) badge=section==1?std::string("Alt + Enter"):shortcut(m.row.selected()?ViewKey:WindowsKey);
    else badge=shortcut(m.row.selected()==4?10:9);
    if(small) {
        panel(5,15,310,159);
        tab(13,15,categories?t("OPÇÕES","OPTIONS"):headings[section],113);
        shape(134,6,172,22,4,ink,ink,0x315886);
        text(badge,298,17,16,cyan,155,2);
    } else {
        panel(28,32,154,380);tab(40,32,t("OPÇÕES","OPTIONS"),104);
        panel(197,32,571,287);tab(210,32,headings[section],160);
        panel(197,333,571,79);
        shape(528,19,223,26,4,ink,ink,0x7591b4);jewel(542,32);
        text(badge,555,32,17,cyan,186);
        sprite({0,616,288,232},33,292,144,116);
    }
    if(!small || categories) {
        select(small?13:40,(small?42:64)+m.category.position()*(small?23:39),small?294:128,small?22:28);
        for(unsigned j=0;j<5;j++) {
            double y=(small?42:64)+j*(small?23:39);
            if(categories || j>=2) lamp(small?23:47,y,j==m.category.selected());
            else sprite({468+40*int(j),648,22,18},51,y-4,11,9);
            text(labels[j],small?49:72,y,20,j==m.category.selected()?white:ice,89);
        }
    }
    if(controls_page) {controls();return;}
    Text help,detail;
    std::string context;
    unsigned row=m.row.selected();
    const bool restoring=!video && !edition && row==5;
    if(categories) {
        help=edition?t("Escolha o idioma do jogo.","Choose the game language."):section==1?t("Tela, tamanho, CRT, volume e flashes.","Screen, size, CRT, volume and flashes."):
                   section==2?t("Janelas do jogo e visões em 3D.","Game windows and 3D views."):
                   t("Velocidade, encontros, ganhos e exploração.","Speed, encounters, rewards and exploration.");
        detail=m.paused?t("Voltar retoma a partida.","Back resumes play."):t("Voltar retorna ao início.","Back returns to the launcher.");
    }
    if(edition && (!small || !categories)) {
        const double x=small?160:481;
        text(t("Texto do jogo","Game text"),x,small?49:78,22,white,276,1);
        if(!categories) select(small?13:224,small?89:130,small?294:515,36);
        text("<",small?21:243,small?89:130,21,cyan,20);
        text(">",small?286:700,small?89:130,21,cyan,20);
        const bool pack=m.draft_edition==Edition::NewPortuguese;
        const bool toy=m.draft_edition==Edition::TecToy;
        text(pack?t("Português · Do japonês","PT-BR · From Japanese"):
             toy?t("Português do Brasil · TecToy","Brazilian Portuguese · TecToy"):
                           t("Inglês · Original","English · Original"),
             x,small?89:130,small?18:22,white,small?243:424,1);
        text(t("O idioma do aplicativo é independente.","App language is independent."),
             x,small?139:192,small?16:19,ice,small?284:493,1);
        if(!small) text(t("O jogo continua usando o cartucho dos EUA / Europa.",
                          "The game still runs on the US / Europe cartridge."),x,225,17,ice,500,1);
        if(!categories) {
            help=pack?t("Usa o pacote local .psiitext.","Uses a local .psiitext pack."):
                 toy?t("Requer a ROM brasileira da TecToy.","Requires the Brazilian TecToy ROM."):
                     t("Texto original em inglês.","Original English text.");
            detail=pack?t("Não precisa de outra ROM.","No second cartridge is needed."):
                   toy?t("Use a sua cópia original, sem modificações.","Use your original, unmodified copy."):
                       t("Usa apenas a ROM dos EUA / Europa.","Only the US / Europe ROM is needed.");
        }
    } else if(video && (!small || !categories)) {
        const bool scenes=section==2;
        struct Row {Text title,help,detail;std::vector<Text> list;unsigned choice,saved;};
        const Text sizes[]{t("Exata","Exact"),t("Ajustada","Fit"),"TV 4:3"},tubes[]{t("Desligado","Off"),"Monitor","TV"};
        const std::vector<Text> views{t("Original","Original"),"3D"};
        const Text shapes[]{t("Pixels inteiros e iguais, com bordas.","Whole, equal pixels, with borders."),
                            t("Usa toda a altura ou a largura da tela.","Uses the full height or width of the screen."),
                            t("Pixels mais estreitos, como na televisão.","Narrower pixels, as on a television.")};
        const Text glass[]{t("Pixels nítidos, sem efeito.","Sharp pixels, no effect."),
                           t("Linhas finas e cores nítidas.","Fine lines and crisp colors."),
                           t("Cores suaves e pontos de fósforo.","Soft colors and phosphor dots.")};
        const Row rows[]{
            {t("Modo de exibição","Display mode"),t("Alt + Enter alterna durante o jogo.","Alt + Enter toggles fullscreen during play."),
             t("A imagem do jogo permanece em 320 × 224 pixels.","The game picture stays at 320 × 224 pixels."),{modes[0],modes[1]},m.preview,m.fullscreen},
            {t("Tamanho da imagem","Picture size"),shapes[unsigned(m.preview_size)],
             t("Nada da imagem é cortado.","No part of the picture is cut."),{sizes[0],sizes[1],sizes[2]},unsigned(m.preview_size),unsigned(m.size)},
            {t("Efeito CRT","CRT effect"),glass[unsigned(m.preview_tube)],
             t("A interface nova e os menus continuam nítidos.","Enhanced windows and menus stay sharp."),{tubes[0],tubes[1],tubes[2]},unsigned(m.preview_tube),unsigned(m.tube)},
            {t("Volume","Volume"),t("Muda a música e os efeitos do jogo.","Changes the game's music and effects."),
             t("O volume do Windows não muda.","The Windows volume stays the same."),{},m.preview_volume,m.volume},
            {t("Reduzir flashes","Reduce flashes"),t("Suaviza golpes e pisos perigosos.","Soften hits and hazardous floors."),
             t("O dano, o som e o ritmo continuam iguais.","Damage, sound and timing stay the same."),{toggles[0],toggles[1]},m.preview_flashes,m.reduce_flashes},
            {t("Interface do jogo","Game windows"),t("Troque sem sair da janela atual.","Switch in place while playing."),
             t("Veja os atalhos em Controles.","See shortcuts under Controls."),{t("Original","Original"),t("Nova","Enhanced")},m.preview_enhanced,m.enhanced},
            {t("Visão das batalhas","Battle view"),t("As batalhas originais, vistas em 3D.","The original battles, seen in 3D."),
             t("Regras, ritmo e som não mudam.","Rules, pace and sound do not change."),views,m.preview_battle,m.battle_3d},
            {t("Visão da exploração","Exploration view"),t("Canos, paredes e máquinas ganham volume.","Pipes, walls and machines gain depth."),
             t("O chão e o grupo ficam no mesmo lugar.","The ground and the party stay in place."),views,m.preview_field,m.field_3d},
            {t("Qualidade do 3D","3D quality"),t("Leve pede menos da placa de vídeo.","Light asks less of the graphics card."),
             t("Sem reflexos, brilho e bordas suaves.","No reflections, glow or smooth edges."),{t("Alta","High"),t("Leve","Light")},m.preview_light,m.battle_light}};
        const auto page=scenes?std::span(rows).subspan(5):std::span(rows).first(5);
        const int top=small?44:64,step=small?25:31;
        if(!categories) {
            help=page[row].help;
            detail=page[row].detail;
            select(small?12:210,top+step*m.row.position(),small?296:544,small?21:28);
        }
        for(unsigned j=0;j<page.size();++j) {
            const auto& q=page[j];
            const bool active=!categories && j==row,changed=q.choice!=q.saved;
            const double y=top+step*int(j);
            lamp(small?19:219,y,active);
            auto end=text(q.title,small?42:241,y,small?18:20,active?cyan:white,small?142:166);
            if(changed) jewel(end+10,y);
            const auto percent=std::to_string(q.choice)+"%";
            if(small) {
                if(active) {text("<",201,y,18,white,12);text(">",293,y,18,white,12);}
                text(q.list.empty()?Text(percent):q.list[q.choice],252,y,18,active?cyan:white,77,1);
            } else if(q.list.empty()) {
                for(unsigned k=0;k<10;++k) {
                    const double x=432+24.5*k,tall=6+1.4*k;
                    box(x,y+10-tall,20,tall,10*k<q.choice?cyan:0x173a62);
                    if(changed && 10*(k+1)==q.saved) box(x,y+11,20,2,white);
                }
                text(percent,741,y,19,active?cyan:white,56,2);
            } else {
                const int n=int(q.list.size()),width=315/n;
                for(int k=0;k<n;++k) {
                    const int x=428+k*width;
                    pill(x,y,width-4,q.list[k],int(q.choice)==k);
                    if(changed && k==int(q.saved)) line(x+4,y+11,x+width-8,y+11,white,2);
                }
            }
        }
        if(!small) {
            shape(236,226,150,86,6,0x16263d,0x16263d,0x6395c0);
            box(241,231,140,76,0x030619);
            const double tall=m.preview?74:63,wide=tall*320/224*(m.preview_size==PictureSize::Television?32/35.:1);
            auto preview=rect(311-wide/2,269-tall/2,wide,tall);
            if(game) SDL_RenderCopy(r,game,nullptr,&preview);
            else {
                SDL_Rect sky{110,0,640,448};
                SDL_RenderCopy(r,art,&sky,&preview);
            }
            const bool battles=!categories && scenes && row==1,depth=!categories && scenes && row>0;
            text(depth?"3D":t("PRÉVIA","PREVIEW"),412,250,17,cyan,276);
            text(battles?t("A cena ocupa a janela inteira.","The scene fills the whole window."):
                 depth?t("Dungeons, com luz e sombra.","Dungeons, with light and shadow."):
                 !scenes && !categories && row==2?t("O efeito aparece ao voltar ao jogo.","The effect shows when you return to play."):
                         t("Imagem inteira, sem cortes.","The full picture, nothing cut."),412,275,19,ice,316);
        }
    } else if(!video && (!small || !categories)) {
        const int top=small?42:68,step=small?22:42;
        if(!categories && m.page!=Page::Restore)
            select(small?12:209,top+step*m.row.position(),small?296:545,small?19:33);
        for(unsigned j=0;j<6;++j) {
            bool active=!categories && row==j;
            const int y=top+j*step;
            lamp(small?19:217,y,active);
            text(names[j],small?40:241,y,small?16:19,active?cyan:white,j==5?245:small?148:165);
            if(j==5) {text("F5",small?296:736,y,16,ice,44,2);break;}
            const Text* list=j==1?rates:j==4?toggles:gains;
            unsigned n=j==1?5:j==4?2:3;
            unsigned selected=j==0?m.draft_speed/2:j==4?m.draft_mapping:m.choice(j-1);
            if(small) {
                text(list[selected],247,y,16,active?cyan:white,84,1);
                if(active) {text("<",194,y,16,white,12);text(">",294,y,16,white,12);}
            } else {
                int width=315/n;
                for(unsigned k=0;k<n;++k) pill(428+k*width,y,width-4,list[k],k==selected);
            }
        }
        if(!categories) {
            help=descriptions[row];
            if(row==0 || row==4) {
                context=std::string(row?t("Abrir mapa","Open map"):t("Velocidade","Speed"))+"    "+shortcut(row?10:9);
                detail=context;
            } else detail=t("Voltar descarta as alterações.","Back discards changes.");
        }
    }
    if(small) {
        text(help,13,190,16,ice,295);
        hint(13,211,enter,categories?t("Abrir","Open"):restoring?t("Escolher","Select"):apply,118);
        hint(139,211,esc,back,94);
        if(!categories && !restoring) text(t("< > Mudar","< > Change"),307,211,15,cyan,77,2);
    } else {
        text(help,215,353,18,white,532);text(detail,215,375,16,ice,530);
        if(!categories && !restoring) hint(385,395,"< >",change,108);
        hint(504,395,enter,categories?t("Abrir","Open"):restoring?t("Escolher","Select"):apply,124);
        hint(639,395,esc,back,113);
    }
    if(m.page==Page::Restore) restore();
}
void Canvas::restore() {
    fill({0,0,w,h},0x010a20,202);
    const Text title=t("REGRAS ORIGINAIS","ORIGINAL RULES");
    const Text ask=t("Restaurar as regras do cartucho?","Restore the cartridge rules?");
    const Text detail=t("Inclui velocidade, encontros e recompensas.","Includes speed, encounters and rewards.");
    const Text keep=t("Só muda ao aplicar. Níveis e ganhos são mantidos.","Apply to confirm. You keep your levels and earnings.");
    if(small) {
        panel(6,40,308,153);tab(18,40,title,190);
        text(ask,20,71,20,white,282);text(detail,20,99,16,cyan,280);
        text(keep,20,123,16,ice,280);
    } else {
        panel(157,124,482,193);tab(170,124,title,189);
        text(ask,182,163,25,white,430);text(detail,182,200,20,cyan,427);
        text(keep,182,226,18,ice,428);box(180,249,435,1,0x315886);
    }
    double x=small?16:180,dx=small?146:207,y=small?163:280;
    select(x+dx*m.dialog.position(),y,small?138:183,30);
    for(unsigned i=0;i<2;++i,x+=dx) {
        lamp(x+9,y,m.dialog.selected()==i);
        text(i?t("Restaurar","Restore"):t("Cancelar","Cancel"),x+34,y,small?18:20,white,small?100:142);
    }
}

void Canvas::map(const Atlas& view,const ConsoleState& state) {
    SDL_GetRendererOutputSize(r,&w,&h);
    if(w<=0 || h<=0) return;
    SDL_SetRenderDrawColor(r,2,6,21,255);
    SDL_RenderClear(r);
    scale=std::min(w/796.,h/448.);
    small=scale<.8;
    const double width=small?400:796,height=small?280:448;
    scale=std::min(w/width,h/height);
    ox=(w-width*scale)/2;oy=(h-height*scale)/2;
    sprite({0,0,796,448},0,0,width,height);
    fill({0,0,w,h},0x030721,202);
    const double side=small?270:538,sz=small?14:18;
    const double left=small?14:32,top=small?38:56,bottom=height-(small?90:123);
    const double right=side-left;
    const double cx=(left+right)/2,cy=(top+bottom)/2;
    auto floor=[&](unsigned a){
        auto it=std::find(view.floors.begin(),view.floors.end(),a);
        return std::string(t("Andar ","Floor "))+std::to_string(1+(it-view.floors.begin()));
    };
    panel(left/2,top-21,side-left,height-top-(small?42:60));
    tab(left+2,top-21,t("MAPA","MAP"),small?70:94);
    shape(right-(small?120:170),top-32,small?123:173,23,5,ink,ink,0x6395c0);
    text(floor(view.cursor.area),right-49,top-20,sz,cyan,small?91:154,2);
    text(std::to_string(view.zoom)+"x",right-5,top-20,sz,ice,41,2);
    auto frame=rect(left,top,right-left,bottom-top);
    SDL_RenderSetClipRect(r,&frame);
    fill(frame,0x030f25);
    double cell=(small?9:15)*view.zoom;
    auto xy=[&](Square p){return std::pair{cx+(int(p.x)-int(view.cursor.x))*cell,
                                         cy+(int(p.y)-int(view.cursor.y))*cell};};
    auto shown=[&](Square p){auto [x,y]=xy(p);return p.area==view.cursor.area &&
        x>=left-cell && x<=right+cell && y>=top-cell && y<=bottom+cell;};
    for(double x=cx-std::ceil(cx/cell)*cell;x<right;x+=cell) line(x,top,x,bottom,0x102947);
    for(double y=cy-std::ceil(cy/cell)*cell;y<bottom;y+=cell) line(left,y,right,y,0x102947);
    // Adjacent fills share a rounded edge, even at fractional window scales.
    // A missing step or the end of sight is never evidence of a wall.
    for(auto [p,borders]:view.visible) if(shown(p)) {
        auto [x,y]=xy(p);
        box(x-cell/2,y-cell/2,cell,cell,0x1c567f);
    }
    for(auto [p,borders]:view.visible) if(borders && shown(p)) {
        auto [x,y]=xy(p);
        double l=x-cell/2,rgt=x+cell/2,t=y-cell/2,b=y+cell/2;
        constexpr Color wall=0x96d9ff;
        if(borders&North) line(l,t,rgt,t,wall,2);
        if(borders&South) line(l,b,rgt,b,wall,2);
        if(borders&West) line(l,t,l,b,wall,2);
        if(borders&East) line(rgt,t,rgt,b,wall,2);
    }
    auto segment=[&](Square p,Square q,bool route) {
        if(!shown(p) || p.area!=q.area) return;
        auto [x,y]=xy(p);auto [u,v]=xy(q);
        if(std::abs(x-u)+std::abs(y-v)!=cell) return;
        if(!route) {
            box((x+u)/2-1.5,(y+v)/2-1.5,3,3,0xe3bcff);
            if(cell>=24) box(x-1.5,y-1.5,3,3,0xe3bcff);
            return;
        }
        line(x,y,u,v,cyan,small?2:3);
        auto dx=(u-x)/cell,dy=(v-y)/cell;
        for(int k:{-1,1}) line(u-dx*cell*.32,v-dy*cell*.32,u-dx*cell*.6+k*dy*cell*.22,
                               v-dy*cell*.6+k*dx*cell*.22,cyan,2);
    };
    if(view.mode==Atlas::History) {
        for(size_t i=view.book.trail.size();i>1;--i) {
            auto v=view.book.trail[i-1];
            if(v.via==Arrival::Entry || v.via==Arrival::Break) break;
            if(v.via==Arrival::Walk) segment(view.book.trail[i-2].at,v.at,false);
        }
    }
    auto& route=view.route.steps;
    if(view.mode==Atlas::Return)
        for(size_t i=1;i<route.size();++i) segment(route[i-1],route[i],true);
    const double rad=std::min(cell*.48,11.);
    auto sign=[&](Square p,Text label,Color color){
        if(!shown(p)) return;
        auto [x,y]=xy(p);
        shape(x-rad,y-rad,2*rad,2*rad,rad*.3,ink,ink,color);
        text(label,x,y,rad*1.9,color,1.8*rad,1);
    };
    if(view.entrance) sign(*view.entrance,"E",ice);
    for(auto q:view.harm) sign(q,"!",warning);
    for(auto c:view.book.chests) sign(c.at,state.byte(0xc780+c.number)&127?"-":"+",white);
    for(auto q:view.book.marks) sign(q,"*",0xe3bcff);
    std::optional<Square> other;
    bool falling=false;
    std::map<std::pair<Square,Square>,std::string> passages;
    for(auto* list:{&view.links,&view.falls}) for(auto [a,b]:*list) {
        const bool down=list==&view.falls;
        if(a.area!=view.cursor.area && b.area!=view.cursor.area) continue;
        auto& name=passages[std::minmax(a,b)];
        if(name.empty()) name=std::string(1,char('A'+(passages.size()-1)%26));
        sign(a,down?"v":name,down?warning:cyan);
        sign(b,down?"v":name,down?warning:cyan);
        if(a==view.cursor || b==view.cursor) {other=a==view.cursor?b:a;falling=down;}
    }
    if(shown(view.here)) {
        auto [x,y]=xy(view.here);
        if(std::find(view.book.marks.begin(),view.book.marks.end(),view.here)!=view.book.marks.end())
            line(x-rad,y+rad,x+rad,y+rad,0xe3bcff,3);
        for(int i=0;i<=int(rad*1.6);++i)
            line(x-i*.5,y-rad+i,x+i*.5,y-rad+i,cyan);
    }
    for(int a:{-1,1}) for(int b:{-1,1}) {
        double d=rad+3;
        line(cx+a*d,cy+b*d,cx+a*d,cy+b*d*.5,white,2);
        line(cx+a*d,cy+b*d,cx+a*d*.5,cy+b*d,white,2);
    }
    SDL_RenderSetClipRect(r,nullptr);
    const bool back=view.mode==Atlas::Return;
    std::string label=std::string(t("Exploração","Exploration"));
    if(view.mode==Atlas::History) label=t("Histórico de passos","Travel history");
    if(back) {
        if(route.empty()) label=t("Sem rota conhecida até a entrada","No known route to the entrance");
        else if(view.route.damage) label=std::string(t("Atenção! Pisos de dano: ","Warning! Damaging steps: "))+std::to_string(view.route.damage);
        else label=t("Volta à entrada","Return to entrance");
        if(!other) for(size_t i=1;i<route.size();++i)
            if(route[i-1].area==view.cursor.area && route[i].area!=view.cursor.area) {
                other=route[i];falling=std::find(view.falls.begin(),view.falls.end(),std::pair{route[i-1],route[i]})!=view.falls.end();break;
            }
    }
    if(view.mode==Atlas::Overview && view.visible.contains(view.cursor) && !view.ground.contains(view.cursor))
        label=t("Piso à vista - passe aqui para marcar","In sight - walk here to mark");
    if(view.mode==Atlas::Overview && view.ground.contains(view.cursor)) {
        if(std::find(view.book.marks.begin(),view.book.marks.end(),view.cursor)!=view.book.marks.end())
            label=t("Sua marca - Remover","Your mark - Remove");
        else label=t("Caminho conhecido","Known path");
    }
    text(label,left,bottom+(small?14:23),sz,back && (route.empty() || view.route.damage)?warning:cyan,right-left);
    const double sx=side+7,sw=width-side-left/2-7,sy=top-21,sh=small?86:149;
    panel(sx,sy,sw,sh);
    text(falling?t("Queda","Drop"):other?t("Conexão","Connection"):t("Sua posição","Your position"),
         sx+sw/2,sy+14,sz,falling?warning:ice,sw-10,1);
    auto focus=other.value_or(view.here);
    double mx=sx+sw/2,my=sy+sh*.5;
    auto mini=rect(sx+7,sy+26,sw-14,sh-50);
    SDL_RenderSetClipRect(r,&mini);fill(mini,0x030f25);
    for(auto [p,borders]:view.visible) if(p.area==focus.area) {
        double n=small?4:8;
        box(mx+(int(p.x)-int(focus.x))*n-n/2,my+(int(p.y)-int(focus.y))*n-n/2,n,n,0x3574a0);
    }
    jewel(mx,my);
    SDL_RenderSetClipRect(r,nullptr);
    text(floor(focus.area),mx,sy+sh-12,sz,cyan,sw-6,1);
    double ly=sy+sh+9;
    panel(sx,ly,sw,height-ly-(small?63:81));
    Text names[]{t("Grupo","Party"),t("Entrada","Entrance"),t("Passagem","Passage"),t("Só descida","Drop only"),
                 t("Perigo","Hazard"),t("Baú fechado","Closed chest"),t("Baú aberto","Open chest"),t("Marca","Marker")};
    Text symbols[]{"^","E","A","v","!","+","-","*"};
    for(int i=0;i<8;++i) {
        double y=ly+(small?11:16)+i*(small?12.3:21);
        text(symbols[i],sx+sw*.14,y,sz,i==3||i==4?warning:cyan,14,1);
        text(names[i],sx+sw*.25,y,sz,white,sw*.7);
    }
    double fy=height-(small?53:69);
    panel(left/2,fy,width-left,small?47:58);
    Text keys[]{"Q E","- +","Enter","H","R","Esc"};
    Text padKeys[]{"LB RB","Y","A","X","Start","B"};
    Text labels[]{t("Andar","Floor"),"Zoom",t("Marcar","Mark"),t("Histórico","History"),t("Volta","Route"),t("Fechar","Close")};
    for(int i=0;i<6;++i) {
        double step=(width-left*2)/(small?3:6);
        hint(left+(i%(small?3:6))*step,fy+(small?14+(i/3)*20:29),m.pad?padKeys[i]:keys[i],labels[i],step-3);
    }
}

void Canvas::draw() {
    SDL_GetRendererOutputSize(r,&w,&h);
    if(w<=0 || h<=0) return;
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r,2,6,21,255);
    SDL_RenderClear(r);
    scale=std::min(w/796.,h/448.);
    // Below nine output pixels for help capitals use one column.
    small=scale*16*.6<9;
    if(small) scale=std::min(w/320.,h/224.);
    ox=(w-(small?320:796)*scale)*.5;
    oy=(h-(small?224:448)*scale)*.5;
    if(game) {
        const auto dest=picture_area(w,h,m.preview_size);
        SDL_RenderCopy(r,game,nullptr,&dest);
    } else {
        if(small) sprite({132,0,640,448},0,0,320,224);
        else sprite({0,0,796,448},0,0,796,448);
    }
    if(m.page==Page::Start || m.page==Page::Setup || m.page==Page::Rejected) {
        if(small) {
            fill(rect(0,0,320,224),0x020717,56);
            sprite({0,448,740,131},8,3,177,31);
        } else sprite({0,448,763,168},39,28,381.5,84);
        ox+=m.slide*scale*(small?.3:1);
        start();
    } else {
        fill({0,0,w,h},0x050926,182);
        ox+=m.slide*scale*(small?.3:1);
        options();
    }
}
} // namespace

Artwork::Artwork(SDL_Renderer* renderer) {
    auto* surface=SDL_LoadBMP_RW(SDL_RWFromConstMem(atlas,sizeof atlas),1);
    if(!surface) throw std::runtime_error(SDL_GetError());
    sheet=SDL_CreateTextureFromSurface(renderer,surface);
    SDL_FreeSurface(surface);
    if(!sheet) throw std::runtime_error(SDL_GetError());
    SDL_SetTextureBlendMode(sheet,SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(sheet,SDL_ScaleModeLinear);
}
void Artwork::map(SDL_Renderer* r,const Menu& menu,const Atlas& view,const ConsoleState& s) const {
    Canvas{r,sheet,menu,nullptr}.map(view,s);
}
double window_width(std::string_view s,double size) {return measure(s,size);}

void Artwork::windows(SDL_Renderer* r,SDL_Texture* game,SDL_Rect dest,std::span<const WindowDraw> draws) const {
    if(draws.empty()) return;
    SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND);
    const Menu menu{};
    Canvas c{r,sheet,menu,game};
    c.scale=dest.h/224.;
    c.narrow=dest.w/320./c.scale;
    // The game picture may come enlarged.
    int tw=320,th=224;
    if(game) SDL_QueryTexture(game,nullptr,nullptr,&tw,&th);
    c.ox=dest.x;
    c.oy=dest.y;
    for(auto& d:draws) {
        using enum WindowDraw::Kind;
        const double x=d.x,y=d.y,w=d.w,h=d.h;
        switch(d.kind) {
        case Dim: c.fill(c.rect(x,y,w,h),0,Uint8(d.color));break;
        case Shade: c.fill(c.rect(x,y,w,h),0x00091c,136);break;
        case Backing: case Gauge: c.box(x,y,w,h,d.color);break;
        case Panel: c.shape(x,y,w,h,panel_cut,0x10315b,0x061633,0x669aca);break;
        case Highlight: c.shape(x,y,w,h,2.5,0x99fff0,0x54cfdc,0x8effee,true);break;
        case Previous: c.shape(x,y,w,h,2.5,0x175071,0x134665,0x175071,true);break;
        case Line: c.line(x,y,x+w,y+h,d.color);break;
        case Jewel:
            for(int n:{3,2,1}) {
                auto color=n==2?ink:cyan;
                c.line(x-n,y,x,y-n,color);c.line(x,y-n,x+n,y,color);
                c.line(x+n,y,x,y+n,color);c.line(x,y+n,x-n,y,color);
            }
            break;
        case Text: c.text(d.value,x,y,h,d.color,w,d.align);break;
        case Picture:
            if(game) {
                SDL_Rect src{int(x)*tw/320,int(y)*th/224,int(w)*tw/320,int(h)*th/224},dst=c.rect(x,y,w,h);
                SDL_RenderCopy(r,game,&src,&dst);
            }
            break;
        }
    }
}
Artwork::~Artwork() {SDL_DestroyTexture(sheet);}
void Artwork::draw(SDL_Renderer* renderer,const Menu& menu,SDL_Texture* game) const {
    Canvas{renderer,sheet,menu,game}.draw();
}
} // namespace psii::app
