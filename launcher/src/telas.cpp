#include "telas.h"

#include "idiomas.h"
#include "semjanela.h"
#include "sistema.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fs = std::filesystem;
using namespace pintura;
using enum Frase;

namespace
{
    // Ids do que se pode clicar. As linhas somam o numero delas.
    enum : int
    {
        kLinha = 1000,
        kMenos = 2000,
        kMais = 3000,
        kAba = 4000,
        kItem = 5000,
        kDoAviso = 6000,
        kCelula = 7000, // linha * 2 + coluna
        kConfirmar = 1,
        kVoltar = 2,
        kPadrao = 3
    };
    constexpr int kControlesVisiveis = 10, kItensVisiveis = 11;
    constexpr float kEspera = 8.0f; // segundos para apertar a tecla nova

    // A ordem em que os controles aparecem, por indice de Config::kNomes. `fixo` = nome igual em todos os idiomas.
    struct Controle
    {
        int indice;
        const char *fixo;
        Frase nome = Frase::Cima, direcao = Frase::kQuantas;
    };
    constexpr Controle kControles[] = {
        {14, "X"}, {13, nullptr, Circulo}, {15, nullptr, Quadrado}, {12, nullptr, Triangulo}, {4, nullptr, Cima}, {6, nullptr, Baixo}, {7, nullptr, Esquerda}, {5, nullptr, Direita},
        {10, "L1"}, {11, "R1"}, {8, "L2"}, {9, "R2"}, {3, "START"}, {0, "SELECT"}, {1, "L3"}, {2, "R3"},
        {16, nullptr, Andar, Cima}, {17, nullptr, Andar, Baixo}, {18, nullptr, Andar, Esquerda}, {19, nullptr, Andar, Direita},
        {20, nullptr, StickDireito, Cima}, {21, nullptr, StickDireito, Baixo}, {22, nullptr, StickDireito, Esquerda}, {23, nullptr, StickDireito, Direita}};
    constexpr int kQuantosControles = static_cast<int>(std::size(kControles));
    std::string nomeDoControle(int l)
    {
        const Controle &c = kControles[l];
        return c.fixo != nullptr ? c.fixo : c.direcao != Frase::kQuantas ? frase(c.nome, frase(c.direcao)) : frase(c.nome);
    }

    // Idiomas do jogo, na ordem dele. Cada um escrito na propria lingua, para quem procura o seu achar.
    constexpr const char *kDoJogo[Config::kIdiomasDoJogo] = {"ENGLISH", "FRANÇAIS", "ITALIANO", "DEUTSCH", "ESPAÑOL"};
    constexpr const char *kDoLauncher[] = {nullptr, "PORTUGUÊS", "ENGLISH", "ESPAÑOL", "FRANÇAIS", "DEUTSCH", "ITALIANO"};

    std::string maiusculas(std::string s)
    {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] >= 'a' && s[i] <= 'z')
                s[i] = static_cast<char>(s[i] - 32);
            else if (s[i] == '\xC3' && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) >= 0xA0 && s[i + 1] != '\xB7') // à a þ, menos ÷
                s[++i] = static_cast<char>(s[i] - 32);
        return s;
    }

    std::string nomeDaTecla(int k)
    {
        static const std::pair<int, const char *> iguais[] = {
            {KEY_ESCAPE, "ESC"}, {KEY_ENTER, "ENTER"}, {KEY_TAB, "TAB"}, {KEY_BACKSPACE, "BACKSPACE"}, {KEY_INSERT, "INSERT"}, {KEY_DELETE, "DELETE"}, {KEY_PAGE_UP, "PAGE UP"},
            {KEY_PAGE_DOWN, "PAGE DOWN"}, {KEY_HOME, "HOME"}, {KEY_END, "END"}, {KEY_CAPS_LOCK, "CAPS LOCK"}, {KEY_SCROLL_LOCK, "SCROLL LOCK"}, {KEY_NUM_LOCK, "NUM LOCK"},
            {KEY_PRINT_SCREEN, "PRINT SCREEN"}, {KEY_PAUSE, "PAUSE"}, {KEY_RIGHT_ALT, "ALT GR"}, {KEY_KB_MENU, "MENU"}, {KEY_KP_DECIMAL, "NUM ,"}, {KEY_KP_DIVIDE, "NUM /"},
            {KEY_KP_MULTIPLY, "NUM *"}, {KEY_KP_SUBTRACT, "NUM -"}, {KEY_KP_ADD, "NUM +"}, {KEY_KP_ENTER, "NUM ENTER"}};
        for (const auto &[c, n] : iguais)
            if (c == k)
                return n;
        switch (k)
        {
        case KEY_SPACE: return frase(TeclaEspaco);
        case KEY_UP: return frase(TeclaSeta, frase(Cima));
        case KEY_DOWN: return frase(TeclaSeta, frase(Baixo));
        case KEY_LEFT: return frase(TeclaSeta, frase(Esquerda));
        case KEY_RIGHT: return frase(TeclaSeta, frase(Direita));
        case KEY_LEFT_SHIFT: return frase(TeclaEsq, "SHIFT");
        case KEY_RIGHT_SHIFT: return frase(TeclaDir, "SHIFT");
        case KEY_LEFT_CONTROL: return frase(TeclaEsq, "CTRL");
        case KEY_RIGHT_CONTROL: return frase(TeclaDir, "CTRL");
        case KEY_LEFT_ALT: return frase(TeclaEsq, "ALT");
        case KEY_LEFT_SUPER: return frase(TeclaEsq, "WINDOWS");
        case KEY_RIGHT_SUPER: return frase(TeclaDir, "WINDOWS");
        default: break;
        }
        if (k >= KEY_F1 && k <= KEY_F1 + 24)
            return "F" + std::to_string(k - KEY_F1 + 1);
        if (k >= KEY_KP_0 && k <= KEY_KP_9)
            return "NUM " + std::to_string(k - KEY_KP_0);
        if (const std::string n = letraNoTeclado(k); !n.empty()) // como esta escrito neste teclado (Ç, por exemplo)
            return maiusculas(n);
        if (k > 32 && k < 127)
            return std::string(1, static_cast<char>(k));
        return frase(TeclaN, std::to_string(k));
    }

    std::string nomeDoBotao(int b)
    {
        static const char *const nomes[] = {"", "", "", "", "", "Y", "B", "A", "X", "LB", "LT", "RB", "RT", "BACK", "GUIDE", "START", "LS", "RS"};
        static constexpr Frase direcoes[] = {Cima, Direita, Baixo, Esquerda};
        if (b >= 1 && b <= 4)
            return std::string("D-PAD ") + frase(direcoes[b - 1]);
        return b > 0 && b < static_cast<int>(std::size(nomes)) ? nomes[b] : "";
    }

    std::string tamanhoInterno(int escala) { return std::to_string(640 * escala) + " × " + std::to_string(448 * escala); }

    // Corta o meio de um caminho comprido: o comeco diz a unidade e o fim, a pasta.
    std::string encurtar(const std::string &s, float cabe, float tamanho, bool forte = false)
    {
        if (largura(s, tamanho, forte) <= cabe)
            return s;
        std::vector<std::string> letras; // por caractere, para nao partir um acento
        for (size_t i = 0; i < s.size();)
        {
            size_t n = 1;
            while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xC0) == 0x80)
                ++n;
            letras.push_back(s.substr(i, n));
            i += n;
        }
        const size_t inicio = std::min<size_t>(3, letras.size());
        std::string frente;
        for (size_t i = 0; i < inicio; ++i)
            frente += letras[i];
        for (size_t corte = inicio + 1; corte < letras.size(); ++corte)
        {
            std::string t = frente + "...";
            for (size_t i = corte; i < letras.size(); ++i)
                t += letras[i];
            if (largura(t, tamanho, forte) <= cabe)
                return t;
        }
        return frente + "...";
    }

    std::vector<std::string> quebrar(const std::string &s, float cabe, float tamanho)
    {
        std::vector<std::string> linhas;
        std::string linha;
        for (size_t i = 0; i < s.size();)
        {
            const size_t fim = std::min(s.find(' ', i), s.size());
            const std::string palavra = s.substr(i, fim - i), junto = linha.empty() ? palavra : linha + " " + palavra;
            if (!linha.empty() && largura(junto, tamanho) > cabe)
            {
                linhas.push_back(linha);
                linha = palavra;
            }
            else
                linha = junto;
            i = fim + 1;
        }
        if (!linha.empty())
            linhas.push_back(linha);
        return linhas;
    }

    void simbolo(char s, float x, float y)
    {
        constexpr Color o{226, 180, 64, 255};
        DrawCircleV({x, y}, 17.0f, {21, 16, 12, 255});
        DrawRing({x, y}, 15.8f, 18.2f, 0, 360, 48, kCorOuro);
        if (s == 'x')
            DrawLineEx({x - 6, y - 6}, {x + 6, y + 6}, 2.6f, o), DrawLineEx({x + 6, y - 6}, {x - 6, y + 6}, 2.6f, o);
        else if (s == 'o')
            DrawRing({x, y}, 5.8f, 8.4f, 0, 360, 32, o);
        else if (s == 't')
        {
            const Vector2 p[]{{x, y - 8}, {x + 8, y + 5}, {x - 8, y + 5}};
            contorno(p, 2.6f, o);
        }
        else // direcional
            DrawLineEx({x - 9, y}, {x + 9, y}, 2.6f, o), DrawLineEx({x, y - 9}, {x, y + 9}, 2.6f, o);
    }

    void seta(float x, float y, int lado, Color c)
    {
        const Vector2 p[]{{x, y}, {x + 20.0f * static_cast<float>(-lado), y - 14}, {x + 20.0f * static_cast<float>(-lado), y + 14}};
        forma(p, c);
    }

    void trapezio(Rectangle r, float corte, bool aceso, float grossura)
    {
        const Vector2 p[]{{r.x + corte, r.y}, {r.x + r.width + corte, r.y}, {r.x + r.width, r.y + r.height}, {r.x, r.y + r.height}};
        forma(p, aceso ? Color{58, 24, 9, 230} : Color{10, 6, 4, 230});
        contorno(p, grossura, aceso ? kOuro : kAco);
    }

    bool escondida(const fs::path &p)
    {
        const std::string n = texto(p.filename());
        return n.empty() || n[0] == '$' || n[0] == '.' || n == "System Volume Information" || n == "Recovery";
    }

    std::string comoGuardar(const fs::path &p, const fs::path &raiz) // dentro da pasta do launcher, relativo: ela pode mudar de lugar
    {
        const fs::path r = p.lexically_relative(raiz);
        return !r.empty() && r.native()[0] != L'.' && r.is_relative() ? texto(r) : texto(p);
    }
}

