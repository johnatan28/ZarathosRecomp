#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

// Que disco e este? O programa foi traduzido de UM executavel: o da versao americana. Qualquer outro travaria sem explicar, entao o
// launcher reconhece pelo conteudo, e nao pelo nome do arquivo.
//
// Versoes de PS2 conhecidas (base de jogos do PCSX2): SLUS-21306, NTSC-U (a aceita), e SLES-54317, PAL, em 5 idiomas.
enum class Disco
{
    Certo,        // americana, SLUS-21306, o executavel que conhecemos
    Falta,        // nenhum executavel de PS2 nesta pasta
    SemDados,     // o executavel esta certo, mas falta o GR.ARC
    DadosDiferentes, // o GR.ARC nao tem o tamanho do original: copia incompleta, provavelmente
    Europeia,     // SLES-54317
    OutraTiragem, // diz SLUS-21306, mas o executavel e diferente
    OutroJogo,    // outro numero de serie
    // So para uma ISO (iso.h):
    NaoEhIso,
    IsoComprimida, // .chd, .cso, .zso, .gz
    IsoCortada     // menor do que o disco diz ser
};

struct DiscoAchado
{
    Disco qual = Disco::Falta;
    std::string serie; // "SLES-54317", quando se sabe
    uint32_t crc = 0;  // do executavel, para a mensagem de OutraTiragem
};

constexpr uint64_t kTamanhoDoElf = 4936852, kTamanhoDoArc = 589260373;
constexpr uint32_t kCrcDoElf = 0xF943DBA7u;

DiscoAchado reconhecerDisco(const std::filesystem::path &pasta);
std::string serieDoDisco(std::string_view s); // "cdrom0:\\SLES_543.17;1" -> "SLES-54317"; vazio se nao ha
uint32_t crc32(std::span<const unsigned char> b);
uint32_t crc32DoArquivo(const std::filesystem::path &p, bool &ok);
