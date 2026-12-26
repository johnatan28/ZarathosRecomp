#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// As escolhas do launcher, guardadas em launcher.ini ao lado dele. Caminhos em UTF-8; os relativos partem da pasta do launcher.
struct Config
{
    static constexpr size_t kBotoes = 16, kControles = 24, kTeclas = 4;
    // Os nomes que o jogo entende em PS2X_KEYS e PS2X_PAD_BUTTONS, na mesma ordem dele (ps2_pad_map.h).
    static constexpr std::array<std::string_view, kControles> kNomes{
        "select", "l3", "r3", "start", "up", "right", "down", "left", "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square",
        "lup", "ldown", "lleft", "lright", "rup", "rdown", "rleft", "rright"};
    static constexpr std::array<std::string_view, 7> kIdiomas{"auto", "pt", "en", "es", "fr", "de", "it"};
    static constexpr int kIdiomasDoJogo = 5;
    static constexpr int kMaiorEscala = 6, kMaiorMonitor = 16, kMaiorTecla = 511, kMaiorBotao = 17;
    using Teclas = std::array<std::array<int, kTeclas>, kControles>; // codigos do raylib; 0 = nenhuma
    using Botoes = std::array<int, kBotoes>;

    int escala = 4;
    bool telaCheia = true;
    int monitor = 0; // 0 = o principal
    bool telaLarga = true;
    bool texturas = true;
    std::string pastaTexturas = "texturas";
    int volume = 100;
    bool somMelhorado = false; // melhor que o do console: musica em estereo e filtro que guarda os agudos
    std::string idioma = "auto"; // do launcher: auto (o do Windows), pt, en, es, fr, de, it
    int idiomaDoJogo = 0;        // ZR_LANGUAGE, na ordem do jogo: ingles, frances, italiano, alemao, espanhol
    std::string programa;                           // vazio = o ZarathosRecomp*.exe mais novo ao lado do launcher
    std::string jogo = "game/SLUS_213.06";          // o executavel do disco, com o resto dos arquivos junto
    std::string cartao = "save/memcard-slot1.bin";  // memory card: so o jogo escreve nele
    std::string cartaoInicial;                      // copiado para `cartao` se ele ainda nao existir (e nunca alterado)
    std::string pastaLogs = "logs";
    Teclas teclas = teclasPadrao();
    Botoes botoes = botoesPadrao();

    static Teclas teclasPadrao();
    static Botoes botoesPadrao();
    bool operator==(const Config &) const = default;

    // O que mudou do padrao, no formato das chaves do jogo. Vazio = nada.
    std::string textoTeclas() const;
    std::string textoBotoes() const;
};

// Le o arquivo. O que faltar, estiver estragado ou fora da faixa fica no padrao; `ignoradas` conta essas linhas.
Config lerConfig(const std::filesystem::path &arquivo, int *ignoradas = nullptr);
Config lerConfigTexto(std::string_view texto, int *ignoradas = nullptr);
std::string configTexto(const Config &c);
// Grava num arquivo temporario e troca pelo antigo de uma vez: nunca sobra um arquivo pela metade.
bool gravarConfig(const std::filesystem::path &arquivo, const Config &c);

std::filesystem::path caminho(std::string_view utf8);
std::string texto(const std::filesystem::path &p); // UTF-8
bool utf8Valido(std::string_view s);