bool Acoes::alguma() const { return cima || baixo || esquerda || direita || confirmar || voltar || padrao || abaAntes || abaDepois || clique || ratoMexeu || roda != 0.0f || tecla != 0 || botao != 0; }

Telas::Telas(fs::path doLauncher, fs::path raiz, std::vector<Monitor> monitores)
    : m_doLauncher(std::move(doLauncher)), m_raiz(std::move(raiz)), m_arquivo(m_raiz / L"launcher.ini"), m_monitores(std::move(monitores)), m_config(lerConfig(m_arquivo)), m_gravada(m_config)
{
    usarIdioma(escolherIdioma(m_config.idioma, idiomaDoWindows()));
    m_monta = temMontagem(m_doLauncher);
    trocarTela(Tela::Principal);
}

void Telas::trocarTela(Tela t)
{
    m_tela = t;
    m_avanco.assign(32, 0.0f);
    m_pecas = acharPecas(m_config, m_raiz, m_doLauncher);
    // A versao e a do programa do jogo que vai abrir: ZarathosRecomp-v31.exe.
    const std::string nome = texto(m_pecas.programa.stem());
    const size_t v = nome.rfind("-v");
    m_versao = m_monta ? versaoDoPacote(m_doLauncher) : m_pecas.temPrograma && v != std::string::npos ? nome.substr(v + 1, 12) : "";
}

void Telas::guardar()
{
    if (m_config == m_gravada)
        return;
    if (gravarConfig(m_arquivo, m_config))
        m_gravada = m_config;
    else
        avisar(frase(TSalvar), {frase(MSalvar), texto(m_raiz)}, {{frase(Entendi), {}}});
}

bool Telas::pediuJogo() { return std::exchange(m_pediu, false); }

void Telas::avisar(std::string titulo, std::vector<std::string> linhas, std::vector<Opcao> opcoes)
{
    m_avisos.push_back({std::move(titulo), std::move(linhas), std::move(opcoes)});
    m_opcaoDoAviso = 0;
}

void Telas::jogar(bool insistir)
{
    m_pecas = acharPecas(m_config, m_raiz, m_doLauncher);
    const Opcao volta{frase(Voltar), {}};
    const Opcao outraPasta{frase(ProcurarOJogo), [this] { abrirNavegador(Procura::Jogo); }};
    const DiscoAchado &d = m_pecas.disco;
    if (!m_pecas.temPrograma && !m_monta)
        return avisar(frase(TFaltaPrograma), {frase(MFaltaPrograma)}, {{frase(Procurar), [this] { abrirNavegador(Procura::Programa); }}, volta});
    if (!m_pecas.discoServe())
    {
        if (d.qual == Disco::Falta && d.serie.empty())
            return avisar(frase(TFaltaDisco), {frase(MFaltaDisco)}, {outraPasta, volta});
        const std::string explica = frase(sobreODisco(d.qual).second, valorDoDisco(d));
        const bool falta = d.qual == Disco::Falta || d.qual == Disco::SemDados;
        return avisar(frase(falta ? TFaltaDisco : TDiscoErrado), {explica, falta ? frase(MFaltaDisco) : frase(SoUsa)}, {outraPasta, volta});
    }
    if (d.qual == Disco::DadosDiferentes && !insistir)
        return avisar(frase(TDados), {frase(DiscoDados)}, {outraPasta, {frase(JogarAssim), [this] { jogar(true); }}, volta});
    if (!m_pecas.cartaoServe)
        return avisar(frase(TCartaoRuim), {frase(MCartaoRuim), texto(m_pecas.cartao)}, {{frase(EscolherOutro), [this] { abrirNavegador(Procura::Cartao); }}, volta});
    if (!processadorServe())
        return avisar(frase(TCpu), {frase(MCpu)}, {volta});
    if (!m_pecas.temPrograma)
        return montar(true);
    if (!prepararCartao(m_pecas))
        return avisar(frase(TCopiaFalhou), {frase(MCopiaFalhou), texto(m_pecas.cartaoInicial)}, {volta});
    guardar();
    const fs::path partida = pastaDaPartida(m_pecas.logs);
    if (partida.empty())
        return avisar(frase(TSemLogs), {texto(m_pecas.logs)}, {volta});
    m_abertura = montarAbertura(m_config, m_pecas, partida);
    m_pediu = true;
}

void Telas::jogoNaoAbriu(const std::string &erro)
{
    avisar(frase(TNaoAbriu), {frase(MNaoAbriu, erro), texto(m_abertura.programa)}, {{frase(Voltar), {}}});
}

void Telas::jogoFechou(uint32_t codigo)
{
    trocarTela(Tela::Principal);
    if (codigo == 0)
        return;
    char c[12];
    std::snprintf(c, sizeof(c), codigo > 0xFFFF ? "0x%08X" : "%u", codigo);
    // 3 = o jogo conferiu o executavel do disco e recusou (runtime/src/main.cpp).
    const Frase causa = codigo == 0xC0000005u ? ErroMemoria : codigo == 0xC0000135u || codigo == 0xC000007Bu ? ErroDll : codigo == 3u ? ErroVersao : ErroOutro;
    avisar(frase(TFechou), {frase(causa), frase(MFechou, c), texto(m_abertura.pasta)},
           {{frase(AbrirLogs), [pasta = m_abertura.pasta] { mostrarNoExplorer(pasta); }}, {frase(Voltar), {}}});
}

int Telas::sobre(const Acoes &a) const
{
    for (auto i = m_alvos.rbegin(); i != m_alvos.rend(); ++i) // o que foi desenhado por ultimo esta por cima
        if (CheckCollisionPointRec(a.rato, i->r))
            return i->id;
    return 0;
}
bool Telas::clicou(const Acoes &a, int id) const { return a.clique && sobre(a) == id; }

void Telas::quadro(const Acoes &a, double tempo, float passou)
{
    m_tempo = tempo;
    m_novos.clear(); // recolhidos enquanto se desenha; os do quadro anterior (m_alvos) respondem ao mouse
    const bool coberto = !m_avisos.empty() || ocupada();
    const Acoes nada{};
    const Acoes &b = coberto ? nada : a;
    comecar();
    if (m_tela == Tela::Principal)
        principal(b, passou);
    else if (m_tela == Tela::Configurar)
        configurar(b, passou);
    else
        navegar(b);
    if (m_copiando)
        copiando(a);
    else if (m_montando)
        montando(a);
    else if (coberto)
        aviso(a);
    terminar();
    m_alvos.swap(m_novos);
}

void Telas::moldura(const std::string &nome, float w)
{
    DrawRectangleRec({borda(-1), -g_sobraY, borda(1) - borda(-1), 118 + g_sobraY}, {5, 2, 1, 219});
    const Vector2 filete[]{{w - 20, 98}, {borda(1), 98}, {borda(1), 102}, {w - 20, 102}};
    forma(filete, kOuro, false);
    DrawRectangleRec({w - 20, 102, borda(1) - w + 20, 2}, {58, 36, 6, 255});
    const Vector2 placa[]{{borda(-1), 40}, {w - 34, 40}, {w, 74}, {w - 26, 122}, {borda(-1), 122}};
    contorno(placa, 12.0f, Color{0, 0, 0, 153});
    forma(placa, Color{7, 3, 2, 255});
    contorno(placa, 6.0f, kOuro);
    titulo(nome, 120, 100, 52, kTextoOuro, Lado::Esquerda, 0.12f);
}

