#pragma once
// Pecas SDL2 comuns as janelas (quest_studio e quest_play): teclado, controle
// de videogame e tamanho da janela.
#include <SDL.h>

#include <cstdint>
#include <cstdio>

#include "core_abi/iretro_core.hpp"

namespace retrox::app {

// Antes do SDL_Init. O controle continua valendo com a janela fora de foco
// (na TV, o foco costuma ficar no terminal ou em outra tela).
inline void configure_sdl_hints() { SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); }

// Botoes de acao (sem o direcional): no briefing, qualquer um comeca.
constexpr uint32_t kActionButtons = BTN_A | BTN_B | BTN_X | BTN_Y | BTN_L | BTN_R | BTN_START | BTN_SELECT;

inline uint32_t keyboard_buttons(const Uint8* k) {
    uint32_t b = 0;
    if (k[SDL_SCANCODE_UP]) b |= BTN_UP;
    if (k[SDL_SCANCODE_DOWN]) b |= BTN_DOWN;
    if (k[SDL_SCANCODE_LEFT]) b |= BTN_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) b |= BTN_RIGHT;
    if (k[SDL_SCANCODE_Z]) b |= BTN_B;
    if (k[SDL_SCANCODE_X]) b |= BTN_A;
    if (k[SDL_SCANCODE_A]) b |= BTN_Y;
    if (k[SDL_SCANCODE_S]) b |= BTN_X;
    if (k[SDL_SCANCODE_Q]) b |= BTN_L;
    if (k[SDL_SCANCODE_W]) b |= BTN_R;
    if (k[SDL_SCANCODE_RETURN]) b |= BTN_START;
    if (k[SDL_SCANCODE_BACKSPACE]) b |= BTN_SELECT;
    return b;
}

// Controle de videogame. Uma entrada so conta depois de ser vista solta uma
// vez: dispositivo com eixo parado no extremo (o SDL mapeia automaticamente
// qualquer joystick evdev, ate controlador de LED da placa-mae) ou botao
// preso nunca entra no replay.
struct Pad {
    SDL_GameController* handle = nullptr;
    uint32_t released_seen = 0;

    uint32_t raw() const {
        if (!handle) return 0;
        auto on = [this](SDL_GameControllerButton btn) { return SDL_GameControllerGetButton(handle, btn) != 0; };
        uint32_t b = 0;
        // Layout Nintendo: A a direita, B embaixo (posicoes do controle SDL).
        if (on(SDL_CONTROLLER_BUTTON_B)) b |= BTN_A;
        if (on(SDL_CONTROLLER_BUTTON_A)) b |= BTN_B;
        if (on(SDL_CONTROLLER_BUTTON_Y)) b |= BTN_X;
        if (on(SDL_CONTROLLER_BUTTON_X)) b |= BTN_Y;
        if (on(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= BTN_L;
        if (on(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= BTN_R;
        if (on(SDL_CONTROLLER_BUTTON_START)) b |= BTN_START;
        if (on(SDL_CONTROLLER_BUTTON_BACK)) b |= BTN_SELECT;
        if (on(SDL_CONTROLLER_BUTTON_DPAD_UP)) b |= BTN_UP;
        if (on(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) b |= BTN_DOWN;
        if (on(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) b |= BTN_LEFT;
        if (on(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) b |= BTN_RIGHT;
        const Sint16 x = SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_LEFTX);
        const Sint16 y = SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_LEFTY);
        if (x < -16000) b |= BTN_LEFT;
        if (x > 16000) b |= BTN_RIGHT;
        if (y < -16000) b |= BTN_UP;
        if (y > 16000) b |= BTN_DOWN;
        return b;
    }

    uint32_t buttons() {
        const uint32_t b = raw();
        released_seen |= ~b;
        return b & released_seen;
    }

    // Gatilho esquerdo: voltar no tempo (mesma regra de "visto solto").
    bool trigger_seen_released = false;
    bool rewind_held() {
        if (!handle) return false;
        const Sint16 t = SDL_GameControllerGetAxis(handle, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
        if (t < 8000) trigger_seen_released = true;
        return trigger_seen_released && t > 16000;
    }

    void open(int index) {
        handle = SDL_GameControllerOpen(index);
        released_seen = 0;
        trigger_seen_released = false;
        if (handle) std::printf("controle: %s\n", SDL_GameControllerName(handle));
    }
};


// Tamanho da janela: a imagem do core vezes scale, ou (fill > 0) com a altura
// em fill% da tela, mantendo a proporcao.
inline void window_size(int display, uint32_t fb_w, uint32_t fb_h, int scale, int fill, int& win_w, int& win_h) {
    win_w = static_cast<int>(fb_w) * scale;
    win_h = static_cast<int>(fb_h) * scale;
    SDL_Rect bounds{};
    if (SDL_GetDisplayBounds(display, &bounds) != 0) return;
    std::printf("tela %d: %dx%d\n", display, bounds.w, bounds.h);
    if (fill <= 0) return;
    win_h = bounds.h * fill / 100;
    win_w = win_h * static_cast<int>(fb_w) / static_cast<int>(fb_h);
    if (win_w > bounds.w * fill / 100) {  // tela mais estreita que a imagem
        win_w = bounds.w * fill / 100;
        win_h = win_w * static_cast<int>(fb_h) / static_cast<int>(fb_w);
    }
}

} // namespace retrox::app
