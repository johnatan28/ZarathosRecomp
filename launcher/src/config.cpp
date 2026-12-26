#include "config.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <functional>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace
{
    constexpr size_t kMaiorArquivo = 64 * 1024, kMaiorCaminho = 1000;

    std::string_view aparar(std::string_view s)
    {
        const auto branco = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
        while (!s.empty() && branco(s.front()))
            s.remove_prefix(1);
        while (!s.empty() && branco(s.back()))
            s.remove_suffix(1);
        return s;
    }

    bool numero(std::string_view s, int menor, int maior, int &saida)
    {
        int v = 0;
        const auto [fim, erro] = std::from_chars(s.data(), s.data() + s.size(), v);
        if (erro != std::errc{} || fim != s.data() + s.size() || v < menor || v > maior)
            return false;
        saida = v;
        return true;
    }

    bool lista(std::string_view s, int maior, std::array<int, Config::kTeclas> &saida)
    {
        std::array<int, Config::kTeclas> v{};
        size_t n = 0;
        while (!s.empty())
        {
            const size_t barra = s.find('/');
            if (n == v.size() || !numero(aparar(s.substr(0, barra)), 1, maior, v[n++]))
                return false;
            s = barra == std::string_view::npos ? std::string_view{} : s.substr(barra + 1);
        }
        saida = v;
        return true;
    }

    std::string juntar(const std::array<int, Config::kTeclas> &v)
    {
        std::string s;
        for (int k : v)
            if (k != 0)
                s += (s.empty() ? "" : "/") + std::to_string(k);
        return s;
    }
}

fs::path caminho(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string texto(const fs::path &p)
{
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

bool utf8Valido(std::string_view s)
{
    for (size_t i = 0; i < s.size();)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (n == 0 || i + n > s.size())
            return false;
        unsigned valor = n == 1 ? c : c & (0x7Fu >> n);
        for (size_t k = 1; k < n; ++k)
        {
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80)
                return false;
            valor = valor << 6 | (d & 0x3Fu);
        }
        if ((n == 3 && (valor < 0x800 || (valor >= 0xD800 && valor < 0xE000))) || (n == 4 && (valor < 0x10000 || valor > 0x10FFFF)))
            return false;
        i += n;
    }
    return true;
}

Config::Teclas Config::teclasPadrao()
{
    return {{{258}, {341}, {345}, {257}, {265}, {262}, {264}, {263}, {340}, {344}, {81}, {69}, {86}, {67, 256, 259}, {88, 32}, {90},
             {87}, {83}, {65}, {68}, {73}, {75}, {74}, {76}}};
}
Config::Botoes Config::botoesPadrao() { return {13, 16, 17, 15, 1, 2, 3, 4, 10, 12, 9, 11, 5, 6, 7, 8}; }

std::string Config::textoTeclas() const
{
    std::string s;
    const Teclas padrao = teclasPadrao();
    for (size_t i = 0; i < kControles; ++i)
        if (teclas[i] != padrao[i])
            s += (s.empty() ? "" : ",") + std::string(kNomes[i]) + "=" + juntar(teclas[i]);
    return s;
}

std::string Config::textoBotoes() const
{
    std::string s;
    const Botoes padrao = botoesPadrao();
    for (size_t i = 0; i < kBotoes; ++i)
        if (botoes[i] != padrao[i])
            s += (s.empty() ? "" : ",") + std::string(kNomes[i]) + "=" + (botoes[i] != 0 ? std::to_string(botoes[i]) : "");
    return s;
}

