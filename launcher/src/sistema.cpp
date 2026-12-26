#include "sistema.h"

#include "config.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <iterator>
#include <string_view>

namespace fs = std::filesystem;

std::span<const unsigned char> recurso(int id)
{
    const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); // RCDATA
    const HGLOBAL h = r != nullptr ? LoadResource(nullptr, r) : nullptr;
    const void *p = h != nullptr ? LockResource(h) : nullptr;
    return p != nullptr ? std::span(static_cast<const unsigned char *>(p), SizeofResource(nullptr, r)) : std::span<const unsigned char>{};
}

fs::path pastaDoLauncher()
{
    std::wstring s(1024, L'\0');
    for (;;)
    {
        const DWORD n = GetModuleFileNameW(nullptr, s.data(), static_cast<DWORD>(s.size()));
        if (n < s.size())
        {
            s.resize(n);
            return fs::path(s).parent_path();
        }
        s.resize(s.size() * 2);
    }
}

std::vector<fs::path> unidades()
{
    std::vector<fs::path> v;
    for (DWORD mapa = GetLogicalDrives(), i = 0; i < 26; ++i)
        if ((mapa >> i & 1u) != 0)
            v.emplace_back(std::wstring{static_cast<wchar_t>(L'A' + i), L':', L'\\'});
    return v;
}

void mostrarNoExplorer(const fs::path &pasta) { ShellExecuteW(nullptr, L"open", pasta.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

std::string dataDoArquivo(const fs::path &p)
{
    WIN32_FILE_ATTRIBUTE_DATA d{};
    FILETIME local{};
    SYSTEMTIME t{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) || !FileTimeToLocalFileTime(&d.ftLastWriteTime, &local) || !FileTimeToSystemTime(&local, &t))
        return {};
    wchar_t dia[64] = L"", hora[64] = L"";
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &t, nullptr, dia, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &t, nullptr, hora, 64);
    return texto(fs::path(std::wstring(dia) + L" " + hora));
}

std::string letraNoTeclado(int k)
{
    // O raylib numera as teclas pela posicao delas num teclado americano: essa posicao e o codigo de varredura.
    static constexpr std::string_view fileiras[] = {"1234567890-=", "QWERTYUIOP[]", "ASDFGHJKL;'`", "ZXCVBNM,./"};
    UINT varredura = k == '\\' ? 0x2B : k == '`' ? 0x29 : k == 161 || k == 162 ? 0x56 : 0;
    static constexpr UINT inicio[] = {0x02, 0x10, 0x1E, 0x2C};
    for (size_t f = 0; varredura == 0 && f < std::size(fileiras); ++f)
        if (const size_t i = k > 32 && k < 127 ? fileiras[f].find(static_cast<char>(k)) : std::string_view::npos; i != std::string_view::npos)
            varredura = inicio[f] + static_cast<UINT>(i);
    const UINT tecla = varredura != 0 ? MapVirtualKeyW(varredura, MAPVK_VSC_TO_VK) : 0;
    const wchar_t c = static_cast<wchar_t>(tecla != 0 ? MapVirtualKeyW(tecla, MAPVK_VK_TO_CHAR) & 0xFFFFu : 0);
    return c > 32 ? texto(fs::path(std::wstring(1, c))) : std::string{};
}

unsigned idiomaDoWindows() { return GetUserDefaultUILanguage(); }
bool processadorServe() { return IsProcessorFeaturePresent(37) != 0; } // PF_SSE4_1_INSTRUCTIONS_AVAILABLE
void mensagem(const std::string &t) { MessageBoxW(nullptr, caminho(t).c_str(), L"Zarathos Recomp", MB_OK | MB_ICONWARNING); }

void escreverLinha(const std::string &s)
{
    // Um programa de janela so tem saida se quem o abriu lhe deu um cano; de um console, e preciso pedir a dele.
    static const HANDLE saida = []
    {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        if ((h == nullptr || h == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS))
            h = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        return h;
    }();
    DWORD n = 0;
    const std::string linha = s + "\n";
    if (const std::wstring w = caminho(linha).native(); GetFileType(saida) == FILE_TYPE_CHAR)
        WriteConsoleW(saida, w.data(), static_cast<DWORD>(w.size()), &n, nullptr);
    else
        WriteFile(saida, linha.data(), static_cast<DWORD>(linha.size()), &n, nullptr); // direto: quem le quer cada linha na hora
}

std::vector<fs::path> argumentos()
{
    int n = 0;
    std::vector<fs::path> v;
    if (wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n))
    {
        v.assign(a + (n > 0), a + n);
        LocalFree(a);
    }
    return v;
}
