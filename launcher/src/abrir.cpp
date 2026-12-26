#include "abrir.h"
#include "montagem.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <fstream>
#include <string_view>

namespace fs = std::filesystem;

namespace
{
    bool arquivo(const fs::path &p)
    {
        std::error_code e;
        return !p.empty() && fs::is_regular_file(p, e);
    }

    fs::path inteiro(const std::string &s, const fs::path &raiz)
    {
        if (s.empty())
            return {};
        fs::path p = (raiz / caminho(s)).lexically_normal();
        return p.make_preferred();
    }

    bool comeca(const std::wstring &s, const wchar_t *prefixo)
    {
        const size_t n = std::wcslen(prefixo);
        return s.size() >= n && CompareStringOrdinal(s.c_str(), static_cast<int>(n), prefixo, static_cast<int>(n), TRUE) == CSTR_EQUAL;
    }

    std::string erroDoWindows(DWORD codigo)
    {
        wchar_t *texto16 = nullptr;
        const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, codigo, 0,
                                       reinterpret_cast<wchar_t *>(&texto16), 0, nullptr);
        std::wstring s(texto16 != nullptr ? texto16 : L"", n);
        LocalFree(texto16);
        while (!s.empty() && (std::iswspace(s.back()) || s.back() == L'.'))
            s.pop_back();
        return texto(fs::path(s)) + " (" + std::to_string(codigo) + ")";
    }
}

bool ehCartao(const fs::path &p)
{
    std::error_code e;
    if (!arquivo(p) || fs::file_size(p, e) != kTamanhoDoCartao || e)
        return false;
    constexpr std::string_view kMarca = "Sony PS2 Memory Card Format";
    std::string inicio(kMarca.size(), '\0');
    std::ifstream in(p, std::ios::binary);
    in.read(inicio.data(), static_cast<std::streamsize>(inicio.size()));
    return in && (inicio == kMarca || inicio == std::string(kMarca.size(), '\xFF'));
}

int contarTexturas(const fs::path &pasta)
{
    int n = 0;
    std::error_code e;
    for (fs::directory_iterator it(pasta, fs::directory_options::skip_permission_denied, e), fim; !e && it != fim; it.increment(e))
    {
        const std::wstring x = it->path().extension().wstring();
        n += x.size() == 4 && comeca(x, L".dds");
    }
    return n;
}

fs::path acharPrograma(const fs::path &pasta)
{
    fs::path melhor;
    fs::file_time_type quando{};
    std::error_code e;
    for (fs::directory_iterator it(pasta, fs::directory_options::skip_permission_denied, e), fim; !e && it != fim; it.increment(e))
    {
        const fs::path &p = it->path();
        std::error_code e2;
        if (!comeca(p.filename().wstring(), L"ZarathosRecomp") || !comeca(p.extension().wstring(), L".exe") || !fs::is_regular_file(p, e2))
            continue;
        const auto t = fs::last_write_time(p, e2);
        if (melhor.empty() || t > quando)
        {
            melhor = p;
            quando = t;
        }
    }
    return melhor;
}

Pecas acharPecas(const Config &c, const fs::path &raiz, const fs::path &doLauncher)
{
    Pecas p;
    p.programa = inteiro(c.programa, doLauncher);
    if (!arquivo(p.programa))
        p.programa = temMontagem(doLauncher) ? jogoMontado(doLauncher, raiz) : acharPrograma(doLauncher);
    p.temPrograma = arquivo(p.programa);
    if (p.temPrograma && temMontagem(doLauncher))
        p.bibliotecas = doLauncher;
    p.jogo = inteiro(c.jogo, raiz);
    std::error_code e;
    if (fs::is_directory(p.jogo, e))
        p.jogo /= L"SLUS_213.06";
    p.disco = reconhecerDisco(p.jogo.parent_path());
    p.cartao = inteiro(c.cartao, raiz);
    p.cartaoServe = !p.cartao.empty() && (!fs::exists(p.cartao, e) || ehCartao(p.cartao));
    p.cartaoInicial = inteiro(c.cartaoInicial, raiz);
    p.texturas = inteiro(c.pastaTexturas, raiz);
    p.quantasTexturas = contarTexturas(p.texturas);
    p.logs = inteiro(c.pastaLogs, raiz);
    return p;
}

