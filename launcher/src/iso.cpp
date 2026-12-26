#include "iso.h"

#include "config.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <set>
#include <string_view>

namespace fs = std::filesystem;

namespace
{
    constexpr uint64_t kSetor = 2048;
    constexpr size_t kMaisArquivos = 5000; // o disco do jogo tem 91

    uint32_t le32(const std::vector<unsigned char> &b, size_t i) { return b[i] | b[i + 1] << 8 | b[i + 2] << 16 | static_cast<uint32_t>(b[i + 3]) << 24; }

    bool ler(std::ifstream &in, uint64_t onde, std::vector<unsigned char> &b)
    {
        in.clear();
        in.seekg(static_cast<std::streamoff>(onde));
        in.read(reinterpret_cast<char *>(b.data()), static_cast<std::streamsize>(b.size()));
        return static_cast<size_t>(in.gcount()) == b.size();
    }

    // So letras, numeros, _ - . e nada que suba de pasta ou aponte para um aparelho do Windows.
    bool nomeBom(std::string_view n)
    {
        if (n.empty() || n.size() > 64 || n.front() == '.' || n.back() == '.')
            return false;
        for (const char c : n)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
                return false;
        std::string antes(n.substr(0, n.find('.')));
        std::transform(antes.begin(), antes.end(), antes.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
        if (antes == "CON" || antes == "PRN" || antes == "AUX" || antes == "NUL")
            return false;
        return !(antes.size() == 4 && (antes.starts_with("COM") || antes.starts_with("LPT")));
    }

    // Entra nas pastas. Falso = o indice nao faz sentido.
    bool listar(std::ifstream &in, uint64_t tamanhoDaIso, uint64_t setor, uint64_t bytes, const fs::path &pasta, int fundo, std::set<uint64_t> &vistas, Iso &iso)
    {
        if (fundo > 8 || bytes == 0 || bytes > 1u << 20 || setor * kSetor + bytes > tamanhoDaIso || !vistas.insert(setor).second)
            return false;
        std::vector<unsigned char> b(static_cast<size_t>(bytes));
        if (!ler(in, setor * kSetor, b))
            return false;
        for (size_t i = 0; i < b.size();)
        {
            const size_t n = b[i];
            if (n == 0) // o resto deste setor esta vazio
            {
                i = (i / kSetor + 1) * kSetor;
                continue;
            }
            if (n < 34 || i + n > b.size() || i % kSetor + n > kSetor || 33u + b[i + 32] > n)
                return false;
            const uint64_t onde = le32(b, i + 2), tamanho = le32(b, i + 10);
            const bool ehPasta = (b[i + 25] & 2) != 0;
            std::string_view nome(reinterpret_cast<const char *>(&b[i + 33]), b[i + 32]);
            i += n;
            if (nome.size() == 1 && (nome[0] == 0 || nome[0] == 1)) // "." e ".."
                continue;
            nome = nome.substr(0, nome.find(';'));
            while (nome.size() > 1 && nome.back() == '.') // "LEIAME." = sem extensao
                nome.remove_suffix(1);
            if (!nomeBom(nome) || iso.arquivos.size() >= kMaisArquivos)
                return false;
            const fs::path p = pasta / fs::path(nome);
            if (ehPasta)
            {
                if (!listar(in, tamanhoDaIso, onde, tamanho, p, fundo + 1, vistas, iso))
                    return false;
                continue;
            }
            iso.arquivos.push_back({p, onde * kSetor, tamanho});
            iso.total += tamanho;
        }
        return true;
    }
}

bool ehIsoComprimida(const fs::path &p)
{
    std::string x = texto(p.extension());
    std::transform(x.begin(), x.end(), x.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    static constexpr std::string_view tipos[] = {".chd", ".cso", ".zso", ".gz"};
    return std::find(std::begin(tipos), std::end(tipos), x) != std::end(tipos);
}

Iso lerIso(const fs::path &p)
{
    Iso iso;
    iso.caminho = p;
    iso.disco.qual = ehIsoComprimida(p) ? Disco::IsoComprimida : Disco::NaoEhIso;
    if (iso.disco.qual == Disco::IsoComprimida)
        return iso;
    std::error_code e;
    const uint64_t tamanho = fs::file_size(p, e);
    std::ifstream in(p, std::ios::binary);
    std::vector<unsigned char> b(kSetor);
    if (e || !in || !ler(in, 16 * kSetor, b) || b[0] != 1 || std::memcmp(&b[1], "CD001", 5) != 0)
        return iso;
    // O tamanho que o disco diz ter. Menor que isso, a copia parou no meio.
    const uint64_t devia = static_cast<uint64_t>(le32(b, 80)) * kSetor;
    std::set<uint64_t> vistas;
    const bool inteira = listar(in, tamanho, le32(b, 156 + 2), le32(b, 156 + 10), {}, 0, vistas, iso) &&
                         std::all_of(iso.arquivos.begin(), iso.arquivos.end(), [&](const ArquivoDaIso &a) { return a.onde + a.tamanho <= tamanho; });

    const auto achar = [&iso](std::string_view nome) -> const ArquivoDaIso *
    {
        for (const ArquivoDaIso &a : iso.arquivos)
            if (a.nome == fs::path(nome))
                return &a;
        return nullptr;
    };
    if (const ArquivoDaIso *c = achar("SYSTEM.CNF"); c != nullptr && c->tamanho <= 4096)
    {
        std::vector<unsigned char> s(static_cast<size_t>(c->tamanho));
        if (ler(in, c->onde, s))
            iso.disco.serie = serieDoDisco(std::string_view(reinterpret_cast<const char *>(s.data()), s.size()));
    }
    const ArquivoDaIso *elf = achar("SLUS_213.06"), *arc = achar("GR.ARC");
    Disco &q = iso.disco.qual;
    if (!iso.disco.serie.empty() && iso.disco.serie != "SLUS-21306")
        q = iso.disco.serie == "SLES-54317" ? Disco::Europeia : Disco::OutroJogo;
    else if (!inteira)
        q = devia > tamanho ? Disco::IsoCortada : Disco::NaoEhIso;
    else if (elf == nullptr)
        q = Disco::NaoEhIso; // uma ISO, mas de um disco que nao e de PS2
    else
    {
        // Um executavel absurdo nao e lido: basta o tamanho para saber que nao e o nosso.
        std::vector<unsigned char> x(static_cast<size_t>(std::min<uint64_t>(elf->tamanho, 16u << 20)));
        iso.disco.crc = ler(in, elf->onde, x) ? crc32({x.data(), x.size()}) : 0;
        q = elf->tamanho != kTamanhoDoElf || iso.disco.crc != kCrcDoElf ? Disco::OutraTiragem
            : arc == nullptr                                            ? Disco::SemDados
            : arc->tamanho != kTamanhoDoArc                             ? Disco::DadosDiferentes
                                                                        : Disco::Certo;
        iso.disco.serie = "SLUS-21306";
    }
    return iso;
}

fs::path pastaLivre(const fs::path &raiz)
{
    std::error_code e;
    for (int i = 1; i < 100; ++i)
    {
        const fs::path p = raiz / (i == 1 ? std::string("game") : "game-" + std::to_string(i));
        if (!fs::exists(p, e) || (fs::is_directory(p, e) && fs::is_empty(p, e)))
            return p;
    }
    return {};
}

float Copia::parte() const { return m_iso.total == 0 ? 0.0f : static_cast<float>(static_cast<double>(m_feito) / static_cast<double>(m_iso.total)); }

void Copia::comecar(Iso iso, const fs::path &destino, bool porCima)
{
    cancelar();
    m_iso = std::move(iso);
    m_destino = destino;
    m_porCima = porCima;
    m_provisoria = destino;
    m_provisoria += L".copiando-zarathos"; // o nome e so nosso: pode ser apagada se sobrou de uma copia interrompida
    m_erro.clear();
    m_feito = 0;
    m_parar = false;
    m_estado = Estado::Copiando;
    m_thread = std::thread([this] { copiar(); });
}

void Copia::cancelar()
{
    m_parar = true;
    if (m_thread.joinable())
        m_thread.join();
}

void Copia::copiar()
{
    std::error_code e;
    const auto acabar = [this](Estado s, const std::string &erro = {})
    {
        std::error_code e2;
        if (s != Estado::Pronta)
            fs::remove_all(m_provisoria, e2);
        m_erro = erro;
        m_estado = s;
    };
    fs::remove_all(m_provisoria, e);
    fs::create_directories(m_provisoria, e);
    if (e)
        return acabar(Estado::Falhou, m_provisoria.parent_path().empty() ? "" : texto(m_provisoria.parent_path()));
    if (const fs::space_info s = fs::space(m_provisoria, e); !e && s.available < m_iso.total + kFolgaNoDisco)
        return acabar(Estado::SemEspaco);
    std::ifstream in(m_iso.caminho, std::ios::binary);
    std::vector<char> parte(4u << 20);
    for (const ArquivoDaIso &a : m_iso.arquivos)
    {
        const fs::path p = m_provisoria / a.nome;
        fs::create_directories(p.parent_path(), e);
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        in.clear();
        in.seekg(static_cast<std::streamoff>(a.onde));
        for (uint64_t falta = a.tamanho; falta > 0;)
        {
            if (m_parar)
            {
                out.close();
                return acabar(Estado::Cancelada);
            }
            const std::streamsize n = static_cast<std::streamsize>(std::min<uint64_t>(falta, parte.size()));
            in.read(parte.data(), n);
            if (in.gcount() != n)
            {
                out.close();
                return acabar(Estado::Falhou, texto(m_iso.caminho));
            }
            out.write(parte.data(), n);
            if (!out)
                break;
            falta -= static_cast<uint64_t>(n);
            m_feito += static_cast<uint64_t>(n);
        }
        out.close();
        if (!out)
        {
            const fs::space_info s = fs::space(m_provisoria, e);
            return acabar(!e && s.available < kFolgaNoDisco ? Estado::SemEspaco : Estado::Falhou, texto(p));
        }
    }
    acabar(porNoLugar() ? Estado::Pronta : Estado::Falhou, texto(m_destino));
}

bool Copia::porNoLugar()
{
    std::error_code e;
    const auto mover = [&e](const fs::path &de, const fs::path &para)
    {
        for (int i = 0; i < 50; ++i) // o antivirus pode estar olhando um arquivo recem-criado
        {
            fs::rename(de, para, e);
            if (!e)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        return false;
    };
    fs::remove(m_destino, e); // so apaga se for uma pasta vazia
    if (!m_porCima || !fs::is_directory(m_destino, e))
        return mover(m_provisoria, m_destino);
    // O executavel sai primeiro e entra por ultimo: no meio do caminho, a pasta nunca parece um jogo pronto.
    const fs::path executavel = L"SLUS_213.06";
    fs::remove(m_destino / executavel, e);
    if (e)
        return false;
    for (const bool ultimo : {false, true})
        for (const ArquivoDaIso &a : m_iso.arquivos)
            if ((a.nome == executavel) == ultimo)
            {
                fs::create_directories((m_destino / a.nome).parent_path(), e);
                if (!mover(m_provisoria / a.nome, m_destino / a.nome))
                    return false;
            }
    fs::remove_all(m_provisoria, e);
    return true;
}
