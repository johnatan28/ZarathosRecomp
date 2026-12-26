#include "disco.h"

#include "config.h"

#include <array>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    constexpr std::array<uint32_t, 256> kTabela = []
    {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c >> 1) ^ ((c & 1u) != 0 ? 0xEDB88320u : 0u);
            t[i] = c;
        }
        return t;
    }();
    uint32_t somar(uint32_t c, const unsigned char *b, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
            c = kTabela[(c ^ b[i]) & 0xFFu] ^ (c >> 8);
        return c;
    }

    std::string serieDaPasta(const fs::path &pasta)
    {
        // O SYSTEM.CNF diz qual e o executavel do disco. Sem ele, vale o nome do proprio executavel.
        std::string cnf(1024, '\0');
        std::ifstream in(pasta / "SYSTEM.CNF", std::ios::binary);
        in.read(cnf.data(), static_cast<std::streamsize>(cnf.size()));
        cnf.resize(static_cast<size_t>(in.gcount() > 0 ? in.gcount() : 0));
        if (const std::string s = serieDoDisco(cnf); !s.empty())
            return s;
        std::error_code e;
        int vistos = 0;
        for (fs::directory_iterator it(pasta, fs::directory_options::skip_permission_denied, e), fim; !e && it != fim && vistos < 5000; it.increment(e), ++vistos)
            if (const std::string s = serieDoDisco(texto(it->path().filename())); !s.empty())
                return s;
        return {};
    }
}

std::string serieDoDisco(std::string_view nome)
{
    const auto letra = [](char c) { return c >= 'A' && c <= 'Z'; };
    const auto numero = [](char c) { return c >= '0' && c <= '9'; };
    for (size_t i = 0; i + 11 <= nome.size(); ++i)
    {
        std::string s(nome.substr(i, 11));
        for (char &c : s)
            c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
        if (letra(s[0]) && letra(s[1]) && letra(s[2]) && letra(s[3]) && s[4] == '_' && numero(s[5]) && numero(s[6]) && numero(s[7]) && s[8] == '.' && numero(s[9]) && numero(s[10]))
            return s.substr(0, 4) + "-" + s.substr(5, 3) + s.substr(9, 2);
    }
    return {};
}

uint32_t crc32(std::span<const unsigned char> b) { return ~somar(~0u, b.data(), b.size()); }

uint32_t crc32DoArquivo(const fs::path &p, bool &ok)
{
    std::ifstream in(p, std::ios::binary);
    std::vector<char> parte(1 << 16);
    uint32_t c = ~0u;
    ok = static_cast<bool>(in);
    while (in)
    {
        in.read(parte.data(), static_cast<std::streamsize>(parte.size()));
        c = somar(c, reinterpret_cast<const unsigned char *>(parte.data()), static_cast<size_t>(in.gcount()));
    }
    ok = ok && in.eof();
    return ~c;
}

DiscoAchado reconhecerDisco(const fs::path &pasta)
{
    DiscoAchado d;
    std::error_code e;
    if (pasta.empty() || !fs::is_directory(pasta, e))
        return d;
    d.serie = serieDaPasta(pasta);
    const fs::path elf = pasta / "SLUS_213.06", arc = pasta / "GR.ARC";
    if (!fs::is_regular_file(elf, e))
    {
        d.qual = d.serie.empty() || d.serie == "SLUS-21306" ? Disco::Falta : d.serie == "SLES-54317" ? Disco::Europeia : Disco::OutroJogo;
        return d;
    }
    bool leu = false;
    if (fs::file_size(elf, e) == kTamanhoDoElf && !e)
        d.crc = crc32DoArquivo(elf, leu);
    if (!leu || d.crc != kCrcDoElf)
    {
        if (!leu)
            d.crc = crc32DoArquivo(elf, leu);
        d.serie = "SLUS-21306";
        d.qual = Disco::OutraTiragem;
        return d;
    }
    d.serie = "SLUS-21306";
    if (!fs::is_regular_file(arc, e))
        d.qual = Disco::SemDados;
    else
        d.qual = fs::file_size(arc, e) == kTamanhoDoArc && !e ? Disco::Certo : Disco::DadosDiferentes;
    return d;
}
