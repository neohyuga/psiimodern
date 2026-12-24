// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/platform.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <stdexcept>
#include <system_error>
#ifdef __SWITCH__
#include <switch.h>
#endif

namespace psii::platform {
namespace fs=std::filesystem;
namespace {
constexpr const char* pack_name="PSIIModern-pt-BR-2.psiitext";
#ifdef __SWITCH__
// newlib reads a path with no device as one on the SD card.
const fs::path card="/switch/psiimodern";
#else
fs::path environment(const char* name) {
    const char* value=std::getenv(name);
    return value && *value=='/' ? fs::path(value) : fs::path{};
}
#endif
}

fs::path data_directory() {
#ifdef __SWITCH__
    return card/"shared";
#else
    auto base=environment("XDG_DATA_HOME");
    if(base.empty()) {
        const auto home=environment("HOME");
        if(home.empty()) throw std::runtime_error("Neither XDG_DATA_HOME nor HOME is set");
        base=home/".local"/"share";
    }
    return base/"PSIIModern"/"shared";
#endif
}

fs::path home_directory() {
#ifdef __SWITCH__
    return card;
#else
    const auto home=environment("HOME");
    return home.empty() ? fs::path("/") : home;
#endif
}

fs::path bundled_pack() {
    std::error_code ec;
#ifdef __SWITCH__
    const auto file=card/pack_name;
#else
    const auto self=fs::read_symlink("/proc/self/exe",ec);
    if(ec) return {};
    const auto file=(self.parent_path()/".."/"share"/"psiimodern"/pack_name).lexically_normal();
#endif
    return fs::is_regular_file(file,ec) ? file : fs::path{};
}

bool brazilian_portuguese() {
#ifdef __SWITCH__
    bool result=false;
    if(R_SUCCEEDED(setInitialize())) {
        u64 code=0;
        SetLanguage language{};
        if(R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code,&language)))
            result=language==SetLanguage_PTBR;
        setExit();
    }
    return result;
#else
    for(const char* name:{"LC_ALL","LC_MESSAGES","LANG"}) {
        const char* value=std::getenv(name);
        if(value && *value) return std::string_view(value).starts_with("pt_BR");
    }
    return false;
#endif
}

std::uint64_t thread_cpu() {
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec t{};
    if(!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))
        return std::uint64_t(t.tv_sec)*10000000u+std::uint64_t(t.tv_nsec)/100u;
#endif
    return 0;
}

std::u32string decode_utf8(std::string_view in) {
    std::u32string out;
    for(std::size_t i=0;i<in.size();) {
        const auto first=static_cast<unsigned char>(in[i]);
        unsigned length=1;
        char32_t value=first,least=0;
        if(first>=0x80) {
            if((first&0xe0)==0xc0) {length=2;value=first&0x1f;least=0x80;}
            else if((first&0xf0)==0xe0) {length=3;value=first&0x0f;least=0x800;}
            else if((first&0xf8)==0xf0) {length=4;value=first&0x07;least=0x10000;}
            else return {};
        }
        if(length>in.size()-i) return {};
        for(unsigned k=1;k<length;++k) {
            const auto next=static_cast<unsigned char>(in[i+k]);
            if((next&0xc0)!=0x80) return {};
            value=(value<<6)|(next&0x3f);
        }
        if(value<least || value>0x10ffff || (value>=0xd800 && value<=0xdfff)) return {};
        out+=value;
        i+=length;
    }
    return out;
}

void place_thread([[maybe_unused]] int core) {
#ifdef __SWITCH__
    svcSetThreadCoreMask(CUR_THREAD_HANDLE,core,1u<<core);
#endif
}

void start() {
#ifdef __SWITCH__
    std::error_code ec;
    fs::create_directories(card,ec);
    // There is no console. Keep what the player would have printed.
    std::freopen((card/"log.txt").c_str(),"w",stderr);
    if(R_SUCCEEDED(romfsInit())) {
        fs::copy_file(fs::path("romfs:/")/pack_name,card/pack_name,fs::copy_options::skip_existing,ec);
        romfsExit();
    }
#endif
}
void stop() {
#ifdef __SWITCH__
    std::fflush(stderr);
#endif
}
}
