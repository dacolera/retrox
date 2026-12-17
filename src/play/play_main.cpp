// quest_play: joga uma campanha numa janela (SDL2). Briefing com a narracao,
// jogo com contador de falhas e tempo, reinicio instantaneo, dica depois de
// algumas falhas, tela de vitoria e resumo no fim.
//
// Uso: quest_play <campaign.json> [--rom-dir DIR]... [--fill PCT] [--display N]
//                 [--scale N] [--pad N|none] [--seed N]
//
// Controles: os mesmos do quest_studio (setas, Z/X, Enter = Start...).
// No briefing, qualquer botao (ou Enter) comeca a etapa. P pausa, Esc sai.
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "app/cores.hpp"
#include "app/sdl_common.hpp"
#include "play/play_presenter.hpp"
#include "play/text.hpp"
#include "quest_engine/rom_library.hpp"

using namespace retrox;

namespace {

int usage() {
    std::fprintf(stderr,
                 "uso: quest_play <campaign.json> [--rom-dir DIR]... [--fill PCT] [--display N]\n"
                 "                [--scale N] [--pad N|none] [--seed N]\n");
    return 64;
}

constexpr uint32_t kGold = 0xFFFFD166, kWhite = 0xFFFFFFFF, kGray = 0xFFD8D8D8, kCyan = 0xFF7FDBFF,
                   kRed = 0xFFFF8A80;

struct Texture {
    SDL_Texture* tex = nullptr;
    int w = 0, h = 0;
    Texture() = default;
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&& o) noexcept : tex(o.tex), w(o.w), h(o.h) { o.tex = nullptr; }
    Texture& operator=(Texture&& o) noexcept {
        std::swap(tex, o.tex);
        w = o.w;
        h = o.h;
        return *this;
    }
    ~Texture() {
        if (tex) SDL_DestroyTexture(tex);
    }
};

Texture make_text(SDL_Renderer* r, const std::string& utf8, int wrap_px, uint32_t color, bool centered) {
    Texture t;
    if (utf8.empty()) return t;
    const auto lines = play::wrap(play::decode_utf8(utf8), wrap_px);
    const play::TextImage img = play::render_lines(lines, color, centered);
    if (img.width == 0) return t;
    t.tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, img.width, img.height);
    SDL_SetTextureBlendMode(t.tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(t.tex, nullptr, img.argb.data(), img.width * 4);
    t.w = img.width;
    t.h = img.height;
    return t;
}

void fill_box(SDL_Renderer* r, const SDL_Rect& box, uint8_t alpha, uint32_t border) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 8, 10, 24, alpha);
    SDL_RenderFillRect(r, &box);
    SDL_SetRenderDrawColor(r, (border >> 16) & 0xFF, (border >> 8) & 0xFF, border & 0xFF, 255);
    SDL_RenderDrawRect(r, &box);
}