void Telas::rodape(std::initializer_list<Dica> dicas)
{
    // Um filete que sobe um degrau perto da esquerda.
    std::vector<Vector2> f{{borda(-1), 978}, {330, 978}};
    const auto curva = [&f](Vector2 a, Vector2 c, Vector2 b)
    {
        for (int i = 1; i <= 8; ++i)
        {
            const float t = static_cast<float>(i) / 8.0f, u = 1 - t;
            f.push_back({u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y});
        }
    };
    curva({330, 978}, {356, 978}, {368, 962});
    curva({368, 962}, {380, 946}, {408, 946});
    f.push_back({borda(1), 946});
    std::vector<Vector2> fundo = f;
    fundo.push_back({borda(1), kAltura + g_sobraY + 10});
    fundo.push_back({borda(-1), kAltura + g_sobraY + 10});
    forma(fundo, Color{5, 2, 1, 224});
    contorno(f, 4.0f, kOuro, false);
    escreverAte(m_versao.empty() ? frase(SoUsa) : m_versao + "  ·  " + frase(SoUsa), 60, 1032, 26, 700, kCorFraca);
    float x = 1812;
    for (auto d = std::rbegin(dicas); d != std::rend(dicas); ++d)
    {
        const float fim = x;
        x -= largura(d->texto, 30, true);
        escrever(d->texto, x, 1031, 30, {232, 226, 214, 255}, Lado::Esquerda, true);
        const float w = largura(d->tecla, 24, true) + 24;
        x -= w + 14;
        const Rectangle caixa{x, 1003, w, 36};
        DrawRectangleRounded(caixa, 0.28f, 6, {21, 16, 12, 255});
        DrawRectangleRoundedLinesEx(caixa, 0.28f, 6, 2.0f, {135, 140, 141, 255});
        escrever(d->tecla, x + w * 0.5f, 1030, 24, {201, 204, 204, 255}, Lado::Meio, true);
        x -= 30;
        simbolo(d->simbolo, x, 1021);
        x -= 17;
        alvo({x - 6, 990, fim - x + 12, 62}, d->id);
        x -= 46;
    }
}

void Telas::principal(const Acoes &a, float passou)
{
    const char *const nomes[] = {frase(Jogar), frase(Configurar), frase(Sair)};
    if (a.ratoMexeu || a.clique)
        if (const int i = sobre(a); i >= kLinha && i < kLinha + 3)
            m_principal = i - kLinha;
    m_principal = (m_principal + a.baixo - a.cima + 3) % 3;
    bool foi = a.confirmar || clicou(a, kConfirmar);
    for (int i = 0; i < 3; ++i)
        foi = foi || clicou(a, kLinha + i);

    cena(m_tempo, passou, 1.0f);
    moldura(frase(MenuPrincipal), 560);
    logo(1490, 196, 1.0f);
    for (int i = 0; i < 3; ++i)
    {
        const bool e = i == m_principal;
        float &av = m_avanco[static_cast<size_t>(i)];
        av += ((e ? 1.0f : 0.0f) - av) * std::min(passou * 14.0f, 1.0f);
        const float y = 330.0f + static_cast<float>(i) * 112.0f;
        barra(y, 660 + 60 * av, 80, e, 0.85f + 0.15f * std::sin(static_cast<float>(m_tempo) * 2.4f));
        titulo(nomes[i], 190, y + 59, 56, e ? kTextoOuro : kTextoAco);
        alvo({0, y - 8, 700, 100}, kLinha + i);
    }

    const Vector2 quadroInfo[]{{borda(-1), 742}, {664, 742}, {632, 902}, {borda(-1), 902}};
    forma(quadroInfo, Color{5, 2, 1, 209});
    contorno(quadroInfo, 2.5f, kAco);
    if (m_pecas.pronto())
    {
        const std::string ponto = "  ·  ";
        escrever(frase(Configurado), 120, 784, 24, kCorOuro, Lado::Esquerda, true);
        escreverAte(std::to_string(m_config.escala) + "x" + ponto + tamanhoInterno(m_config.escala) + ponto + frase(m_config.telaCheia ? TelaCheia : EmJanela), 120, 826, 36, 500, kCorForte, Lado::Esquerda, true);
        const bool hd = m_config.texturas && m_pecas.quantasTexturas > 0;
        escreverAte(frase(m_config.telaLarga ? LargaSim : LargaNao) + ponto + frase(hd ? TexturasSim : TexturasNao) + ponto + frase(MonitorN, std::to_string(std::max(m_config.monitor, 1))), 120, 864, 27, 500, kCorFraca);
    }
    else
    {
        escrever(frase(FaltaParaJogar), 120, 784, 24, kCorAviso, Lado::Esquerda, true);
        escreverAte(frase(!m_pecas.temPrograma && !m_monta ? FaltaPrograma : !m_pecas.discoServe() ? FaltaDisco : !m_pecas.temPrograma ? FaltaMontar : FaltaCartao), 120, 826, 36, 500, kCorForte, Lado::Esquerda, true);
        escreverAte(frase(EscolhaJogar), 120, 864, 27, 500, kCorFraca);
    }
    rodape({{'x', "ENTER", frase(DicaEscolher), kConfirmar}, {'o', "ESC", frase(DicaSair), kVoltar}});

    if (a.voltar || clicou(a, kVoltar) || (foi && m_principal == 2))
        m_sair = true;
    else if (foi && m_principal == 0)
        jogar();
    else if (foi)
    {
        trocarTela(Tela::Configurar);
        m_aba = Video;
        m_linha = m_topo = m_coluna = 0;
    }
}

int Telas::quantas() const { return m_aba == Video ? 6 : m_aba == Som ? 2 : m_aba == Controles ? kQuantosControles + 1 : m_aba == Lingua ? 2 : 4; }

void Telas::configurar(const Acoes &a, float passou)
{
    if (m_captura > 0.0f)
        capturar(a, passou);
    const bool preso = m_captura > 0.0f;
    const Acoes nada{};
    const Acoes &b = preso ? nada : a;

    int nova = (m_aba + (b.abaDepois ? 1 : 0) - (b.abaAntes ? 1 : 0) + kAbas) % kAbas;
    for (int i = 0; i < kAbas; ++i)
        if (clicou(b, kAba + i))
            nova = i;
    if (nova != m_aba)
    {
        m_aba = nova;
        m_linha = m_topo = m_coluna = 0;
        m_avanco.assign(m_avanco.size(), 0.0f);
    }

    const char *const nomes[kAbas] = {frase(AbaVideo), frase(AbaSom), frase(AbaControles), frase(AbaIdioma), frase(AbaJogo)};
    cena(m_tempo, passou, 0.40f);
    moldura(std::string(frase(Configurar)) + "  ·  " + nomes[m_aba], 820);
    logo(1650, 66, 0.33f);
    float x = 120;
    for (int i = 0; i < kAbas; ++i)
    {
        const float w = larguraTitulo(nomes[i], 34) + 84;
        trapezio({x - 26, 160, w, 52}, 26, i == m_aba, i == m_aba ? 4.0f : 2.5f);
        titulo(nomes[i], x + w * 0.5f - 12, 199, 34, i == m_aba ? kTextoOuro : kTextoAco, Lado::Meio);
        alvo({x - 20, 156, w + 14, 60}, kAba + i);
        x += w + 18;
    }

    if (m_aba == Controles)
        controles(b);
    else
        opcoes(b, passou);
    const Dica padraoDica{'t', "R", frase(DicaPadrao), kPadrao}, salvar{'o', "ESC", frase(DicaSalvar), kVoltar};
    if (preso || m_aba == Controles)
        rodape({{'x', "ENTER", frase(DicaMudar), kConfirmar}, padraoDica, salvar});
    else if (m_aba == Jogo)
        rodape({{'x', "ENTER", frase(m_linha == 3 ? DicaAbrir : DicaEscolher), kConfirmar}, padraoDica, salvar});
    else
        rodape({{'d', frase(TeclaSetas), frase(DicaMudar), 0}, padraoDica, salvar});

    if (preso) // a janela pedindo a tecla fica por cima de tudo
    {
        DrawRectangleRec({borda(-1), -g_sobraY, borda(1) - borda(-1), kAltura + 2 * g_sobraY}, {0, 0, 0, 150});
        const Vector2 q[]{{480, 400}, {1440, 400}, {1464, 424}, {1464, 680}, {1440, 704}, {480, 704}, {456, 680}, {456, 424}};
        forma(q, Color{10, 5, 3, 250});
        contorno(q, 5.0f, kOuro);
        tituloAte(frase(m_coluna == 0 ? AperteTecla : AperteBotao), 960, 500, 50, 900, kTextoOuro, Lado::Meio);
        escrever(frase(Para, nomeDoControle(m_linha)), 960, 566, 38, kCorForte, Lado::Meio, true);
        escrever(frase(m_coluna == 0 ? EscCancela : EscOuEspere), 960, 612, 28, kCorFraca, Lado::Meio);
        corrente(960 - 8 * 61 * 0.6f, 656, 17, static_cast<int>(std::ceil(m_captura / kEspera * 17.0f)), 0.6f);
        return;
    }
    if (b.voltar || clicou(b, kVoltar))
    {
        guardar();
        trocarTela(Tela::Principal);
    }
}