Abertura montarAbertura(const Config &c, const Pecas &p, const fs::path &pasta)
{
    Abertura a;
    a.programa = p.programa;
    a.pasta = pasta;
    a.bibliotecas = p.bibliotecas;
    a.argumentos = {p.jogo.wstring()};
    const auto liga = [](bool b) { return std::wstring(b ? L"1" : L"0"); };
    a.chaves = {
        // Sempre iguais, as mesmas do .bat (tools/pacote/jogar.bat.in): o teste confere uma lista contra a outra.
        {L"PS2X_VU1_COMPILED", L"1"}, {L"PS2X_GPU", L"1"}, {L"PS2X_MICROVU", L"1"}, {L"PS2X_VU1_THREAD", L"2"}, {L"PS2X_SCHED_STATS", L"1"},
        {L"PS2X_SPU_STATS", L"1"}, {L"PS2X_IOP_LOWPRIO_THROTTLE", L"126"}, {L"PS2X_SIF_MIN_LATENCY", L"8192"}, {L"PS2X_IOP_SETTLE", L"16384"},
        {L"ZR_NO_HOST_PAD", L"0"}, {L"ZR_MC", L"1"}, {L"ZR_SNAP_EVERY", L"0"}, {L"ZR_WATCHDOG_SEC", L"90"},
        // As escolhas.
        {L"PS2X_GPU_SCALE", std::to_wstring(c.escala)}, {L"PS2X_FULLSCREEN", liga(c.telaCheia)}, {L"ZR_WIDESCREEN", liga(c.telaLarga)},
        {L"ZR_WIDE_LOGOS", liga(c.telaLarga)}, {L"PS2X_AUDIO_VOLUME", std::to_wstring(c.volume)}, {L"PS2X_AUDIO_IMPROVED", liga(c.somMelhorado)}, {L"ZR_LANGUAGE", std::to_wstring(c.idiomaDoJogo)}, {L"ZR_MC_IMAGE", p.cartao.wstring()},
        // Quem abriu pelo launcher quer jogar ja: a janela do jogo pega o teclado.
        {L"ZR_MONITOR", std::to_wstring(std::max(c.monitor, 1))}, {L"PS2X_WINDOW_FOCUS", L"1"}};
    if (c.texturas && p.quantasTexturas > 0)
        a.chaves.emplace_back(L"PS2X_GPU_TEXPACK", p.texturas.wstring());
    if (const std::string t = c.textoTeclas(); !t.empty())
        a.chaves.emplace_back(L"PS2X_KEYS", std::wstring(t.begin(), t.end()));
    if (const std::string t = c.textoBotoes(); !t.empty())
        a.chaves.emplace_back(L"PS2X_PAD_BUTTONS", std::wstring(t.begin(), t.end()));
    return a;
}

