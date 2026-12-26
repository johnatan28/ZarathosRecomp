// Roda em chamas que gira durante as cargas. O jogo so redesenha a tela de carregamento quando chega um pedaco do disco, e fica
// ate segundos sem mudar nada; esta animacao e do port, desenhada pela thread da janela, e nao depende dele.
// Aparece so com o disco em uso E a imagem quase parada (menos de 30 imagens novas por segundo): no jogo, que mostra 60, nunca.
// ZR_LOAD_WHEEL=0 desliga; 2 deixa sempre na tela, para ver sem carregar nada. Arte: launcher/arte (feita por codigo).
#include "ps2_host_presentation.h"
#include "raylib.h"
#include "wheel_png.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>

void zrNoteDiscRead();
void zrDrawWheel(float x, float y, float radius, float time, float alpha);
bool zrLoadingOverlay(const ps2_host_presentation::Fit &picture, bool newPicture);

namespace
{
    using Clock = std::chrono::steady_clock;
    const Clock::time_point g_start = Clock::now();
    std::atomic<int64_t> g_lastRead{-1'000'000}; // ms desde g_start

    int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - g_start).count(); }

    Texture2D load(const unsigned char *png, int bytes)
    {
        const Image image = LoadImageFromMemory(".png", png, bytes);
        const Texture2D t = LoadTextureFromImage(image);
        UnloadImage(image);
        SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
        return t;
    }

    // Um quadro da chama, somado ao que ja esta na tela.
    void drawFlame(const Texture2D &sheet, int frame, float x, float y, float radius, float alpha)
    {
        const float w = kFlameWidth, h = kFlameHeight, scale = radius / kFlameRadius;
        const Rectangle from{static_cast<float>(frame % kFlameColumns) * w + 0.5f, static_cast<float>(frame / kFlameColumns) * h + 0.5f, w - 1.0f, h - 1.0f};
        DrawTexturePro(sheet, from, {x - kFlameCentreX * scale, y - kFlameCentreY * scale, w * scale, h * scale}, {0.0f, 0.0f}, 0.0f, Fade(WHITE, alpha));
    }
}

void zrNoteDiscRead() { g_lastRead.store(nowMs(), std::memory_order_relaxed); }

void zrDrawWheel(float x, float y, float radius, float time, float alpha)
{
    static const Texture2D s_wheel = load(kWheelPng, static_cast<int>(sizeof(kWheelPng)));
    static const Texture2D s_flame = load(kFlamePng, static_cast<int>(sizeof(kFlamePng)));
    const float position = std::fmod(time * 24.0f, static_cast<float>(kFlameFrames)); // 24 quadros por segundo, misturados dois a dois
    const int frame = static_cast<int>(position) % kFlameFrames, next = (frame + 1) % kFlameFrames;
    const float blend = position - std::floor(position);
    const auto flames = [&](float strength)
    {
        BeginBlendMode(BLEND_ADDITIVE);
        drawFlame(s_flame, frame, x, y, radius, strength * (1.0f - blend) * alpha);
        drawFlame(s_flame, next, x, y, radius, strength * blend * alpha);
        EndBlendMode();
    };
    BeginBlendMode(BLEND_ADDITIVE);
    DrawCircleGradient(static_cast<int>(x), static_cast<int>(y), radius * 2.1f, Fade({190, 60, 14, 255}, 0.34f * alpha), {0, 0, 0, 0});
    EndBlendMode();
    flames(0.9f);
    const float size = radius * 2.0f * 1.04f;
    DrawTexturePro(s_wheel, {0.0f, 0.0f, static_cast<float>(s_wheel.width), static_cast<float>(s_wheel.height)}, {x, y, size, size},
                   {size * 0.5f, size * 0.5f}, time * 300.0f, Fade(WHITE, alpha));
    flames(0.6f); // o fogo passa na frente do pneu
}

bool zrLoadingOverlay(const ps2_host_presentation::Fit &picture, bool newPicture)
{
    static Clock::time_point s_last = Clock::now();
    static float s_rate = 60.0f, s_wanted = 0.0f, s_alpha = 0.0f, s_time = 0.0f, s_gap = 1.0f;
    static int s_steady = 0; // imagens seguidas no ritmo do jogo
    const auto now = Clock::now();
    const float dt = std::min(0.1f, std::chrono::duration<float>(now - s_last).count());
    s_last = now;
    constexpr float kWindow = 0.4f; // s: media das imagens novas por segundo
    s_rate = s_rate * std::exp(-dt / kWindow) + (newPicture ? 1.0f / kWindow : 0.0f);
    s_gap += dt;
    if (newPicture)
    {
        s_steady = s_gap < 0.030f ? s_steady + 1 : 0;
        s_gap = 0.0f;
    }
    const bool reading = nowMs() - g_lastRead.load(std::memory_order_relaxed) < 1500;
    const bool visible = s_alpha > 0.0f;
    s_wanted = reading && s_steady < 8 && s_rate < (visible ? 45.0f : 30.0f) ? s_wanted + dt : 0.0f;
    static const bool s_always = []
    {
        const char *env = std::getenv("ZR_LOAD_WHEEL");
        return env != nullptr && *env == '2';
    }();
    const bool on = s_always || s_wanted > (visible ? 0.0f : 0.25f); // cargas de um instante nao piscam
    s_alpha = std::clamp(s_alpha + (on ? dt / 0.25f : -dt / 0.2f), 0.0f, 1.0f);
    if (s_alpha <= 0.0f)
        return s_wanted > 0.0f; // prestes a aparecer: a janela ja passa a contar o tempo fino
    s_time += dt;
    zrDrawWheel(picture.x + picture.width * 0.925f, picture.y + picture.height * 0.64f, picture.height * 0.058f, s_time, s_alpha);
    return true;
}
