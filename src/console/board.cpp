// SPDX-License-Identifier: GPL-3.0-or-later
#include "console/board.h"
#include <chrono>
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif
#include "platform/platform.h"

namespace psii {
namespace {
inline void relax() {
#if defined(__x86_64__) || defined(__i386__)
    _mm_pause();
#elif defined(__aarch64__)
    __asm__ volatile("yield");
#endif
}
}

SoundWorker::SoundWorker(SoundBus& bus, Timeline& times, bool trace, WorkerConfig config)
    :sound(bus),clock(times),tracing(trace),sync_mode(config.synchronous),
     // A burst of FM writes can require hundreds of short round trips
     // per frame. Give live playback the longer bounded spin on both
     // sides before sleeping. No core reservation or clock change.
     spins(config.dedicated || config.speaker ? 4000 : 180),wait_ns(config.wait_ns) {
    records.reserve(tracing ? 16384 : 1024);
    if(config.speaker) speaker=std::make_unique<Speaker>(sound.mixer,clock);
#ifdef PSII_REFERENCE_BOARD
    audit=config.audit;
#endif
    if(!sync_mode) thread=std::thread([this,config]{ run(config); });
}
SoundWorker::~SoundWorker() {
    if(sync_mode) return;
    goal.value.store(never,std::memory_order_seq_cst);
    if(goal.waiting.load(std::memory_order_seq_cst)) goal.value.notify_one();
    thread.join();
}

void SoundWorker::submit(Time t) {
    if(t<=sent) return;
    sent=t;
    goal.value.store(t,std::memory_order_seq_cst);
    if(goal.waiting.load(std::memory_order_seq_cst)) goal.value.notify_one();
}

// Coalesce already elapsed work only. A barrier before every shared
// strobe prevents a newer target from superseding an earlier deadline.
void SoundWorker::run(WorkerConfig config) try {
    platform::place_thread(1);
    if(config.place) config.place(config.index);
    Time at=0;
    for(;;) {
        unsigned n=0;
        auto next=goal.value.load(std::memory_order_acquire);
        while(next==at) {
            if(++n<spins) relax();
            else {
                goal.waiting.store(true,std::memory_order_seq_cst);
                next=goal.value.load(std::memory_order_seq_cst);
                if(next==at) goal.value.wait(at,std::memory_order_acquire);
                goal.waiting.store(false,std::memory_order_relaxed);
            }
            next=goal.value.load(std::memory_order_acquire);
        }
        if(next==never) return;
        advance(next);
        at=next;
        done.value.store(at,std::memory_order_seq_cst);
        if(done.waiting.load(std::memory_order_seq_cst)) done.value.notify_one();
    }
} catch(...) {
    failure=std::current_exception();
    done.value.store(never,std::memory_order_seq_cst);
    if(done.waiting.load(std::memory_order_seq_cst)) done.value.notify_one();
}

void SoundWorker::flush(Time t, Output& out, BoardObserver* observer) {
    if(t<sent || t==never) throw std::logic_error("Sound deadline reversal");
    if(sync_mode) {
        if(t>sent) {
            sent=t;
            advance(t);
        }
    } else {
        using Clock=std::chrono::steady_clock;
        const auto before=wait_ns ? Clock::now() : Clock::time_point{};
        submit(t);
        for(unsigned n=0;;) {
            const auto at=done.value.load(std::memory_order_acquire);
            if(at==never) std::rethrow_exception(failure);
            if(at==t) break;
            if(at>t) throw std::logic_error("Missed sound deadline");
            if(++n<spins) relax();
            else {
                done.waiting.store(true,std::memory_order_seq_cst);
                const auto check=done.value.load(std::memory_order_seq_cst);
                if(check==at) done.value.wait(at,std::memory_order_acquire);
                done.waiting.store(false,std::memory_order_relaxed);
            }
        }
        if(wait_ns) *wait_ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-before).count();
    }
    // The main thread alone touches the host, trace buffers and display.
    for(const auto& e:records) switch(e.kind) {
    case Record::Sample:
        if(speaker) out.speaker_sample(e.at,e.sample,e.heard);
        else out.sample_at(e.at,e.sample);
        break;
    case Record::Access: observer->sound_at_detail(e.at,e.op,e.pc,e.fm_busy); break;
    case Record::Grant: observer->grant_at(e.at,e.op.value!=0); break;
    }
    records.clear();
}
void SoundWorker::push(Record e) {
    if(records.size()>=524288) throw std::logic_error("Sound event buffer exhausted");
    records.push_back(e);
}