// Textos do cartao central, refeitos quando o presenter muda ou a janela muda.
struct PanelTextures {
    Texture heading, title, body, footer;
};

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string campaign_path, pad_choice;
    int scale = 3, fill = 0, display = 0;
    DirectorConfig config;
    RomLibrary library;
    library.set_cache_file(default_rom_cache_file());
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if ((arg == "--rom-dir" || arg == "--fill" || arg == "--display" || arg == "--scale" || arg == "--pad" ||
             arg == "--seed") &&
            i + 1 < argc) {
            const std::string v = argv[++i];
            if (arg == "--rom-dir") library.add_dir(v);
            else if (arg == "--fill") fill = std::clamp(std::atoi(v.c_str()), 10, 100);
            else if (arg == "--display") display = std::max(0, std::atoi(v.c_str()));
            else if (arg == "--scale") scale = std::max(1, std::atoi(v.c_str()));
            else if (arg == "--pad") pad_choice = v;
            else config.shuffle_seed = static_cast<uint32_t>(std::strtoul(v.c_str(), nullptr, 10));
        } else if (!arg.empty() && arg[0] != '-' && campaign_path.empty()) {
            campaign_path = arg;
        } else {
            return usage();
        }
    }
    if (campaign_path.empty()) return usage();

    Campaign campaign;
    std::string error;
    if (!load_campaign_file(campaign_path, campaign, &error)) {
        std::fprintf(stderr, "erro: %s\n", error.c_str());
        return 1;
    }
    CoreRegistry registry;
    app::register_all_cores(registry);
    FileContentProvider content(&library);
    play::PlayPresenter presenter;
    config.victory_hold_frames = 300;  // 5 s na tela de vitoria
    QuestDirector director(registry, content, presenter, config);
    director.start(campaign);  // em erro, o presenter ja mostra o cartao de erro

    SDL_SetMainReady();
    app::configure_sdl_hints();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "erro: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");  // pixels nitidos, jogo e texto
    const bool audio = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    if (display >= SDL_GetNumVideoDisplays()) display = 0;
    const uint32_t fb_w = 256, fb_h = 240;  // so para o tamanho inicial; a imagem real vem do core
    int win_w = 0, win_h = 0;
    app::window_size(display, fb_w, fb_h, scale, fill, win_w, win_h);
    const std::string title = "retrox | " + campaign.title;
    SDL_Window* window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                          SDL_WINDOWPOS_CENTERED_DISPLAY(display), win_w, win_h,
                                          SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED) : nullptr;
    if (!renderer && window) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        std::fprintf(stderr, "erro: janela: %s\n", SDL_GetError());
        return 1;
    }

    SDL_AudioDeviceID audio_dev = 0;
    int audio_rate = 0;

    app::Pad pad;
    if (pad_choice != "none") {
        for (int i = 0; i < SDL_NumJoysticks() && !pad.handle; ++i) {
            if (!SDL_IsGameController(i)) continue;
            if (pad_choice.empty() || std::atoi(pad_choice.c_str()) == i) pad.open(i);
        }
    }

    SDL_Texture* game_tex = nullptr;
    uint32_t game_w = 0, game_h = 0;
    PanelTextures panel_tex;
    std::vector<Texture> toast_tex;
    Texture hud_tex, pause_tex;
    std::string hud_text;
    bool hud_dirty = true;
    uint64_t revision = ~0ull;
    int layout_w = 0, layout_h = 0;
    bool quit = false, paused = false;
    uint32_t prev_buttons = 0;
    Uint64 next = SDL_GetPerformanceCounter();

    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = true;
            if (ev.type == SDL_CONTROLLERDEVICEADDED && !pad.handle && pad_choice.empty()) pad.open(ev.cdevice.which);
            if (ev.type != SDL_KEYDOWN || ev.key.repeat) continue;
            if (ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE) quit = true;
            if (ev.key.keysym.scancode == SDL_SCANCODE_P && director.phase() == Phase::ActivePlay) paused = !paused;
        }

        InputFrame input;
        input.port[0].buttons = app::keyboard_buttons(SDL_GetKeyboardState(nullptr)) | pad.buttons();
        const uint32_t pressed = input.port[0].buttons & ~prev_buttons;
        prev_buttons = input.port[0].buttons;
        // No briefing, qualquer botao de acao comeca. O botao segurado nao vaza
        // para o jogo (o director so solta depois de soltar).
        if (director.phase() == Phase::Briefing && (pressed & app::kActionButtons)) director.skip_briefing();

        IRetroCore* core = director.core();
        const double fps = core ? core->av_info().fps : 60.0;
        presenter.set_fps(fps);
        const bool running = director.phase() != Phase::Complete && director.phase() != Phase::Error;
        if (running && !paused) {
            director.tick(input);
            presenter.frame();
        }
        core = director.core();

        // Audio do core da etapa (a taxa pode mudar de um console para outro).
        if (audio && core) {
            const int rate = static_cast<int>(core->av_info().sample_rate);
            if (rate != audio_rate) {
                if (audio_dev) SDL_CloseAudioDevice(audio_dev);
                SDL_AudioSpec want{}, have{};
                want.freq = rate;
                want.format = AUDIO_S16SYS;
                want.channels = 2;
                want.samples = 1024;
                audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
                if (audio_dev) SDL_PauseAudioDevice(audio_dev, 0);
                audio_rate = rate;
            }
            if (audio_dev && director.phase() == Phase::ActivePlay && !paused) {
                const auto samples = core->get_audio_samples();
                if (SDL_GetQueuedAudioSize(audio_dev) < 48000)
                    SDL_QueueAudio(audio_dev, samples.data(), static_cast<Uint32>(samples.size_bytes()));
            } else if (audio_dev && director.phase() != Phase::ActivePlay) {
                SDL_ClearQueuedAudio(audio_dev);
            }
        }

        // Imagem do jogo, com as barras pretas mantendo a proporcao.
        int out_w = 0, out_h = 0;
        SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
        uint32_t w = 0, h = 0;
        const uint32_t* fb = core ? core->get_framebuffer(w, h) : nullptr;
        if (fb && w && h) {
            if (w != game_w || h != game_h) {
                if (game_tex) SDL_DestroyTexture(game_tex);
                game_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING,
                                             static_cast<int>(w), static_cast<int>(h));
                game_w = w;
                game_h = h;
            }
            SDL_UpdateTexture(game_tex, nullptr, fb, static_cast<int>(w * sizeof(uint32_t)));
        }
        SDL_Rect game_rect{0, 0, out_w, out_h};
        if (game_w && game_h) {
            const double s = std::min(out_w / double(game_w), out_h / double(game_h));
            game_rect.w = static_cast<int>(game_w * s);
            game_rect.h = static_cast<int>(game_h * s);
            game_rect.x = (out_w - game_rect.w) / 2;
            game_rect.y = (out_h - game_rect.h) / 2;
        }
        const int ts = std::max(1, static_cast<int>(out_h / 480.0 + 0.5));  // escala do texto

        // Refaz os textos quando o que mostrar ou o tamanho mudam.
        const int box_w = game_rect.w * 85 / 100;
        const int wrap_px = (box_w - 32 * ts) / ts;
        if (presenter.revision() != revision || out_w != layout_w || out_h != layout_h) {
            const play::Panel& p = presenter.panel();
            panel_tex.heading = make_text(renderer, p.heading, wrap_px, kGold, true);
            panel_tex.title = make_text(renderer, p.title, wrap_px, p.kind == play::PanelKind::Error ? kRed : kWhite, true);
            panel_tex.body = make_text(renderer, p.body, wrap_px, kGray, p.kind != play::PanelKind::Briefing);
            panel_tex.footer = make_text(renderer, p.footer, wrap_px, kCyan, true);
            toast_tex.clear();
            for (const auto& t : presenter.toasts())
                toast_tex.push_back(make_text(renderer, t.text, wrap_px, t.hint ? kCyan : kGold, true));
            pause_tex = make_text(renderer, "Pausa (P para continuar)", wrap_px, kWhite, true);
            revision = presenter.revision();
            layout_w = out_w;
            layout_h = out_h;
            hud_dirty = true;
        }
        const std::string hud = director.phase() == Phase::ActivePlay ? play::hud_line(director) : std::string();
        // Fora do jogo o HUD some: texto vazio da textura vazia.
        if (hud_dirty || hud != hud_text) {
            hud_tex = make_text(renderer, hud, out_w, kWhite, false);
            hud_text = hud;
            hud_dirty = false;
        }

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (game_tex) SDL_RenderCopy(renderer, game_tex, nullptr, &game_rect);

        const play::Panel& p = presenter.panel();
        if (p.kind != play::PanelKind::None) {
            // Escurece o jogo e desenha o cartao no centro.
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, p.kind == play::PanelKind::Victory ? 110 : 170);
            SDL_RenderFillRect(renderer, &game_rect);
            const int gap = 10 * ts, pad_px = 16 * ts;
            int content_h = 0;
            for (const Texture* t : {&panel_tex.heading, &panel_tex.title, &panel_tex.body, &panel_tex.footer})
                if (t->tex) content_h += t->h * ts + gap;
            const SDL_Rect box{game_rect.x + (game_rect.w - box_w) / 2, game_rect.y + (game_rect.h - content_h) / 2 - pad_px,
                               box_w, content_h + 2 * pad_px - gap};
            fill_box(renderer, box, 215, p.kind == play::PanelKind::Error ? kRed : kGold);
            int y = box.y + pad_px;
            for (const Texture* t : {&panel_tex.heading, &panel_tex.title, &panel_tex.body, &panel_tex.footer}) {
                if (!t->tex) continue;
                const SDL_Rect dst{box.x + (box.w - t->w * ts) / 2, y, t->w * ts, t->h * ts};
                SDL_RenderCopy(renderer, t->tex, nullptr, &dst);
                y += t->h * ts + gap;
            }
        }

        // Avisos (falha, dica) embaixo; HUD em cima.
        int ty = game_rect.y + game_rect.h - 12 * ts;
        for (auto it = toast_tex.rbegin(); it != toast_tex.rend(); ++it) {
            if (!it->tex) continue;
            const SDL_Rect dst{game_rect.x + (game_rect.w - it->w * ts) / 2, ty - it->h * ts, it->w * ts, it->h * ts};
            fill_box(renderer, {dst.x - 8 * ts, dst.y - 4 * ts, dst.w + 16 * ts, dst.h + 8 * ts}, 200, kGold);
            SDL_RenderCopy(renderer, it->tex, nullptr, &dst);
            ty = dst.y - 12 * ts;
        }
        if (hud_tex.tex) {
            const SDL_Rect dst{game_rect.x + 10 * ts, game_rect.y + 6 * ts, hud_tex.w * ts, hud_tex.h * ts};
            fill_box(renderer, {dst.x - 6 * ts, dst.y - 3 * ts, dst.w + 12 * ts, dst.h + 4 * ts}, 160, 0xFF404060);
            SDL_RenderCopy(renderer, hud_tex.tex, nullptr, &dst);
        }
        if (paused && pause_tex.tex) {
            const SDL_Rect dst{game_rect.x + (game_rect.w - pause_tex.w * ts) / 2,
                               game_rect.y + (game_rect.h - pause_tex.h * ts) / 2, pause_tex.w * ts, pause_tex.h * ts};
            fill_box(renderer, {dst.x - 12 * ts, dst.y - 8 * ts, dst.w + 24 * ts, dst.h + 16 * ts}, 220, kWhite);
            SDL_RenderCopy(renderer, pause_tex.tex, nullptr, &dst);
        }
        SDL_RenderPresent(renderer);

        next += static_cast<Uint64>(static_cast<double>(SDL_GetPerformanceFrequency()) / fps);
        const Uint64 now = SDL_GetPerformanceCounter();
        if (next > now) SDL_Delay(static_cast<Uint32>((next - now) * 1000 / SDL_GetPerformanceFrequency()));
        else if (now - next > SDL_GetPerformanceFrequency() / 6) next = now;
    }

    if (pad.handle) SDL_GameControllerClose(pad.handle);
    if (audio_dev) SDL_CloseAudioDevice(audio_dev);
    if (game_tex) SDL_DestroyTexture(game_tex);
    panel_tex = {};
    toast_tex.clear();
    hud_tex = {};
    pause_tex = {};
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