// Linhas grandes: Video, Som, Idioma e Jogo.
void Telas::opcoes(const Acoes &a, float passou)
{
    const int n = quantas();
    if (a.ratoMexeu || a.clique)
    {
        const int i = sobre(a);
        if (i >= kLinha && i < kLinha + n)
            m_linha = i - kLinha;
        else if ((i >= kMenos && i < kMenos + n) || (i >= kMais && i < kMais + n))
            m_linha = i % 1000;
    }
    m_linha = (m_linha + a.baixo - a.cima + n) % n;
    if (a.padrao || clicou(a, kPadrao))
        padrao(m_linha);
    if (a.esquerda || clicou(a, kMenos + m_linha))
        mudar(m_linha, -1);
    if (a.direita || clicou(a, kMais + m_linha))
        mudar(m_linha, +1);
    if (a.confirmar || clicou(a, kConfirmar) || (clicou(a, kLinha + m_linha) && (m_aba == Jogo || (m_aba == Video && m_linha == 5))))
        entrar(m_linha);

    struct Linha
    {
        std::string nome, valor, detalhe;
        bool aviso = false;
    };
    std::vector<Linha> l;
    const auto liga = [](bool b, Frase sim, Frase nao) { return std::string(frase(b ? sim : nao)); };
    if (m_aba == Video)
    {
        const int m = std::max(m_config.monitor, 1);
        const bool ha = m <= static_cast<int>(m_monitores.size());
        l = {{frase(ResInterna), std::to_string(m_config.escala) + "X", tamanhoInterno(m_config.escala)},
             {frase(Frase::Tela), liga(m_config.telaCheia, Cheia, Janela), frase(F11NoJogo)},
             {frase(QualMonitor), std::to_string(m), ha ? std::to_string(m_monitores[static_cast<size_t>(m - 1)].largura) + " × " + std::to_string(m_monitores[static_cast<size_t>(m - 1)].altura) : frase(NaoLigado), !ha},
             {frase(Larga), liga(m_config.telaLarga, Ligada, Desligada), ""},
             {frase(TexturasHd), liga(m_config.texturas, Ligadas, Desligadas), m_pecas.quantasTexturas > 0 ? frase(NTexturas, milhares(m_pecas.quantasTexturas)) : frase(NenhumaTextura), m_config.texturas && m_pecas.quantasTexturas == 0},
             {frase(PastaTexturas), "", texto(m_pecas.texturas)}};
    }
    else if (m_aba == Som)
        l = {{frase(Volume), std::to_string(m_config.volume), m_config.volume == 0 ? frase(SemSom) : ""}, {frase(SomMelhorado), liga(m_config.somMelhorado, Ligado, Desligado), ""}};
    else if (m_aba == Lingua)
    {
        const size_t i = static_cast<size_t>(std::find(Config::kIdiomas.begin(), Config::kIdiomas.end(), m_config.idioma) - Config::kIdiomas.begin());
        l = {{frase(IdiomaLauncher), i == 0 ? frase(Automatico) : kDoLauncher[i], i == 0 ? "Windows" : ""}, {frase(IdiomaJogo), kDoJogo[m_config.idiomaDoJogo], ""}};
    }
    else
    {
        const DiscoAchado &d = m_pecas.disco;
        l = {{frase(DiscoJogo), "", m_pecas.discoServe() ? texto(m_pecas.jogo.parent_path()) : frase(sobreODisco(d.qual).first, d.serie), d.qual != Disco::Certo},
             {frase(MemoryCard), "", m_pecas.cartaoServe ? texto(m_pecas.cartao) : frase(LinhaCartaoRuim), !m_pecas.cartaoServe},
             {frase(Programa), "", m_pecas.temPrograma ? texto(m_pecas.programa) : frase(LinhaSemPrograma), !m_pecas.temPrograma},
             {frase(PastaLogs), "", texto(m_pecas.logs)}};
    }

    for (int i = 0; i < n; ++i)
    {
        const Linha &r = l[static_cast<size_t>(i)];
        const bool e = i == m_linha;
        float &av = m_avanco[static_cast<size_t>(i)];
        av += ((e ? 1.0f : 0.0f) - av) * std::min(passou * 14.0f, 1.0f);
        const float y = 252.0f + static_cast<float>(i) * 104.0f;
        barra(y, 1080 + 50 * av, 76, e, 0.85f + 0.15f * std::sin(static_cast<float>(m_tempo) * 2.4f));
        tituloAte(r.nome, 120, y + 53, 42, r.valor.empty() ? 560 : 400, e ? kTextoOuro : kTextoAco);
        alvo({0, y - 6, 1100, 88}, kLinha + i);
        if (!r.valor.empty())
        {
            constexpr float cx = 700;
            tituloAte(r.valor, cx, y + 54, 44, 176, e ? kTextoOuro : kTextoClaro, Lado::Meio, 0.06f);
            const Color c = e ? Color{226, 180, 64, 255} : Color{135, 140, 141, 255};
            seta(cx - 128, y + 38, -1, c);
            seta(cx + 128, y + 38, +1, c);
            alvo({cx - 160, y, 90, 76}, kMenos + i);
            alvo({cx + 70, y, 90, 76}, kMais + i);
        }
        if (!r.detalhe.empty())
        {
            const float fim = 1030 + 32 * av, inicio = r.valor.empty() ? 120 + std::min(larguraTitulo(r.nome, 42), 560.0f) + 50 : 860;
            if (!r.valor.empty() || r.aviso)
                escreverAte(r.detalhe, fim, y + 48, 26, fim - inicio, r.aviso ? kCorAviso : e ? Color{240, 220, 168, 255} : kCorFraca, Lado::Direita);
            else
                escrever(encurtar(r.detalhe, fim - inicio, 26), fim, y + 48, 26, r.aviso ? kCorAviso : e ? Color{240, 220, 168, 255} : kCorFraca, Lado::Direita);
        }
    }
    ajuda(m_linha);
}

void Telas::mudar(int linha, int para)
{
    const auto gira = [para](int v, int menor, int maior) { return std::clamp(v + para, menor, maior); };
    if (m_aba == Som && linha == 1)
        m_config.somMelhorado = !m_config.somMelhorado;
    else if (m_aba == Som)
        m_config.volume = std::clamp((m_config.volume / 5 + para) * 5, 0, 100);
    if (m_aba == Lingua && linha == 0)
    {
        const int n = static_cast<int>(Config::kIdiomas.size()), i = static_cast<int>(std::find(Config::kIdiomas.begin(), Config::kIdiomas.end(), m_config.idioma) - Config::kIdiomas.begin());
        m_config.idioma = Config::kIdiomas[static_cast<size_t>((i + para + n) % n)];
        usarIdioma(escolherIdioma(m_config.idioma, idiomaDoWindows())); // muda na hora
    }
    else if (m_aba == Lingua)
        m_config.idiomaDoJogo = (m_config.idiomaDoJogo + para + Config::kIdiomasDoJogo) % Config::kIdiomasDoJogo;
    if (m_aba != Video)
        return;
    if (linha == 0)
        m_config.escala = gira(m_config.escala, 1, Config::kMaiorEscala);
    else if (linha == 1)
        m_config.telaCheia = !m_config.telaCheia;
    else if (linha == 2)
        m_config.monitor = gira(std::max(m_config.monitor, 1), 1, std::max(static_cast<int>(m_monitores.size()), 1));
    else if (linha == 3)
        m_config.telaLarga = !m_config.telaLarga;
    else if (linha == 4)
        m_config.texturas = !m_config.texturas;
}

void Telas::entrar(int linha)
{
    if (m_aba == Video && linha == 5)
        abrirNavegador(Procura::Texturas);
    else if (m_aba == Video && linha != 0 && linha != 2) // Enter tambem troca o que e so liga e desliga
        mudar(linha, +1);
    else if (m_aba == Som && linha == 1)
        mudar(linha, +1);
    else if (m_aba == Jogo && linha == 3)
    {
        std::error_code e;
        fs::create_directories(m_pecas.logs, e);
        mostrarNoExplorer(m_pecas.logs);
    }
    else if (m_aba == Jogo)
        abrirNavegador(linha == 0 ? Procura::Jogo : linha == 1 ? Procura::Cartao : Procura::Programa);
}

void Telas::padrao(int linha)
{
    // Os caminhos voltam para o que estava gravado ao abrir o launcher: o padrao de fabrica poderia apontar para outro save.
    const Config p;
    if (m_aba == Video)
    {
        if (linha == 0) m_config.escala = p.escala;
        else if (linha == 1) m_config.telaCheia = p.telaCheia;
        else if (linha == 2) m_config.monitor = p.monitor;
        else if (linha == 3) m_config.telaLarga = p.telaLarga;
        else if (linha == 4) m_config.texturas = p.texturas;
        else m_config.pastaTexturas = p.pastaTexturas;
    }
    else if (m_aba == Som && linha == 1)
        m_config.somMelhorado = p.somMelhorado;
    else if (m_aba == Som)
        m_config.volume = p.volume;
    else if (m_aba == Lingua && linha == 0)
    {
        m_config.idioma = p.idioma;
        usarIdioma(escolherIdioma(m_config.idioma, idiomaDoWindows()));
    }
    else if (m_aba == Lingua)
        m_config.idiomaDoJogo = p.idiomaDoJogo;
    else if (m_aba == Jogo)
    {
        if (linha == 0) m_config.jogo = m_gravada.jogo;
        else if (linha == 1) m_config.cartao = m_gravada.cartao;
        else if (linha == 2) m_config.programa = m_gravada.programa;
    }
    m_pecas = acharPecas(m_config, m_raiz, m_doLauncher);
}

