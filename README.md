# 🧬 Instrumental Patch of GFXReconstruct: Real-Time Shader-Coverage Oracle 🔥

> **⚠️ WARNING: NOT YOUR VANILLA API RECORDER!**
>
> This is an instrumented, fuzzing-oriented patch of [**LunarG/gfxreconstruct**](https://github.com/LunarG/gfxreconstruct).
>
> 📖 Looking for the official upstream documentation? Check out the [**Original GFXReconstruct README**](https://github.com/LunarG/gfxreconstruct/blob/dev/README.md) (or jump to [`# Project Components`](#project-components) below).

We hijacked `VK_LAYER_LUNARG_gfxreconstruct` and turned it into a real-time, zero-copy **GPU Shader Coverage Oracle** 🧠⚡. Instead of passively dumping `.gfxr` capture files to disk, this instrumental patch hooks straight into the Vulkan ICD dispatch pipeline (including DXVK/VKD3D-Proton translation layers!) to spy on which SPIR-V shaders *actually* execute on the GPU—streaming live execution feedback to external fuzzers (`main_fuzzer.cpp`) and autonomous LLM agents 🤖🕹️.

## 🆚 Upstream vs. This Instrumental Patch

| Feature | 🧊 Original (`LunarG/gfxreconstruct`) | 🔥 This Instrumental Patch (`instrumentation` branch) |
| :--- | :--- | :--- |
| **Primary Goal** | Lossless graphics API capture & deterministic replay | **Real-time SPIR-V shader coverage feedback** for black-box game fuzzing |
| **Shader Tracking** | Serializes shader bytecode into `.gfxr` trace files | Hashes SPIR-V (`vkCreateShaderModule` + inline `pNext` / GPL libraries) in memory |
| **Execution Verification** | Records API calls regardless of GPU execution | Injects `RecordDrawCall()` across **20+ Draw/MeshTask commands** to verify real GPU hits 💥 |
| **IPC & Telemetry** | Offline `.gfxr` file output | **Zero-copy POSIX Shared Memory** (`/gfxr_fuzz_coverage`) + `/dev/shm` spin-lock sync |
| **External Control** | None (passive capture layer) | Driven by `/dev/uinput` hardware input injection (`main_fuzzer.cpp`) or **LLM Agents** |

## 🎮 Running on Steam / Proton (Target Game Setup)

Since Windows AAA engines (RE Engine, Dunia, Frostbite) run on Linux via **Proton (DXVK / VKD3D-Proton)**, every DirectX 11/12 draw call gets translated straight into Vulkan—meaning our instrumented layer captures them natively! 🐧⚡

### 📋 How to Attach to a Steam Game
1. Open **Steam** and go to your **Library**.
2. **Right-click** the target game (e.g., *Resident Evil 2 Remake*, *Far Cry 4*, *Mirror's Edge Catalyst*) $\rightarrow$ **Properties...**
3. Under the **General** tab, scroll down to **Launch Options**.
4. Paste the command below (adjust `VK_LAYER_PATH` and `GFXRECON_CAPTURE_FILE` to match your local build paths):

```bash
VK_LOADER_DEBUG=error GFXRECON_CAPTURE_TRIGGER=F3 GFXRECON_LOG_LEVEL=warn,error GFXRECON_CAPTURE_FILE=/home/akarumu/RE2_DATA.gfxr GFXRECON_MEMORY_TRACKING_MODE=page_guard VK_INSTANCE_LAYERS=VK_LAYER_LUNARG_gfxreconstruct VK_LAYER_PATH=/home/akarumu/gfxreconstruct/build/layer/ gamescope -w 1920 -h 1080 -- %command%
```

### 🔍 Launch Command Breakdown
* `VK_LAYER_PATH=.../build/layer/` & `VK_INSTANCE_LAYERS=VK_LAYER_LUNARG_gfxreconstruct`: Forces the Vulkan loader to inject our custom-built instrumented layer ahead of the GPU driver (Mesa RADV / NVIDIA).
* `GFXRECON_MEMORY_TRACKING_MODE=page_guard`: Uses `page_guard` memory tracking so heavy open-world streaming doesn't choke under Proton/Wine.
* `GFXRECON_CAPTURE_TRIGGER=F3` & `GFXRECON_CAPTURE_FILE=...`: Keeps `.gfxr` disk dumping idle until `F3` is pressed, while our shader coverage oracle starts immediately upon `vkCreateDevice`!
* `gamescope -w 1920 -h 1080 -- %command%`: Wraps the game inside a nested Wayland micro-compositor so `/dev/uinput` mouse snaps (`REL_X`/`REL_Y`) and keystrokes never lose focus or escape the window 🎯.

## 🛠️ Under the Hood: How the Instrumentation Works

1. **💉 Device Bootstrapping (`layer/layer_vulkan_entry.cpp`)**

   The second `vkCreateDevice` returns `VK_SUCCESS`, we hijack the lifecycle and spin up `FuzzingPipeline::Get()->Start()`, initializing our shared-memory telemetry backbone before frame #1 even renders.

2. **🔍 SPIR-V Fingerprinting — Standard & Inline (`framework/encode/custom_vulkan_api_call_encoders.cpp`)**

   * **Classic Modules:** Intercepts `vkCreateShaderModule` and hashes the raw SPIR-V bytecode (`pCode`, `codeSize`).
   * **Modern Inline Shaders (`VK_KHR_maintenance5` / GPL):** Hunts down `VkShaderModuleCreateInfo` structs smuggled inside `pNext` chains, verifies the SPIR-V magic number (`0x07230203`), and hashes them on the fly (`[INLINE-SHADER-W]`). Even resolves `VK_EXT_graphics_pipeline_library` dependencies recursively!

3. **🎯 Draw-Call Execution Oracle (`framework/generated/generated_vulkan_api_call_encoders.cpp`)**

   Compiling a shader doesn't mean the GPU ran it. We track `vkCmdBindPipeline` per `VkCommandBuffer` and inject `RecordDrawCall()` across **20+ Vulkan draw/mesh-task entrypoints** (`vkCmdDraw`, `vkCmdDrawIndexedIndirect`, `vkCmdDrawMeshTasksEXT`, etc.). A shader only counts as a **HIT** when a real draw call pulls the trigger 💥.

4. **📡 Lock-Free IPC & Sync Handshake (`/dev/shm`)**

   Zero sockets, zero serialization overhead. The layer communicates with external processes via POSIX Shared Memory (`/gfxr_fuzz_coverage`) and filesystem spin-locks:

   * **Trigger Start:** Fuzzer creates `/dev/shm/fuzzer_start` ➡️ Layer resets/snapshots active shader counters.
   * **Action & Render:** Fuzzer injects virtual hardware events via Linux `/dev/uinput` (`KEY_W`, `BTN_RIGHT`, `REL_X` 360° camera snaps) 🎮.
   * **Trigger Stop:** Fuzzer creates `/dev/shm/fuzzer_stop` ➡️ Layer flushes the executed SPIR-V hash spectrum into `SharedCoverageMap` for instant evaluation.

## 🤖 Plugging in External LLMs (Agentic Fuzzing Loop)

Because all state transitions are exposed via `/dev/shm` and plain-text telemetry logs (`direct_hash.log`, `inline_shader_w.log`, `draw_covered.log`), an external LLM agent can drive the game loop autonomously:

* **👀 Perception:** The LLM tails the coverage logs or reads `SharedCoverageMap` to see which shader hashes or pipeline configurations (`total_pipes`) remain cold ❄️.
* **🧠 Reasoning & Action:** Prompted with the current engine context and past rule hit-rates, the LLM synthesizes new `RuleAction` sequences (e.g., *"Try crouching + firing a flare near water reflections to trigger submerged volumetric shaders"*) and dispatches them through the `/dev/shm/fuzzer_start` $\rightarrow$ `/dev/uinput` $\rightarrow$ `/dev/shm/fuzzer_stop` loop 🔄.

## 🕹️ Companion Fuzzer Example (`main_fuzzer.cpp`)

Below is the standalone Linux `uinput` + `ncurses` TUI fuzzer that pairs with this instrumented layer. It executes engine-specific input policies (*RE Engine*, *Dunia Engine*, *Frostbite*), reads `SharedCoverageMap` via `shm_open`, and filters out redundant GPU states using **Jaccard Similarity ($\ge 90\%$)** 🗑️✨:

```cpp
#include <linux/input.h>
#include <linux/input-event-codes.h>
#include <linux/uinput.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <math.h>

#include <ncurses.h>

#ifdef KEY_F
#undef KEY_F
#endif
#define KEY_F 33 // <linux/input-event-codes.h> 기준 'F' 키 상수값 (33)

#include <thread>
#include <atomic>
#include <mutex>
#include <vector>
#include <string>
#include "shared_coverage.h"

#define START_CMD "/dev/shm/fuzzer_start"
#define STOP_CMD  "/dev/shm/fuzzer_stop"
#define MAX_QUEUE_SIZE 256
#define MAX_PATTERN_ACTIONS 8
#define SIMILARITY_THRESHOLD 0.90

// ---------------------------------------------------
// 1. 데이터 구조체 & 실시간 메트릭 모니터링 버퍼
// ---------------------------------------------------
typedef enum {
    ACTION_KEY_PRESS = 0,
    ACTION_KEY_RELEASE,
    ACTION_KEY_PULSE,
    ACTION_MOUSE_SNAP,
    ACTION_DELAY
} ActionType;

typedef struct {
    ActionType type;
    int code;
    int val;
    int delay_ms;
} RuleAction;

typedef struct {
    const char* pattern_name;
    RuleAction actions[MAX_PATTERN_ACTIONS];
    int action_count;
    double weight;
    uint64_t hit_count;
} InputPattern;

typedef enum {
    ENGINE_RE_ENGINE = 0,
    ENGINE_DUNIA,
    ENGINE_FROSTBITE
} EngineType;

// C++11 컴파일러 선언 순서 엄격 일치
typedef struct {
    EngineType engine_type;
    const char* engine_name;
    int pattern_count;
    InputPattern patterns[4];
} EngineInputPolicy;

struct FuzzerMetrics {
    std::atomic<uint64_t> total_iterations{0};
    std::atomic<uint64_t> total_hits{0};
    std::atomic<uint64_t> total_redundant_skips{0};
    std::atomic<uint32_t> current_active_shaders{0};
    std::atomic<uint32_t> max_unique_shaders_found{0};
    std::atomic<double> last_jaccard_similarity{0.0};
    std::atomic<double> avg_exec_time_ms{0.0};
    char last_rule_name[64] = "INIT_BOOTSTRAP";
    char fuzzer_status[64] = "IDLE";
    std::mutex mtx;
} g_metrics;

// ---------------------------------------------------
// 2. C++11 표준 순서에 맞춘 엔진별 룰 초기화
// ---------------------------------------------------
static EngineInputPolicy G_ENGINE_POLICIES[] = {
    // [0] RE Engine
    {
        ENGINE_RE_ENGINE,
        "RE Engine (RE2/RE4 Remake)",
        3, // pattern_count
        {
            {"ADS_Quick_Weapon_Switch", {{ACTION_KEY_PRESS, BTN_RIGHT, 1, 50}, {ACTION_KEY_PULSE, KEY_1, 1, 20}, {ACTION_KEY_PULSE, KEY_2, 1, 20}, {ACTION_KEY_PULSE, KEY_C, 1, 30}, {ACTION_KEY_RELEASE, BTN_RIGHT, 0, 10}}, 5, 0.5, 0},
            {"Evasion_Inventory_Interruption", {{ACTION_KEY_PRESS, KEY_LEFTSHIFT, 1, 10}, {ACTION_KEY_PULSE, KEY_SPACE, 1, 15}, {ACTION_KEY_PULSE, KEY_F, 1, 5}, {ACTION_KEY_RELEASE, KEY_LEFTSHIFT, 0, 10}}, 4, 0.3, 0},
            {"Camera_Snap_Zoom", {{ACTION_MOUSE_SNAP, REL_X, 400, 10}, {ACTION_KEY_PULSE, BTN_RIGHT, 1, 100}, {ACTION_MOUSE_SNAP, REL_Y, -200, 10}}, 3, 0.2, 0}
        }
    },
    // [1] Dunia Engine
    {
        ENGINE_DUNIA,
        "Dunia Engine (Far Cry 4)",
        3, // pattern_count
        {
            {"Vehicle_Mount_Fire_Burst", {{ACTION_KEY_PULSE, KEY_F, 1, 100}, {ACTION_KEY_PRESS, BTN_RIGHT, 1, 50}, {ACTION_KEY_PULSE, BTN_LEFT, 1, 200}, {ACTION_KEY_RELEASE, BTN_RIGHT, 0, 10}, {ACTION_KEY_PULSE, KEY_F, 1, 50}}, 5, 0.4, 0},
            {"HighSpeed_Foliage_360_Snap", {{ACTION_KEY_PRESS, KEY_W, 1, 0}, {ACTION_KEY_PRESS, KEY_LEFTSHIFT, 1, 200}, {ACTION_MOUSE_SNAP, REL_X, 800, 20}, {ACTION_KEY_RELEASE, KEY_W, 0, 0}}, 4, 0.4, 0},
            {"Particle_Trigger_Spam", {{ACTION_KEY_PULSE, BTN_LEFT, 1, 50}, {ACTION_DELAY, 0, 0, 30}, {ACTION_KEY_PULSE, BTN_LEFT, 1, 50}}, 3, 0.2, 0}
        }
    },
    // [2] Frostbite Engine
    {
        ENGINE_FROSTBITE,
        "Frostbite Engine (Mirror's Edge 2)",
        3, // pattern_count
        {
            {"Parkour_Jump_MicroDelay_Slide", {{ACTION_KEY_PRESS, KEY_W, 1, 0}, {ACTION_KEY_PULSE, KEY_SPACE, 1, 10}, {ACTION_DELAY, 0, 0, 15}, {ACTION_KEY_PULSE, KEY_C, 1, 50}, {ACTION_KEY_RELEASE, KEY_W, 0, 0}}, 5, 0.5, 0},
            {"HighAlt_Drop_MotionBlur_Snap", {{ACTION_KEY_PULSE, KEY_SPACE, 1, 100}, {ACTION_MOUSE_SNAP, REL_X, 600, 10}, {ACTION_MOUSE_SNAP, REL_Y, 300, 10}}, 3, 0.3, 0},
            {"Turn_180_Parkour_Ledge", {{ACTION_MOUSE_SNAP, REL_X, 1000, 5}, {ACTION_KEY_PULSE, KEY_SPACE, 1, 20}, {ACTION_KEY_PULSE, KEY_W, 1, 100}}, 3, 0.2, 0}
        }
    }
};

static EngineInputPolicy* current_policy = &G_ENGINE_POLICIES[ENGINE_DUNIA];

typedef struct {
    uint32_t total_unique_shaders;
    uint64_t shader_hashes[MAX_SHADERS];
} ShaderSpectrum;

typedef struct {
    int id;
    ShaderSpectrum spectrum;
    int selected_count;
    uint32_t score;
    int cluster_id;
} FuzzSeed;

FuzzSeed seed_queue[MAX_QUEUE_SIZE];
int queue_count = 0;
int last_selected_cluster = -1;

// ---------------------------------------------------
// 3. ncurses TUI 대시보드 렌더러 스레드
// ---------------------------------------------------
std::atomic<bool> g_tui_running{true};

void render_tui_dashboard() {
    initscr();
    cbreak();
    noecho();
    curs_set(0);
    start_color();

    init_pair(1, COLOR_CYAN, COLOR_BLACK);   // Header / Border
    init_pair(2, COLOR_GREEN, COLOR_BLACK);  // Hits / Success
    init_pair(3, COLOR_YELLOW, COLOR_BLACK); // Skip / Warning
    init_pair(4, COLOR_RED, COLOR_BLACK);    // Status Active
    init_pair(5, COLOR_MAGENTA, COLOR_BLACK);// Metrics

    while (g_tui_running) {
        erase();

        attron(COLOR_PAIR(1) | A_BOLD);
        mvprintw(0, 0,  "+----------------------------------------------------------------------------+");
        mvprintw(1, 0,  "|         GFXReconstruct Coverage-Guided OpenWorld Shader Fuzzer             |");
        mvprintw(2, 0,  "+----------------------------------------------------------------------------+");
        attroff(COLOR_PAIR(1) | A_BOLD);

        attron(COLOR_PAIR(1));
        mvprintw(3, 2,  "Target Engine  : "); attroff(COLOR_PAIR(1));
        attron(A_BOLD); printw("%s", current_policy->engine_name); attroff(A_BOLD);

        attron(COLOR_PAIR(1));
        mvprintw(4, 2,  "Fuzzer Status  : "); attroff(COLOR_PAIR(1));
        attron(COLOR_PAIR(4) | A_BOLD); printw("[%s]", g_metrics.fuzzer_status); attroff(COLOR_PAIR(4) | A_BOLD);

        attron(COLOR_PAIR(1));
        mvprintw(6, 0,  "+--- [ Coverage Metrics ] ----------------------------------------------------+");
        attroff(COLOR_PAIR(1));

        mvprintw(7, 2,  "Total Iterations    : %llu", (unsigned long long)g_metrics.total_iterations.load());
        
        attron(COLOR_PAIR(2) | A_BOLD);
        mvprintw(8, 2,  "Unique Seeds (Hits) : %llu / %d", (unsigned long long)g_metrics.total_hits.load(), MAX_QUEUE_SIZE);
        attroff(COLOR_PAIR(2) | A_BOLD);

        attron(COLOR_PAIR(3));
        mvprintw(9, 2,  "Jaccard Skips       : %llu", (unsigned long long)g_metrics.total_redundant_skips.load());
        mvprintw(10, 2, "Last Similarity     : %.2f%%", g_metrics.last_jaccard_similarity.load() * 100.0);
        attroff(COLOR_PAIR(3));

        attron(COLOR_PAIR(5) | A_BOLD);
        mvprintw(11, 2, "Active Unique Shaders: %u", g_metrics.current_active_shaders.load());
        mvprintw(12, 2, "Max Spectrum Shader : %u", g_metrics.max_unique_shaders_found.load());
        attroff(COLOR_PAIR(5) | A_BOLD);

        attron(COLOR_PAIR(1));
        mvprintw(14, 0, "+--- [ Rule-Based Domain Policy ] -------------------------------------------+");
        attroff(COLOR_PAIR(1));

        {
            std::lock_guard<std::mutex> lock(g_metrics.mtx);
            mvprintw(15, 2, "Last Executed Rule  : %s", g_metrics.last_rule_name);
        }

        for (int i = 0; i < current_policy->pattern_count; i++) {
            mvprintw(16 + i, 4, "- Rule #%d [%-30s] Weight: %.2f | Executed: %llu",
                     i, current_policy->patterns[i].pattern_name,
                     current_policy->patterns[i].weight,
                     (unsigned long long)current_policy->patterns[i].hit_count);
        }

        attron(COLOR_PAIR(1));
        mvprintw(20, 0, "+----------------------------------------------------------------------------+");
        mvprintw(21, 2, "IPC SHM: /gfxr_fuzz_coverage | ACO vs LLVM Trace Driver: ACTIVE");
        mvprintw(22, 0, "+----------------------------------------------------------------------------+");
        attroff(COLOR_PAIR(1));

        refresh();
        usleep(100000);
    }

    endwin();
}

// ---------------------------------------------------
// 4. 커버리지 및 룰 수행 모듈
// ---------------------------------------------------
int compare_hashes(const void* a, const void* b) {
    uint64_t arg1 = *(const uint64_t*)a;
    uint64_t arg2 = *(const uint64_t*)b;
    if (arg1 < arg2) return -1;
    if (arg1 > arg2) return 1;
    return 0;
}

double calculate_similarity(ShaderSpectrum* a, ShaderSpectrum* b) {
    uint32_t i = 0, j = 0, intersection = 0;
    while (i < a->total_unique_shaders && j < b->total_unique_shaders) {
        if (a->shader_hashes[i] < b->shader_hashes[j]) i++;
        else if (a->shader_hashes[i] > b->shader_hashes[j]) j++;
        else { intersection++; i++; j++; }
    }
    uint32_t union_size = a->total_unique_shaders + b->total_unique_shaders - intersection;
    return union_size == 0 ? 0.0 : (double)intersection / union_size;
}

int is_redundant_state(ShaderSpectrum* new_spectrum) {
    for (int i = 0; i < queue_count; i++) {
        double sim = calculate_similarity(new_spectrum, &seed_queue[i].spectrum);
        if (sim >= SIMILARITY_THRESHOLD) {
            g_metrics.last_jaccard_similarity.store(sim);
            return 1;
        }
    }
    return 0;
}

int select_diverse_seed() {
    if (queue_count == 0) return -1;
    if (queue_count == 1) { seed_queue[0].selected_count++; return 0; }

    double total_weight = 0.0;
    double weights[MAX_QUEUE_SIZE];

    for (int i = 0; i < queue_count; i++) {
        double base_score = (double)seed_queue[i].score;
        double fatigue_penalty = 1.0 / (seed_queue[i].selected_count + 1);
        double diversity_multiplier = (seed_queue[i].cluster_id == last_selected_cluster) ? 0.2 : 1.0;
        
        weights[i] = base_score * fatigue_penalty * diversity_multiplier;
        total_weight += weights[i];
    }

    double random_spin = ((double)rand() / RAND_MAX) * total_weight;
    double current_sum = 0.0;
    int selected_idx = 0;

    for (int i = 0; i < queue_count; i++) {
        current_sum += weights[i];
        if (random_spin <= current_sum) { selected_idx = i; break; }
    }

    seed_queue[selected_idx].selected_count++;
    last_selected_cluster = seed_queue[selected_idx].cluster_id;
    return selected_idx;
}

int setup_uinput() {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) return -1;

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_KEYBIT, KEY_W); ioctl(fd, UI_SET_KEYBIT, KEY_A);
    ioctl(fd, UI_SET_KEYBIT, KEY_S); ioctl(fd, UI_SET_KEYBIT, KEY_D);
    ioctl(fd, UI_SET_KEYBIT, KEY_1); ioctl(fd, UI_SET_KEYBIT, KEY_2);
    ioctl(fd, UI_SET_KEYBIT, KEY_SPACE); ioctl(fd, UI_SET_KEYBIT, KEY_C);
    ioctl(fd, UI_SET_KEYBIT, KEY_LEFTSHIFT); ioctl(fd, UI_SET_KEYBIT, KEY_F);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT); ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);

    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_RELBIT, REL_X); ioctl(fd, UI_SET_RELBIT, REL_Y);

    struct uinput_user_dev uidev;
    memset(&uidev, 0, sizeof(uidev));
    snprintf(uidev.name, UINPUT_MAX_NAME_SIZE, "TUIEngineFuzzer");
    uidev.id.bustype = BUS_USB; uidev.id.vendor = 0x9999; uidev.id.product = 0x8888; uidev.id.version = 1;

    if (write(fd, &uidev, sizeof(uidev)) < 0) {
        close(fd);
        return -1;
    }
    ioctl(fd, UI_DEV_CREATE, 0);
    usleep(100000);
    return fd;
}

void emit(int fd, int type, int code, int val) {
    struct input_event ie;
    memset(&ie, 0, sizeof(ie));
    ie.type = type; ie.code = code; ie.value = val;
    write(fd, &ie, sizeof(ie));

    ie.type = EV_SYN; ie.code = SYN_REPORT; ie.value = 0;
    write(fd, &ie, sizeof(ie));
}

void execute_rule_pattern(int uinput_fd, InputPattern* pattern) {
    {
        std::lock_guard<std::mutex> lock(g_metrics.mtx);
        snprintf(g_metrics.last_rule_name, sizeof(g_metrics.last_rule_name), "%s", pattern->pattern_name);
    }
    pattern->hit_count++;

    for (int i = 0; i < pattern->action_count; i++) {
        RuleAction* act = &pattern->actions[i];
        switch (act->type) {
            case ACTION_KEY_PRESS:   emit(uinput_fd, EV_KEY, act->code, 1); break;
            case ACTION_KEY_RELEASE: emit(uinput_fd, EV_KEY, act->code, 0); break;
            case ACTION_KEY_PULSE:
                emit(uinput_fd, EV_KEY, act->code, 1);
                if (act->delay_ms > 0) usleep(act->delay_ms * 1000);
                emit(uinput_fd, EV_KEY, act->code, 0);
                break;
            case ACTION_MOUSE_SNAP: emit(uinput_fd, EV_REL, act->code, act->val); break;
            case ACTION_DELAY: if (act->delay_ms > 0) usleep(act->delay_ms * 1000); break;
        }
        if (act->delay_ms > 0 && act->type != ACTION_KEY_PULSE) usleep(act->delay_ms * 1000);
    }
}

void inject_rule_based_input(int uinput_fd, int parent_idx) {
    double total_w = 0.0;
    for (int i = 0; i < current_policy->pattern_count; i++) {
        total_w += current_policy->patterns[i].weight;
    }

    double spin = ((double)rand() / RAND_MAX) * total_w;
    double sum = 0.0;
    int selected_pattern_idx = 0;

    for (int i = 0; i < current_policy->pattern_count; i++) {
        sum += current_policy->patterns[i].weight;
        if (spin <= sum) { selected_pattern_idx = i; break; }
    }

    execute_rule_pattern(uinput_fd, &current_policy->patterns[selected_pattern_idx]);
}

// ---------------------------------------------------
// 메인 루프
// ---------------------------------------------------
int main(int argc, char** argv) {
    srand((unsigned int)time(NULL));

    if (argc > 1) {
        int choice = atoi(argv[1]);
        if (choice >= 0 && choice <= 2) {
            current_policy = &G_ENGINE_POLICIES[choice];
        }
    }

    int uinput_fd = setup_uinput();
    if (uinput_fd < 0) return 1;

    int shm_fd = shm_open(SHM_COVERAGE_NAME, O_RDWR, 0666);
    if (shm_fd < 0) { 
        ioctl(uinput_fd, UI_DEV_DESTROY); close(uinput_fd);
        return 1; 
    }

    SharedCoverageMap* shared_cov = (SharedCoverageMap*)mmap(NULL, sizeof(SharedCoverageMap), PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (shared_cov == MAP_FAILED) return 1;

    std::thread tui_thread(render_tui_dashboard);

    snprintf(g_metrics.fuzzer_status, sizeof(g_metrics.fuzzer_status), "MUTATING & INJECTING");

    while (1) {
        g_metrics.total_iterations++;

        int parent_idx = select_diverse_seed();

        int fd = open(START_CMD, O_CREAT | O_WRONLY, 0666); if (fd >= 0) close(fd);
        while (access(START_CMD, F_OK) == 0) usleep(1000);
        
        inject_rule_based_input(uinput_fd, parent_idx);

        fd = open(STOP_CMD, O_CREAT | O_WRONLY, 0666); if (fd >= 0) close(fd);
        while (access(STOP_CMD, F_OK) == 0) usleep(1000);

        ShaderSpectrum cur_spec;
        memset(&cur_spec, 0, sizeof(cur_spec));
        cur_spec.total_unique_shaders = shared_cov->total_unique_shaders;
        if (cur_spec.total_unique_shaders > MAX_SHADERS) {
            cur_spec.total_unique_shaders = MAX_SHADERS;
        }

        g_metrics.current_active_shaders.store(cur_spec.total_unique_shaders);

        for (uint32_t i = 0; i < cur_spec.total_unique_shaders; i++) {
            cur_spec.shader_hashes[i] = shared_cov->entries[i].shader_hash;
        }
        qsort(cur_spec.shader_hashes, cur_spec.total_unique_shaders, sizeof(uint64_t), compare_hashes);

        if (is_redundant_state(&cur_spec)) {
            g_metrics.total_redundant_skips++;
            usleep(200000);
            continue;
        }

        g_metrics.total_hits++;
        if (cur_spec.total_unique_shaders > g_metrics.max_unique_shaders_found.load()) {
            g_metrics.max_unique_shaders_found.store(cur_spec.total_unique_shaders);
        }

        if (queue_count < MAX_QUEUE_SIZE) {
            seed_queue[queue_count].id = queue_count;
            seed_queue[queue_count].spectrum = cur_spec;
            seed_queue[queue_count].score = cur_spec.total_unique_shaders;
            seed_queue[queue_count].cluster_id = cur_spec.total_unique_shaders / 20;
            queue_count++;
        }

        usleep(200000);
    }

    g_tui_running = false;
    if (tui_thread.joinable()) tui_thread.join();

    ioctl(uinput_fd, UI_DEV_DESTROY);
    close(uinput_fd);
    return 0;
}
```

### ⚡ Quick Build & Run (Companion Fuzzer)

```bash
# Requires framework/encode/shared_coverage.h in include path & ncurses dev headers
g++ -O2 -std=c++17 main_fuzzer.cpp -I./framework/encode -lncurses -lpthread -lrt -o fuzzer

# Run against target engine (0: RE Engine, 1: Dunia, 2: Frostbite)
sudo ./fuzzer 1
```

# Project Components

The GFXReconstruct project provides tools for the capture and replay of graphics
API calls, allowing the graphics commands executed by an application
to be recorded to a file that may later be replayed to reconstruct the
graphics-specific behavior of the captured application. The replay code has
been organized with a framework design to make it easy to create additional
tools for processing capture files.

The GFXReconstruct components currently provided with this repository are:

* The `VK_LAYER_LUNARG_gfxreconstruct` Vulkan layer for capturing
  Vulkan application commands.
* The D3D12 capture libraries for capturing D3D12 application commands.
* The `gfxrecon-replay` tool to replay GFXReconstruct capture files.
* The `gfxrecon-info` tool to print information describing GFXReconstruct
  capture files.
* The `gfxrecon-compress` tool to compress/decompress GFXReconstruct
  capture files.
* **NOTE:** The gfxrecon-compress tool requires LZ4, Zstandard, and/or
      zlib, which are currently optional build dependencies.
* The `gfxrecon-extract` tool to extract SPIR-V binaries from
  GFXReconstruct capture files.
* The `gfxrecon-convert` tool to convert GFXReconstruct capture files to
  a [JSON Lines](https://jsonlines.org/) listing of API calls. (experimental
  for D3D12 captures)
* The `gfxrecon-optimize` tool to produce new capture files with
  improved replay performance.

## Experimental OpenXR Support

OpenXR support in GFXReconstruct is experimental and is recommended only for
developer use for evaluation!
Only a subset of features and a very small number of apps are supported.
See [USAGE_desktop_OpenXR](USAGE_desktop_OpenXR.md) and the
"Supported Capabilities" table below for more detail.

Because OpenXR support is considered a Proof-of-Concept, it is not enabled
in the SDK built version of GFXReconstruct.
If OpenXR support is desired, please pull the source down from the
GitHub repo and build manually.

## Contributing

If you intend to contribute, the preferred work flow is for you to develop
your contribution in a fork of this repo in your GitHub account and then
submit a pull request.
Please see the [CONTRIBUTING](CONTRIBUTING.md) file in this repository for
more details

## Supported Capabilities

| Capability | Windows | Linux | Mac | Android | Meta Quest |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **Vulkan Support** | | | | | |
| Capture | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: | :construction: |
| Replay | :white_check_mark: | :white_check_mark: | :white_check_mark: | :white_check_mark: | :construction: |
| gfxrecon-compress | :white_check_mark: | :white_check_mark: | :white_check_mark: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-convert | :white_check_mark: | :white_check_mark: | :white_check_mark: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-info | :white_check_mark: | :white_check_mark: | :white_check_mark: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-optimize | :white_check_mark: | :white_check_mark: | :white_check_mark: | :large_orange_diamond: | :x: |
| gfxrecon-tocpp | :x: | :construction: | :x: | :construction: | :x: |
| **D3D12 Support** | | | | | |
| Capture | :white_check_mark: | :x: | :x: | :x: | :x: |
| Replay | :white_check_mark: | :x: | :x: | :x: | :x: |
| gfxrecon-compress | :white_check_mark: | :x: | :x: | :x: | :x: |
| gfxrecon-convert | :white_check_mark: | :x: | :x: | :x: | :x: |
| gfxrecon-info | :white_check_mark: | :x: | :x: | :x: | :x: |
| gfxrecon-optimize | :white_check_mark: | :x: | :x: | :x: | :x: |
| **OpenXR (Vulkan Graphics API only)** | | | | | |
| Capture | :construction: | :construction: | :x: | :construction: | :construction: |
| Replay | :construction: | :construction: | :x: | :construction: | :construction: |
| gfxrecon-compress | :construction: | :construction: | :x: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-convert | :construction: | :construction: | :x: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-info | :construction: | :construction: | :x: | :large_orange_diamond: | :large_orange_diamond: |
| gfxrecon-optimize | :x: | :x: | :x: | :x: | :x: |
| gfxrecon-tocpp | :x: | :x: | :x: | :x: | :x: |

**Legend**

* :white_check_mark: : Supported
* :x: : Not Supported
* :large_orange_diamond: : Not supported on Android/Meta Quest, but Desktop tools support modifying the resulting captures
* :construction: : Early Preview / Alpha / Beta

### Cross-Platform Capture/Replay Support

The table above only represents replay on the same platform and driver
version on which the file was captured.

It is possible in some circumstances to replay on one operating system a
trace that was captured on another operating system.
However this is not currently supported unless specified.

For example, a Windows capture may replay on Linux, and vice versa,
if:

* Certain settings are forced in the replay application
  * Overriding the windowing system used
  * Disabling unknown extensions
  * Rebinding memory
* Compability libraries are enabled to expose operating system behavior
  * Such as Wine.

## Building

Instructions for building the contents of this repository can be found in
the [BUILD.md](BUILD.md) documentation.

## Usage

Instructions for using the GFXReconstruct capture and replay tools can be
found at the following locations:

* [Desktop Usage - Vulkan](USAGE_desktop_Vulkan.md)
* [Desktop Usage - D3D12](USAGE_desktop_D3D12.md)
* [Android Usage](USAGE_android.md)

## Testing

In addition to unit tests, there are several [test apps](TESTING_test_apps.md) included that can
be used to verify GFXReconstruct output.  These test apps execute small graphics workloads which
result in small, known .gfxr outputs.

## License

This work is licensed under the terms of the MIT License; see
[LICENSE.md](LICENSE.md) for more information.

## Appropriate Use

GFXReconstruct is a suite of tools intended for the purpose of
improving application and platform quality by allowing the analysis
of capture and replay of graphics command streams. Use cases
include, for example, regression testing, silicon and platform
bringup, and reporting bugs. Using GFXReconstruct to extract assets
from an application or game for which you don’t have an appropriate
license may violate copyrights or software licenses.