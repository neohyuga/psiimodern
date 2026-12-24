// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/display.h"
#include "app/playback.h"
#include "app/replay.h"
#include "app/preferences.h"
#include "app/save_store.h"
#ifndef _WIN32
#include "platform/platform.h"
#include <string>
#include <vector>
#endif
#include <iostream>
#include <optional>

namespace {
using namespace psii;
struct Session final : Output {
    std::unique_ptr<SaveStore> store;
    std::unique_ptr<Display> display;
    std::optional<Replay> replay;
    std::filesystem::path profile;
    Options selection;
    Playback playback;
    bool mixed{};
    unsigned spans[5]{};
    std::uint64_t generated{};
    bool changed{};
    std::vector<Stereo> pending;
    unsigned frames{},picture{},combat{},messages{},field_after{};
    std::uint64_t delivered{},audible{};
    // In headless mode only, summarize the actual outputs at the
    // presentation boundary. No register tracing or reference input.
    Bytes pictures,audio;
    bool stop{},reported_rom_write{},map_notice{};

    std::uint8_t frame(const Machine& m,unsigned index) override {
        if(index!=frames) throw std::logic_error("Missing or repeated frame");
        ++frames;
        const auto& s=m.state();
        if(s.video.wide() && s.video.display()) ++picture;
        if(s.byte(0xf600)==20) {
            ++combat;
            if(s.longword(0xcd00)) ++messages;
        }
        if(combat && s.byte(0xf600)==12 && !s.word(0xc640)) ++field_after;
        if(display) {
            ++spans[playback.rate()];
            playback.frame(m.time(),pending);
            if(replay && frames==replay->limit) playback.drain(pending);
            display->present(s.video,pending,playback.rate());
        }
        if(!display) {
            const auto hash=[](Bytes& destination,const auto& block) {
                const auto* raw=reinterpret_cast<const std::uint8_t*>(block.data());
                auto digest=sha256({raw,block.size()*sizeof(block[0])});
                destination.insert(destination.end(),digest.begin(),digest.end());
            };
            hash(pictures,s.video.image);
            hash(audio,pending);
        }
        delivered+=pending.size();
        pending.clear();
        const auto before=selection;
        auto buttons=display?display->poll(selection,&m):0;
        if(display) {
            if(mixed) {
                constexpr unsigned cycle[]{4,1,2,4,2,1};
                display->speed=cycle[(frames/180)%6];
            }
            playback.select(m.time(),display->speed);
        }
        if(display && display->quit) {
            if(!replay) display->end_play();
            stop=true;
        }
        if(replay) {
            selection=replay->options_at(frames);
            if(frames%1000==0) std::cout<<frames<<" frames at half tick "<<m.time()<<std::endl;
            if(frames==replay->limit) stop=true;
            return replay->at(frames);
        }
        changed=before!=selection;
        return buttons;
    }
    Options settings(Options) override {
        auto active=selection;
        if(display && !replay) {
            active.reduce_flashes=display->reduce_flashes();
        }
        return active;
    }
    void sample(Stereo value) override {
        ++generated;
        if(!playback.active()) pending.push_back(value);
        if(value.left || value.right) ++audible;
    }
    void save(const Image& image) override {
        if(store) {
            if(store->maps.has_metadata()) display->pause_for_storage();
            store->store(image);
            map_notice=true;
        }
    }
    void slot_event(SlotEvent kind,unsigned slot,const Image& image) override {
        if(store) {
            if(kind==SlotEvent::Return && store->maps.has_metadata()) display->pause_for_storage();
            store->maps.observe(kind,slot,image);
            map_notice=true;
        }
        if(display && (kind==SlotEvent::NewGame || kind==SlotEvent::Reset || kind==SlotEvent::Load))
            display->reset_trail();
    }
    void rom_write(unsigned pc,unsigned address,Time at) override {
        if(reported_rom_write) return;
        reported_rom_write=true;
        std::cerr<<"Ignored write to cartridge ROM at $"<<std::hex<<address
                 <<", 68000 PC $"<<pc<<std::dec<<", half tick "<<at<<'\n';
    }
    void discard() override {pending.clear();}
};
}

