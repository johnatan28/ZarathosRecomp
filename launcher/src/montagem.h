#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

// O pacote publicado nao traz codigo do jogo. Quem o faz, no PC de quem joga, e runtime/setup/prepare.py: traduz o executavel que
// veio do disco da pessoa, confere e compila. Aqui so se abre esse programa e se acompanha o que ele conta.

bool temMontagem(const std::filesystem::path &pacote); // falso numa pasta de desenvolvimento, que ja traz o jogo compilado
std::string versaoDoPacote(const std::filesystem::path &pacote); // "v0.1.0"; vazio fora de um pacote
// O programa em <dados>/build, se foi montado por esta versao do pacote; senao, vazio.
std::filesystem::path jogoMontado(const std::filesystem::path &pacote, const std::filesystem::path &dados);
constexpr uint64_t kEspacoDaMontagem = 2ull << 30; // o codigo traduzido e o que sai do compilador; quase tudo e devolvido no fim

class Montagem
{
public:
    enum class Estado
    {
        Parada,
        Montando,
        Pronta,
        Cancelada,
        Falhou
    };
    ~Montagem() { cancelar(); }

    void comecar(const std::filesystem::path &pacote, const std::filesystem::path &dados, const std::filesystem::path &elf);
    void cancelar(); // derruba o que a montagem abriu e espera a thread sair
    Estado estado() const { return m_estado; }
    float parte() const { return m_parte; } // 0 a 1, e nunca volta
    std::string etapa() const;              // o que esta fazendo, no idioma em uso
    std::string erro() const;               // por que parou, em palavras que sirvam a quem joga

    void ouvir(std::string_view linha); // uma linha do prepare.py. Publica para os testes

private:
    void montar(const std::filesystem::path &pacote, const std::filesystem::path &dados, const std::filesystem::path &elf);

    std::thread m_thread;
    mutable std::mutex m_tranca; // m_erro e m_grupo
    std::string m_erro;
    void *m_grupo = nullptr; // "job" do Windows com o Python e os compiladores
    std::atomic<Estado> m_estado{Estado::Parada};
    std::atomic<float> m_parte{0.0f};
    std::atomic<int> m_porcento{0};
    std::atomic<bool> m_compilando{false}, m_parar{false};
};
