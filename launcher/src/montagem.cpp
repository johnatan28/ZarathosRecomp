#include "montagem.h"

#include "abrir.h"
#include "idiomas.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fs = std::filesystem;

namespace
{
    std::string conteudo(const fs::path &p)
    {
        std::ifstream f(p, std::ios::binary);
        std::string s{std::istreambuf_iterator<char>(f), {}};
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
            s.pop_back();
        return s;
    }

    std::string_view palavra(std::string_view &resto) // a primeira; `resto` fica com o que vem depois
    {
        const size_t n = std::min(resto.find(' '), resto.size());
        const std::string_view p = resto.substr(0, n);
        resto.remove_prefix(std::min(n + 1, resto.size()));
        return p;
    }

    // build_id.txt: "0.1.0 3f2a9c...": a versao do pacote e a marca do que entra na montagem. So a marca decide se monta de novo:
    // uma versao que muda apenas o launcher aproveita o que ja esta pronto.
    std::pair<std::string, std::string> doPacote(const fs::path &pacote)
    {
        const std::string s = conteudo(pacote / L"runtime" / L"build_id.txt");
        std::string_view resto = s;
        std::string versao(palavra(resto));
        return {std::move(versao), std::string(resto)};
    }

    struct Alca // um HANDLE que se fecha sozinho
    {
        HANDLE h = nullptr;
        Alca() = default;
        Alca(const Alca &) = delete;
        Alca &operator=(const Alca &) = delete;
        ~Alca() { fechar(); }
        void fechar()
        {
            if (h != nullptr && h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
            h = nullptr;
        }
    };
}

bool temMontagem(const fs::path &pacote)
{
    std::error_code e;
    return fs::is_regular_file(pacote / L"runtime" / L"setup" / L"prepare.py", e);
}

std::string versaoDoPacote(const fs::path &pacote)
{
    const std::string v = doPacote(pacote).first;
    return v.empty() ? v : "v" + v;
}

fs::path jogoMontado(const fs::path &pacote, const fs::path &dados)
{
    const std::string marca = doPacote(pacote).second;
    if (marca.empty() || conteudo(dados / L"build" / L"prepared.json").find('"' + marca + '"') == std::string::npos)
        return {};
    return acharPrograma(dados / L"build");
}

std::string Montagem::etapa() const
{
    return frase(m_compilando ? Frase::MCompilando : Frase::MTraduzindo, std::to_string(m_porcento));
}

std::string Montagem::erro() const
{
    const std::lock_guard tranca(m_tranca);
    return m_erro;
}

void Montagem::ouvir(std::string_view linha)
{
    while (!linha.empty() && (linha.back() == '\r' || linha.back() == ' '))
        linha.remove_suffix(1);
    const std::string_view tipo = palavra(linha);
    if (tipo == "progress")
    {
        m_parte = std::clamp(std::strtof(std::string(palavra(linha)).c_str(), nullptr), m_parte.load(), 1.0f);
        m_compilando = palavra(linha) == "compile";
        m_porcento = std::clamp(std::atoi(std::string(linha).c_str()), 0, 100);
    }
    else if (tipo == "error")
    {
        const std::string_view codigo = palavra(linha);
        const Frase f = codigo == "space"        ? Frase::MMontarEspaco
                        : codigo == "blocked"    ? Frase::MMontarBloqueado
                        : codigo == "incomplete" ? Frase::MMontarIncompleto
                        : codigo == "busy"       ? Frase::MMontarOcupado
                                                 : Frase::MMontarFalhou;
        const std::lock_guard tranca(m_tranca);
        m_erro = frase(f, linha);
    }
}

void Montagem::comecar(const fs::path &pacote, const fs::path &dados, const fs::path &elf)
{
    cancelar();
    m_erro.clear();
    m_parte = 0.0f;
    m_porcento = 0;
    m_compilando = false;
    m_parar = false;
    m_estado = Estado::Montando;
    m_thread = std::thread([this, pacote, dados, elf] { montar(pacote, dados, elf); });
}

void Montagem::cancelar()
{
    {
        const std::lock_guard tranca(m_tranca);
        m_parar = true;
        if (m_grupo != nullptr)
            TerminateJobObject(m_grupo, 1);
    }
    if (m_thread.joinable())
        m_thread.join();
}

void Montagem::montar(const fs::path &pacote, const fs::path &dados, const fs::path &elf)
{
    const fs::path python = pacote / L"runtime" / L"python" / L"python.exe";
    std::wstring linha = citar(python.wstring()) + L" -X utf8 " + citar((pacote / L"runtime" / L"setup" / L"prepare.py").wstring()) +
                         L" --data " + citar(dados.wstring()) + L" --elf " + citar(elf.wstring());

    SECURITY_ATTRIBUTES herda{sizeof(herda), nullptr, TRUE};
    Alca ler, escrever, nulo, grupo, processo, fio;
    CreatePipe(&ler.h, &escrever.h, &herda, 0);
    SetHandleInformation(ler.h, HANDLE_FLAG_INHERIT, 0);
    nulo.h = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &herda, OPEN_EXISTING, 0, nullptr);

    // Se o launcher for fechado, ou derrubado, o grupo leva junto o Python e os compiladores.
    grupo.h = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limites{};
    limites.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(grupo.h, JobObjectExtendedLimitInformation, &limites, sizeof(limites));

    STARTUPINFOW inicio{};
    inicio.cb = sizeof(inicio);
    inicio.dwFlags = STARTF_USESTDHANDLES;
    inicio.hStdInput = nulo.h;
    inicio.hStdOutput = escrever.h;
    inicio.hStdError = nulo.h;
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(python.c_str(), linha.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, dados.c_str(), &inicio, &info))
    {
        const DWORD codigo = GetLastError();
        ouvir(codigo == ERROR_FILE_NOT_FOUND || codigo == ERROR_PATH_NOT_FOUND ? "error incomplete python.exe" : "error blocked python.exe");
        m_estado = Estado::Falhou;
        return;
    }
    processo.h = info.hProcess;
    fio.h = info.hThread;
    escrever.fechar(); // so o Python segura esta ponta: quando ele sai, a leitura abaixo acaba
    {
        const std::lock_guard tranca(m_tranca);
        AssignProcessToJobObject(grupo.h, processo.h);
        m_grupo = grupo.h;
        if (m_parar)
            TerminateJobObject(grupo.h, 1);
    }
    ResumeThread(fio.h);

    std::string sobra;
    char bloco[4096];
    for (DWORD n = 0; ReadFile(ler.h, bloco, sizeof(bloco), &n, nullptr) && n > 0;)
    {
        sobra.append(bloco, n);
        for (size_t fim; (fim = sobra.find('\n')) != std::string::npos; sobra.erase(0, fim + 1))
            ouvir(std::string_view(sobra).substr(0, fim));
    }
    WaitForSingleObject(processo.h, INFINITE);
    {
        const std::lock_guard tranca(m_tranca);
        m_grupo = nullptr;
    }
    DWORD codigo = 1;
    GetExitCodeProcess(processo.h, &codigo);
    if (m_parar)
        m_estado = Estado::Cancelada;
    else if (codigo == 0 && !jogoMontado(pacote, dados).empty())
        m_estado = Estado::Pronta;
    else
    {
        if (erro().empty()) // saiu sem dizer por que
            ouvir("error failed python.exe");
        m_estado = Estado::Falhou;
    }
}
