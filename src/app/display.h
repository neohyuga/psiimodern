// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "console/machine.h"
#include "app/graphics.h"
#include "app/battle_stage.h"
#include "app/field_scene.h"
#include "app/r4.h"
#include "app/windows.h"
#include "app/dungeon.h"
#include "game/game_text.h"
#include <array>
#include <atomic>
#include <chrono>
#include <span>
#include <memory>

namespace psii {
class Display {
    SDL_Window* window{};
    SDL_Renderer* renderer{};
    SDL_Texture* texture{};
    SDL_GameController* controller{};
    SDL_AudioDeviceID audio{};
    using Clock=std::chrono::steady_clock;
    bool test{},playing{},held{},focused=true,pad{},display_changed{};
    int window_w=960,window_h=672;
    std::array<bool,SDL_NUM_SCANCODES> blocked_keys{};
    std::array<bool,SDL_CONTROLLER_BUTTON_MAX> blocked_pad{};
    bool blocked_stick{};
    unsigned stick_direction() const;
    app::Navigation navigation;
    app::Navigation cursor;
    app::PanelRepeat panel_repeat;
    unsigned panel{},pulse{};
    app::Key navigate(bool suppress=false);
    std::optional<app::Bindings> pending_controls;
    void block_held(bool include_keyboard=true);
    std::unique_ptr<app::Artwork> artwork;
    app::Backend backend{};
    std::unique_ptr<app::ShaderPass> shaders;
    // Choosing the live view only sets shaded. The renderer stays put.
    bool shaded{};
    std::uint64_t shaded_frames{};
    // Battles in 3D. Null while nobody asked for them.
    struct Battle {
        app::BattleReader reader;
        app::BattlePicture picture;
        app::Director director;
        app::WindowList panes;
        bool windowed{},staged{};   // staged: the picture on screen is this one
        float depth{};              // 0 the original picture, 1 the 3D one
        unsigned frames{},rate=1;
    };
    std::unique_ptr<Battle> battle;
    // Exploration in 3D, kept in the same way.
    struct Field {
        app::FieldReader reader;
        app::FieldPicture picture;
        app::WindowList panes;
        bool windowed{},staged{};
        float depth{};
        unsigned frames{},rate=1;
    };
    std::unique_ptr<Field> field;
    SDL_Texture* layer{};           // the game's own windows, above the 3D scene
    // A sharp enlargement, for sizes that are not whole multiples.
    SDL_Texture* grown{};
    SDL_Point grown_by{};
    SDL_Texture* sharp(SDL_Texture* from,const SDL_Rect& dest);
    bool enlarge(SDL_Texture* from,const SDL_Rect& dest);
    bool picture(const SDL_Rect& dest,const app::WindowList* panes);
    std::uint64_t staged_frames{},field_frames{};
    void stage_battle(const app::WindowList* panes,bool translated);
    bool draw_battle(const SDL_Rect& dest);
    void stage_field(const app::WindowList* panes,bool translated);
    bool draw_field(const SDL_Rect& dest);
    bool choose_3d();
    std::string refusal;            // why OpenGL could not be used
    void prepare_video(app::Menu&);
    SDL_BlendMode blend=SDL_BLENDMODE_NONE;
    unsigned recoveries{};
    std::uint64_t recovered_at{};
    bool build(app::Backend,bool art);
    bool replace(app::Backend,bool art);
    std::optional<SDL_Rect> viewport() const {return viewport(settings.size);}
    std::optional<SDL_Rect> viewport(app::PictureSize) const;
    void teardown();
    bool rebuild(bool with_shaders);
    bool recover();
    bool no_display();
    void show();
    bool renderer_event(const SDL_Event&);
    bool drawable();
    app::Settings settings;
    app::GameWindows windows;
    bool windows_changed{};
    Clock::time_point window_notice{};
    bool view_notice{};
    void open_bags(const Machine&);
    GameText* text{};
    MapStore* maps{};
    app::Trail trail;
    void open_map(const Machine&);
    Machine* running{};
    std::optional<Edition> switch_pending;
    bool choose_text(app::Settings&,GameText*,bool startup=false);
    app::Language language=app::Language::English;
    void hold();
    void stop_audio();
    void resume();
    bool fullscreen(bool on);
    void borderless();
    bool event(const SDL_Event&);
    bool from_controller(const SDL_Event&) const;
    void draw_menu(app::Menu&,Clock::time_point&);
    std::uint8_t buttons(const Machine*);
    app::Intent menu_event(const SDL_Event&,app::Menu&);
    void pause(Options&);
    bool retry(app::Result);
    int ask(const SDL_MessageBoxData&,int* result);
    void notice(Uint32 kind,const char* message);
#ifndef _WIN32
    std::optional<std::filesystem::path> choose_file(const wchar_t* title,bool pack);
#endif
    void error(const char* pt,const char* en);
    std::atomic<bool> ending{};
    std::array<Stereo,8192> ring{};
    std::atomic<unsigned> volume{100};
    float gain=1;                   // the callback's own, on its way to the volume
    void change_volume(unsigned value) {settings.volume=value;volume.store(value,std::memory_order_relaxed);}
    void amplify(std::span<Stereo>);
    std::atomic<std::uint64_t> written{},consumed{},underruns{};
    // Callback owns these measurements until the device is stopped.
    // Keep bounded detail and count every short read, including empty ones.
    struct ShortRead {
        std::uint64_t available{},requested{};
        Clock::duration interval{};
    };
    static constexpr unsigned detail_limit=16;
    std::array<ShortRead,detail_limit> shortages{};
    std::uint64_t missing{},low_water=ring.size();
    Clock::time_point previous_callback{};
    Clock::duration longest_interval{};