// A janela dourada da direita. Devolve o y logo depois do texto.
float Telas::painel(const std::string &nome, const std::string &corpo)
{
    constexpr float X = 1210, Y = 252, W = 610, H = 596;
    const Vector2 p[]{{X + 22, Y}, {X + W - 22, Y}, {X + W, Y + 22}, {X + W, Y + H - 22}, {X + W - 22, Y + H}, {X + 22, Y + H}, {X, Y + H - 22}, {X, Y + 22}};
    contorno(p, 10.0f, Color{0, 0, 0, 128});
    forma(p, Color{7, 3, 2, 232});
    contorno(p, 4.0f, kOuro);
    float t = 38;
    while (t > 24 && larguraTitulo(nome, t) > W - 80)
        t -= 1;
    titulo(nome, X + 44, Y + 66, t, kTextoOuro);
    float y = Y + 118;
    for (const std::string &l : quebrar(corpo, W - 88, 28))
    {
        escrever(l, X + 44, y, 28);
        y += 36;
    }
    return y;
}

void Telas::ajuda(int linha)
{
    constexpr float X = 1210, W = 610;
    const auto linhaDaTabela = [](float y, const std::string &a, const std::string &b, const std::string &c, bool e)
    {
        if (e)
        {
            const Vector2 p[]{{X + 30, y - 29}, {X + W - 30, y - 29}, {X + W - 42, y + 9}, {X + 30, y + 9}};
            forma(p, Color{90, 33, 11, 217});
            contorno(p, 1.5f, kCorOuro);
        }
        const float fimC = X + W - 56;
        escrever(a, X + 52, y, 29, e ? kCorDestaque : kCorFraca, Lado::Esquerda, true);
        escrever(encurtar(b, fimC - largura(c, 26) - 14 - (X + 116), 29), X + 116, y, 29, e ? kCorDestaque : kCorFraca);
        escrever(c, fimC, y, 26, e ? kCorDestaque : kCorApagada, Lado::Direita);
    };
    const auto caminhoInteiro = [](const fs::path &p, float y)
    {
        // Um caminho nao tem espacos onde quebrar: parte depois das barras.
        std::string s = texto(p), linhaAtual;
        for (size_t i = 0; i < s.size();)
        {
            const size_t fim = std::min(s.find('\\', i), s.size() - 1) + 1;
            const std::string parte = s.substr(i, fim - i);
            if (!linhaAtual.empty() && largura(linhaAtual + parte, 26) > W - 88)
            {
                escrever(encurtar(linhaAtual, W - 88, 26), X + 44, y, 26, kCorDestaque);
                y += 33;
                linhaAtual.clear();
            }
            linhaAtual += parte;
            i = fim;
        }
        escrever(encurtar(linhaAtual, W - 88, 26), X + 44, y, 26, kCorDestaque);
        return y + 33;
    };
    const auto paragrafo = [](const std::string &s, float y, Color c)
    {
        for (const std::string &l : quebrar(s, W - 88, 26))
        {
            escrever(l, X + 44, y, 26, c);
            y += 33;
        }
        return y;
    };

    if (m_aba == Som && linha == 1)
        painel(frase(SomMelhorado), frase(SomMelhoradoAjuda));
    else if (m_aba == Som)
    {
        painel(frase(Volume), frase(VolumeAjuda));
        corrente(X + 66, 810, 17, static_cast<int>(std::lround(m_config.volume * 0.17)), 0.5f);
    }
    else if (m_aba == Video && linha == 0)
    {
        painel(frase(ResInterna), frase(ResInternaAjuda));
        for (int i = 0; i < 6; ++i)
        {
            const std::string nota = i == 0 ? frase(IgualPs2) : i == 2 ? frase(ParaTela, "1080p") : i == 3 ? frase(ParaTela, "1440p") : i == 5 ? frase(ParaTela, "4K") : "";
            linhaDaTabela(526 + static_cast<float>(i) * 37, std::to_string(i + 1) + "x", tamanhoInterno(i + 1), nota, i + 1 == m_config.escala);
        }
        static const int peso[] = {1, 3, 5, 8, 12, 17};
        escrever(frase(PesoNaPlaca), X + 44, 776, 23, kCorOuro, Lado::Esquerda, true);
        corrente(X + 66, 810, 17, peso[m_config.escala - 1], 0.5f);
    }
    else if (m_aba == Video && linha == 1)
        painel(frase(Frase::Tela), frase(TelaAjuda));
    else if (m_aba == Video && linha == 2)
    {
        const float y = painel(frase(QualMonitor), frase(MonitorAjuda)) + 32;
        for (size_t i = 0; i < m_monitores.size() && i < 9; ++i)
            linhaDaTabela(y + static_cast<float>(i) * 38, std::to_string(i + 1), m_monitores[i].nome, std::to_string(m_monitores[i].largura) + " × " + std::to_string(m_monitores[i].altura),
                          static_cast<int>(i) + 1 == std::max(m_config.monitor, 1));
    }
    else if (m_aba == Video && linha == 3)
        painel(frase(Larga), frase(LargaAjuda));
    else if (m_aba == Video)
    {
        const float y = caminhoInteiro(m_pecas.texturas, painel(frase(linha == 4 ? TexturasHd : PastaTexturas), frase(linha == 4 ? TexturasAjuda : PastaTexturasAjuda)) + 14);
        const bool ha = m_pecas.quantasTexturas > 0;
        paragrafo(ha ? frase(Frase::TexturasAqui, milhares(m_pecas.quantasTexturas)) : frase(SemTexturas), y + 14, ha ? kCorFraca : kCorAviso);
    }
    else if (m_aba == Lingua && linha == 0)
    {
        const float y = painel(frase(IdiomaLauncher), frase(IdiomaLauncherAjuda)) + 32;
        for (int i = 1; i < static_cast<int>(std::size(kDoLauncher)); ++i)
            linhaDaTabela(y + static_cast<float>(i - 1) * 38, "", kDoLauncher[i], "", i - 1 == static_cast<int>(idiomaEmUso()));
    }
    else if (m_aba == Lingua)
    {
        const float y = painel(frase(IdiomaJogo), frase(IdiomaJogoAjuda)) + 32;
        for (int i = 0; i < Config::kIdiomasDoJogo; ++i)
            linhaDaTabela(y + static_cast<float>(i) * 38, "", kDoJogo[i], frase(TextosEVozes), i == m_config.idiomaDoJogo);
    }
    else if (linha == 0)
    {
        const float y = caminhoInteiro(m_pecas.jogo.parent_path(), painel(frase(DiscoJogo), frase(DiscoJogoAjuda)) + 14);
        paragrafo(frase(sobreODisco(m_pecas.disco.qual).second, valorDoDisco(m_pecas.disco)), y + 14, m_pecas.disco.qual == Disco::Certo ? kCorOuro : kCorAviso);
    }
    else if (linha == 1)
    {
        const float y = caminhoInteiro(m_pecas.cartao, painel(frase(MemoryCard), frase(CartaoAjuda)) + 14);
        const std::string quando = dataDoArquivo(m_pecas.cartao);
        paragrafo(!m_pecas.cartaoServe                ? frase(CartaoRuim)
                  : !quando.empty()                  ? frase(CartaoGravado, quando)
                  : ehCartao(m_pecas.cartaoInicial) ? frase(CartaoCopia)
                                                    : frase(Frase::CartaoNovo),
                  y + 14, m_pecas.cartaoServe ? kCorFraca : kCorAviso);
    }
    else if (linha == 2)
        caminhoInteiro(m_pecas.programa, painel(frase(Programa), frase(ProgramaAjuda)) + 14);
    else
        caminhoInteiro(m_pecas.logs, painel(frase(PastaLogs), frase(PastaLogsAjuda)) + 14);
}