static int run(int argc,wchar_t** argv) try {
    const bool playback=argc==4 || (argc==6 && std::wstring_view(argv[4])==L"--initial");
    const auto mode=playback?std::wstring_view(argv[1]):std::wstring_view{};
    const bool mixed=mode==L"--benchmark-mixed";
    const unsigned rate=mode==L"--benchmark-2"?2:mode==L"--benchmark-4" || mixed?4:1;
    const bool test=mode==L"--benchmark" || rate>1;
    const bool headless=playback && std::wstring_view(argv[1])==L"--headless";
    if(argc!=1 && argc!=2 && !test && !headless) {
        std::cerr<<"Usage: psiimodern [CARTRIDGE] or psiimodern [--headless|--benchmark|--benchmark-2|--benchmark-4|--benchmark-mixed] CARTRIDGE RECORDING [--initial SAVE]\n";
        return 2;
    }
    Session host;
    std::optional<Cartridge> rom;
    if(argc==1) {
        host.profile=SaveStore::standard();
        host.display=std::make_unique<Display>(false);
        rom=host.display->launch(host.profile);
        if(!rom) return 0;
    } else rom=Cartridge::load(argv[argc==2?1:2]);
    auto save=blank_save();
    if(test || headless) {
        if(argc==6) save=Replay::initial(argv[5]);
        host.replay=Replay::load(argv[3],save,rom->id());
        host.selection=host.replay->options_at(0);
    } else {
        host.profile=SaveStore::standard();
        try {
            host.store=std::make_unique<SaveStore>(host.profile);
        } catch(...) {
            if(host.display) host.display->profile_error();
            throw;
        }
        // Another launcher may have finished a write between validation and
        // the exclusive lock. Keep the locked settings for later toggles.
        if(!host.display) host.display=std::make_unique<Display>(false);
        const auto profile=app::read_profile(host.profile);
        host.display->configure(profile);
        host.selection=*profile.gameplay;
        save=host.store->image();
        if(host.store->used_backup()) std::cout<<"Restored the last good save from backup.\n";
    }
    if(!headless && !host.display) {
        host.display=std::make_unique<Display>(test);
    }
    GameText text(std::move(*rom));
    if(host.store && !host.display->start_text(text,host.profile)) return 0;
    auto machine=std::make_unique<Machine>(text.cartridge(),save,host);
    if(host.store) host.display->bind(*machine,&host.store->maps);
    host.mixed=mixed;
    if(test) host.display->speed=rate;
    if(host.display) host.playback.select(0,host.display->speed);
    machine->pipeline(nullptr,host.display ? host.display->sound_config() : WorkerConfig{});
    machine->options(host.selection);
    if(host.store) host.display->title(host.selection);
    if(host.replay) machine->buttons(host.replay->at(0));
    using Clock=std::chrono::steady_clock;
    auto start=Clock::now();
    while(!host.stop) {
        if(host.playback.requested!=1 || host.playback.active()) host.playback.before(*machine,host.pending);
        if(text.translation()) text.before(*machine);
        machine->step();
        if(host.store) {
            auto pc=machine->instruction();
            if(pc>=0x6fc2 && pc<=0x7110) host.display->observe(pc);
            if(host.map_notice || host.display->needs_flush()) {
                host.map_notice=false;
                auto& maps=host.store->maps;
                bool failed=maps.write_failed();
                if(maps.warning()) host.display->map_warning(failed);
            }
        }
        if(host.store && (host.changed || host.display->needs_flush())) {
            host.display->flush(host.profile,host.selection,host.changed);
            host.changed=false;
        }
        if(host.display && host.display->reset) {
            machine->reset();
            host.display->reset=false;
        }
        if(host.replay && machine->time()>steady_frame*(Time(host.replay->limit)+3))
            throw std::runtime_error("Missing video frame boundary");
    }
    // Drain the remainder of the instruction before reporting success.
    auto final=std::make_unique<Snapshot>();
    machine->checkpoint(*final);
    if(host.store) final->state.check_save_at_exit();
    auto duration=std::chrono::duration<double>(Clock::now()-start).count();
    if(test && rate>1) {
        auto& a=host.playback;
        std::cout<<"Rate spans "<<host.spans[1]<<' '<<host.spans[2]<<' '<<host.spans[4]
                 <<", internal "<<host.generated<<", private "<<a.private_samples
                 <<", audible "<<a.nonzero<<", updates "<<a.updates<<", commands "<<a.commands<<'\n';
        if(!a.nonzero || !a.commands || !host.spans[rate] || host.delivered!=a.expected_samples() ||
           (mixed && (!host.spans[2] || !host.spans[4] || !host.spans[1])))
            throw std::runtime_error("Missing accelerated playback");
    }
    if(test) host.display->finish(host.frames,host.delivered,duration,rate>1);
    if(host.replay && host.frames!=host.replay->limit) throw std::runtime_error("Replay interrupted");
    if(headless) std::cout<<"Outputs "<<sha256(host.pictures)<<' '<<sha256(host.audio)
                          <<' '<<sha256(final->state.image)<<'\n';
    std::cout<<host.frames<<" frames, "<<host.picture<<" enabled H40 frames, "<<host.combat
             <<" combat frames, "<<host.messages<<" combat messages, "<<host.field_after
             <<" field frames after combat, "<<host.audible<<" nonzero samples, "<<duration<<" s\n";
    return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {return run(argc,argv);}
#else
int main(int argc,char** argv) {
    psii::platform::start();
    int result=1;
    try {
        std::vector<std::wstring> wide;
        for(int i=0;i<argc;++i) wide.push_back(std::filesystem::path(argv[i]).wstring());
        std::vector<wchar_t*> list;
        for(auto& argument:wide) list.push_back(argument.data());
        list.push_back(nullptr);
        result=run(argc,list.data());
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';}
    psii::platform::stop();
    return result;
}
#endif
