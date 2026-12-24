// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/playback.h"
#include "console/board.h"
#include "game/music.h"
#include "platform/platform.h"
#include <algorithm>

namespace psii {
void Playback::sample(Stereo value) {
    if(pcm.size()>=4096) throw std::runtime_error("Playback queue exceeded its bound");
    pcm.push_back(value);
}

void Playback::start(Machine& game) {
    if(game.active || game.main().getPC()!=0xb9886 || game.main().accepting() ||
       game.s.control || game.s.reset_at!=never) return;
    game.synchronize();
    const auto& s=game.state();
    if(s.sound.pins.reset || s.sound.pins.request || s.sound.pins.grant) return;
    entry=game.main().boundary();
    reset_count=s.resets;
    last_gate=s.byte(0xd012);
    if(s.longword(entry.ssp)!=0x5b0c) throw std::logic_error("Unexpected driver caller");
    if(!rom) rom.emplace(game.cartridge);
    auto branch=std::make_unique<Machine>(*rom,blank_save(),static_cast<Output&>(*this));
    auto& b=branch->s;
    b.clock=s.clock;
    b.clock.video=b.video.next=never;
    b.refresh=s.refresh;
    b.ram=s.ram;
    b.sound=s.sound;
    b.open=s.open;
    // A private synchronous worker uses the same batched chip and drum path.
    branch->config.synchronous=true;
    branch->config.speaker=game.config.speaker;
    branch->board=std::make_unique<SoundWorker>(b.sound,b.clock,false,branch->config);
    if(branch->config.speaker) branch->board->copy_speaker(*game.board);
    clock={game.time(),game.time(),0,requested};
    next=game.time();
    last=b.sound.mixer.last;
    phase=b.sound.mixer.phase;
    copy=std::move(branch);
    if(!worker.joinable()) worker=std::thread([this]{loop();});
}

void Playback::run(Working w,unsigned stop,const Event* command) {
    auto execution_limit=later(copy->time(),steady_frame);
    const auto sp=w.ssp;
    do {
        const auto* site=region(w.pc);
        if(!site || copy->time()>=execution_limit ||
           (site->owner!=Routine::Driver && site->owner!=Routine::Sequence &&
            site->owner!=Routine::Command))
            throw std::logic_error("Private sound driver escaped its scope");
        if(command && w.pc==0xba3cc) {
            // Place the actual selection between the empty scan and the
            // track update. A late interrupt must not defer the first note.
            // Waiting for the selection advances the chips but consumes
            // none of the driver's remaining execution budget.
            const auto before=copy->time();
            advance(command->at);
            execution_limit=later(execution_limit,copy->time()-before);
            copy->s.ram[0xd003]=command->value;
            copy->s.ram[0xd008]=command->priority;
            command=nullptr;
            ++commands;
        }
        copy->pc=w.pc;
        music_step(site->owner,w,*copy);
    } while(w.pc!=stop);
    if(w.ssp!=sp+4 || command) throw std::logic_error("Incomplete private sound call");
}

void Playback::call(unsigned pc,const Event* command) {
    auto w=entry;
    w.pc=pc;
    w.opcode=copy->cartridge.word(pc);
    w.prefetch=copy->cartridge.word(pc+2);
    if(pc==0xba3cc) w.a[3]=0xffd030;
    run(w,0x5b0c,command);
}

void Playback::advance(Time when) {
    // An earlier command may still own the sound bus. Serialize calls
    // and keep the not-yet-due suffix of the generated PCM for later.
    if(when>copy->time()) copy->advance(when);
    else if(copy->time()-when>steady_frame)
        throw std::runtime_error("Private sound driver fell behind");
}

void Playback::tick(const Event* command) {
    advance(next);
    auto& ram=copy->s.ram;
    ram[0xd003]=0x80;
    ram[0xd004]=ram[0xd005]=ram[0xd006]=0;
    call(0xb9886,command);
    ++updates;
    next=later(next,steady_frame);
}

void Playback::event(Machine& game,unsigned pc) {
    if(game.main().accepting()) return;
    const auto& src=game.s;
    if(pc==0xba3cc) {
        const auto selected=src.byte(0xd003);
        if(selected==0x80) return;
        incoming.push_back({clock.map(game.time()),0xd003,selected,src.byte(0xd008)});
    } else if(pc==0xb98b4 || pc==0xb9892) {
        const unsigned a=pc==0xb98b4?0xd012:0xd01c;
        const auto value=src.byte(a);
        if(a==0xd012) {
            // The pause cue silences the channels before it suspends
            // the driver. Let the copy reach that command at its own
            // speed. A repeated zero from the cue can arrive late, so
            // only a transition to zero can reopen it during a pause.
            const bool repeated_zero=!value && !last_gate;
            last_gate=value;
            if(src.word(0xf63a) && (value==1 || repeated_zero)) return;
        }
        incoming.push_back({clock.map(game.time()),a,value,0});
    } else if(pc==0x89f8) {
        const unsigned a=game.main().getA(6)&65535;
        if(a>=0xd000 && a<0xd300)
            incoming.push_back({clock.map(game.time()),a,0,0,true});
    }
    if(incoming.size()>steady_frame/(4*m68k_cycle))
        throw std::runtime_error("Too many playback events");
}

void Playback::produce(Time end) {
    auto& ram=copy->s.ram;
    for(const auto& e:work) {
        if(e.address==0xd003) {
            // Only an open gate at $B98B4 can reach the selection at
            // $BA3CC. The copy may have finished a pause cue across a
            // frame split since that read. Reassert the observed zero.
            ram[0xd012]=0;
            // Selections that fall between ticks still take effect, in
            // order, without advancing tracks or consuming another queue.
            if(next<=e.at) tick(&e);
            else call(0xba3cc,&e);
        } else if(e.clear) {
            if(next<e.at) tick();
            advance(e.at);
            std::fill_n(ram.begin()+e.address,4,0);
        } else {
            ram[e.address]=e.value;
        }
    }
    while(next<=end) tick();
    advance(end);
    copy->synchronize();
    copy->sync_mix();
    auto width=(end-last)*Mixer::rate+phase;
    const auto count=width/Mixer::frequency;
    phase=width%Mixer::frequency;
    last=end;
    if(count>pcm.size()) throw std::logic_error("Missing playback samples");
    for(unsigned i=0;i<count;++i) nonzero+=pcm[i]!=Stereo{};
    ready.assign(pcm.begin(),pcm.begin()+count);
    pcm.erase(pcm.begin(),pcm.begin()+count);
    private_samples+=count;
}

// Exactly one job in flight. No worker can read the live game or the
// device buffer. Publish a complete block before accepting the next job.
void Playback::loop() {
    platform::place_thread(2);
    std::unique_lock lock(mutex);
    for(;;) {
        changed.wait(lock,[&]{return busy || stop;});
        if(stop) return;
        lock.unlock();
        try { produce(deadline); }
        catch(...) {
            lock.lock();
            failure=std::current_exception();
            busy=false;
            changed.notify_one();
            return;
        }
        lock.lock();
        busy=false;
        changed.notify_one();
    }
}

Playback::~Playback() {
    if(!worker.joinable()) return;
    { std::lock_guard lock(mutex); stop=true; }
    changed.notify_one();
    worker.join();
}

void Playback::drain(std::vector<Stereo>& block) {
    if(!copy) return;
    std::unique_lock lock(mutex);
    changed.wait(lock,[&]{return !busy;});
    if(failure) std::rethrow_exception(failure);
    block.insert(block.end(),ready.begin(),ready.end());
    ready.clear();
}

void Playback::frame(Time now,std::vector<Stereo>& block) {
    if(!copy) return;
    drain(block);
    clock.latch(now,requested);
    {
        std::lock_guard lock(mutex);
        deadline=clock.heard;
        incoming.swap(work);
        incoming.clear();
        busy=true;
    }
    changed.notify_one();
}

void Playback::restart(Machine& game,std::vector<Stereo>& block) {
    // Resume the real chip timeline at vector reload (hardware) or at
    // the actual restart jump. Do not wait for another video boundary.
    game.synchronize();
    if(game.state().resets!=reset_count) ++hardware;
    else ++software;
    frame(game.time(),block);
    drain(block);
    // Only speculative samples *past* the restart may be discarded.
    if(phase!=(last%Mixer::frequency)*Mixer::rate%Mixer::frequency)
        throw std::logic_error("Playback lost reset phase");
    copy.reset();
    pcm.clear();
}

void Playback::select(Time now,unsigned speed) {
    if(speed!=1 && speed!=2 && speed!=4) throw std::logic_error("Invalid game speed");
    requested=speed;
    if(copy) clock.latch(now,speed);
}
} // namespace psii
