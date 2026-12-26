#include "semjanela.h"
#include "montagem.h"

#include "iso.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cwchar>
#include <optional>
#include <thread>

namespace fs = std::filesystem;

namespace
{
    std::wstring variavel(const wchar_t *nome)
    {
        std::wstring v(GetEnvironmentVariableW(nome, nullptr, 0), L'\0');
        if (!v.empty())
            v.resize(GetEnvironmentVariableW(nome, v.data(), static_cast<DWORD>(v.size())));
        return v;
    }
}

std::string emGb(uint64_t bytes)
{
    const uint64_t d = (bytes * 10 + (1ull << 30) - 1) >> 30;
    return std::to_string(d / 10) + (idiomaEmUso() == Idioma::Ingles ? "." : ",") + std::to_string(d % 10);
}

std::pair<Frase, Frase> sobreODisco(Disco d)
{
    switch (d)
    {
    case Disco::Certo: return {Frase::DiscoCerto, Frase::DiscoCerto};
    case Disco::SemDados: return {Frase::LinhaSemDados, Frase::DiscoSemDados};
    case Disco::DadosDiferentes: return {Frase::DiscoDados, Frase::DiscoDados};
    case Disco::Europeia: return {Frase::LinhaEuropeu, Frase::DiscoEuropeu};
    case Disco::OutraTiragem: return {Frase::LinhaTiragem, Frase::DiscoTiragem};
    case Disco::OutroJogo: return {Frase::LinhaOutro, Frase::DiscoOutro};
    case Disco::NaoEhIso: return {Frase::NaoEhIso, Frase::NaoEhIso};
    case Disco::IsoComprimida: return {Frase::IsoComprimida, Frase::IsoComprimida};
    case Disco::IsoCortada: return {Frase::IsoCortada, Frase::IsoCortada};
    default: return {Frase::LinhaFalta, Frase::DiscoFalta};
    }
}

std::string valorDoDisco(const DiscoAchado &d)
{
    char crc[12];
    std::snprintf(crc, sizeof(crc), "%08X", d.crc);
    return d.qual == Disco::OutraTiragem ? crc : d.serie;
}

Linha lerLinha(const std::vector<fs::path> &a)
{
    Linha l;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const std::wstring &x = a[i].native();
        // --game=<caminho> ou --game <caminho>
        const auto valor = [&](std::wstring_view nome) -> std::optional<fs::path>
        {
            if (x == nome)
                return i + 1 < a.size() ? a[++i] : fs::path();
            if (x.size() > nome.size() && x.starts_with(nome) && x[nome.size()] == L'=')
                return fs::path(x.substr(nome.size() + 1));
            return std::nullopt;
        };
        if (x == L"--prepare")
            l.preparar = true;
        else if (x == L"--play")
            l.jogar = true;
        else if (x == L"--window")
            l.janela = true;
        else if (const auto iso = valor(L"--game"))
            l.iso = *iso;
        else if (const auto dados = valor(L"--data"))
            l.dados = *dados;
    }
    return l;
}

fs::path pastaDosDados(const Linha &l, const fs::path &doLauncher)
{
    fs::path p = l.dados;
    if (p.empty())
        p = variavel(L"RECOMPLAUNCHER_DATA");
    if (p.empty())
        return doLauncher;
    std::error_code e;
    fs::path inteira = fs::absolute(p, e).lexically_normal();
    if (e)
        return doLauncher;
    if (!inteira.has_filename() && inteira.has_relative_path()) // termina em barra
        inteira = inteira.parent_path();
    return inteira.make_preferred();
}

namespace
{
    constexpr double kParteDaCopia = 0.1; // do progresso inteiro, quando depois da copia ainda se monta o jogo

    int montar(const fs::path &pacote, const fs::path &dados, double antes, const Escreve &escreve)
    {
        Montagem m;
        m.comecar(pacote, dados, dados / L"game" / L"SLUS_213.06");
        for (std::string ultima; m.estado() == Montagem::Estado::Montando; std::this_thread::sleep_for(std::chrono::milliseconds(200)))
        {
            char parte[16];
            std::snprintf(parte, sizeof(parte), "%.2f ", antes + (1.0 - antes) * m.parte());
            const std::string linha = "progress " + std::string(parte) + m.etapa();
            if (linha != ultima)
                escreve(ultima = linha);
        }
        if (m.estado() == Montagem::Estado::Pronta)
        {
            escreve(std::string("progress 1 ") + frase(Frase::TPronto));
            return 0;
        }
        escreve(m.erro());
        return 1;
    }
}

