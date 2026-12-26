#pragma once

#include "disco.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

// A ISO do disco (ISO 9660, setores de 2048 bytes): reconhecer a versao sem copiar nada e, se for a certa, tirar os arquivos dela.
// A ISO so e lida. Ela pode vir de qualquer lugar, entao nada do que esta escrito nela e aceito sem conferir.

struct ArquivoDaIso
{
    std::filesystem::path nome; // "DATA/MOVIES/FMV.BIK"
    uint64_t onde = 0, tamanho = 0;
};

struct Iso
{
    std::filesystem::path caminho;
    DiscoAchado disco;
    std::vector<ArquivoDaIso> arquivos;
    uint64_t total = 0;
};
Iso lerIso(const std::filesystem::path &p);
bool ehIsoComprimida(const std::filesystem::path &p); // pelo nome: .chd, .cso, .zso, .gz

// Copia em outra thread. Tudo entra primeiro numa pasta provisoria, que so ganha o nome certo quando a copia terminou inteira:
// uma copia interrompida nunca parece um jogo pronto.
class Copia
{
public:
    enum class Estado
    {
        Parada,
        Copiando,
        Pronta,
        Cancelada,
        SemEspaco,
        Falhou
    };
    ~Copia() { cancelar(); }

    // O destino nao pode existir, ou tem de ser uma pasta vazia. Com `porCima`, pode ser uma copia estragada do jogo: so os
    // arquivos do disco sao trocados, e o resto da pasta fica.
    void comecar(Iso iso, const std::filesystem::path &destino, bool porCima = false);
    void cancelar();                                             // espera a thread sair; o que foi copiado e apagado
    Estado estado() const { return m_estado; }
    float parte() const; // 0 a 1
    uint64_t total() const { return m_iso.total; }
    const std::filesystem::path &destino() const { return m_destino; }
    std::string erro() const { return m_estado == Estado::Falhou ? m_erro : std::string{}; }

private:
    void copiar();
    bool porNoLugar();
    Iso m_iso;
    std::filesystem::path m_destino, m_provisoria;
    std::string m_erro;
    std::thread m_thread;
    std::atomic<Estado> m_estado{Estado::Parada};
    std::atomic<uint64_t> m_feito{0};
    std::atomic<bool> m_parar{false};
    bool m_porCima = false;
};
constexpr uint64_t kFolgaNoDisco = 64ull << 20;
// "game" ao lado do launcher; se ja houver outra coisa la, "game-2"... Nada que ja existe e tocado.
std::filesystem::path pastaLivre(const std::filesystem::path &raiz);
