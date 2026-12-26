// Launcher do Zarathos Recomp: guarda as escolhas e abre o jogo com elas. O jogo continua abrindo sem ele, pelo .bat.
#include "idiomas.h"
#include "pintura.h"
#include "semjanela.h"
#include "sistema.h"
#include "recursos.h"
#include "telas.h"

#include "raylib.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    // Segura a direcao: a primeira vale na hora, as outras depois de uma espera.
    class Repete
    {
    public:
        bool vale(bool apertada, float passou)
        {
            if (!apertada)
            {
                m_falta = -1.0f;
                return false;
            }
            if (m_falta < 0.0f)
            {
                m_falta = 0.38f;
                return true;
            }
            m_falta -= passou;
            if (m_falta > 0.0f)
                return false;
            m_falta = 0.085f;
            return true;
        }

    private:
        float m_falta = -1.0f;
    };

    Acoes lerAcoes(float passou)
    {
        static std::array<Repete, 4> repete;
        static Vector2 antes{-1, -1};
        Acoes a;
        bool dir[4]{IsKeyDown(KEY_UP), IsKeyDown(KEY_DOWN), IsKeyDown(KEY_LEFT), IsKeyDown(KEY_RIGHT)};
        a.confirmar = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
        a.voltar = IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
        a.padrao = IsKeyPressed(KEY_R);
        const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        a.abaAntes = IsKeyPressed(KEY_Q) || IsKeyPressed(KEY_PAGE_UP) || (IsKeyPressed(KEY_TAB) && shift);
        a.abaDepois = IsKeyPressed(KEY_E) || IsKeyPressed(KEY_PAGE_DOWN) || (IsKeyPressed(KEY_TAB) && !shift);
        a.tecla = GetKeyPressed();
        for (int p = 0; p < 4; ++p)
        {
            if (!IsGamepadAvailable(p))
                continue;
            const float x = GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_X), y = GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_Y);
            dir[0] |= IsGamepadButtonDown(p, GAMEPAD_BUTTON_LEFT_FACE_UP) || y < -0.55f;
            dir[1] |= IsGamepadButtonDown(p, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || y > 0.55f;
            dir[2] |= IsGamepadButtonDown(p, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || x < -0.55f;
            dir[3] |= IsGamepadButtonDown(p, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || x > 0.55f;
            a.confirmar |= IsGamepadButtonPressed(p, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || IsGamepadButtonPressed(p, GAMEPAD_BUTTON_MIDDLE_RIGHT);
            a.voltar |= IsGamepadButtonPressed(p, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
            a.padrao |= IsGamepadButtonPressed(p, GAMEPAD_BUTTON_RIGHT_FACE_UP);
            a.abaAntes |= IsGamepadButtonPressed(p, GAMEPAD_BUTTON_LEFT_TRIGGER_1);
            a.abaDepois |= IsGamepadButtonPressed(p, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
            for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; ++b)
                if (IsGamepadButtonPressed(p, b))
                    a.botao = b;
        }
        a.cima = repete[0].vale(dir[0], passou);
        a.baixo = repete[1].vale(dir[1], passou);
        a.esquerda = repete[2].vale(dir[2], passou);
        a.direita = repete[3].vale(dir[3], passou);
        a.rato = pintura::mouse();
        a.ratoMexeu = std::fabs(a.rato.x - antes.x) + std::fabs(a.rato.y - antes.y) > 1.0f && antes.x > -1.0f;
        antes = a.rato;
        a.clique = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        a.roda = GetMouseWheelMove();
        return a;
    }

    std::vector<Monitor> lerMonitores()
    {
        std::vector<Monitor> v;
        for (int i = 0; i < std::min(GetMonitorCount(), Config::kMaiorMonitor); ++i)
            v.push_back({GetMonitorName(i), GetMonitorWidth(i), GetMonitorHeight(i)});
        return v;
    }

    // --foto <pasta> <tela,tela,...> <largura> <altura> <idioma>: desenha as telas e sai. Para conferir o visual sem abrir a mao.
    // O <idioma>-aperto.txt conta, de cada tela, a maior reducao feita numa frase para ela caber (100 = nenhuma).
    int fotos(Telas &t, const std::vector<std::filesystem::path> &a)
    {
        const std::string idioma = texto(a[5]);
        usarIdioma(escolherIdioma(idioma, 0));
        std::ofstream aperto(a[1] / (idioma + "-aperto.txt"));
        std::istringstream telas(texto(a[2]));
        bool ok = true;
        for (std::string nome; std::getline(telas, nome, ',');)
        {
            t.mostrar(nome);
            pintura::g_menorAperto = 1.0f;
            for (int i = 0; i < 12; ++i)
                t.quadro({}, 7.0 + i / 30.0, 1.0f / 30.0f);
            const Image i = LoadImageFromScreen();
            ok = ExportImage(i, texto(a[1] / (idioma + "-" + nome + ".png")).c_str()) && ok;
            UnloadImage(i);
            aperto << nome << ' ' << std::lround(pintura::g_menorAperto * 100.0f) << '\n';
        }
        return ok ? 0 : 1;
    }
}

[[noreturn]] void semPlaca()
{
    const Config c = lerConfig(pastaDosDados(lerLinha(argumentos()), pastaDoLauncher()) / L"launcher.ini");
    mensagem(frase(Frase::SemOpenGl, escolherIdioma(c.idioma, idiomaDoWindows())));
    std::_Exit(1);
}

int main()
{
    const std::vector<std::filesystem::path> args = argumentos();
    const bool fotografar = args.size() == 6 && args[0] == L"--foto";
    const Linha linha = lerLinha(args);
    const std::filesystem::path casa = pastaDoLauncher(), dados = pastaDosDados(linha, casa);
    std::error_code semPasta;
    std::filesystem::create_directories(dados, semPasta);
    if (linha.preparar)
        return preparar(linha, casa, dados, escreverLinha);
    const bool direto = linha.jogar && !linha.janela;
    if (uint32_t codigo = 0; direto && processadorServe() && jogarDireto(casa, dados, codigo))
        return static_cast<int>(codigo);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIDDEN);
    // Sem OpenGL 3.3 o raylib 5.5 usa a janela que nao abriu e cai. O erro do GLFW chega antes, por este aviso.
    SetTraceLogCallback(
        [](int, const char *t, va_list a)
        {
            const int erro = std::strncmp(t, "GLFW: Error: %i", 15) == 0 ? va_arg(a, int) : 0;
            if (erro == 0x10006 || erro == 0x10007 || erro == 0x10009) // sem a API, sem a versao, sem formato de pixel
                semPlaca();
        });
    InitWindow(1280, 720, "Zarathos Recomp");
    SetTraceLogCallback(nullptr);
    SetExitKey(KEY_NULL);
    const std::vector<Monitor> monitores = lerMonitores();
    if (fotografar)
        SetWindowState(FLAG_WINDOW_UNDECORATED), SetWindowSize(std::atoi(texto(args[3]).c_str()), std::atoi(texto(args[4]).c_str())), SetWindowPosition(0, 0);
    else
    {
        // Tres quartos do monitor, em pixels de verdade: a escala do Windows (125%, 150%) nao encolhe nem embaca nada.
        const int m = GetCurrentMonitor(), h = std::max(GetMonitorHeight(m) * 3 / 4, 360), w = std::min(h * 16 / 9, GetMonitorWidth(m));
        SetWindowSize(w, h);
        SetWindowMinSize(640, 360);
        const Vector2 p = GetMonitorPosition(m);
        SetWindowPosition(static_cast<int>(p.x) + (GetMonitorWidth(m) - w) / 2, static_cast<int>(p.y) + (GetMonitorHeight(m) - h) / 2);
    }
    if (!pintura::iniciar())
    {
        CloseWindow();
        semPlaca();
    }
    const auto icone = recurso(R_ICONE_PNG);
    if (Image i = LoadImageFromMemory(".png", icone.data(), static_cast<int>(icone.size())); i.data != nullptr)
    {
        SetWindowIcon(i);
        UnloadImage(i);
    }
    ClearWindowState(FLAG_WINDOW_HIDDEN);

    int saida = 0;
    {
        Telas telas(casa, dados, monitores);
        if (fotografar)
            saida = fotos(telas, args);
        else
        {
            SetWindowFocused();
            SetTargetFPS(30);
            if (direto) // nao deu para abrir o jogo direto: diz por que
                telas.tentarJogar();
            Processo jogo;
            double parado = 0.0;
            while (!telas.sair() && !WindowShouldClose())
            {
                const float passou = std::min(GetFrameTime(), 0.1f);
                // Fora de foco ou minimizado, nada se move e o programa dorme ate o Windows ter o que contar.
                if ((!IsWindowFocused() || IsWindowMinimized()) && !telas.ocupada())
                    EnableEventWaiting();
                else
                    DisableEventWaiting();
                const Acoes a = lerAcoes(passou);
                parado = a.alguma() || telas.ocupada() ? 0.0 : parado + passou;
                SetTargetFPS(parado > 60.0 ? 10 : 30); // um minuto sem ninguem mexer: o fogo pode ir mais devagar
                if (a.tecla == KEY_F11 && !telas.capturando())
                    ToggleBorderlessWindowed();
                telas.quadro(a, GetTime(), passou);
                if (!telas.pediuJogo())
                    continue;
                std::string erro;
                if (!jogo.abrir(telas.abertura(), erro))
                {
                    telas.jogoNaoAbriu(erro);
                    continue;
                }
                // Com o jogo aberto, o launcher some e nao desenha: a placa e toda do jogo.
                SetWindowState(FLAG_WINDOW_HIDDEN);
                DisableEventWaiting();
                uint32_t codigo = 0;
                while (!jogo.terminou(200, codigo))
                    PollInputEvents();
                ClearWindowState(FLAG_WINDOW_HIDDEN);
                SetWindowFocused();
                PollInputEvents(); // o que foi apertado no jogo nao vale aqui
                PollInputEvents();
                telas.jogoFechou(codigo);
            }
            telas.guardar();
        }
    }
    pintura::encerrar();
    CloseWindow();
    return saida;
}
