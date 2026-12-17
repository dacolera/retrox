// quest_studio: Studio Mode no PC (SDL2). Joga a etapa, captura o ponto de
// inicio e grava o save state + replay da campanha.
//
// Uso: quest_studio <campaign.json> --stage ID [--rom-dir DIR]... [--scale N]
//                   [--fill PCT] [--display N]
//   --fill PCT: a altura da janela ocupa PCT% da tela (proporcao mantida);
//               sem ele, a imagem do core vezes --scale.
//   --display N: tela onde a janela abre centralizada (padrao 0, a principal).
//   --load: abre ja carregado no estado + replay salvos da etapa (como F9),
//           para continuar a captura de onde parou.
//                   [--pad N|none]
//
// Controles (teclado; controle de videogame tambem funciona):
//   setas          direcional        Z / X        B / A
//   A / S          Y / X             Q / W        L / R
//   Enter          Start             Backspace    Select
//   Espaco         pausa             N            avanca 1 quadro (em pausa)
//   R (segurar)    volta no tempo (gatilho esquerdo no controle)
//   Tab (segurar)  acelera 4x        F1           aplica os teleport hints
//   F5             salva a etapa (estado + replay, conferidos bit a bit)
//   F9             carrega a etapa salva            F6  liga as regras aqui
//   F8             volta ao power-on (zera o replay)  Esc sai
//
// O titulo da janela mostra quadro, pausa e o estado das regras da etapa.
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "app/cores.hpp"
#include "app/sdl_common.hpp"
#include "quest_engine/rom_library.hpp"
#include "studio/studio_session.hpp"

using namespace retrox;

