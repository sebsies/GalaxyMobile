// Internal interface of the port platform layer (not seen by decomp code).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------
void port_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void port_fatal(const char* fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
// Also write the log to this file, keeping the previous one as <path>.prev.
void port_log_file(const char* path);
#define PORT_LOG(...) port_log(__VA_ARGS__)

// ---------------------------------------------------------------------------
// Memory map.  The game sees a Wii-like 32-bit address space:
//   MEM1 cached 0x80000000 (uncached mirror 0xC0000000)
//   MEM2 cached 0x90000000 (uncached mirror 0xD0000000)
//   game library image loaded at 0x98000000 by the launcher
//   low pool (thread stacks etc) at 0xA0000000
// ---------------------------------------------------------------------------
#define PORT_MEM1_BASE 0x80000000u
#define PORT_MEM1_SIZE 0x08000000u /* 128 MiB (Wii: 24 MiB) */
#define PORT_MEM2_BASE 0x90000000u
#define PORT_MEM2_SIZE 0x08000000u /* 128 MiB (Wii: 64 MiB) */
#define PORT_MEM1_UNCACHED 0xC0000000u
#define PORT_MEM2_UNCACHED 0xD0000000u
#define PORT_LIB_BASE 0x98000000u
#define PORT_LIB_SIZE 0x08000000u
#define PORT_LOWPOOL_BASE 0xA0000000u
#define PORT_LOWPOOL_SIZE 0x10000000u
#define PORT_LOCKED_CACHE 0xE0000000u

int port_mem_init(void);
// The disc's ID (game code + maker, 6 characters), which the console's
// loader leaves at the start of memory.
void port_mem_set_disc_id(const char* id);
// Page-granular allocations below 4 GiB (never freed individually).
void* port_low_alloc(size_t size);
int port_is_game_memory(const void* p);

// Translation between game "physical" addresses (as programmed into GPU/DSP
// registers) and host pointers.
void* port_phys_to_host(uint32_t phys);
uint32_t port_host_to_phys(const void* p);

// ---------------------------------------------------------------------------
// The disc the game's files come from (platform/src/dvd/dvd.cpp)
// ---------------------------------------------------------------------------
typedef struct PortLanguage {
    const char* name;    // as the `language` setting spells it: "english", "french"...
    const char* folder;  // the folder the game reads that language's texts from
    int code;            // the language as the console's setting (SC_LANG_*)
} PortLanguage;
#define PORT_DISC_MAX_LANGUAGES 6
typedef struct PortDisc {
    const char* id;      // game code + maker: "RMGP01", "RMGE01"...
    const char* region;  // for the log
    // The languages the disc has texts in, its own first.
    PortLanguage languages[PORT_DISC_MAX_LANGUAGES];
    int languageCount;
} PortDisc;
// The disc whose converted files are in `root`, told by the language folders
// in its file table (sys/fst.bin); null when they are those of no region the
// port knows, or the texts are not there.
const PortDisc* port_dvd_identify(const char* root);
// The disc of the running game.
const PortDisc* port_dvd_disc(void);
// The game's language.  The running disc's languages (those whose texts the
// copy has; index 0 is the disc's own), the one asked for by name
// (port_language_set, at any time: the game reads it once, when it starts)
// as an index into them (0 when the disc lacks it), and the one the game
// started in (-1 before it has).  port_language_start is the game's read:
// the console's setting (SC_LANG_*) for the language asked for.
int port_language_count(void);
const char* port_language_name(int index);
void port_language_set(const char* name);
int port_language_wanted(void);
int port_language_running(void);
int port_language_start(void);

// ---------------------------------------------------------------------------
// Virtual CPU: interrupts
// Hardware-like host threads raise interrupt bits; they are delivered on the
// game "CPU" at safe points (OS calls, GX flushes) or when the CPU is idle.
// ---------------------------------------------------------------------------
enum PortIrq {
    PORT_IRQ_ALARM = 0,
    PORT_IRQ_VI,
    PORT_IRQ_DVD,
    PORT_IRQ_AI,
    PORT_IRQ_DSP,
    PORT_IRQ_PE_TOKEN,
    PORT_IRQ_PE_FINISH,
    PORT_IRQ_NAND,
    PORT_IRQ_WPAD,
    PORT_IRQ_COUNT
};
typedef void (*PortIrqHandler)(void);
void port_irq_set_handler(int irq, PortIrqHandler handler);
void port_irq_raise(int irq);  // thread-safe, from any host thread
void port_irq_poll(void);      // safe point; only from the thread owning the CPU

// ---------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------
// Boots the OS layer and runs `entry` as the Wii default thread (priority 16).
void port_os_boot(void (*entry)(void));
int port_is_game_thread(void);
int64_t port_host_time_ns(void);  // monotonic
void port_host_sleep_ns(int64_t ns);

// Freezes the game: the video retrace and audio DMA clocks stop, so the game
// thread waits in VIWaitForRetrace and no new audio is mixed.  Used while the
// headset session does not have input focus (system menu, headset removed).
void port_set_paused(int paused);
int port_is_paused(void);
void port_audio_set_paused(int paused);

// A video retrace timed by the headset's display (vi.cpp).  While these keep
// coming, the free-running 59.94 Hz clock stays quiet, so every game frame
// stays on screen for the same whole number of display refreshes.
void port_vi_retrace(void);

// Cutscene skipping (platform/src/port/cutscene_skip.cpp; the game's side is
// in port/compat.h).
void port_skip_set_hold_seconds(float seconds);  // 0 turns skipping off
int port_skip_inject_a(void);                    // A as the game should read it, -1: as pressed
void port_skip_indicator(float* progress, int* forwarding, unsigned* skips);
int port_input_real_a(void);  // controller 0's A button as the player presses it (wpad.cpp)
// The camera's left and right turns swapped (the invert_camera setting; the
// game's side is port_input_camera_inverted in port/compat.h).
void port_input_set_camera_inverted(int inverted);
int port_input_camera_inverted(void);
float port_get_display_aspect(void);
int port_is_fullscreen_aspect(void);
int port_is_4x3_aspect(void);
int port_is_plus_edition(void);
int port_is_early_luigi_unlocked(void);
int port_is_modern_boo_flight(void);
int port_is_skip_cutscenes(void);
int port_is_infinite_health(void);
int port_is_infinite_powerup(void);
int port_is_flight_everywhere(void);
int port_is_hd_ui_enabled(void);
void port_request_warp(const char* stage, int scenario);
void port_request_warp_ex(const char* stage, int scenario, int broadcast);
int port_take_warp_request(char* outStage, size_t maxLen, int* outScenario);
void port_request_powerup(int type);
int port_take_powerup_request(void);
void port_set_current_powerup(int mode);
int port_get_current_powerup(void);
void port_request_unlock_spin(void);
int port_take_unlock_spin_request(void);
void port_set_spin_unlocked(int unlocked);
int port_is_spin_unlocked(void);
int port_has_game_data(void);
void port_open_installer(void);
void port_open_url(const char* url);
int port_is_plus_installed(void);
void port_install_plus(void);
void port_share_log(void);
int port_has_save_data(void);
void port_export_save(void);
void port_import_save(void);
void port_set_game_language(int index);
int port_get_game_language(void);
int port_take_language_change_request(int* outLangIndex);
void port_set_camera_cutout(int show);
int port_get_camera_cutout(void);
void port_set_player_character(int isLuigi);
int port_get_player_character(void);
void port_request_character_change(int isLuigi);
int port_take_character_change_request(void);

#ifndef PORT_UI_SE_NONE
#define PORT_UI_SE_NONE 0
#define PORT_UI_SE_OPEN 1
#define PORT_UI_SE_CLOSE 2
#define PORT_UI_SE_TAB 3
#define PORT_UI_SE_TICK 4
#define PORT_UI_SE_DECIDE 5
#define PORT_UI_SE_CANCEL 6
#define PORT_UI_SE_WINDOW_OPEN 7
#define PORT_UI_SE_WARP 8
#endif

void port_play_ui_se(int seType);
int port_take_ui_se_request(void);

// ---------------------------------------------------------------------------
// Riivolution Mod Overlay & Management (platform/src/dvd/dvd.cpp)
// ---------------------------------------------------------------------------
typedef struct PortModInfo {
    char id[64];
    char name[96];
    char saveId[64];
    int enabled;
    int activeAtBoot;
    int fileCount;
    int createdCount;
    int ppcPatchCount;
} PortModInfo;

void port_mods_set_root(const char* dataRoot);
void port_mods_reload(void);
int port_mods_count(void);
int port_mods_get(int index, PortModInfo* outInfo);
int port_mods_set_enabled(const char* modId, int enabled);
int port_mods_has_pending_changes(void);
int port_mods_get_active_save(char* outSaveId, size_t maxLen, int* outCloneVanilla);
int port_dvd_resolve_sys_file(const char* name, char* outPath, size_t maxLen);
void port_open_mod_installer(void);

// ---------------------------------------------------------------------------
// Built-in In-Settings GalaxyInstaller & Cooker IPC (mobile_app.cpp)
// ---------------------------------------------------------------------------
typedef struct PortCookerStatus {
    char state[24];
    char mode[16];
    int percent;
    int storageGranted;
    char status[160];
    char sourcePath[512];
    char sourceLabel[128];
    char packId[64];
    char packName[96];
    int ppcPatches;
    char error[160];
} PortCookerStatus;

typedef struct PortCookerCandidate {
    int isMod;
    char path[512];
    char label[128];
} PortCookerCandidate;

typedef struct PortRiivPack {
    char id[64];
    char name[96];
    int compatible;
    int ppcPatches;
} PortRiivPack;

typedef struct PortRiivOpt {
    int packIdx;
    char key[64];
    char name[96];
    int defaultIdx;
    int choiceCount;
    char choices[12][64];
} PortRiivOpt;

void port_cooker_scan(const char* mode);
void port_cooker_pick(const char* pickerAction);
void port_cooker_select_source(const char* path, const char* label, const char* mode);
void port_cooker_start_game(const char* sourcePath, int withMovies);
void port_cooker_inspect_mod(const char* sourcePath, const char* label);
void port_cooker_start_mod(const char* packId, const char* optionsJson);
void port_cooker_cancel_mod(void);
void port_cooker_delete_mod(const char* modId);
int port_cooker_get_status(PortCookerStatus* outStatus);
int port_cooker_get_candidates(PortCookerCandidate* outItems, int maxItems);
int port_cooker_get_log_lines(char outLines[][160], int maxLines);
int port_cooker_get_riiv_packs(PortRiivPack* outPacks, int maxPacks);
int port_cooker_get_riiv_opts(int packIdx, PortRiivOpt* outOpts, int maxOpts);
int port_cooker_is_running(void);

// ---------------------------------------------------------------------------
// Live Game Pause Menu & HUD Integration (wpad.cpp / PauseMenu.cpp / GameScene.cpp)
// ---------------------------------------------------------------------------
typedef struct PortGameHudInfo {
    int inGame;
    int isObservatory;
    int pauseMenuSelecting;
    int pointerMode;
    int onTitleScreen;
    int inMenuMode;
    int stars;
    int coins;
    int starPieces;
    int lives;
    char stageName[64];
} PortGameHudInfo;

void port_input_request_pause(void);
void port_input_request_unpause(void);
void port_game_set_pause_menu_open(int selecting);
int port_game_is_pause_menu_open(void);
void port_game_set_pointer_mode(int mode);
int port_game_get_pointer_mode(void);
void port_game_get_hud_info(PortGameHudInfo* outInfo);
void port_game_request_return_action(int action); // 1 = Back to Observatory (or Title if in Observatory)
int port_game_take_return_action(void);


// Frame-time statistics (platform/src/port/perf.cpp), logged every 10 s.
void port_perf_frame_begin(void);      // the game thread starts a frame
void port_perf_frame_work_done(void);  // ... and waits for the retrace
void port_perf_record(int64_t ns);     // GX command recording, game thread
void port_perf_prepare(int64_t ns);    // a frame prepared for the renderer
void port_perf_render(int64_t cpuNs, int64_t uploadNs);  // a displayed frame
void port_perf_gpu_wait(int64_t ns);   // GPU time after submission (simulation)

#ifdef __cplusplus
}
#endif