fs::path pastaDaPartida(const fs::path &logs)
{
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t nome[32];
    std::swprintf(nome, 32, L"%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::error_code e;
    fs::create_directories(logs, e);
    for (int i = 1; i < 100; ++i) // duas partidas no mesmo segundo
    {
        const fs::path p = logs / (nome + (i == 1 ? std::wstring() : L"-" + std::to_wstring(i)));
        if (fs::create_directory(p, e))
        {
            fs::create_directory(p / L"build", e); // o jogo grava aqui quando esta em diagnostico
            return p;
        }
    }
    return {};
}

bool prepararCartao(const Pecas &p)
{
    std::error_code e;
    if (fs::exists(p.cartao, e))
        return true;
    fs::create_directories(p.cartao.parent_path(), e);
    if (!arquivo(p.cartaoInicial))
        return true; // cartao novo: quem cria e o jogo
    if (!ehCartao(p.cartaoInicial))
        return false;
    return CopyFileW(p.cartaoInicial.c_str(), p.cartao.c_str(), TRUE) != 0; // TRUE = falha se ja existe
}

std::wstring citar(const std::wstring &a)
{
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return a;
    std::wstring s = L"\"";
    for (size_t i = 0;; ++i)
    {
        size_t barras = 0;
        for (; i < a.size() && a[i] == L'\\'; ++i)
            ++barras;
        if (i == a.size())
        {
            s.append(barras * 2, L'\\'); // antes da aspa final, barras valem em dobro
            break;
        }
        s.append(a[i] == L'"' ? barras * 2 + 1 : barras, L'\\');
        s += a[i];
    }
    return s + L'"';
}

bool Processo::abrir(const Abertura &a, std::string &erro)
{
    soltar();
    std::wstring linha = citar(a.programa.wstring());
    for (const std::wstring &x : a.argumentos)
        linha += L' ' + citar(x);

    std::vector<std::wstring> ambiente;
    if (wchar_t *bloco = GetEnvironmentStringsW())
    {
        for (const wchar_t *v = bloco; *v != L'\0'; v += std::wcslen(v) + 1)
            if (!a.bibliotecas.empty() && comeca(v, L"PATH="))
                ambiente.push_back(L"PATH=" + a.bibliotecas.wstring() + L';' + (v + 5));
            else if (!comeca(v, L"ZR_") && !comeca(v, L"PS2X_"))
                ambiente.emplace_back(v);
        FreeEnvironmentStringsW(bloco);
    }
    for (const auto &[k, v] : a.chaves)
        ambiente.push_back(k + L'=' + v);
    std::sort(ambiente.begin(), ambiente.end(), [](const std::wstring &x, const std::wstring &y)
              { return CompareStringOrdinal(x.c_str(), -1, y.c_str(), -1, TRUE) == CSTR_LESS_THAN; });
    std::wstring bloco;
    for (const std::wstring &v : ambiente)
        bloco.append(v).push_back(L'\0');
    bloco.push_back(L'\0');

    SECURITY_ATTRIBUTES herda{sizeof(herda), nullptr, TRUE};
    const auto criar = [&](const wchar_t *nome)
    { return CreateFileW((a.pasta / nome).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &herda, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr); };
    HANDLE canos[3] = {CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &herda, OPEN_EXISTING, 0, nullptr), criar(L"stdout.log"),
                       criar(L"stderr.log")};
    const auto fechar = [&canos] { for (HANDLE h : canos) if (h != INVALID_HANDLE_VALUE) CloseHandle(h); };
    if (canos[1] == INVALID_HANDLE_VALUE || canos[2] == INVALID_HANDLE_VALUE)
    {
        erro = "não consegui criar os logs: " + erroDoWindows(GetLastError());
        fechar();
        return false;
    }

    // So estes tres canos passam para o jogo.
    SIZE_T tamanho = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &tamanho);
    std::vector<unsigned char> memoria(tamanho);
    STARTUPINFOEXW inicio{};
    inicio.StartupInfo.cb = sizeof(inicio);
    inicio.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    inicio.StartupInfo.hStdInput = canos[0];
    inicio.StartupInfo.hStdOutput = canos[1];
    inicio.StartupInfo.hStdError = canos[2];
    inicio.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memoria.data());
    PROCESS_INFORMATION info{};
    BOOL ok = InitializeProcThreadAttributeList(inicio.lpAttributeList, 1, 0, &tamanho);
    if (ok)
    {
        ok = UpdateProcThreadAttribute(inicio.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, canos, sizeof(canos), nullptr, nullptr) &&
             CreateProcessW(a.programa.c_str(), linha.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                            bloco.data(), a.pasta.c_str(), &inicio.StartupInfo, &info);
        const DWORD codigo = GetLastError();
        DeleteProcThreadAttributeList(inicio.lpAttributeList);
        SetLastError(codigo);
    }
    if (!ok)
        erro = erroDoWindows(GetLastError());
    fechar();
    if (!ok)
        return false;
    AllowSetForegroundWindow(info.dwProcessId);
    CloseHandle(info.hThread);
    m_processo = info.hProcess;
    return true;
}

bool Processo::terminou(uint32_t ms, uint32_t &codigo)
{
    if (m_processo == nullptr || WaitForSingleObject(m_processo, ms) != WAIT_OBJECT_0)
        return false;
    DWORD c = 0;
    GetExitCodeProcess(m_processo, &c);
    codigo = c;
    soltar();
    return true;
}

void Processo::soltar()
{
    if (m_processo != nullptr)
        CloseHandle(m_processo);
    m_processo = nullptr;
}
