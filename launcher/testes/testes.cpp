// Testes do launcher sem janela: configuracao, busca das pecas e abertura do jogo com um programa falso (este mesmo exe com
// outro nome), numa pasta com espaco e acento. Uso: launcher_testes.exe [raiz do repositorio]
#include "../src/abrir.h"
#include "../src/config.h"
#include "../src/idiomas.h"
#include "../src/iso.h"
#include "../src/montagem.h"
#include "../src/semjanela.h"

#include "runtime/ps2_pad_map.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <regex>
#include <set>

namespace fs = std::filesystem;

namespace
{
    int g_falhas = 0, g_conferidos = 0;
    void confere(bool ok, const std::string &o)
    {
        ++g_conferidos;
        if (!ok)
        {
            ++g_falhas;
            std::printf("  FALHOU: %s\n", o.c_str());
        }
    }
    void escreve(const fs::path &p, const std::string &s) { std::ofstream(p, std::ios::binary) << s; }
    std::string le(const fs::path &p)
    {
        std::ifstream in(p, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    void ambiente(const wchar_t *k, const wchar_t *v) { SetEnvironmentVariableW(k, v); }

    // O programa falso: conta o que recebeu e sai com o codigo pedido pelo tamanho do argumento.
    int falso(int n, wchar_t **v)
    {
        std::ofstream out("recebido.txt", std::ios::binary); // na pasta em que foi aberto
        for (int i = 1; i < n; ++i)
            out << "arg=" << texto(fs::path(v[i])) << "\n";
        wchar_t *bloco = GetEnvironmentStringsW();
        for (const wchar_t *e = bloco; *e != L'\0'; e += wcslen(e) + 1)
            out << "env=" << texto(fs::path(e)) << "\n";
        std::puts("saida do falso");
        std::fputs("erro do falso\n", stderr);
        return 7;
    }

    void testaConfig(const fs::path &pasta)
    {
        const Config padrao;
        int ruins = -1;
        confere(lerConfig(pasta / "nao-existe.ini", &ruins) == padrao && ruins == 0, "arquivo ausente = padrao");
        escreve(pasta / "vazio.ini", "");
        confere(lerConfig(pasta / "vazio.ini", &ruins) == padrao && ruins == 0, "arquivo vazio = padrao");
        confere(lerConfig(pasta, &ruins) == padrao, "uma pasta no lugar do arquivo = padrao");

        Config c;
        c.escala = 6;
        c.telaCheia = c.telaLarga = c.texturas = false;
        c.monitor = 2;
        c.volume = 35;
        c.somMelhorado = true;
        c.idioma = "de";
        c.idiomaDoJogo = 4;
        c.pastaTexturas = "D:\\Jogos\\Texturas em HD\\ação";
        c.jogo = "C:\\Usuários\\José da Silva\\jogo\\SLUS_213.06";
        c.cartaoInicial = "..\\save\\memcard-slot1.bin";
        c.teclas[14] = {75, 80};
        c.teclas[3] = {};
        c.botoes[14] = 5;
        c.botoes[0] = 0;
        confere(gravarConfig(pasta / "tudo.ini", c) && lerConfig(pasta / "tudo.ini", &ruins) == c && ruins == 0, "grava e le tudo de volta");
        confere(gravarConfig(pasta / "tudo.ini", padrao) && lerConfig(pasta / "tudo.ini") == padrao, "grava por cima do que existe");
        confere(!fs::exists(pasta / "tudo.ini.novo"), "nao deixa o temporario para tras");
        confere(!gravarConfig(pasta / "pasta que nao existe" / "x.ini", c), "pasta que nao existe: avisa que nao gravou");
        {
            const HANDLE preso = CreateFileW((pasta / "tudo.ini").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            confere(!gravarConfig(pasta / "tudo.ini", c), "arquivo preso por outro programa: avisa");
            CloseHandle(preso);
            confere(lerConfig(pasta / "tudo.ini") == padrao, "e o antigo continua inteiro");
        }

        // Valores extremos ou estragados, um por um: cada um volta ao padrao e nao mexe nos outros.
        const std::string bons = "volume=40\n";
        for (const char *l : {"resolucao=0", "resolucao=7", "resolucao=-1", "resolucao=4x", "resolucao=", "resolucao=99999999999999999999", "resolucao=0x4", "resolucao=4.0",
                              "tela_cheia=2", "tela_cheia=sim", "monitor=-1", "monitor=17", "volume=101", "volume=-5", "volume=NaN", "som_melhorado=2", "som_melhorado=", "pasta_texturas=", "jogo=", "cartao=", "idioma=", "idioma=PT", "idioma=xx", "idioma_do_jogo=5", "idioma_do_jogo=-1",
                              "jogo=a|b", "jogo=a\"b", "jogo=\x01", "jogo=\xFF\xFE", "jogo=\xC3", "jogo=\xED\xA0\x80", "tecla_cross=512", "tecla_cross=0", "tecla_cross=1/2/3/4/5", "tecla_cross=88//32",
                              "tecla_pular=88", "botao_cross=18", "botao_lup=3", "sem igual", "=4", "nada=1"})
        {
            const Config lida = lerConfigTexto(bons + l + "\n", &ruins);
            Config esperada = padrao;
            esperada.volume = 40;
            confere(lida == esperada && ruins == 1, std::string("linha estragada: ") + l);
        }
        confere(lerConfigTexto("jogo=" + std::string(1001, 'a')) == padrao, "caminho comprido demais");
        confere(lerConfigTexto(std::string(70000, 'a')) == padrao, "arquivo grande demais");
        confere(lerConfigTexto("\xEF\xBB\xBF" "resolucao = 3 \r\n# nota\r\n; nota\r\n\r\nmonitor=2", &ruins).escala == 3 && ruins == 0, "BOM, espacos, CRLF e comentarios");
        confere(lerConfigTexto("resolucao=2\nresolucao=5\n").escala == 5, "repetida: vale a ultima");

        std::mt19937 r(25);
        std::string base = configTexto(c);
        for (int i = 0; i < 3000; ++i) // nunca trava, e o que sai sempre pode ser gravado e lido igual
        {
            std::string s = base;
            for (int k = 0, n = 1 + static_cast<int>(r() % 12); k < n && !s.empty(); ++k)
                if (r() % 4 == 0)
                    s.erase(r() % s.size(), r() % 40);
                else
                    s[r() % s.size()] = static_cast<char>(r());
            const Config lida = lerConfigTexto(s);
            if (lerConfigTexto(configTexto(lida)) != lida || lida.escala < 1 || lida.escala > 6 || lida.volume < 0 || lida.volume > 100)
            {
                confere(false, "texto estragado numero " + std::to_string(i));
                break;
            }
        }
    }

    void testaTeclas()
    {
        const PSPadMap jogo = PSPadMap::standard();
        const Config padrao;
        confere(std::equal(padrao.kNomes.begin(), padrao.kNomes.end(), jogo.kNames.begin(), jogo.kNames.end()), "os nomes dos controles sao os do jogo");
        confere(padrao.teclas == jogo.keys && padrao.botoes == jogo.buttons, "o padrao do launcher e o do jogo");
        confere(padrao.textoTeclas().empty() && padrao.textoBotoes().empty(), "no padrao, nada e mandado");
        Config c;
        c.teclas[14] = {75};
        c.teclas[3] = {80, 257};
        c.teclas[16] = {265};
        c.teclas[15] = {};
        c.botoes[14] = 5;
        c.botoes[1] = 0;
        PSPadMap lido = jogo;
        confere(lido.applyKeys(c.textoTeclas()) == 0 && lido.applyButtons(c.textoBotoes()) == 0, "o jogo aceita tudo: " + c.textoTeclas() + " " + c.textoBotoes());
        confere(lido.keys == c.teclas && lido.buttons == c.botoes, "e entende igual");
    }

    // As letras que uma fonte TrueType sabe desenhar (tabela cmap, formato 4).
    std::set<unsigned> letrasDaFonte(const std::string &d)
    {
        std::set<unsigned> v;
        const auto b16 = [&d](size_t i) { return i + 1 < d.size() ? static_cast<unsigned>(static_cast<unsigned char>(d[i]) << 8 | static_cast<unsigned char>(d[i + 1])) : 0u; };
        const auto b32 = [&](size_t i) { return b16(i) << 16 | b16(i + 2); };
        for (unsigned t = 0; t < b16(4); ++t)
            if (d.compare(12 + 16 * t, 4, "cmap") == 0)
                for (size_t c = b32(12 + 16 * t + 8), k = 0; k < b16(c + 2); ++k)
                    if (const size_t f = c + b32(c + 4 + 8 * k + 4); b16(f) == 4)
                        for (size_t n = b16(f + 6), i = 0; i < n; i += 2)
                            for (unsigned x = b16(f + 16 + n + i); x <= b16(f + 14 + i) && x != 0xFFFF; ++x)
                                v.insert(x);
        return v;
    }

    void testaIdiomas(const fs::path &repo)
    {
        const fs::path fontes = repo / "launcher" / "fontes";
        const std::set<unsigned> opcao = letrasDaFonte(le(fontes / "Bangers-Regular.ttf")), corrido = letrasDaFonte(le(fontes / "SairaCondensed-Medium.ttf")),
                                 forte = letrasDaFonte(le(fontes / "SairaCondensed-SemiBold.ttf"));
        confere(opcao.size() > 100 && corrido.size() > 100 && forte.size() > 100, "leu as fontes");
        const auto quantos = [](std::string_view s) { int n = 0; for (size_t i = 0; (i = s.find("{}", i)) != s.npos; ++i) ++n; return n; };
        for (int f = 0; f < static_cast<int>(Frase::kQuantas); ++f)
        {
            const std::string_view pt = frase(static_cast<Frase>(f), Idioma::Portugues);
            for (int i = 0; i < static_cast<int>(Idioma::kQuantos); ++i)
            {
                const std::string_view s = frase(static_cast<Frase>(f), static_cast<Idioma>(i));
                const std::string onde = " (frase " + std::to_string(f) + ", idioma " + std::to_string(i) + ": " + std::string(s.substr(0, 40)) + ")";
                confere(!s.empty() && utf8Valido(s) && s.front() != ' ' && s.back() != ' ' && s.find("  ") == s.npos, "frase vazia ou com espaco sobrando" + onde);
                confere(quantos(s) == quantos(pt), "os {} nao batem com o portugues" + onde);
                for (const char32_t c : fs::path(std::u8string(s.begin(), s.end())).u32string())
                    if (!corrido.contains(c) || !forte.contains(c) || !opcao.contains(c))
                    {
                        confere(false, "letra U+" + std::to_string(static_cast<unsigned>(c)) + " falta numa fonte" + onde);
                        break;
                    }
            }
        }
        confere(escolherIdioma("auto", 0x0416) == Idioma::Portugues && escolherIdioma("auto", 0x0816) == Idioma::Portugues && escolherIdioma("auto", 0x0409) == Idioma::Ingles &&
                    escolherIdioma("auto", 0x080A) == Idioma::Espanhol && escolherIdioma("auto", 0x0C0C) == Idioma::Frances && escolherIdioma("auto", 0x0C07) == Idioma::Alemao &&
                    escolherIdioma("auto", 0x0410) == Idioma::Italiano && escolherIdioma("auto", 0x0411) == Idioma::Ingles,
                "o idioma do Windows, em qualquer pais; o que nao temos vira ingles");
        confere(escolherIdioma("de", 0x0416) == Idioma::Alemao && escolherIdioma("pt", 0x0409) == Idioma::Portugues, "o escolhido vale mais que o do Windows");
        usarIdioma(Idioma::Ingles);
        confere(milhares(5056) == "5,056" && milhares(7) == "7" && milhares(1234567) == "1,234,567" && frase(Frase::NTexturas, "12") == "12 textures", "numeros e valores dentro da frase");
        usarIdioma(Idioma::Portugues);
        confere(milhares(5056) == "5.056", "e em portugues");
    }

    // Uma ISO 9660 pequena: setor 16 = descritor, 18 em diante = pastas, depois os arquivos. Os nomes entram como vierem, para
    // os testes poderem mentir.
    struct FazIso
    {
        struct No
        {
            std::string nome, dados;
            std::vector<No> dentro;
            bool pasta = false;
        };
        std::string b = std::string(18 * 2048, '\0');
        static void p32(std::string &s, size_t i, uint32_t v)
        {
            for (size_t k = 0; k < 4; ++k)
                s[i + k] = s[i + 7 - k] = static_cast<char>(v >> (8 * k));
        }
        static std::string registro(const std::string &nome, uint32_t setor, uint32_t bytes, bool pasta)
        {
            std::string r(33 + nome.size() + (nome.size() % 2 == 0), '\0');
            r[0] = static_cast<char>(r.size()), r[25] = pasta ? 2 : 0, r[32] = static_cast<char>(nome.size());
            p32(r, 2, setor), p32(r, 10, bytes);
            return r.replace(33, nome.size(), nome);
        }
        std::pair<uint32_t, uint32_t> grava(const No &n)
        {
            std::string d = n.dados;
            if (n.pasta)
            {
                d = registro(std::string(1, '\0'), 0, 2048, true) + registro("\x01", 0, 2048, true);
                for (const No &f : n.dentro)
                {
                    const auto [setor, bytes] = grava(f);
                    const std::string r = registro(f.nome, setor, bytes, f.pasta);
                    if (d.size() / 2048 != (d.size() + r.size() - 1) / 2048)
                        d.resize((d.size() / 2048 + 1) * 2048);
                    d += r;
                }
                d.resize((d.size() + 2047) / 2048 * 2048);
            }
            const uint32_t setor = static_cast<uint32_t>(b.size() / 2048);
            b += d;
            b.resize((b.size() + 2047) / 2048 * 2048);
            return {setor, static_cast<uint32_t>(d.size())};
        }
        explicit FazIso(std::vector<No> raiz)
        {
            const auto [setor, bytes] = grava({"", "", std::move(raiz), true});
            b.replace(16 * 2048, 7, "\x01" "CD001\x01");
            p32(b, 16 * 2048 + 80, static_cast<uint32_t>(b.size() / 2048));
            b.replace(16 * 2048 + 156, 34, registro(std::string(1, '\0'), setor, bytes, true));
        }
    };

    void testaIso(const fs::path &raiz, const fs::path &repo)
    {
        using No = FazIso::No;
        const fs::path casa = raiz / L"iso do João Игра", iso = casa / L"jogo.iso";
        fs::create_directories(casa);
        const auto eh = [&](const std::string &dados, Disco qual, const char *serie, const char *o)
        {
            escreve(iso, dados);
            const Iso i = lerIso(iso);
            confere(i.disco.qual == qual && i.disco.serie == serie, std::string("iso: ") + o + " (deu " + std::to_string(static_cast<int>(i.disco.qual)) + " " + i.disco.serie + ")");
            return i;
        };
        const auto cnf = [](const char *s) { return No{"SYSTEM.CNF;1", std::string("BOOT2 = cdrom0:\\") + s + ";1\r\nVER = 1.01\r\n", {}, false}; };
        eh("", Disco::NaoEhIso, "", "vazia");
        eh(std::string(100000, 'x'), Disco::NaoEhIso, "", "um arquivo qualquer");
        eh(FazIso({{"LEIAME.TXT;1", "oi", {}, false}}).b, Disco::NaoEhIso, "", "disco que nao e de PS2");
        eh(FazIso({cnf("SLES_543.17"), {"SLES_543.17;1", "elf", {}, false}}).b, Disco::Europeia, "SLES-54317", "europeia");
        eh(FazIso({cnf("SLUS_204.82")}).b, Disco::OutroJogo, "SLUS-20482", "outro jogo");
        eh(FazIso({cnf("SLUS_213.06"), {"SLUS_213.06;1", "elf", {}, false}}).b, Disco::OutraTiragem, "SLUS-21306", "executavel diferente");
        confere(lerIso(casa / L"nao existe.iso").disco.qual == Disco::NaoEhIso, "iso que nao existe");
        for (const wchar_t *n : {L"jogo.chd", L"jogo.CSO", L"jogo.gz"})
            confere(lerIso(casa / n).disco.qual == Disco::IsoComprimida, "iso comprimida");
        // Nomes que tentam sair da pasta ou apontar para um aparelho: a ISO inteira e recusada.
        for (const char *mau : {"..;1", "../FORA;1", "..\\FORA;1", "C:FORA;1", "A/B;1", "CON;1", "nul.txt;1", "COM1;1", ".;1", "TAB\t;1", ";1"})
            eh(FazIso({cnf("SLUS_213.06"), {"SLUS_213.06;1", "elf", {}, false}, {mau, "x", {}, false}}).b, Disco::NaoEhIso, "SLUS-21306", mau); // sem o nome mau seria OutraTiragem
        // Uma pasta que aponta para si mesma nao pode prender o launcher.
        // Oito pastas, cada uma com 30 atalhos para a seguinte: seguir todos levaria 30^7 passos.
        std::vector<No> escada;
        for (char k = '0'; k < '8'; ++k)
        {
            No d{std::string("PASTA") + k, "", {}, true};
            for (int i = 10; i < 40; ++i)
                d.dentro.push_back({std::string("ATALHO") + k + std::to_string(i), "", {}, true});
            escada.push_back(d);
        }
        std::string volta = FazIso(escada).b;
        for (size_t i = volta.find("ATALHO"); i != std::string::npos; i = volta.find("ATALHO", i + 1))
            if (const char k = volta[i + 6]; k < '7')
                volta.replace(i - 31, 16, volta.substr(volta.rfind(std::string("PASTA") + static_cast<char>(k + 1)) - 31, 16));
        const ULONGLONG t0 = GetTickCount64();
        eh(volta, Disco::NaoEhIso, "", "atalhos em cascata");
        confere(GetTickCount64() - t0 < 2000, "e sem demora");

        const std::string grande(5u << 20, 'g');
        const std::vector<No> arvore{cnf("SLUS_213.06"), {"DATA", "", {{"MOVIES", "", {{"FMV.BIK;1", grande, {}, false}, {"VAZIO.;1", "", {}, false}}, true}, {"X.TXT;1", "xis", {}, false}}, true}, {"GR.ARC;1", "dados", {}, false}};
        FazIso f(arvore);
        escreve(iso, f.b);
        Iso lida = lerIso(iso);
        confere(lida.arquivos.size() == 5 && lida.total == grande.size() + 8 + arvore[0].dados.size(), "lista os arquivos e as pastas");
        const auto espera = [](Copia &c) { while (c.estado() == Copia::Estado::Copiando) Sleep(5); return c.estado(); };
        const auto limpo = [&] { for (const auto &x : fs::directory_iterator(casa)) if (x.path().filename().wstring().find(L"copiando") != std::wstring::npos) return false; return true; };
        {
            Copia c;
            confere(pastaLivre(casa) == casa / "game", "a pasta padrao");
            c.comecar(lida, pastaLivre(casa));
            confere(espera(c) == Copia::Estado::Pronta && c.parte() == 1.0f && limpo(), "copia inteira: " + c.erro());
            confere(le(casa / "game" / "DATA" / "MOVIES" / "FMV.BIK") == grande && le(casa / "game" / "DATA" / "X.TXT") == "xis" && fs::is_regular_file(casa / "game" / "DATA" / "MOVIES" / "VAZIO") &&
                        le(casa / "game" / "GR.ARC") == "dados" && le(iso) == f.b,
                    "conteudo igual, e a iso como estava");
            confere(pastaLivre(casa) == casa / "game-2", "com a pasta ocupada, usa outra");
            c.comecar(lida, casa / "game");
            confere(espera(c) == Copia::Estado::Falhou && limpo() && le(casa / "game" / "GR.ARC") == "dados", "nunca por cima de uma pasta com arquivos");
            fs::create_directory(casa / "game-2");
            confere(pastaLivre(casa) == casa / "game-2", "pasta vazia serve");
            c.comecar(lida, casa / "game-2");
            confere(espera(c) == Copia::Estado::Pronta, "e recebe a copia");
        }
        {
            Copia c; // cancelar, e sobra de uma copia interrompida
            fs::create_directories(casa / "game-3.copiando-zarathos");
            escreve(casa / "game-3.copiando-zarathos" / "SOBRA", "velho");
            Iso longa = lida;
            for (int i = 0; i < 400; ++i)
                longa.arquivos.push_back({fs::path("B" + std::to_string(i)), lida.arquivos[1].onde, 5u << 20}), longa.total += 5u << 20;
            c.comecar(longa, casa / "game-3");
            Sleep(60);
            c.cancelar();
            confere(c.estado() == Copia::Estado::Cancelada && limpo() && !fs::exists(casa / "game-3"), "cancelar nao deixa nada");
            longa.total = 1ull << 60;
            c.comecar(longa, casa / "game-3");
            confere(espera(c) == Copia::Estado::SemEspaco && limpo() && !fs::exists(casa / "game-3"), "sem espaco: nem comeca");
            fs::resize_file(iso, f.b.size() - 4096); // a iso encolheu depois de lida (pendrive tirado, por exemplo)
            Iso curta = lida;
            curta.arquivos = {{fs::path("FIM"), f.b.size() - 6144, 6144}};
            c.comecar(curta, casa / "game-3");
            confere(espera(c) == Copia::Estado::Falhou && !c.erro().empty() && limpo() && !fs::exists(casa / "game-3"), "leitura que falha no meio");
            fs::resize_file(iso, 0), escreve(iso, f.b);
            c.comecar(lida, casa / L"game" / L"GR.ARC" / L"x"); // onde nao da para criar pasta
            confere(espera(c) == Copia::Estado::Falhou, "destino impossivel");
            // Por cima de uma copia estragada: troca os arquivos do disco e nao toca no resto.
            const fs::path velha = casa / "velha";
            fs::create_directories(velha / "DATA"), fs::create_directories(velha / "mc0");
            escreve(velha / "GR.ARC", "metade"), escreve(velha / "DATA" / "X.TXT", "errado"), escreve(velha / "mc0" / "meu", "save"), escreve(velha / "SLUS_213.06", "velho");
            c.comecar(lida, velha, true);
            confere(espera(c) == Copia::Estado::Pronta && limpo() && le(velha / "GR.ARC") == "dados" && le(velha / "DATA" / "X.TXT") == "xis" && le(velha / "DATA" / "MOVIES" / "FMV.BIK") == grande &&
                        le(velha / "mc0" / "meu") == "save",
                    "por cima: os do disco trocados, o resto como estava");
            confere(!fs::exists(velha / "SLUS_213.06"), "o executavel antigo saiu (esta iso de teste nao tem um)");
            fs::remove(velha / "GR.ARC"), fs::create_directories(velha / "GR.ARC" / "ocupada"); // uma pasta no lugar de um arquivo
            escreve(velha / "SLUS_213.06", "velho");
            c.comecar(lida, velha, true);
            confere(espera(c) == Copia::Estado::Falhou && limpo() && !fs::exists(velha / "SLUS_213.06") && le(velha / "mc0" / "meu") == "save", "se nao da, a pasta nao parece um jogo pronto");
        }
        // Estragos ao acaso no indice: nunca cai, nunca aceita um nome que saia da pasta.
        const std::string boa = FazIso({cnf("SLUS_213.06"), {"DATA", "", {{"X.TXT;1", "xis", {}, false}}, true}}).b;
        uint32_t acaso = 12345;
        const auto sorte = [&acaso](uint32_t n) { acaso = acaso * 1664525u + 1013904223u; return (acaso >> 8) % n; };
        bool dentro = true;
        for (int i = 0; i < 1500; ++i)
        {
            std::string m = boa;
            for (uint32_t k = sorte(6) + 1; k > 0; --k)
                m[16 * 2048 + sorte(static_cast<uint32_t>(m.size()) - 16 * 2048)] = static_cast<char>(sorte(256));
            if (sorte(5) == 0)
                m.resize(sorte(static_cast<uint32_t>(m.size())));
            escreve(iso, m);
            for (const ArquivoDaIso &a : lerIso(iso).arquivos)
                for (const fs::path &pedaco : a.nome)
                    dentro = dentro && a.nome.is_relative() && pedaco != ".." && pedaco.wstring().find(L':') == std::wstring::npos;
        }
        confere(dentro, "iso estragada: todo nome fica dentro da pasta");

        // A certa, com o executavel verdadeiro. O GR.ARC e so o tamanho: 589 MB de zeros no fim da ISO.
        const fs::path elf = repo.empty() ? fs::path() : repo / L"game" / L"SLUS_213.06";
        confere(fs::is_regular_file(elf), "precisa do executavel do repositorio");
        std::string certa = FazIso({cnf("SLUS_213.06"), {"SLUS_213.06;1", le(elf), {}, false}, {"GR.ARC;1", "z", {}, false}}).b;
        eh(certa, Disco::DadosDiferentes, "SLUS-21306", "GR.ARC curto");
        const size_t arc = certa.rfind("GR.ARC;1") - 33;
        FazIso::p32(certa, arc + 2, static_cast<uint32_t>(certa.size() / 2048)), FazIso::p32(certa, arc + 10, static_cast<uint32_t>(kTamanhoDoArc));
        FazIso::p32(certa, 16 * 2048 + 80, static_cast<uint32_t>((certa.size() + kTamanhoDoArc + 2047) / 2048));
        eh(certa, Disco::IsoCortada, "SLUS-21306", "cortada no meio");
        fs::resize_file(iso, certa.size() + kTamanhoDoArc);
        lida = lerIso(iso);
        confere(lida.disco.qual == Disco::Certo && lida.arquivos.size() == 3, "a americana");
    }

    std::vector<fs::path> partes(std::initializer_list<const wchar_t *> l) { return {l.begin(), l.end()}; }

    void testaSemJanela(const fs::path &raiz, const fs::path &repo)
    {
        const fs::path casa = raiz / L"programa é", dados = raiz / L"dados do João" / L"recompdata";
        fs::create_directories(casa), fs::create_directories(dados);
        Linha l = lerLinha(partes({L"--prepare", L"--game=C:\\jogos do João\\jogo.iso", L"--data", L"D:\\x y"}));
        confere(l.preparar && !l.jogar && !l.janela && l.iso == L"C:\\jogos do João\\jogo.iso" && l.dados == L"D:\\x y", "linha do --prepare");
        l = lerLinha(partes({L"--data=D:\\a=b", L"--play", L"--game", L"x.iso", L"--outra", L"solta"}));
        confere(l.jogar && !l.preparar && l.dados == L"D:\\a=b" && l.iso == L"x.iso", "os dois jeitos de dar o valor, e o que nao conhece e ignorado");
        l = lerLinha(partes({L"--play", L"--window", L"--game", L""}));
        confere(l.jogar && l.janela && l.iso.empty(), "--window");
        confere(lerLinha(partes({L"--data"})).dados.empty() && lerLinha(partes({L"--gamer=x", L"--prepared"})).iso.empty() && !lerLinha(partes({L"--prepared"})).preparar, "valor que falta e nomes parecidos");
        confere(lerLinha({}).iso.empty() && !lerLinha({}).jogar, "sem argumentos");

        ambiente(L"RECOMPLAUNCHER_DATA", nullptr);
        confere(pastaDosDados({}, casa) == casa, "sem nada, a pasta do launcher, como sempre foi");
        ambiente(L"RECOMPLAUNCHER_DATA", (dados.wstring() + L"\\").c_str());
        confere(pastaDosDados({}, casa) == dados, "RECOMPLAUNCHER_DATA, com barra no fim");
        confere(pastaDosDados(lerLinha(partes({L"--data", L"Z:\\outra"})), casa) == L"Z:\\outra", "--data vale mais");
        confere(pastaDosDados(lerLinha(partes({L"--data", L"C:\\"})), casa) == L"C:\\", "a raiz de um disco");
        confere(pastaDosDados(lerLinha(partes({L"--data", L"aqui"})), casa).is_absolute(), "um caminho relativo vira inteiro");
        ambiente(L"RECOMPLAUNCHER_DATA", nullptr);

        // As pecas: o programa fica com o launcher, o resto com os dados.
        escreve(casa / L"ZarathosRecomp-v9.exe", "x");
        escreve(dados / L"ZarathosRecomp-v1.exe", "nao e este");
        const Pecas p = acharPecas(Config{}, dados, casa);
        confere(p.programa == casa / L"ZarathosRecomp-v9.exe" && p.jogo == dados / L"game" / L"SLUS_213.06" && p.cartao == dados / L"save" / L"memcard-slot1.bin" && p.logs == dados / L"logs" && p.texturas == dados / L"texturas",
                "programa de um lado, dados do outro");

        std::vector<std::string> saida;
        const auto roda = [&](std::initializer_list<const wchar_t *> a)
        {
            saida.clear();
            return preparar(lerLinha(partes(a)), casa, dados, [&saida](const std::string &s) { saida.push_back(s); });
        };
        escreve(dados / L"launcher.ini", "idioma=en\n");
        const fs::path iso = raiz / L"jogo.iso";
        confere(roda({L"--prepare"}) != 0 && saida.size() == 1 && saida[0].starts_with("wrong-input game "), "sem a ISO e sem o jogo pronto");
        confere(roda({L"--prepare", L"--game", L"C:\\nao existe.iso"}) != 0 && saida.back().starts_with("wrong-input game "), "ISO que nao existe");
        escreve(iso, "nada");
        confere(roda({L"--prepare", L"--game", iso.c_str()}) != 0 && saida.back() == std::string("wrong-input game ") + frase(Frase::NaoEhIso, Idioma::Ingles), "nao e uma ISO, no idioma escolhido");
        using No = FazIso::No;
        escreve(iso, FazIso({No{"SYSTEM.CNF;1", "BOOT2 = cdrom0:\\SLES_543.17;1\r\n", {}, false}, No{"SLES_543.17;1", "elf", {}, false}}).b);
        confere(roda({L"--prepare", L"--game", iso.c_str()}) != 0 && saida.size() == 1 && saida[0].starts_with("wrong-input game ") && saida[0].find("SLUS-21306") != std::string::npos, "a europeia e recusada, dizendo qual serve");
        confere(!fs::exists(dados / L"game") && !fs::exists(dados / L"texturas"), "recusar nao cria nada");

        // A copia inteira de verdade: executavel do repositorio e um GR.ARC so de zeros, do tamanho certo.
        const fs::path elf = repo.empty() ? fs::path() : repo / L"game" / L"SLUS_213.06";
        std::string certa = FazIso({No{"SYSTEM.CNF;1", "BOOT2 = cdrom0:\\SLUS_213.06;1\r\n", {}, false}, No{"SLUS_213.06;1", le(elf), {}, false}, No{"GR.ARC;1", "z", {}, false}}).b;
        const size_t arc = certa.rfind("GR.ARC;1") - 33;
        FazIso::p32(certa, arc + 2, static_cast<uint32_t>(certa.size() / 2048)), FazIso::p32(certa, arc + 10, static_cast<uint32_t>(kTamanhoDoArc));
        FazIso::p32(certa, 16 * 2048 + 80, static_cast<uint32_t>((certa.size() + kTamanhoDoArc + 2047) / 2048));
        escreve(iso, certa);
        fs::resize_file(iso, certa.size() + kTamanhoDoArc);
        fs::create_directories(dados / L"game"), escreve(dados / L"game" / L"GR.ARC", "copia que parou no meio");
        confere(roda({L"--prepare", L"--game", iso.c_str()}) == 0 && saida.size() > 2, "copia pela ISO");
        float antes = -1.0f;
        bool emOrdem = true;
        for (const std::string &s : saida)
        {
            float v = -1.0f;
            emOrdem = emOrdem && std::sscanf(s.c_str(), "progress %f ", &v) == 1 && v >= antes && v <= 1.0f && s.size() > 14;
            antes = v;
        }
        confere(emOrdem && antes == 1.0f, "so linhas progress, de 0 a 1 e sem voltar");
        confere(reconhecerDisco(dados / L"game").qual == Disco::Certo && fs::is_directory(dados / L"texturas"), "o jogo esta no lugar");
        for (const auto &x : {roda({L"--prepare", L"--game", iso.c_str()}), roda({L"--prepare"})})
            confere(x == 0 && saida == std::vector<std::string>{"progress 1 Already built"}, "pronto antes: nao copia de novo, com ou sem a ISO");
        escreve(iso, "outra coisa");
        confere(roda({L"--prepare", L"--game", iso.c_str()}) != 0 && reconhecerDisco(dados / L"game").qual == Disco::Certo, "uma ISO errada e recusada, e o jogo pronto fica");
        fs::remove(casa / L"ZarathosRecomp-v9.exe");
        confere(roda({L"--prepare"}) != 0 && saida.back() == frase(Frase::MFaltaPrograma, Idioma::Ingles), "pacote sem o programa do jogo");
        uint32_t codigo = 77;
        confere(!jogarDireto(casa, dados, codigo) && codigo == 77 && !fs::exists(dados / L"logs"), "--play sem o programa: nao abre nada, e a janela explica");
        usarIdioma(Idioma::Portugues);
    }

    // O jogo montado no PC de quem joga: quando vale, quando nao vale, e o que o prepare.py conta.
    void testaMontagem(const fs::path &raiz)
    {
        const fs::path pacote = raiz / L"pacote é", dados = raiz / L"dados do pacote";
        fs::create_directories(pacote / L"runtime" / L"setup"), fs::create_directories(dados / L"build");
        const auto pecas = [&] { return acharPecas(Config{}, dados, pacote); };
        escreve(pacote / L"ZarathosRecomp-v9.exe", "x");
        confere(!temMontagem(pacote) && versaoDoPacote(pacote).empty() && pecas().programa == pacote / L"ZarathosRecomp-v9.exe" && pecas().bibliotecas.empty(), "fora de um pacote, vale o programa ao lado");
        escreve(pacote / L"runtime" / L"setup" / L"prepare.py", "x");
        escreve(pacote / L"runtime" / L"build_id.txt", "0.2.0 abc123\n");
        confere(temMontagem(pacote) && versaoDoPacote(pacote) == "v0.2.0" && !pecas().temPrograma, "num pacote, so vale o que foi montado");
        const fs::path exe = dados / L"build" / L"ZarathosRecomp.exe", marca = dados / L"build" / L"prepared.json";
        escreve(exe, "x");
        confere(jogoMontado(pacote, dados).empty(), "sem o prepared.json, a montagem nao acabou");
        escreve(marca, "{\n \"build_id\": \"abc1234\",\n \"version\": \"0.2.0\"\n}");
        confere(jogoMontado(pacote, dados).empty(), "montado por um pacote diferente");
        escreve(marca, "{\n \"build_id\": \"abc123\",\n \"version\": \"0.1.0\"\n}");
        confere(pecas().programa == exe && pecas().bibliotecas == pacote, "versao nova que nao muda a montagem aproveita a antiga; as DLLs vem do pacote");
        fs::remove(exe);
        confere(!pecas().temPrograma, "a marca sozinha nao basta");

        usarIdioma(Idioma::Ingles);
        Montagem m;
        m.ouvir("progress 0.150 translate 100\r"), m.ouvir("progress 0.420 compile 34");
        confere(m.parte() > 0.41f && m.parte() < 0.43f && m.etapa() == "Compiling the game for this PC: 34%", "linha de progresso");
        m.ouvir("progress 0.1 compile 35"), m.ouvir(""), m.ouvir("progress"), m.ouvir("warning x"), m.ouvir("progress 7 compile 900");
        confere(m.parte() == 1.0f && m.etapa().ends_with(" 100%") && m.erro().empty(), "nunca volta, nunca passa de 1, e ignora o que nao conhece");
        m.ouvir("error space 2.1");
        confere(m.erro().find("needs 2.1 GB") != std::string::npos, "falta espaco");
        m.ouvir("error blocked clang++.exe");
        confere(m.erro().find("clang++.exe") != std::string::npos && m.erro().find("ANTIVIRUS.txt") != std::string::npos, "antivirus");
        m.comecar(pacote, dados, dados / L"x");
        while (m.estado() == Montagem::Estado::Montando)
            Sleep(5);
        confere(m.estado() == Montagem::Estado::Falhou && m.erro().find("python.exe") != std::string::npos, "pacote sem o Python: " + m.erro());
        m.cancelar(), m.cancelar();
        usarIdioma(Idioma::Portugues);
    }

    // O recomplauncher.json: tudo o que ele escreve no launcher.ini tem de ser aceito, e os padroes que ele diz tem de ser os nossos.
    void testaManifesto(const fs::path &repo)
    {
        const std::string m = repo.empty() ? "" : le(repo / L"recomplauncher.json");
        confere(!m.empty(), "precisa do recomplauncher.json do repositorio");
        const std::regex bloco("\"(set|defaults)\": \\{ \"([a-z0-9_]+)\": \"([^\"]*)\" \\}");
        std::set<std::string> escritas, padroes;
        for (std::sregex_iterator i(m.begin(), m.end(), bloco), fim; i != fim; ++i)
        {
            const std::string chave = (*i)[2], linha = chave + "=" + (*i)[3].str() + "\n";
            int ruins = -1;
            const Config c = lerConfigTexto(linha, &ruins);
            confere(ruins == 0, "manifesto: o launcher.ini aceita " + linha);
            if ((*i)[1] == "defaults")
                confere(c == Config{}, "manifesto: o padrao de " + chave + " e o mesmo do launcher"), padroes.insert(chave);
            else
                escritas.insert(chave);
        }
        escritas.insert("volume"); // de arrastar: nao tem "set"
        confere(escritas == padroes && escritas.size() == 7, "manifesto: toda escolha tem padrao (" + std::to_string(escritas.size()) + ")");
        for (const char *s : {"--prepare", "--play", "--data", "--game={input:game}", "ZarathosLauncher.exe"})
            confere(m.find(std::string("\"") + s + "\"") != std::string::npos, std::string("manifesto: usa ") + s);
        // Pedido do dono: Jogar abre a janela do launcher. Ir direto ao jogo e escolha de quem joga ("Play Opens").
        confere(std::regex_search(m, std::regex("\"args\": \\[\"--data\", \"\\{data\\}\"\\],\\s*\"opens\": \"launcher\"")), "manifesto: Jogar abre o launcher");
        confere(std::regex_search(m, std::regex("\"Zarathos launcher\", \"args\": \\[\\] \\},\\s*\\{ \"label\": \"The game\", \"args\": \\[\"--play\"\\]")), "manifesto: ir direto ao jogo e uma escolha");
        const Config padrao;
        for (const std::string &s : {"{data}/" + padrao.jogo, "{data}/" + padrao.pastaLogs, "{data}/" + padrao.pastaTexturas, "{data}/" + texto(caminho(padrao.cartao).parent_path())})
            confere(m.find("\"" + s + "\"") != std::string::npos, "manifesto: aponta para " + s);
    }

    void testaCitar()
    {
        const std::vector<std::wstring> dificeis{L"simples", L"com espaço", L"", L"termina com barra\\", L"C:\\pasta com espaço\\", L"aspas \" no meio", L"\\\" barra e aspa",
                                                 L"a\\\\\"b c\\\\", L"tab\taqui", L"José & Cia (1)", L"%PATH% ^ !x!"};
        std::wstring linha = L"programa.exe";
        for (const auto &a : dificeis)
            linha += L" " + citar(a);
        int n = 0;
        wchar_t **v = CommandLineToArgvW(linha.c_str(), &n);
        bool igual = n == static_cast<int>(dificeis.size()) + 1;
        for (size_t i = 0; igual && i < dificeis.size(); ++i)
            igual = dificeis[i] == v[i + 1];
        confere(igual, "o Windows separa os argumentos como foram dados");
        LocalFree(v);
    }

    void testaAbertura(const fs::path &raiz, const fs::path &eu, const fs::path &repo)
    {
        const fs::path casa = raiz / L"Ghost Rider é ação (1)";
        fs::create_directories(casa / L"jogo do João");
        fs::create_directories(casa / L"texturas");
        Config c;
        c.jogo = "jogo do João/SLUS_213.06";
        c.cartao = "meu save/cartão.bin";
        c.cartaoInicial = "original.bin";
        c.escala = 3;
        c.monitor = 2;
        c.volume = 55;
        c.somMelhorado = true;
        c.telaLarga = false;
        c.teclas[14] = {75};
        Pecas p = acharPecas(c, casa, casa);
        confere(!p.temPrograma && p.disco.qual == Disco::Falta && !p.pronto(), "pasta vazia: falta tudo");
        fs::copy_file(eu, casa / L"ZarathosRecomp-falso.exe");
        const fs::path disco = casa / L"jogo do João";
        const auto eh = [&](Disco qual, const char *serie, const char *o)
        {
            const DiscoAchado d = reconhecerDisco(disco);
            confere(d.qual == qual && d.serie == serie, std::string("disco: ") + o + " (deu " + std::to_string(static_cast<int>(d.qual)) + " " + d.serie + ")");
        };
        eh(Disco::Falta, "", "pasta vazia");
        escreve(disco / L"SYSTEM.CNF", "BOOT2 = cdrom0:\\SLES_543.17;1\r\nVER = 1.00\r\nVMODE = PAL\r\n");
        eh(Disco::Europeia, "SLES-54317", "europeia, pelo SYSTEM.CNF");
        fs::remove(disco / L"SYSTEM.CNF");
        escreve(disco / L"sles_543.17", "elf");
        eh(Disco::Europeia, "SLES-54317", "europeia, pelo nome do executavel, em minusculas");
        fs::remove(disco / L"sles_543.17");
        escreve(disco / L"SYSTEM.CNF", "BOOT2 = cdrom0:\\SLUS_204.82;1");
        eh(Disco::OutroJogo, "SLUS-20482", "outro jogo");
        escreve(disco / L"SYSTEM.CNF", "BOOT2 = cdrom0:\\SLUS_213.06;1\r\nVER = 1.01\r\nVMODE = NTSC\r\n");
        eh(Disco::Falta, "SLUS-21306", "americana sem o executavel");
        escreve(disco / L"SLUS_213.06", "elf");
        eh(Disco::OutraTiragem, "SLUS-21306", "executavel de outro tamanho");
        {
            bool ok = false;
            confere(crc32DoArquivo(disco / L"SLUS_213.06", ok) == 0xDCC4301Fu && ok, "o CRC-32 e o de sempre"); // zlib.crc32(b"elf")
            confere((crc32DoArquivo(disco / L"nao existe", ok), !ok), "e avisa quando nao leu");
        }
        // Com o executavel verdadeiro (do repositorio, se o teste souber onde ele esta).
        const fs::path elf = repo.empty() ? fs::path() : repo / L"game" / L"SLUS_213.06";
        const bool temElf = fs::is_regular_file(elf);
        if (temElf)
        {
            std::string e = le(elf);
            e[3000000] ^= 1;
            escreve(disco / L"SLUS_213.06", e);
            eh(Disco::OutraTiragem, "SLUS-21306", "um bit diferente");
            fs::copy_file(elf, disco / L"SLUS_213.06", fs::copy_options::overwrite_existing);
            eh(Disco::SemDados, "SLUS-21306", "sem o GR.ARC");
            escreve(disco / L"GR.ARC", "curto");
            eh(Disco::DadosDiferentes, "SLUS-21306", "GR.ARC pela metade");
            fs::resize_file(disco / L"GR.ARC", kTamanhoDoArc);
            eh(Disco::Certo, "SLUS-21306", "a americana");
        }
        confere(temElf, "o teste completo precisa da raiz do repositorio, com game/SLUS_213.06 nela");
        p = acharPecas(c, casa, casa);
        confere(p.temPrograma && p.discoServe(), "programa e disco no lugar");
        std::string save = "Sony PS2 Memory Card Format 1.2.0.0";
        save.resize(kTamanhoDoCartao, 'x');
        escreve(casa / L"original.bin", save);
        // So cartao de verdade: o jogo gravaria por cima de qualquer outra coisa.
        const fs::path teste = casa / L"outro.bin";
        confere(!ehCartao(teste) && !ehCartao(casa), "nem o que nao existe nem pasta");
        escreve(teste, std::string(kTamanhoDoCartao, '\xFF'));
        confere(ehCartao(teste), "em branco serve");
        for (const std::string &s : {std::string(), std::string("Sony PS2 Memory Card Format"), std::string(kTamanhoDoCartao, 'a'), save + "x", save.substr(1),
                                     [&] { std::string ecc = save; ecc.resize(8650752, 'x'); return ecc; }()})
        {
            escreve(teste, s);
            Config d = c;
            d.cartao = "outro.bin";
            confere(!ehCartao(teste) && !acharPecas(d, casa, casa).pronto(), "nao e cartao deste jogo: " + std::to_string(s.size()) + " bytes");
        }
        for (const wchar_t *t : {L"a.dds", L"b.DDS", L"c.png", L"dds"})
            escreve(casa / L"texturas" / t, "x");
        p = acharPecas(c, casa, casa);
        confere(p.pronto() && p.programa.filename() == L"ZarathosRecomp-falso.exe", "acha o programa e o jogo sozinho");
        confere(p.quantasTexturas == 2, "conta so os .dds");
        {
            Config d = c;
            d.jogo = "jogo do João"; // a pasta serve
            confere(acharPecas(d, casa, casa).pronto(), "aceita a pasta no lugar do arquivo");
            d.programa = "sumiu.exe";
            confere(acharPecas(d, casa, casa).temPrograma, "programa escolhido sumiu: usa o que esta ao lado");
        }

        const auto antes = fs::last_write_time(casa / L"original.bin");
        confere(prepararCartao(p) && le(p.cartao) == save, "primeira vez: o cartao vira uma copia do original");
        std::string progresso = save;
        progresso[5000000] = 'P';
        escreve(p.cartao, progresso);
        confere(prepararCartao(p) && le(p.cartao) == progresso, "depois disso nunca mais copia por cima");
        confere(le(casa / L"original.bin") == save && fs::last_write_time(casa / L"original.bin") == antes, "o original nao foi tocado");

        // Chaves herdadas de fora nao podem chegar ao jogo; as dele, sim; o resto do ambiente continua.
        ambiente(L"PS2X_GPU_SCALE", L"9");
        ambiente(L"zr_god", L"1");
        ambiente(L"ZR_VELHA", L"1");
        ambiente(L"OUTRA_COISA", L"é isso");
        const fs::path partida = pastaDaPartida(p.logs);
        confere(!partida.empty() && fs::is_directory(partida / L"build") && partida.parent_path() == casa / L"logs", "cria a pasta da partida");
        const fs::path outra = pastaDaPartida(p.logs);
        confere(!outra.empty() && outra != partida, "duas no mesmo segundo nao se misturam");
        Processo jogo;
        std::string erro;
        const Abertura a = montarAbertura(c, p, partida);
        confere(jogo.abrir(a, erro) && jogo.aberto(), "abre: " + erro);
        uint32_t codigo = 0;
        confere(jogo.terminou(20000, codigo) && codigo == 7 && !jogo.aberto(), "espera e traz o codigo de saida: " + std::to_string(codigo));
        confere(le(partida / L"stdout.log").starts_with("saida do falso") && le(partida / L"stderr.log").starts_with("erro do falso"), "guarda os dois logs");

        std::set<std::string> args;
        std::map<std::string, std::string> env;
        std::ifstream in(partida / L"recebido.txt", std::ios::binary);
        for (std::string l; std::getline(in, l);)
            if (l.starts_with("arg="))
                args.insert(l.substr(4));
            else if (const size_t i = l.find('=', 5); l.starts_with("env=") && i != std::string::npos)
                env[l.substr(4, i - 4)] = l.substr(i + 1);
        confere(args == std::set<std::string>{texto(p.jogo)}, "um argumento so, com espaco e acento inteiros");
        confere(env["ZR_MC_IMAGE"] == texto(p.cartao) && env["PS2X_GPU_TEXPACK"] == texto(p.texturas), "caminhos com espaco e acento nas chaves");
        confere(env["PS2X_GPU_SCALE"] == "3" && env["ZR_MONITOR"] == "2" && env["PS2X_AUDIO_VOLUME"] == "55" && env["PS2X_AUDIO_IMPROVED"] == "1" && env["ZR_WIDESCREEN"] == "0" && env["ZR_WIDE_LOGOS"] == "0" &&
                    env["PS2X_FULLSCREEN"] == "1" && env["ZR_LANGUAGE"] == "0" && env["PS2X_KEYS"] == "cross=75",
                "as escolhas chegaram");
        confere(!env.contains("zr_god") && !env.contains("ZR_VELHA"), "as herdadas ficaram de fora");
        confere(env["OUTRA_COISA"] == "é isso" && (env.contains("PATH") || env.contains("Path")), "o resto do ambiente passou");
        confere(!env.contains("PS2X_PAD_BUTTONS"), "o que esta no padrao nao vai");
        wchar_t velha[8];
        confere(GetEnvironmentVariableW(L"PS2X_GPU_SCALE", velha, 8) == 1 && velha[0] == L'9' && GetEnvironmentVariableW(L"ZR_MC_IMAGE", velha, 8) == 0,
                "nada mudou no ambiente do proprio launcher");

        Abertura ruim = a;
        ruim.programa = casa / L"original.bin";
        ruim.pasta = outra;
        erro.clear();
        confere(!jogo.abrir(ruim, erro) && !erro.empty() && !jogo.aberto(), "programa que nao e programa: explica (" + erro + ")");

        // As chaves fixas tem de ser as mesmas do .bat.
        if (const fs::path modelo = repo / "tools" / "pacote" / "jogar.bat.in"; fs::exists(modelo)) // so no repositorio de trabalho
        {
            std::map<std::string, std::string> bat, nossas;
            std::ifstream b(modelo);
            for (std::string l; std::getline(b, l);)
                if (const size_t i = l.find("set \""), j = l.find('=', i == std::string::npos ? 0 : i); i == 0 && j != std::string::npos && (l.substr(5, 5) == "PS2X_" || l.substr(5, 3) == "ZR_"))
                    bat[l.substr(5, j - 5)] = l.substr(j + 1, l.rfind('"') - j - 1);
            for (const auto &[k, v] : a.chaves)
                nossas[texto(fs::path(k))] = texto(fs::path(v));
            confere(bat.size() >= 18, "leu o .bat");
            const std::set<std::string> escolhas{"PS2X_GPU_SCALE", "PS2X_GPU_TEXPACK", "ZR_MONITOR", "ZR_MC_IMAGE", "ZR_WIDESCREEN", "ZR_WIDE_LOGOS", "PS2X_AUDIO_WAV"};
            for (const auto &[k, v] : bat)
                if (!escolhas.contains(k))
                    confere(nossas.contains(k) && nossas[k] == v, "chave do .bat diferente no launcher: " + k + "=" + v);
        }
    }
}

int wmain(int n, wchar_t **v)
{
    wchar_t eu[MAX_PATH];
    GetModuleFileNameW(nullptr, eu, MAX_PATH);
    if (fs::path(eu).filename().wstring().find(L"falso") != std::wstring::npos)
        return falso(n, v);
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    fs::path raiz; // sempre uma pasta nova: sobras de outra rodada mudariam o resultado
    for (int i = 0; raiz.empty() || !fs::create_directory(raiz); ++i)
        raiz = fs::path(temp) / (L"teste do launcher é " + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(i));
    testaConfig(raiz);
    testaTeclas();
    testaIdiomas(n > 1 ? fs::path(v[1]) : fs::path());
    testaIso(raiz, n > 1 ? fs::path(v[1]) : fs::path());
    testaSemJanela(raiz, n > 1 ? fs::path(v[1]) : fs::path());
    testaMontagem(raiz);
    testaManifesto(n > 1 ? fs::path(v[1]) : fs::path());
    testaCitar();
    testaAbertura(raiz, eu, n > 1 ? fs::path(v[1]) : fs::path());
    std::error_code e;
    for (int i = 0; i < 50 && fs::exists(raiz); ++i) // so a pasta que este teste criou; o Windows as vezes demora a soltar um exe
    {
        fs::remove_all(raiz, e);
        if (e)
            Sleep(50);
    }
    confere(!fs::exists(raiz), "limpa a propria pasta: " + e.message());
    std::printf("%d conferidos, %d falhas\n", g_conferidos, g_falhas);
    return g_falhas != 0;
}