int preparar(const Linha &l, const fs::path &doLauncher, const fs::path &dados, const Escreve &escreve)
{
    usarIdioma(escolherIdioma(lerConfig(dados / L"launcher.ini").idioma, GetUserDefaultUILanguage()));
    const auto recusar = [&](const std::string &motivo)
    {
        escreve("wrong-input game " + motivo);
        return 1;
    };
    const fs::path destino = dados / L"game";
    std::error_code e;
    Iso iso;
    if (!l.iso.empty()) // escolheram outra: ela tem de servir, mesmo com o jogo ja pronto
    {
        if (!fs::exists(l.iso, e))
            return recusar(frase(Frase::DiscoFalta));
        iso = lerIso(l.iso);
        if (iso.disco.qual != Disco::Certo)
            return recusar(frase(sobreODisco(iso.disco.qual).second, valorDoDisco(iso.disco)));
    }
    const bool monta = temMontagem(doLauncher);
    if (!monta && acharPrograma(doLauncher).empty()) // pacote incompleto: melhor dizer agora do que depois de copiar 2,4 GB
    {
        escreve(frase(Frase::MFaltaPrograma));
        return 1;
    }
    const bool copiado = reconhecerDisco(destino).qual == Disco::Certo;
    if (copiado && (!monta || !jogoMontado(doLauncher, dados).empty()))
    {
        escreve("progress 1 Already built"); // estas palavras sao do contrato: o RecompLauncher procura por elas
        return 0;
    }
    if (copiado) // outra versao do pacote, ou uma montagem que parou: a copia que ja existe serve
        return montar(doLauncher, dados, 0.0, escreve);
    if (l.iso.empty())
        return recusar(frase(Frase::MFaltaDisco));

    fs::create_directories(dados / L"texturas", e); // onde a pessoa pode por o pacote HD
    Copia copia;
    copia.comecar(iso, destino, true);
    for (int antes = -1; copia.estado() == Copia::Estado::Copiando; std::this_thread::sleep_for(std::chrono::milliseconds(100)))
    {
        const int agora = static_cast<int>(copia.parte() * 100.0f);
        if (agora == antes)
            continue;
        antes = agora;
        char parte[16];
        std::snprintf(parte, sizeof(parte), "%.2f ", agora / 100.0 * (monta ? kParteDaCopia : 1.0));
        escreve("progress " + std::string(parte) + frase(Frase::MCopiando, std::to_string(agora)));
    }
    const Copia::Estado fim = copia.estado();
    if (fim == Copia::Estado::Pronta && reconhecerDisco(destino).qual == Disco::Certo)
    {
        if (monta)
            return montar(doLauncher, dados, kParteDaCopia, escreve);
        escreve(std::string("progress 1 ") + frase(Frase::TPronto));
        return 0;
    }
    if (fim == Copia::Estado::SemEspaco)
        escreve(frase(Frase::MSemEspaco, emGb(copia.total() + kFolgaNoDisco)) + " " + texto(destino.root_path()));
    else
        escreve(std::string(frase(Frase::MCopiaParou)) + " " + copia.erro());
    return 1;
}

bool jogarDireto(const fs::path &doLauncher, const fs::path &dados, uint32_t &codigo)
{
    Config c = lerConfig(dados / L"launcher.ini");
    // No modo de tela cheia do RecompLauncher (controle, sofa), uma janela no meio da tela seria estranha.
    c.telaCheia = c.telaCheia || variavel(L"RECOMPLAUNCHER_MODE") == L"bigpicture";
    const Pecas p = acharPecas(c, dados, doLauncher);
    if (!p.temPrograma || p.disco.qual != Disco::Certo || !p.cartaoServe || !prepararCartao(p))
        return false;
    const fs::path partida = pastaDaPartida(p.logs);
    std::string erro;
    Processo jogo;
    if (partida.empty() || !jogo.abrir(montarAbertura(c, p, partida), erro))
        return false;
    while (!jogo.terminou(1000, codigo))
        ;
    return true;
}
