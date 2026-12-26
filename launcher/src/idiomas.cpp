#include "idiomas.h"

#include "config.h"

#include <algorithm>

namespace
{
    constexpr int kIdiomas = static_cast<int>(Idioma::kQuantos);
    constexpr const char *kFrases[][kIdiomas] = {
#define F(nome, ...) {__VA_ARGS__},
#include "frases.inc"
#undef F
    };
    static_assert(std::size(kFrases) == static_cast<size_t>(Frase::kQuantas));
    Idioma g_idioma = Idioma::Portugues;
}

const char *frase(Frase f, Idioma i) { return kFrases[static_cast<size_t>(f)][static_cast<size_t>(i)]; }
const char *frase(Frase f) { return frase(f, g_idioma); }
std::string frase(Frase f, std::string_view valor)
{
    std::string s = frase(f);
    if (const size_t i = s.find("{}"); i != std::string::npos)
        s.replace(i, 2, valor);
    return s;
}

void usarIdioma(Idioma i) { g_idioma = i; }
Idioma idiomaEmUso() { return g_idioma; }

Idioma escolherIdioma(std::string_view codigo, unsigned doWindows)
{
    for (size_t i = 1; i < Config::kIdiomas.size(); ++i)
        if (Config::kIdiomas[i] == codigo)
            return static_cast<Idioma>(i - 1);
    switch (doWindows & 0x3FFu) // a lingua, sem o pais
    {
    case 0x16: return Idioma::Portugues;
    case 0x0A: return Idioma::Espanhol;
    case 0x0C: return Idioma::Frances;
    case 0x07: return Idioma::Alemao;
    case 0x10: return Idioma::Italiano;
    default: return Idioma::Ingles;
    }
}

std::string milhares(int n)
{
    std::string s = std::to_string(n);
    const char *const separador = g_idioma == Idioma::Ingles ? "," : g_idioma == Idioma::Frances ? " " : ".";
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
        s.insert(static_cast<size_t>(i), separador);
    return s;
}