// Lista compacta: cada controle do PS2 com a tecla e o botao dele.
void Telas::controles(const Acoes &a)
{
    const int n = quantas(), todos = kQuantosControles;
    if (a.ratoMexeu || a.clique)
        if (const int i = sobre(a); i >= kCelula && i < kCelula + 2 * n)
        {
            m_linha = (i - kCelula) / 2;
            m_coluna = m_linha == todos ? 0 : (i - kCelula) % 2;
        }
    m_linha = (m_linha + a.baixo - a.cima + n) % n;
    if (a.esquerda || a.direita)
        m_coluna = a.direita ? 1 : 0;
    m_topo = std::clamp(m_topo - static_cast<int>(a.roda), 0, n - kControlesVisiveis);
    if (a.cima || a.baixo || a.confirmar)
        m_topo = std::clamp(m_topo, m_linha - kControlesVisiveis + 1, m_linha);
    if (a.roda != 0.0f)
        m_linha = std::clamp(m_linha, m_topo, m_topo + kControlesVisiveis - 1);
    const auto indice = [](int l) { return static_cast<size_t>(kControles[l].indice); };
    const auto analogico = [&](int l) { return l < todos && indice(l) >= Config::kBotoes; };
    if (m_coluna == 1 && (m_linha == todos || analogico(m_linha)))
        m_coluna = 0;

    if (a.padrao || clicou(a, kPadrao))
    {
        if (m_linha == todos)
            m_config.teclas = Config::teclasPadrao(), m_config.botoes = Config::botoesPadrao();
        else if (m_coluna == 0)
            m_config.teclas[indice(m_linha)] = Config::teclasPadrao()[indice(m_linha)];
        else
            m_config.botoes[indice(m_linha)] = Config::botoesPadrao()[indice(m_linha)];
    }
    if (a.confirmar || clicou(a, kConfirmar) || clicou(a, kCelula + 2 * m_linha + m_coluna))
    {
        if (m_linha == todos)
            m_config.teclas = Config::teclasPadrao(), m_config.botoes = Config::botoesPadrao();
        else
            m_captura = kEspera;
    }

    const auto textoTeclas = [&](int l)
    {
        std::string s;
        for (int k : m_config.teclas[indice(l)])
            if (k != 0)
                s += (s.empty() ? "" : "  /  ") + nomeDaTecla(k);
        return s;
    };
    constexpr float kX[] = {560, 860}, kW[] = {290, 200};
    escrever(frase(NoPs2), 120, 256, 23, kCorOuro, Lado::Esquerda, true);
    escrever(frase(Teclado), kX[0] + 16, 256, 23, kCorOuro, Lado::Esquerda, true);
    escrever(frase(Frase::Controle), kX[1] + 16, 256, 23, kCorOuro, Lado::Esquerda, true);
    for (int i = 0; i < kControlesVisiveis; ++i)
    {
        const int l = m_topo + i;
        const float y = 272.0f + static_cast<float>(i) * 64.0f;
        const bool e = l == m_linha;
        const Vector2 faixa[]{{borda(-1), y}, {1096, y}, {1074, y + 54}, {borda(-1), y + 54}};
        forma(faixa, e ? kBarraEscolhida : kBarra, true);
        contorno(faixa, e ? 4.0f : 2.5f, e ? kOuro : kAco);
        if (l == todos)
        {
            tituloAte(frase(VoltarTodos), 120, y + 39, 32, 900, e ? kTextoOuro : kTextoAco);
            alvo({0, y, 1090, 58}, kCelula + 2 * l);
            continue;
        }
        tituloAte(nomeDoControle(l), 120, y + 39, 32, 410, e ? kTextoOuro : kTextoAco);
        for (int c = 0; c < 2; ++c)
        {
            const bool aqui = e && c == m_coluna;
            const Rectangle r{kX[c], y + 7, kW[c], 40};
            if (aqui)
                DrawRectangleRec(r, {122, 42, 12, 235}), DrawRectangleLinesEx(r, 2, {226, 180, 64, 255});
            std::string s = c == 0 ? textoTeclas(l) : analogico(l) ? std::string(frase(indice(l) < 20 ? AnalogicoEsq : AnalogicoDir)) : nomeDoBotao(m_config.botoes[indice(l)]);
            const bool vazio = s.empty();
            escreverAte(vazio ? frase(Nenhum) : s, r.x + 14, y + 36, 25, kW[c] - 26, aqui ? kCorDestaque : vazio || (c == 1 && analogico(l)) ? kCorApagada : kCorForte, Lado::Esquerda, true);
            alvo({r.x, y, r.width, 58}, kCelula + 2 * l + c);
        }
    }
    // Onde a lista esta.
    const float altura = 64.0f * kControlesVisiveis - 10, parte = altura * kControlesVisiveis / static_cast<float>(n);
    DrawRectangleRec({1118, 272, 6, altura}, {40, 28, 20, 255});
    DrawRectangleRec({1118, 272 + (altura - parte) * static_cast<float>(m_topo) / static_cast<float>(n - kControlesVisiveis), 6, parte}, kCorOuro);

    if (m_linha == todos)
    {
        painel(frase(VoltarTodos), frase(VoltarTodosAjuda));
        return;
    }
    float y = painel(nomeDoControle(m_linha), frase(m_coluna == 0 ? TeclaAjuda : BotaoAjuda)) + 20;
    // A mesma tecla em dois lugares funciona, mas quase nunca e o que se quer.
    std::string outros;
    for (int l = 0; l < todos; ++l)
    {
        if (l == m_linha)
            continue;
        bool igual = false;
        if (m_coluna == 1)
            igual = !analogico(l) && m_config.botoes[indice(l)] != 0 && m_config.botoes[indice(l)] == m_config.botoes[indice(m_linha)];
        else
            for (int k : m_config.teclas[indice(l)])
                for (int j : m_config.teclas[indice(m_linha)])
                    igual = igual || (k != 0 && k == j);
        if (igual)
            outros += (outros.empty() ? "" : ", ") + nomeDoControle(l);
    }
    if (!outros.empty())
        for (const std::string &s : quebrar(frase(TambemEm, outros), 522.0f, 28))
        {
            escrever(s, 1254, y, 28, kCorAviso);
            y += 36;
        }
    if (m_coluna == 0)
    {
        bool f11 = false;
        for (int k : m_config.teclas[indice(m_linha)])
            f11 = f11 || k == KEY_F11;
        if (f11)
            escrever(frase(F11Tambem), 1254, y, 28, kCorAviso);
    }
}

void Telas::capturar(const Acoes &a, float passou)
{
    m_captura -= passou;
    const size_t i = static_cast<size_t>(kControles[m_linha].indice);
    if (a.tecla == KEY_ESCAPE)
        m_captura = 0.0f;
    else if (m_coluna == 0 && a.tecla > 0 && a.tecla <= Config::kMaiorTecla)
    {
        m_config.teclas[i] = {a.tecla};
        m_captura = 0.0f;
    }
    else if (m_coluna == 1 && a.botao > 0 && a.botao <= Config::kMaiorBotao)
    {
        m_config.botoes[i] = a.botao;
        m_captura = 0.0f;
    }
    m_captura = std::max(m_captura, 0.0f);
}

void Telas::abrirNavegador(Procura p)
{
    m_procura = p;
    fs::path onde = p == Procura::Jogo ? m_pecas.jogo.parent_path() : p == Procura::Cartao ? m_pecas.cartao.parent_path() : p == Procura::Programa ? m_pecas.programa.parent_path() : m_pecas.texturas;
    std::error_code e;
    while (!onde.empty() && !fs::is_directory(onde, e) && onde != onde.parent_path())
        onde = onde.parent_path(); // a pasta pode ter sumido: comeca na mais proxima que existe
    trocarTela(Tela::Navegar);
    irPara(fs::is_directory(onde, e) ? onde : m_raiz);
}

void Telas::irPara(const fs::path &pasta)
{
    const fs::path antes = m_pasta;
    m_pasta = pasta;
    m_itens.clear();
    m_item = m_topoItens = 0;
    m_texturasAqui = 0;
    m_discoAqui = m_procura == Procura::Jogo ? reconhecerDisco(pasta) : DiscoAchado{};
    if (pasta.empty()) // acima de C:\ estao as unidades
    {
        for (const fs::path &u : unidades())
            m_itens.push_back({Item::Pasta, texto(u), u});
        return;
    }
    std::error_code e;
    if (m_procura == Procura::Texturas)
    {
        m_texturasAqui = contarTexturas(pasta);
        m_itens.push_back({Item::Usar, frase(UsarPasta), pasta});
    }
    else if (m_procura == Procura::Jogo && (m_discoAqui.qual == Disco::Certo || m_discoAqui.qual == Disco::DadosDiferentes))
        m_itens.push_back({Item::Usar, frase(UsarPasta), pasta / L"SLUS_213.06"});
    else if (m_procura == Procura::Cartao)
    {
        fs::path novo = pasta / L"memcard-slot1.bin";
        for (int i = 2; fs::exists(novo, e) && i < 100; ++i)
            novo = pasta / (L"memcard-" + std::to_wstring(i) + L".bin");
        m_itens.push_back({Item::Novo, frase(NovoAqui), novo});
    }
    m_itens.push_back({Item::Acima, frase(SubirPasta), pasta == pasta.root_path() ? fs::path() : pasta.parent_path()});

    std::vector<Item> pastas, arquivos;
    for (fs::directory_iterator it(pasta, fs::directory_options::skip_permission_denied, e), fim; !e && it != fim; it.increment(e))
    {
        std::error_code e2;
        const fs::path &p = it->path();
        if (escondida(p))
            continue;
        const std::string x = maiusculas(texto(p.extension()));
        if (it->is_directory(e2))
            pastas.push_back({Item::Pasta, texto(p.filename()), p});
        else if ((m_procura == Procura::Programa && x == ".EXE") || (m_procura == Procura::Cartao && x == ".BIN") || (m_procura == Procura::Jogo && (x == ".ISO" || ehIsoComprimida(p))))
            arquivos.push_back({Item::Arquivo, texto(p.filename()), p});
    }
    for (std::vector<Item> *v : {&arquivos, &pastas})
    {
        std::sort(v->begin(), v->end(), [](const Item &a, const Item &b) { return maiusculas(a.nome) < maiusculas(b.nome); });
        m_itens.insert(m_itens.end(), v->begin(), v->end());
    }
    for (size_t i = 0; i < m_itens.size(); ++i) // ao subir, a escolhida e a pasta de onde se veio
        if (!antes.empty() && m_itens[i].onde == antes && m_itens[i].tipo == Item::Pasta)
            m_item = static_cast<int>(i);
}