Config lerConfigTexto(std::string_view t, int *ignoradas)
{
    Config c;
    int ruins = 0;
    if (t.starts_with("\xEF\xBB\xBF"))
        t.remove_prefix(3);
    if (t.size() > kMaiorArquivo)
    {
        t = {};
        ruins = 1;
    }
    const auto ligado = [](std::string_view v, bool &saida)
    {
        int n = 0;
        if (!numero(v, 0, 1, n))
            return false;
        saida = n == 1;
        return true;
    };
    const auto pasta = [](std::string_view v, bool podeVazio, std::string &saida)
    {
        if ((v.empty() && !podeVazio) || v.size() > kMaiorCaminho || !utf8Valido(v) ||
            std::any_of(v.begin(), v.end(), [](char x) { return static_cast<unsigned char>(x) < 32 || std::string_view("<>|\"?*").find(x) != std::string_view::npos; }))
            return false;
        saida = v;
        return true;
    };
    while (!t.empty())
    {
        const size_t fim = t.find('\n');
        const std::string_view linha = aparar(t.substr(0, fim));
        t = fim == std::string_view::npos ? std::string_view{} : t.substr(fim + 1);
        if (linha.empty() || linha.front() == '#' || linha.front() == ';')
            continue;
        const size_t igual = linha.find('=');
        if (igual == std::string_view::npos)
        {
            ++ruins;
            continue;
        }
        const std::string_view k = aparar(linha.substr(0, igual)), v = aparar(linha.substr(igual + 1));
        bool bom = false;
        if (k == "resolucao")
            bom = numero(v, 1, Config::kMaiorEscala, c.escala);
        else if (k == "tela_cheia")
            bom = ligado(v, c.telaCheia);
        else if (k == "monitor")
            bom = numero(v, 0, Config::kMaiorMonitor, c.monitor);
        else if (k == "tela_16x9")
            bom = ligado(v, c.telaLarga);
        else if (k == "texturas_hd")
            bom = ligado(v, c.texturas);
        else if (k == "pasta_texturas")
            bom = pasta(v, false, c.pastaTexturas);
        else if (k == "volume")
            bom = numero(v, 0, 100, c.volume);
        else if (k == "som_melhorado")
            bom = ligado(v, c.somMelhorado);
        else if (k == "idioma")
        {
            bom = std::find(Config::kIdiomas.begin(), Config::kIdiomas.end(), v) != Config::kIdiomas.end();
            if (bom)
                c.idioma = v;
        }
        else if (k == "idioma_do_jogo")
            bom = numero(v, 0, Config::kIdiomasDoJogo - 1, c.idiomaDoJogo);
        else if (k == "programa")
            bom = pasta(v, true, c.programa);
        else if (k == "jogo")
            bom = pasta(v, false, c.jogo);
        else if (k == "cartao")
            bom = pasta(v, false, c.cartao);
        else if (k == "cartao_inicial")
            bom = pasta(v, true, c.cartaoInicial);
        else if (k == "pasta_logs")
            bom = pasta(v, false, c.pastaLogs);
        else if (k.starts_with("tecla_") || k.starts_with("botao_"))
        {
            const bool tecla = k.front() == 't';
            const auto fimNomes = Config::kNomes.begin() + (tecla ? Config::kControles : Config::kBotoes);
            const auto nome = std::find(Config::kNomes.begin(), fimNomes, k.substr(6));
            const size_t i = static_cast<size_t>(nome - Config::kNomes.begin());
            if (nome != fimNomes && tecla)
                bom = lista(v, Config::kMaiorTecla, c.teclas[i]);
            else if (nome != fimNomes)
                bom = v.empty() ? (c.botoes[i] = 0, true) : numero(v, 1, Config::kMaiorBotao, c.botoes[i]);
        }
        ruins += !bom;
    }
    if (ignoradas != nullptr)
        *ignoradas = ruins;
    return c;
}

Config lerConfig(const fs::path &arquivo, int *ignoradas)
{
    std::ifstream in(arquivo, std::ios::binary);
    std::string t;
    if (in)
    {
        t.resize(kMaiorArquivo + 1); // o que passar disso nao e nosso
        in.read(t.data(), static_cast<std::streamsize>(t.size()));
        t.resize(static_cast<size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    }
    return lerConfigTexto(t, ignoradas);
}

std::string configTexto(const Config &c)
{
    std::string s = "# Escolhas do launcher do Zarathos Recomp. Linha apagada ou estragada volta ao padrao.\n";
    const auto linha = [&s](std::string_view k, const std::string &v) { s.append(k).append("=").append(v).append("\n"); };
    linha("resolucao", std::to_string(c.escala));
    linha("tela_cheia", c.telaCheia ? "1" : "0");
    linha("monitor", std::to_string(c.monitor));
    linha("tela_16x9", c.telaLarga ? "1" : "0");
    linha("texturas_hd", c.texturas ? "1" : "0");
    linha("pasta_texturas", c.pastaTexturas);
    linha("volume", std::to_string(c.volume));
    linha("som_melhorado", c.somMelhorado ? "1" : "0");
    linha("idioma", c.idioma);
    linha("idioma_do_jogo", std::to_string(c.idiomaDoJogo));
    linha("programa", c.programa);
    linha("jogo", c.jogo);
    linha("cartao", c.cartao);
    linha("cartao_inicial", c.cartaoInicial);
    linha("pasta_logs", c.pastaLogs);
    const Config padrao;
    for (size_t i = 0; i < Config::kControles; ++i) // so o que mudou
        if (c.teclas[i] != padrao.teclas[i])
            linha("tecla_" + std::string(Config::kNomes[i]), juntar(c.teclas[i]));
    for (size_t i = 0; i < Config::kBotoes; ++i)
        if (c.botoes[i] != padrao.botoes[i])
            linha("botao_" + std::string(Config::kNomes[i]), c.botoes[i] != 0 ? std::to_string(c.botoes[i]) : "");
    return s;
}

bool gravarConfig(const fs::path &arquivo, const Config &c)
{
    fs::path novo = arquivo;
    novo += ".novo";
    {
        std::ofstream out(novo, std::ios::binary | std::ios::trunc);
        out << configTexto(c);
        out.flush();
        if (!out)
        {
            std::error_code e;
            fs::remove(novo, e);
            return false;
        }
    }
    std::error_code erro;
    fs::rename(novo, arquivo, erro); // no Windows, troca o que existe
    if (erro)
        fs::remove(novo, erro);
    return !erro && fs::exists(arquivo, erro) && lerConfig(arquivo) == c;
}