namespace {


int usage() {
    std::fprintf(stderr, "uso: quest_studio <campaign.json> --stage ID [--rom-dir DIR]... [--scale N] [--fill PCT]\n"
                         "                    [--display N] [--pad N|none] [--load]\n");
    return 64;
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // log ao vivo, mesmo redirecionado
    std::string campaign_path, stage_id;
    int scale = 3;
    int fill = 0, display = 0;
    bool load_saved = false;
    std::string pad_choice;  // vazio: primeiro controle reconhecido
    RomLibrary library;
    library.set_cache_file(default_rom_cache_file());
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--stage" || arg == "--rom-dir" || arg == "--scale" || arg == "--pad" || arg == "--fill" ||
             arg == "--display") &&
            i + 1 < argc) {
            const std::string v = argv[++i];
            if (arg == "--stage") stage_id = v;
            else if (arg == "--pad") pad_choice = v;
            else if (arg == "--rom-dir") library.add_dir(v);
            else if (arg == "--fill") fill = std::clamp(std::atoi(v.c_str()), 10, 100);
            else if (arg == "--display") display = std::max(0, std::atoi(v.c_str()));
            else scale = std::max(1, std::atoi(v.c_str()));
        } else if (arg == "--load") {
            load_saved = true;
        } else if (!arg.empty() && arg[0] != '-' && campaign_path.empty()) {
            campaign_path = arg;
        } else {
            return usage();
        }
    }
    if (campaign_path.empty() || stage_id.empty()) return usage();

    Campaign campaign;
    std::string error;
    if (!load_campaign_file(campaign_path, campaign, &error)) {
        std::fprintf(stderr, "erro: %s\n", error.c_str());
        return 1;
    }
    CoreRegistry registry;
    app::register_all_cores(registry);
    FileContentProvider content(&library);
    studio::StudioSession session(registry, content);
    if (!session.open(campaign, stage_id, &error)) {
        std::fprintf(stderr, "erro: %s\n", error.c_str());
        return 1;
    }
    std::printf("ROM: %s\n", session.rom_location().c_str());
    if (!session.rules_error().empty()) std::printf("regras invalidas para este core: %s\n", session.rules_error().c_str());
    std::printf("save state: %s\nreplay: %s\n", session.state_path().string().c_str(),
                session.replay_path().string().c_str());

    SDL_SetMainReady();
    app::configure_sdl_hints();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "erro: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const bool audio = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    uint32_t fb_w = 0, fb_h = 0;
    session.step(InputFrame{});  // primeiro quadro, para saber o tamanho da imagem
    session.core().get_framebuffer(fb_w, fb_h);
    if (fb_w == 0 || fb_h == 0) fb_w = 256, fb_h = 240;

    if (display >= SDL_GetNumVideoDisplays()) display = 0;
    int win_w = 0, win_h = 0;
    app::window_size(display, fb_w, fb_h, scale, fill, win_w, win_h);
    SDL_Window* window = SDL_CreateWindow("retrox studio", SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                          SDL_WINDOWPOS_CENTERED_DISPLAY(display), win_w, win_h,
                                          SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED) : nullptr;
    if (!renderer && window) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        std::fprintf(stderr, "erro: janela: %s\n", SDL_GetError());
        return 1;
    }
    SDL_RenderSetLogicalSize(renderer, static_cast<int>(fb_w), static_cast<int>(fb_h));
    SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING,
                                             static_cast<int>(fb_w), static_cast<int>(fb_h));

    SDL_AudioDeviceID audio_dev = 0;
    if (audio) {
        SDL_AudioSpec want{}, have{};
        want.freq = static_cast<int>(session.core().av_info().sample_rate);
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (audio_dev) SDL_PauseAudioDevice(audio_dev, 0);
    }
    if (!audio_dev) std::printf("sem audio (nenhum dispositivo de som disponivel nesta build)\n");

    app::Pad pad;
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        std::printf("joystick %d: %s%s\n", i, SDL_JoystickNameForIndex(i), SDL_IsGameController(i) ? "" : " (sem mapeamento)");
    if (pad_choice != "none") {
        if (!pad_choice.empty()) {
            const int index = std::atoi(pad_choice.c_str());
            if (index >= 0 && index < SDL_NumJoysticks() && SDL_IsGameController(index)) pad.open(index);
            else std::printf("--pad %s: nao e um controle reconhecido\n", pad_choice.c_str());
        } else {
            for (int i = 0; i < SDL_NumJoysticks() && !pad.handle; ++i)
                if (SDL_IsGameController(i)) pad.open(i);
        }
    }

    const double fps = session.core().av_info().fps;
    const Uint64 ticks_per_frame = static_cast<Uint64>(static_cast<double>(SDL_GetPerformanceFrequency()) / fps);
    Uint64 next = SDL_GetPerformanceCounter();
    std::string status = "F5 salva a etapa, F1 aplica os teleportes";
    if (load_saved && !session.load_stage(&status)) {
        std::fprintf(stderr, "erro: --load: %s\n", status.c_str());
        return 1;
    }
    std::printf("%s\n", status.c_str());
    std::string printed;
    bool quit = false;
    uint64_t loop = 0;
    while (!quit) {
        bool step_one = false;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_CONTROLLERDEVICEADDED && !pad.handle && pad_choice.empty()) pad.open(ev.cdevice.which);
            if (ev.type != SDL_KEYDOWN || ev.key.repeat) continue;
            switch (ev.key.keysym.scancode) {
            case SDL_SCANCODE_ESCAPE: quit = true; break;
            case SDL_SCANCODE_SPACE: session.set_paused(!session.paused()); break;
            case SDL_SCANCODE_N: step_one = session.paused(); break;
            case SDL_SCANCODE_F1:
                status = std::to_string(session.apply_teleport_hints()) + " teleporte(s) aplicado(s)";
                break;
            case SDL_SCANCODE_F5: session.save_stage(&status); break;
            case SDL_SCANCODE_F9: session.load_stage(&status); break;
            case SDL_SCANCODE_F6:
                session.arm_rules();
                status = "regras ligadas neste quadro";
                break;
            case SDL_SCANCODE_F8:
                session.power_on();
                status = "power-on: replay zerado";
                break;
            default: break;
            }
            if (status != printed) std::printf("%s\n", status.c_str());
            printed = status;
        }

        InputFrame input;
        input.port[0].buttons = app::keyboard_buttons(SDL_GetKeyboardState(nullptr)) | pad.buttons();
        const bool turbo = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB];
        const bool rewinding = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_R] || pad.rewind_held();
        ++loop;
        if (rewinding) {
            if (loop % 3 == 0) status = session.rewind() ? "voltando no tempo" : "inicio do historico";
        } else if (step_one) {
            session.step(input);
        } else {
            for (int i = 0; i < (turbo ? 4 : 1); ++i) session.frame(input);
        }

        uint32_t w = 0, h = 0;
        if (const uint32_t* fb = session.core().get_framebuffer(w, h); fb && w == fb_w && h == fb_h) {
            SDL_UpdateTexture(texture, nullptr, fb, static_cast<int>(w * sizeof(uint32_t)));
        }
        SDL_RenderClear(renderer);
        SDL_RenderCopy(renderer, texture, nullptr, nullptr);
        SDL_RenderPresent(renderer);

        if (audio_dev && !session.paused() && !turbo && !rewinding) {
            const auto samples = session.core().get_audio_samples();
            if (SDL_GetQueuedAudioSize(audio_dev) < 48000)  // no maximo ~0,25 s na fila
                SDL_QueueAudio(audio_dev, samples.data(), static_cast<Uint32>(samples.size_bytes()));
        }

        char title[256];
        std::string rules = studio::rules_state_name(session.rules_state());
        if (session.rules_state() == studio::RulesState::Fail && session.rules_fail_index() >= 0)
            rules += " (falha " + std::to_string(session.rules_fail_index()) + ")";
        std::snprintf(title, sizeof title, "retrox studio | %s | quadro %llu%s | regras: %s | %s",
                      session.stage().stage_id.c_str(), static_cast<unsigned long long>(session.frames()),
                      session.paused() ? " | PAUSA" : "", rules.c_str(), status.c_str());
        SDL_SetWindowTitle(window, title);

        next += ticks_per_frame;
        const Uint64 now = SDL_GetPerformanceCounter();
        if (next > now) {
            SDL_Delay(static_cast<Uint32>((next - now) * 1000 / SDL_GetPerformanceFrequency()));
        } else if (now - next > ticks_per_frame * 10) {
            next = now;  // atrasou demais (janela arrastada etc.): nao tenta compensar
        }
    }

    if (pad.handle) SDL_GameControllerClose(pad.handle);
    if (audio_dev) SDL_CloseAudioDevice(audio_dev);
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
