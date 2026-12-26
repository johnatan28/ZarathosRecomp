#pragma once

#include "raylib.h"

#include <span>
#include <string_view>
#include <vector>

// Desenho no estilo do launcher. Tudo em coordenadas de uma tela de 1920 x 1080, encaixada na janela de qualquer tamanho.
// Medidas, cores e degrades: arte/telas-proposta.html, aprovada pelo dono em 25/12/2026.
namespace pintura
{
    constexpr float kLargura = 1920.0f, kAltura = 1080.0f;

    struct Ponto
    {
        float onde;
        Color cor;
    };
    using Degrade = std::span<const Ponto>;
    extern const Degrade kOuro, kAco, kBarra, kBarraEscolhida, kTextoOuro, kTextoAco, kTextoClaro;

    constexpr Color kCorTexto{217, 210, 198, 255}, kCorForte{240, 235, 224, 255}, kCorFraca{166, 157, 144, 255}, kCorApagada{125, 116, 104, 255},
        kCorOuro{203, 161, 50, 255}, kCorDestaque{255, 231, 166, 255}, kCorAviso{255, 138, 60, 255};

    enum class Lado
    {
        Esquerda,
        Meio,
        Direita
    };

    bool iniciar(); // com a janela aberta
    void encerrar();
    void comecar();
    // Numa janela que nao e 16:9 sobra espaco dos lados ou em cima e embaixo. A cena e as barras vao ate a borda de verdade.
    extern float g_sobraX, g_sobraY;
    inline float borda(int lado) { return lado < 0 ? -g_sobraX - 20.0f : kLargura + g_sobraX + 20.0f; }
    void terminar();
    Vector2 mouse();

    // Cena: couro, correntes e roda; fogo que ondula; brasas que sobem. `luz` = 1 na tela principal, menos atras das opcoes.
    void cena(double tempo, float passou, float luz);
    void logo(float x, float y, float escala);

    void forma(std::span<const Vector2> p, Degrade d, bool horizontal, float alfa = 1.0f);
    void forma(std::span<const Vector2> p, Color c);
    void contorno(std::span<const Vector2> p, float grossura, Degrade d, bool fechado = true);
    void contorno(std::span<const Vector2> p, float grossura, Color c, bool fechado = true);

    // Letra de opcao: maiuscula, inclinada, espacada e com sombra. y = linha de base.
    void titulo(std::string_view s, float x, float y, float tamanho, Degrade d, Lado lado = Lado::Esquerda, float espaco = 0.09f);
    float larguraTitulo(std::string_view s, float tamanho, float espaco = 0.09f);
    // As duas "Ate" diminuem a letra para caber em `cabe` (as frases mudam de tamanho com o idioma).
    void tituloAte(std::string_view s, float x, float y, float tamanho, float cabe, Degrade d, Lado lado = Lado::Esquerda, float espaco = 0.09f);
    void escreverAte(std::string_view s, float x, float y, float tamanho, float cabe, Color c = kCorTexto, Lado lado = Lado::Esquerda, bool forte = false);
    extern float g_menorAperto; // a maior reducao feita ate agora (1 = nenhuma): os testes de tela conferem
    // Texto corrido.
    void escrever(std::string_view s, float x, float y, float tamanho, Color c = kCorTexto, Lado lado = Lado::Esquerda, bool forte = false);
    float largura(std::string_view s, float tamanho, bool forte = false);

    // Barra que sai da borda esquerda, com a ponta cortada em diagonal; a escolhida fica dourada e avanca.
    void barra(float y, float ate, float altura, bool escolhida, float brilho = 1.0f);
    // Corrente como barra de progresso: `cheios` elos em brasa de `total`.
    void corrente(float x, float y, int total, int cheios, float escala);
}