void Telas::usarJogo(const fs::path &pasta)
{
    m_config.jogo = comoGuardar(pasta / L"SLUS_213.06", m_raiz);
    trocarTela(Tela::Principal);
    m_principal = 0;
    guardar();
    if (!m_pecas.temPrograma && m_monta)
        return montar(false);
    avisar(frase(TPronto), {frase(MPronto)}, {{frase(Jogar), [this] { jogar(); }}, {frase(Voltar), {}}});
}

void Telas::escolherIso(const fs::path &p)
{
    const Iso iso = lerIso(p);
    const Disco d = iso.disco.qual;
    if (d != Disco::Certo && d != Disco::DadosDiferentes)
        return avisar(frase(TIsoRuim), {frase(sobreODisco(d).second, valorDoDisco(iso.disco)), texto(p.filename())}, {{frase(EscolherOutro), {}}});
    if (d == Disco::Certo && reconhecerDisco(m_raiz / L"game").qual == Disco::Certo) // ja foi copiada antes
        return usarJogo(m_raiz / L"game");
    const fs::path destino = pastaLivre(m_raiz);
    std::vector<std::string> linhas{frase(MCopiar, emGb(iso.total + kFolgaNoDisco + (m_monta ? kEspacoDaMontagem : 0))), texto(destino)};
    if (d == Disco::DadosDiferentes)
        linhas.insert(linhas.begin(), frase(DiscoDados));
    avisar(frase(TCopiar), std::move(linhas), {{frase(Copiar), [this, iso, destino] { m_copiando = true, m_copia.comecar(iso, destino); }}, {frase(Voltar), {}}});
}

// Por cima da tela, enquanto outra thread trabalha.
void Telas::espera(const std::string &titulo, const std::string &linha, const std::string &dica, float parte)
{
    DrawRectangleRec({borda(-1), -g_sobraY, borda(1) - borda(-1), kAltura + 2 * g_sobraY}, {0, 0, 0, 165});
    constexpr float x0 = 430, x1 = 1490, y = 390, h = 300;
    const Vector2 q[]{{x0 + 24, y}, {x1 - 24, y}, {x1, y + 24}, {x1, y + h - 24}, {x1 - 24, y + h}, {x0 + 24, y + h}, {x0, y + h - 24}, {x0, y + 24}};
    contorno(q, 14.0f, Color{0, 0, 0, 150});
    forma(q, Color{10, 5, 3, 252});
    contorno(q, 5.0f, kOuro);
    tituloAte(titulo, 960, y + 88, 50, 960, kTextoOuro, Lado::Meio);
    escreverAte(linha, 960, y + 146, 32, 960, kCorForte, Lado::Meio);
    constexpr int kElos = 25;
    corrente(960 - (kElos - 1) * 30.5f * 0.5f, y + 200, kElos, static_cast<int>(std::lround(parte * kElos)), 0.5f);
    escreverAte(dica, 960, y + 262, 27, 980, kCorFraca, Lado::Meio);
    alvo({x0, y, x1 - x0, h}, kDoAviso);
}

void Telas::copiando(const Acoes &a)
{
    const float parte = m_copiaDaFoto >= 0.0f ? m_copiaDaFoto : m_copia.parte();
    espera(frase(TCopiando), frase(MCopiando, std::to_string(static_cast<int>(parte * 100.0f))), frase(EscCancela), parte);
    if (m_copiaDaFoto >= 0.0f)
        return;
    if (a.voltar)
        m_copia.cancelar();
    const Copia::Estado e = m_copia.estado();
    if (e == Copia::Estado::Copiando)
        return;
    m_copiando = false;
    m_copia.cancelar(); // ja acabou: so recolhe a thread
    const Opcao volta{frase(Voltar), {}};
    if (e == Copia::Estado::Pronta)
        usarJogo(m_copia.destino());
    else if (e == Copia::Estado::SemEspaco)
        avisar(frase(TSemEspaco), {frase(MSemEspaco, emGb(m_copia.total() + kFolgaNoDisco)), texto(m_copia.destino().root_path())}, {volta});
    else if (e == Copia::Estado::Falhou)
        avisar(frase(TCopiaParou), {frase(MCopiaParou), m_copia.erro()}, {volta});
}

void Telas::montar(bool jogarDepois)
{
    m_jogarDepois = jogarDepois;
    m_montando = true;
    m_montagem.comecar(m_doLauncher, m_raiz, m_pecas.jogo);
}

void Telas::montando(const Acoes &a)
{
    const bool foto = m_copiaDaFoto >= 0.0f;
    espera(frase(TMontando), foto ? frase(MCompilando, "62") : m_montagem.etapa(), std::string(frase(MSoUmaVez)) + "  ·  " + frase(EscCancela),
           foto ? m_copiaDaFoto : m_montagem.parte());
    if (foto)
        return;
    if (a.voltar)
        m_montagem.cancelar();
    const Montagem::Estado e = m_montagem.estado();
    if (e == Montagem::Estado::Montando)
        return;
    m_montando = false;
    m_montagem.cancelar(); // ja acabou: so recolhe a thread
    trocarTela(m_tela);    // acha o programa novo
    const Opcao volta{frase(Voltar), {}};
    if (e == Montagem::Estado::Pronta && m_jogarDepois)
        jogar();
    else if (e == Montagem::Estado::Pronta)
        avisar(frase(TPronto), {frase(MPronto)}, {{frase(Jogar), [this] { jogar(); }}, volta});
    else if (e == Montagem::Estado::Falhou)
        avisar(frase(TMontagemParou), {m_montagem.erro()}, {{frase(TentarDeNovo), [this] { montar(m_jogarDepois); }}, volta});
}

void Telas::escolher(const fs::path &p)
{
    if (m_procura == Procura::Jogo && p.filename() != L"SLUS_213.06")
        return escolherIso(p);
    if (m_procura == Procura::Cartao && fs::exists(p) && !ehCartao(p))
        return avisar(frase(TCartaoRuim), {frase(MCartaoRuim), texto(p.filename())}, {{frase(Entendi), {}}});
    const std::string s = comoGuardar(p, m_procura == Procura::Programa ? m_doLauncher : m_raiz);
    (m_procura == Procura::Jogo ? m_config.jogo : m_procura == Procura::Cartao ? m_config.cartao : m_procura == Procura::Programa ? m_config.programa : m_config.pastaTexturas) = s;
    if (m_procura == Procura::Texturas)
        m_config.texturas = true;
    trocarTela(Tela::Configurar);
    m_aba = m_procura == Procura::Texturas ? Video : Jogo;
    m_linha = m_procura == Procura::Texturas ? 5 : m_procura == Procura::Jogo ? 0 : m_procura == Procura::Cartao ? 1 : 2;
}