    // Producer observations end at the first enqueue that sees each gap.
    struct Mark {
        Clock::time_point wall{};
        Clock::duration waiting{};
        std::uint64_t cpu{},sound_ns{};
    };
    struct Activity {
        std::uint64_t frame{};
        unsigned rate{},frames{};
        Clock::duration elapsed{},waiting{};
        std::uint64_t cpu{},sound_ns{};
    };
    std::array<Mark,32> recent{};
    std::array<Activity,detail_limit> activity{};
    std::uint64_t produced{},since_hold{},sound_ns{};
    void observe_delivery(unsigned rate,Clock::time_point now);
    void report_delivery() const;
    Clock::duration paced{};
    Clock::time_point first_audio{},last_audio{};
    Clock::time_point hold_start{};
    Clock::duration stopped_audio{};
    unsigned holds{};
    bool skipped{};
    bool show_speed=true;
    Clock::time_point visible_until{};
    void change_speed(unsigned value) {
        if(value==speed) return;
        speed=value;
        show_speed=true;
        skip_upload=0;
    }
    std::uint64_t reported{};
    friend struct DeliveryProof;
    unsigned device_frames{},skip_upload{};
    void upload(const Video&,bool settled=true);
    bool draw(const Video&,bool settled,const app::WindowList* panes);
    std::array<std::uint32_t,320*224> pixels{};
    std::uint64_t presented{};
    void open_controller();
    static void SDLCALL callback(void*,Uint8*,int);
    void enqueue(std::span<const Stereo>,unsigned rate=1);
    void close();
public:
    bool quit{},reset{};
    explicit Display(bool measure);
    ~Display();
    Display(const Display&)=delete;
    WorkerConfig sound_config() {return {.speaker=true,.wait_ns=&sound_ns};}
    void end_play() {ending.store(true);}
    unsigned speed=1;
    void present(const Video&,std::span<const Stereo> samples,unsigned rate=1);
    bool start_text(GameText&,const std::filesystem::path&);
    void bind(Machine& machine,MapStore* store=nullptr) {
        running=&machine;maps=store;
        if(maps) maps->enable(settings.mapping);
    }
    void reset_trail() {trail={};}
    void observe(unsigned pc) {
        if(settings.mapping) trail.instruction(pc);
    }
    void pause_for_storage() {hold();}
    void map_warning(bool failed);
    void title(Options);
    bool enhanced() const {return settings.enhanced;}
    bool reduce_flashes() const {return settings.reduce_flashes;}
    void configure(const app::Settings&);
    std::optional<Cartridge> launch(const std::filesystem::path& profile);
    std::uint8_t poll(Options&,const Machine* machine=nullptr);
    bool needs_flush() const {return held || display_changed || settings.speed!=speed || (quit && windows_changed);}
    void flush(const std::filesystem::path& profile,Options,bool rules_changed);
    void profile_error();
    void finish(unsigned frames,std::uint64_t samples,double seconds,bool accelerated=false);
};
} // namespace psii
