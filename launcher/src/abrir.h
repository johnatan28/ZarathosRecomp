#pragma once

#include "config.h"
#include "disco.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// Acha as pecas do jogo e abre o programa dele com as escolhas da pessoa.

struct Pecas // o que a configuracao aponta, ja com caminhos inteiros
{
    std::filesystem::path programa, jogo, cartao, cartaoInicial, texturas, logs;
    std::filesystem::path bibliotecas; // a pasta das DLLs, quando o programa do jogo nao esta nela
    bool temPrograma = false;
    DiscoAchado disco;
    bool cartaoServe = false; // ou ainda nao existe, ou e mesmo um cartao que o jogo entende
    int quantasTexturas = 0;
    // Um GR.ARC de outro tamanho avisa, mas a pessoa pode insistir.
    bool discoServe() const { return disco.qual == Disco::Certo || disco.qual == Disco::DadosDiferentes; }
    bool pronto() const { return temPrograma && discoServe() && cartaoServe; }
};
// raiz = de onde partem os caminhos relativos: a pasta dos dados. O programa do jogo fica junto do launcher, que pode ser outra
// pasta (semjanela.h).
Pecas acharPecas(const Config &c, const std::filesystem::path &raiz, const std::filesystem::path &doLauncher);
// O jogo grava em qualquer arquivo que receba como cartao: um .ps2 do PCSX2 (com ECC) ou outro .bin seria estragado. Serve so
// a imagem crua de 8 MiB, formatada ou em branco.
constexpr uint64_t kTamanhoDoCartao = 8u * 1024u * 1024u;
bool ehCartao(const std::filesystem::path &p);
int contarTexturas(const std::filesystem::path &pasta);
std::filesystem::path acharPrograma(const std::filesystem::path &pasta); // o ZarathosRecomp*.exe mais novo; vazio se nao ha

struct Abertura
{
    std::filesystem::path programa, pasta; // pasta = onde o jogo roda e onde ficam os logs dele
    std::filesystem::path bibliotecas; // entra no PATH do jogo; vazia = as DLLs estao ao lado dele
    std::vector<std::wstring> argumentos;
    std::vector<std::pair<std::wstring, std::wstring>> chaves;
};
Abertura montarAbertura(const Config &c, const Pecas &p, const std::filesystem::path &pasta);

// Pasta nova para esta partida, com a data e a hora no nome. Vazio se nao deu.
std::filesystem::path pastaDaPartida(const std::filesystem::path &logs);

// Se o cartao ainda nao existe e ha um inicial, copia (nunca por cima de nada). Falso = precisava e nao deu.
bool prepararCartao(const Pecas &p);

class Processo
{
public:
    Processo() = default;
    ~Processo() { soltar(); }
    Processo(const Processo &) = delete;
    Processo &operator=(const Processo &) = delete;

    // stdout.log e stderr.log vao para a pasta da partida. So as chaves de Abertura entram: ZR_* e PS2X_* herdadas saem.
    bool abrir(const Abertura &a, std::string &erro);
    bool aberto() const { return m_processo != nullptr; }
    // Espera ate `ms`. Verdadeiro quando o jogo fechou, com o codigo de saida.
    bool terminou(uint32_t ms, uint32_t &codigo);

private:
    void soltar();
    void *m_processo = nullptr;
};

std::wstring citar(const std::wstring &argumento); // como o Windows separa os argumentos de um programa
