#pragma once

#include "abrir.h"
#include "config.h"
#include "iso.h"
#include "montagem.h"
#include "pintura.h"

#include <functional>
#include <string>
#include <vector>

// O que a pessoa fez neste quadro, venha do teclado, do mouse ou do controle.
struct Acoes
{
    bool cima = false, baixo = false, esquerda = false, direita = false, confirmar = false, voltar = false, padrao = false, abaAntes = false, abaDepois = false;
    bool clique = false, ratoMexeu = false;
    Vector2 rato{-1, -1};
    float roda = 0.0f;
    int tecla = 0, botao = 0; // apertados agora, para trocar os controles
    bool alguma() const;
};

struct Monitor
{
    std::string nome;
    int largura = 0, altura = 0;
};

class Telas
{
public:
    // raiz = pasta dos dados: launcher.ini, jogo copiado, save, logs e texturas. Fora do RecompLauncher, e a do proprio launcher.
    Telas(std::filesystem::path doLauncher, std::filesystem::path raiz, std::vector<Monitor> monitores);
    void tentarJogar() { jogar(); } // como se apertassem JOGAR: se faltar algo, a tela diz o que

    void quadro(const Acoes &a, double tempo, float passou); // usa as acoes e desenha
    bool capturando() const { return m_captura > 0.0f; } // esperando a tecla ou o botao novo: F11 vale como tecla
    bool ocupada() const { return m_copiando || m_montando; } // copiando a ISO ou montando o jogo: a tela tem de continuar andando
    bool sair() const { return m_sair; }
    // Verdadeiro uma vez, quando a pessoa mandou jogar e esta tudo no lugar: abertura() diz como.
    bool pediuJogo();
    const Abertura &abertura() const { return m_abertura; }
    void jogoNaoAbriu(const std::string &erro);
    void jogoFechou(uint32_t codigo);
    void guardar(); // grava a configuracao, se mudou
    void mostrar(const std::string &nome); // para as fotos de conferencia (--foto)

private:
    enum class Tela
    {
        Principal,
        Configurar,
        Navegar
    };
    enum Aba
    {
        Video,
        Som,
        Controles,
        Lingua,
        Jogo,
        kAbas
    };
    enum class Procura
    {
        Jogo,
        Cartao,
        Programa,
        Texturas
    };
    struct Item
    {
        enum Tipo
        {
            Usar,
            Novo,
            Acima,
            Pasta,
            Arquivo
        } tipo;
        std::string nome;
        std::filesystem::path onde;
    };
    struct Opcao
    {
        std::string texto;
        std::function<void()> fazer;
    };
    struct Aviso
    {
        std::string titulo;
        std::vector<std::string> linhas;
        std::vector<Opcao> opcoes;
    };
    struct Alvo
    {
        Rectangle r;
        int id;
    };
    struct Dica
    {
        char simbolo;
        std::string tecla, texto;
        int id;
    };

    void principal(const Acoes &a, float passou);
    void configurar(const Acoes &a, float passou);
    void navegar(const Acoes &a);
    void aviso(const Acoes &a);
    void opcoes(const Acoes &a, float passou);
    void controles(const Acoes &a);
    void capturar(const Acoes &a, float passou);

    int quantas() const;
    void mudar(int linha, int para);
    void entrar(int linha);
    void padrao(int linha);
    void ajuda(int linha);
    void abrirNavegador(Procura p);
    void irPara(const std::filesystem::path &pasta);
    void escolher(const std::filesystem::path &p);
    void escolherIso(const std::filesystem::path &p);
    void usarJogo(const std::filesystem::path &pasta); // guarda a pasta e avisa que esta pronto
    void copiando(const Acoes &a);
    void montar(bool jogarDepois); // compila o jogo neste PC (montagem.h)
    void montando(const Acoes &a);
    void espera(const std::string &titulo, const std::string &linha, const std::string &dica, float parte);
    void jogar(bool insistir = false); // insistir: mesmo com o GR.ARC de outro tamanho
    void avisar(std::string titulo, std::vector<std::string> linhas, std::vector<Opcao> opcoes);
    void trocarTela(Tela t);

    void moldura(const std::string &titulo, float largura);
    void rodape(std::initializer_list<Dica> dicas);
    float painel(const std::string &titulo, const std::string &texto);
    bool clicou(const Acoes &a, int id) const;
    int sobre(const Acoes &a) const; // id do que esta debaixo do mouse; 0 = nada
    void alvo(Rectangle r, int id) { m_novos.push_back({r, id}); }

    std::filesystem::path m_doLauncher, m_raiz, m_arquivo;
    std::vector<Monitor> m_monitores;
    Config m_config, m_gravada;
    Pecas m_pecas;
    std::string m_versao;
    Tela m_tela = Tela::Principal;
    int m_aba = Video, m_linha = 0, m_topo = 0, m_coluna = 0, m_principal = 0;
    std::vector<float> m_avanco; // 0 a 1: quanto cada barra ja avancou
    std::vector<Alvo> m_alvos, m_novos;
    std::vector<Aviso> m_avisos;
    int m_opcaoDoAviso = 0;

    Procura m_procura = Procura::Jogo;
    std::filesystem::path m_pasta;
    std::vector<Item> m_itens;
    DiscoAchado m_discoAqui;
    int m_item = 0, m_topoItens = 0, m_texturasAqui = 0;

    Copia m_copia;
    bool m_copiando = false;
    float m_copiaDaFoto = -1.0f; // so para --foto
    Montagem m_montagem;
    bool m_monta = false, m_montando = false, m_jogarDepois = false; // m_monta: este pacote monta o jogo no PC de quem joga
    float m_captura = 0.0f; // segundos que restam esperando uma tecla; 0 = nao esta esperando
    double m_tempo = 0.0;
    Abertura m_abertura;
    bool m_sair = false, m_pediu = false;
};