void SoundWorker::finish_mix(Time end,Output& out) {
    sound.mixer.advance(end,[&](Stereo value) {
        if(speaker) out.speaker_sample(end,value,speaker->sample());
        else out.sample(value);
    });
}

// Sound CPU transactions can observe FM status. Advance both chips through
// that time before each transfer, FM first on a tie, using the same mixer.
void SoundWorker::synth(Time end) {
    auto sample=[&](Time at) {
        sound.mixer.advance(at,[&](Stereo value){
            Record e{Record::Sample,at,value,{}};
            if(speaker) e.heard=speaker->sample();
            push(e);
        });
    };
    auto fm=clock.fm, psg=clock.psg;
    for(;;) {
        while(fm<=psg && fm<=end) {
            sample(fm);
            if(speaker) speaker->fm_edge(fm,sound.mixer);
            sound.mixer.fm=sound.fm.tick();
            fm=later(fm,fm_step);
        }
        if(psg>end) break;
        sample(psg);
        if(speaker) speaker->psg_edge(psg,sound.mixer.psg);
        sound.mixer.psg=sound.psg.tick();
        psg=later(psg,psg_step);
    }
    clock.fm=fm;
    clock.psg=psg;
}
int SoundWorker::transfer(Time at,unsigned type,std::uint16_t addr,std::uint8_t data) {
    synth(at);
    if(type>=2) {
        sound.pins.grant=type==3;
        if(tracing) push({Record::Grant,at,{},{0,std::uint8_t(sound.pins.grant),false,false}});
        return 0;
    }
    SoundAccess op{addr,data,type==1,false};
    op.value=sound.transfer(op);
    if(tracing) {
        std::uint16_t pc=0;
        if(sound.native) pc=sound.drums.pc;
        push({Record::Access,at,{},op,pc,sound.fm.busy()});
    }
    return op.value;
}
int SoundWorker::callback(void* user,Time at,unsigned type,std::uint16_t addr,std::uint8_t data) {
    auto& w=*static_cast<SoundWorker*>(user);
    try { return w.transfer(at,type,addr,data); }
    catch(...) { w.bus_error=std::current_exception(); return -1; }
}
void SoundWorker::advance(Time end) {
    if(clock.z80<=end) {
        if(end-clock.z80>steady_frame*2) throw std::logic_error("Sound work exceeded two frames");
        const auto n=unsigned((end-clock.z80)/z80_edge+1);
        auto& pins=sound.pins;
        if(sound.native) {
#ifdef PSII_REFERENCE_BOARD
            if(audit) {
                struct Bus {
                    SoundWorker& board;
                    Time at;
                    std::uint8_t sound_read(std::uint16_t a) {return board.transfer(at,0,a,0);}
                    void sound_write(std::uint16_t a,std::uint8_t v) {board.transfer(at,1,a,v);}
                } bus{*this,clock.z80};
                for(unsigned i=0;i<n;++i,bus.at+=z80_edge) {
                    sound.drums.edge(bus,pins.request,pins.reset);
                    if(pins.grant!=sound.drums.lines.grant)
                        transfer(bus.at,2+sound.drums.lines.grant,0,0);
                    audit->observe(bus.at,sound);
                }
            } else
#endif
            {
                bus_error=nullptr;
                pins.grant=sound.drums.step_block(clock.z80,z80_edge,n,pins.request,pins.reset,pins.grant,this,callback);
                if(bus_error) std::rethrow_exception(bus_error);
            }
        }
#ifdef PSII_REFERENCE_BOARD
        else if(audit) {
            // RZ80's grouped driver only exposes its exit. Use its
            // single-edge API here for an independent retirement history.
            for(unsigned i=0;i<n;++i) {
                const auto at=clock.z80+i*z80_edge;
                synth(at);
                const bool held=pins.grant;
                sound.edge([&](SoundAccess op){if(tracing) push({Record::Access,at,{},op});});
                if(held!=pins.grant && tracing)
                    push({Record::Grant,at,{},{0,std::uint8_t(pins.grant),false,false}});
                audit->observe(at,sound);
            }
        }
        else try {
            bus_error=nullptr;
            pins.grant=sound.cpu.stream_block(clock.z80,n,pins.input(),pins.grant,this,callback);
        } catch(...) {
            if(bus_error) std::rethrow_exception(bus_error);
            throw;
        }
#endif
        clock.z80=later(clock.z80,n*z80_edge);
    }
    synth(end);
}

} // namespace psii