void Telas::navegar(const Acoes &a)
{
    static constexpr Frase titulos[] = {DiscoJogo, MemoryCard, Programa, PastaTexturas}, textos[] = {ProcurarJogo, ProcurarCartao, ProcurarPrograma, ProcurarTexturas};
    const int n = static_cast<int>(m_itens.size());
    if (a.ratoMexeu || a.clique)
        if (const int i = sobre(a); i >= kItem && i < kItem + n)
            m_item = i - kItem;
    if (n > 0)
        m_item = (m_item + a.baixo - a.cima + n) % n;
    m_topoItens = std::clamp(m_topoItens - static_cast<int>(a.roda), 0, std::max(n - kItensVisiveis, 0));
    if (a.roda != 0.0f && n > 0)
        m_item = std::clamp(m_item, m_topoItens, std::min(m_topoItens + kItensVisiveis, n) - 1);
    m_topoItens = std::clamp(m_topoItens, std::max(m_item - kItensVisiveis + 1, 0), std::max(m_item, 0));

    cena(m_tempo, 0.0f, 0.40f);
    moldura(frase(titulos[static_cast<int>(m_procura)]), 820);
    logo(1650, 66, 0.33f);
    escrever(m_pasta.empty() ? std::string(frase(EsteComputador)) : encurtar(texto(m_pasta), 1040, 30, true), 120, 200, 30, kCorDestaque, Lado::Esquerda, true);
    for (int i = 0; i < kItensVisiveis && m_topoItens + i < n; ++i)
    {
        const int l = m_topoItens + i;
        const Item &it = m_itens[static_cast<size_t>(l)];
        const float y = 224.0f + static_cast<float>(i) * 62.0f;
        const bool e = l == m_item, acao = it.tipo == Item::Usar || it.tipo == Item::Novo || it.tipo == Item::Acima;
        const Vector2 faixa[]{{borda(-1), y}, {1096, y}, {1074, y + 52}, {borda(-1), y + 52}};
        forma(faixa, e ? kBarraEscolhida : kBarra, true);
        contorno(faixa, e ? 4.0f : 2.5f, e ? kOuro : kAco);
        if (acao)
            titulo(it.nome, 120, y + 38, 32, e || it.tipo == Item::Usar ? kTextoOuro : kTextoAco);
        else
        {
            if (it.tipo == Item::Pasta) // pastinha
            {
                const Color c = e ? kCorDestaque : kCorOuro;
                DrawRectangleRec({120, y + 14, 16, 6}, c), DrawRectangleRec({120, y + 19, 34, 20}, c);
            }
            else
                DrawRectangleLinesEx({125, y + 12, 24, 29}, 2.5f, e ? kCorDestaque : kCorFraca);
            escrever(encurtar(it.nome, 860, 30), 176, y + 37, 30, e ? kCorDestaque : kCorForte);
        }
        alvo({0, y, 1090, 58}, kItem + l);
    }
    if (n > kItensVisiveis)
    {
        const float altura = 62.0f * kItensVisiveis - 10, parte = std::max(altura * kItensVisiveis / static_cast<float>(n), 30.0f);
        DrawRectangleRec({1118, 224, 6, altura}, {40, 28, 20, 255});
        DrawRectangleRec({1118, 224 + (altura - parte) * static_cast<float>(m_topoItens) / static_cast<float>(n - kItensVisiveis), 6, parte}, kCorOuro);
    }
    const float y = painel(frase(titulos[static_cast<int>(m_procura)]), frase(textos[static_cast<int>(m_procura)])) + 20;
    std::string achado;
    Color corDoAchado = kCorFraca;
    if (m_procura == Procura::Texturas && !m_pasta.empty())
        achado = m_texturasAqui > 0 ? frase(Frase::TexturasAqui, milhares(m_texturasAqui)) : frase(NenhumaTextura), corDoAchado = m_texturasAqui > 0 ? kCorDestaque : kCorFraca;
    else if (m_procura == Procura::Jogo && !(m_discoAqui.qual == Disco::Falta && m_discoAqui.serie.empty())) // ha algum disco aqui: diz qual
        achado = frase(sobreODisco(m_discoAqui.qual).second, valorDoDisco(m_discoAqui)), corDoAchado = m_discoAqui.qual == Disco::Certo ? kCorOuro : kCorAviso;
    float ya = y;
    for (const std::string &linha : quebrar(achado, 522, 28))
    {
        escrever(linha, 1254, ya, 28, corDoAchado, Lado::Esquerda, true);
        ya += 36;
    }
    rodape({{'x', "ENTER", frase(DicaAbrir), kConfirmar}, {'t', "R", frase(DicaSubir), kPadrao}, {'o', "ESC", frase(DicaCancelar), kVoltar}});

    if (a.voltar || clicou(a, kVoltar))
    {
        trocarTela(Tela::Configurar);
        m_aba = m_procura == Procura::Texturas ? Video : Jogo;
        m_linha = m_procura == Procura::Texturas ? 5 : m_procura == Procura::Jogo ? 0 : m_procura == Procura::Cartao ? 1 : 2;
    }
    else if ((a.padrao || clicou(a, kPadrao)) && !m_pasta.empty())
        irPara(m_pasta == m_pasta.root_path() ? fs::path() : m_pasta.parent_path());
    else if (n > 0 && (a.confirmar || clicou(a, kConfirmar) || clicou(a, kItem + m_item)))
    {
        const Item it = m_itens[static_cast<size_t>(m_item)];
        if (it.tipo == Item::Pasta || it.tipo == Item::Acima)
            irPara(it.onde);
        else
            escolher(it.onde);
    }
}

void Telas::aviso(const Acoes &a)
{
    const Aviso v = m_avisos.back(); // copia: a opcao escolhida pode abrir outro aviso
    const int n = static_cast<int>(v.opcoes.size());
    std::vector<std::string> linhas;
    for (const std::string &paragrafoInteiro : v.linhas)
        for (const std::string &l : quebrar(paragrafoInteiro, 1060, 30))
            linhas.push_back(l);
    DrawRectangleRec({borda(-1), -g_sobraY, borda(1) - borda(-1), kAltura + 2 * g_sobraY}, {0, 0, 0, 165});
    const float h = 230.0f + static_cast<float>(linhas.size()) * 42.0f, y = (kAltura - h) * 0.5f, x0 = 360, x1 = 1560;
    const Vector2 q[]{{x0 + 24, y}, {x1 - 24, y}, {x1, y + 24}, {x1, y + h - 24}, {x1 - 24, y + h}, {x0 + 24, y + h}, {x0, y + h - 24}, {x0, y + 24}};
    contorno(q, 14.0f, Color{0, 0, 0, 150});
    forma(q, Color{10, 5, 3, 252});
    contorno(q, 5.0f, kOuro);
    tituloAte(v.titulo, 960, y + 84, 48, 1080, kTextoOuro, Lado::Meio);
    for (size_t i = 0; i < linhas.size(); ++i)
        escrever(encurtar(linhas[i], x1 - x0 - 100, 30), 960, y + 140 + static_cast<float>(i) * 42.0f, 30, kCorForte, Lado::Meio);
    if (a.ratoMexeu || a.clique)
        if (const int i = sobre(a); i >= kDoAviso && i < kDoAviso + n)
            m_opcaoDoAviso = i - kDoAviso;
    m_opcaoDoAviso = std::clamp(m_opcaoDoAviso + (a.direita || a.baixo) - (a.esquerda || a.cima), 0, n - 1);
    float total = 0, letra = 37;
    do // tres botoes compridos encolhem juntos ate caber
    {
        total = 0;
        letra -= 1;
        for (const Opcao &o : v.opcoes)
            total += larguraTitulo(o.texto, letra) + 110;
    } while (total > x1 - x0 - 40 && letra > 20);
    float x = 960 - total * 0.5f;
    for (int i = 0; i < n; ++i)
    {
        const std::string &s = v.opcoes[static_cast<size_t>(i)].texto;
        const float w = larguraTitulo(s, letra) + 80;
        const Rectangle r{x + 4, y + h - 88, w, 56};
        trapezio(r, 24, i == m_opcaoDoAviso, i == m_opcaoDoAviso ? 4.0f : 2.5f);
        titulo(s, x + w * 0.5f + 14, r.y + 41, letra, i == m_opcaoDoAviso ? kTextoOuro : kTextoAco, Lado::Meio);
        alvo({r.x, r.y - 6, w + 24, 68}, kDoAviso + i);
        x += w + 30;
    }
    int feita = -1;
    if (a.confirmar)
        feita = m_opcaoDoAviso;
    else if (a.voltar)
        feita = n; // fecha sem fazer nada
    for (int i = 0; i < n; ++i)
        if (clicou(a, kDoAviso + i))
            feita = i;
    if (feita < 0)
        return;
    m_avisos.pop_back();
    m_opcaoDoAviso = 0;
    if (feita < n && v.opcoes[static_cast<size_t>(feita)].fazer)
        v.opcoes[static_cast<size_t>(feita)].fazer();
}

void Telas::mostrar(const std::string &nome)
{
    m_avisos.clear();
    trocarTela(nome == "principal" || nome == "montando" || nome.starts_with("aviso") ? Tela::Principal : Tela::Configurar);
    m_aba = nome.starts_with("som") ? Som : nome.starts_with("controles") || nome == "captura" ? Controles : nome.starts_with("idioma") ? Lingua : nome.starts_with("jogo") ? Jogo : Video;
    m_linha = nome == "video-tela" || nome == "som-melhorado" || nome == "jogo-cartao" || nome == "idioma-jogo" ? 1 : nome == "video-monitor" || nome == "jogo-programa" ? 2 : nome == "video-larga" || nome == "jogo-logs" ? 3
              : nome == "video-texturas" ? 4 : nome == "video-pasta" ? 5 : nome == "controles-fim" ? kQuantosControles : nome == "controles-meio" ? 16 : 0;
    m_coluna = nome == "controles-botao" ? 1 : 0;
    m_topo = std::max(m_linha - kControlesVisiveis + 1, 0);
    m_captura = nome == "captura" ? kEspera * 0.6f : 0.0f;
    if (nome == "navegar")
        abrirNavegador(Procura::Jogo);
    if (nome == "aviso-jogar")
        jogar(), m_pediu = false;
    if (nome == "aviso-erro")
        m_abertura.pasta = m_pecas.logs / L"20261225-213000", jogoFechou(0xC0000005u);
    m_copiando = nome == "iso-copiando";
    m_montando = nome == "montando";
    m_copiaDaFoto = ocupada() ? 0.62f : -1.0f;
    if (nome.starts_with("iso-"))
        abrirNavegador(Procura::Jogo);
    if (nome == "iso-copiar")
        avisar(frase(TCopiar), {frase(MCopiar, emGb(2615703866ull + kFolgaNoDisco)), texto(m_raiz / L"game")}, {{frase(Copiar), {}}, {frase(Voltar), {}}});
    if (nome == "iso-pronto")
        trocarTela(Tela::Principal), avisar(frase(TPronto), {frase(MPronto)}, {{frase(Jogar), {}}, {frase(Voltar), {}}});
    if (nome == "iso-comprimida")
        avisar(frase(TIsoRuim), {frase(Frase::IsoComprimida), "Ghost Rider (USA).chd"}, {{frase(EscolherOutro), {}}});
    if (nome == "aviso-dados")
        m_pecas.disco.qual = Disco::DadosDiferentes, avisar(frase(TDados), {frase(DiscoDados)}, {{frase(ProcurarOJogo), {}}, {frase(JogarAssim), {}}, {frase(Voltar), {}}});
    m_avanco.assign(m_avanco.size(), 1.0f);
}
