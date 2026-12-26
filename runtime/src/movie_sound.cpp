// Som dos videos Bink. O SDK do jogo toca o som deles por um driver proprio no IOP, que o port nao roda; por isso ele abre os
// videos sem som e cadencia a imagem pelo relogio. Aqui a mesma faixa que o jogo pede e decodificada no PC e somada a saida do
// SPU2 (mesmo relogio), com a posicao presa ao numero do quadro que o jogo esta copiando para a tela.
// O jogo continua mandando: video sem faixa pedida fica mudo, e o volume e o dele. ZR_MOVIE_SOUND=0 desliga.
#include "runtime/ps2_host_sound.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

// Tudo na thread do jogo.
void zrMovieAsk(bool sound, uint32_t track);         // BinkOpen vai abrir um arquivo, com esta faixa
void zrMovieFile(const std::filesystem::path &file); // o arquivo que ele abriu
void zrMovieVolume(uint32_t volume);                 // BinkSetVolume: 0 a 32768
void zrMovieFrame(uint32_t frame);                   // o quadro (de 1 em diante) que foi para a tela
void zrMovieClose();
void zrMovieMix(int16_t *samples, size_t frames);

namespace
{
    constexpr double kRate = 48000.0;
    constexpr double kLoose = 0.080 * kRate;   // diferenca para a imagem que ninguem percebe
    constexpr uint64_t kStalled = 48000u / 4u; // sem quadro novo ha tanto tempo: o video parou, o som espera

    struct Movie
    {
        std::shared_ptr<ps2_host_sound::BinkTrack> track;
        bool asked = false, started = false;
        uint32_t id = 0u;
        float volume = 1.0f, fade = 0.0f;
        double position = 0.0; // em pares de amostras
        uint64_t sinceFrame = 0u;
        uint32_t jumps = 0u;
        double worst = 0.0;
        std::string name;
    } g_movie;

    // O que tocava num corte (video pulado, posicao corrigida, imagem parada) some em uns 6 ms em vez de estalar.
    float g_last[2]{}, g_tail[2]{};
    void cut()
    {
        for (int side = 0; side < 2; ++side)
        {
            g_tail[side] = g_last[side];
            g_last[side] = 0.0f;
        }
        g_movie.fade = 0.0f;
    }
}

void zrMovieAsk(bool sound, uint32_t track)
{
    zrMovieClose();
    g_movie.asked = sound;
    g_movie.id = track;
}

void zrMovieFile(const std::filesystem::path &file)
{
    if (!g_movie.asked)
        return;
    g_movie.asked = false;
    g_movie.name = file.filename().string();
    g_movie.track = ps2_host_sound::openBinkTrack(file, g_movie.id);
}

void zrMovieVolume(uint32_t volume) { g_movie.volume = static_cast<float>(std::min(volume, 32768u)) / 32768.0f; }

void zrMovieFrame(uint32_t frame)
{
    Movie &m = g_movie;
    m.sinceFrame = 0u;
    if (!m.track || !m.track->ready.load(std::memory_order_acquire) || m.track->failed.load(std::memory_order_relaxed) || frame == 0u)
        return;
    const double wanted = (frame - 1u) / m.track->framesPerSecond * kRate;
    const double off = wanted - m.position;
    if (m.started)
        m.worst = std::max(m.worst, std::fabs(off));
    if (m.started && std::fabs(off) <= kLoose)
        return;
    m.jumps += m.started ? 1u : 0u; // primeiro quadro, salto ou volta ao comeco
    m.started = true;
    m.position = wanted;
    cut();
}

void zrMovieClose()
{
    if (g_movie.track)
    {
        g_movie.track->cancel.store(true, std::memory_order_relaxed);
        std::fprintf(stderr, "[MOVIE] %s: track %u, %s, played up to %.1f s, volume %.2f, largest drift %.0f ms, %u jumps\n", g_movie.name.c_str(),
                     g_movie.id, g_movie.track->failed.load() ? "no sound" : g_movie.track->ready.load() ? "ok" : "not ready", g_movie.position / kRate,
                     g_movie.volume, g_movie.worst / kRate * 1000.0, g_movie.jumps);
    }
    cut();
    g_movie = Movie{};
}

void zrMovieMix(int16_t *samples, size_t frames)
{
    Movie &m = g_movie;
    const bool waiting = m.sinceFrame > kStalled;
    m.sinceFrame += frames;
    if (m.sinceFrame > kStalled && !waiting)
        cut();
    const bool playing = m.started && m.sinceFrame <= kStalled;
    if (!playing && std::fabs(g_tail[0]) + std::fabs(g_tail[1]) < 1.0f)
        return;
    const size_t total = playing ? m.track->samples.size() / 2u : 0u;
    for (size_t i = 0u; i < frames; ++i)
    {
        const size_t at = static_cast<size_t>(m.position) + i;
        m.fade = std::min(1.0f, m.fade + 1.0f / 256.0f);
        for (size_t side = 0u; side < 2u; ++side)
        {
            g_tail[side] *= 0.985f;
            g_last[side] = (at < total ? static_cast<float>(m.track->samples[at * 2u + side]) * m.volume * m.fade : 0.0f) + g_tail[side];
            samples[i * 2u + side] = static_cast<int16_t>(std::clamp(static_cast<float>(samples[i * 2u + side]) + g_last[side], -32768.0f, 32767.0f));
        }
    }
    if (playing)
        m.position += static_cast<double>(frames);
}
