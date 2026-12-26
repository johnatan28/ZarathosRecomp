#pragma once

#include <string>
#include <string_view>

enum class Idioma
{
    Portugues,
    Ingles,
    Espanhol,
    Frances,
    Alemao,
    Italiano,
    kQuantos
};

enum class Frase
{
#define F(nome, ...) nome,
#include "frases.inc"
#undef F
    kQuantas
};

const char *frase(Frase f, Idioma i);
const char *frase(Frase f); // no idioma em uso
std::string frase(Frase f, std::string_view valor); // com o valor no lugar de {}

void usarIdioma(Idioma i);
Idioma idiomaEmUso();
Idioma escolherIdioma(std::string_view codigo, unsigned idiomaDoWindows); // "auto", "pt"...; LANGID do Windows
std::string milhares(int n); // 5056 -> 5.056, 5,056 ou 5 056
