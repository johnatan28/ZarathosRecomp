#include "pintura.h"

#include "recursos.h"
#include "sistema.h"

#include "rlgl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

namespace pintura
{
    namespace
    {
        constexpr Color cor(unsigned rgb, unsigned char a = 255) { return {static_cast<unsigned char>(rgb >> 16), static_cast<unsigned char>(rgb >> 8), static_cast<unsigned char>(rgb), a}; }
        constexpr Ponto ouro[]{{0.0f, cor(0xfff0b4)}, {0.18f, cor(0xe0b84a)}, {0.5f, cor(0x8a5f14)}, {0.72f, cor(0xcba132)}, {1.0f, cor(0x5d3c0a)}};
        constexpr Ponto aco[]{{0.0f, cor(0xe3e7e8)}, {0.2f, cor(0x878c8d)}, {0.5f, cor(0x3d4143)}, {0.75f, cor(0x878c8d)}, {1.0f, cor(0x2a2d2e)}};
        constexpr Ponto dentro[]{{0.0f, cor(0x050302, 240)}, {0.75f, cor(0x0c0705, 224)}, {1.0f, cor(0x1a0f09, 209)}};
        constexpr Ponto dentroEscolhida[]{{0.0f, cor(0x0b0502, 240)}, {0.55f, cor(0x33150a, 235)}, {1.0f, cor(0x7a2a0c, 230)}};
        constexpr Ponto textoOuro[]{{0.0f, cor(0xfff3c4)}, {0.45f, cor(0xe2b440)}, {0.55f, cor(0xa87420)}, {1.0f, cor(0xf0c860)}};
        constexpr Ponto textoAco[]{{0.0f, cor(0xd4d8d8)}, {0.48f, cor(0x8f9495)}, {0.56f, cor(0x666b6c)}, {1.0f, cor(0xa5aaab)}};
        constexpr Ponto textoClaro[]{{0.0f, cor(0xe8e2d6)}, {1.0f, cor(0xe8e2d6)}};

        float g_escala = 1.0f, g_x = 0.0f, g_y = 0.0f;

        // Um degrade de ate 6 cores, por pixel, em qualquer coisa desenhada: formas (textura branca) e letras (alfa do atlas).
        Shader g_degrade{};
        int g_uCores, g_uPontos, g_uQuantos, g_uDe, g_uPara, g_uAltura;
        constexpr const char *kDegrade = R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor; out vec4 saida;
uniform sampler2D texture0; uniform vec4 cores[6]; uniform float pontos[6]; uniform int quantos; uniform vec2 de, para; uniform float altura;
void main(){
  vec2 p = vec2(gl_FragCoord.x, altura - gl_FragCoord.y), d = para - de;
  float t = clamp(dot(p - de, d) / max(dot(d, d), 1e-4), 0.0, 1.0);
  vec4 c = cores[0];
  for (int i = 1; i < quantos; i++) c = mix(c, cores[i], clamp((t - pontos[i-1]) / max(pontos[i] - pontos[i-1], 1e-4), 0.0, 1.0));
  saida = vec4(c.rgb * fragColor.rgb, c.a * fragColor.a * texture(texture0, fragTexCoord).a);
})";

        // O fogo parado da arte ganha vida: duas copias sobem em fases trocadas (uma some enquanto a outra volta) e tremem com ruido.
        Shader g_fogo{};
        int g_uTempo, g_uLuz;
        constexpr const char *kFogo = R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor; out vec4 saida;
uniform sampler2D texture0; uniform float tempo, luz;
float h(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float n(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f); return mix(mix(h(i), h(i+vec2(1,0)), f.x), mix(h(i+vec2(0,1)), h(i+vec2(1,1)), f.x), f.y); }
void main(){
  vec2 uv = fragTexCoord; vec3 soma = vec3(0.0);
  float treme = n(uv * vec2(26.0, 15.0) + vec2(0.0, tempo * 1.9)) - 0.5 + 0.5 * (n(uv * vec2(58.0, 34.0) + vec2(3.7, tempo * 3.1)) - 0.5);
  for (int i = 0; i < 2; i++) {
    float fase = fract(tempo * 0.42 + 0.5 * float(i) + 0.35 * n(uv * vec2(7.0, 3.0)));
    vec2 q = uv + vec2(treme * 0.011 * (0.4 + fase), (fase - 0.5) * 0.034 + treme * 0.010);
    soma += texture(texture0, clamp(q, 0.002, 0.998)).rgb * (1.0 - abs(2.0 * fase - 1.0));
  }
  float pulso = 0.90 + 0.20 * n(vec2(tempo * 1.3, uv.x * 5.0));
  saida = vec4(soma * pulso * luz, 1.0);
})";

        std::map<int, Texture2D> g_imagens;
        Texture2D imagem(int id)
        {
            const auto [it, nova] = g_imagens.try_emplace(id);
            if (nova)
            {
                const auto dados = recurso(id);
                Image i = LoadImageFromMemory(".png", dados.data(), static_cast<int>(dados.size()));
                it->second = LoadTextureFromImage(i);
                UnloadImage(i);
                GenTextureMipmaps(&it->second);
                SetTextureFilter(it->second, TEXTURE_FILTER_TRILINEAR);
                SetTextureWrap(it->second, TEXTURE_WRAP_CLAMP);
            }
            return it->second;
        }

        // Fontes: um atlas por tamanho em pixels, feito quando aparece, para a letra sair nitida em qualquer janela.
        struct Fonte
        {
            int recurso;
            float altura, subida; // da fonte, por unidade de tamanho (hhea)
        };
        constexpr Fonte kOpcao{R_FONTE_OPCAO, 1.0640f, 0.8830f}, kTexto{R_FONTE_TEXTO, 1.5740f, 1.1350f}, kForte{R_FONTE_TEXTO_FORTE, 1.5740f, 1.1350f};
        struct Atlas
        {
            Font fonte{};
            float porPixel = 1.0f; // unidades da tela de 1920 por pixel do atlas
        };
        std::map<std::pair<int, int>, Font> g_fontes;
        Atlas atlas(const Fonte &f, float tamanho)
        {
            const int px = std::clamp(static_cast<int>(std::lround(tamanho * g_escala * f.altura)), 6, 400);
            const auto [it, nova] = g_fontes.try_emplace({f.recurso, px});
            if (nova)
            {
                static const std::vector<int> letras = []
                {
                    std::vector<int> v;
                    for (int c = 32; c < 127; ++c)
                        v.push_back(c);
                    for (int c = 160; c < 384; ++c) // Latin-1 e Latin Extended-A
                        v.push_back(c);
                    return v;
                }();
                const auto dados = recurso(f.recurso);
                it->second = LoadFontFromMemory(".ttf", dados.data(), static_cast<int>(dados.size()), px, const_cast<int *>(letras.data()), static_cast<int>(letras.size()));
                SetTextureFilter(it->second.texture, TEXTURE_FILTER_BILINEAR);
            }
            return {it->second, tamanho * f.altura / static_cast<float>(px)};
        }

        template <class CadaLetra>
        float percorrer(const Atlas &a, std::string_view s, float espaco, CadaLetra letra)
        {
            float x = 0.0f;
            for (size_t i = 0; i < s.size();)
            {
                int bytes = 1;
                const int c = GetCodepointNext(s.data() + i, &bytes); // o texto vem sempre de std::string: termina em zero
                i += static_cast<size_t>(std::max(bytes, 1));
                const int g = GetGlyphIndex(a.fonte, c);
                letra(g, x);
                const float avanco = static_cast<float>(a.fonte.glyphs[g].advanceX != 0 ? a.fonte.glyphs[g].advanceX : static_cast<int>(a.fonte.recs[g].width));
                x += avanco * a.porPixel + espaco;
            }
            return x - (s.empty() ? 0.0f : espaco);
        }

        float medir(const Fonte &f, std::string_view s, float tamanho, float espaco)
        {
            return percorrer(atlas(f, tamanho), s, espaco, [](int, float) {});
        }

        void letras(const Fonte &f, std::string_view s, float x, float y, float tamanho, float espaco, float inclina, Color c)
        {
            const Atlas a = atlas(f, tamanho);
            const float topo = y - f.subida * tamanho, w = static_cast<float>(a.fonte.texture.width), h = static_cast<float>(a.fonte.texture.height);
            rlSetTexture(a.fonte.texture.id);
            rlBegin(RL_QUADS);
            rlColor4ub(c.r, c.g, c.b, c.a);
            percorrer(a, s, espaco, [&](int g, float dx)
                      {
                const float margem = static_cast<float>(a.fonte.glyphPadding) * 0.5f;
                const Rectangle r{a.fonte.recs[g].x - margem, a.fonte.recs[g].y - margem, a.fonte.recs[g].width + 2 * margem, a.fonte.recs[g].height + 2 * margem};
                const float x0 = x + dx + (static_cast<float>(a.fonte.glyphs[g].offsetX) - margem) * a.porPixel, x1 = x0 + r.width * a.porPixel;
                const float y0 = topo + (static_cast<float>(a.fonte.glyphs[g].offsetY) - margem) * a.porPixel, y1 = y0 + r.height * a.porPixel;
                const float cima = (y - y0) * inclina, baixo = (y - y1) * inclina;
                rlTexCoord2f(r.x / w, r.y / h); rlVertex2f(x0 + cima, y0);
                rlTexCoord2f(r.x / w, (r.y + r.height) / h); rlVertex2f(x0 + baixo, y1);
                rlTexCoord2f((r.x + r.width) / w, (r.y + r.height) / h); rlVertex2f(x1 + baixo, y1);
                rlTexCoord2f((r.x + r.width) / w, r.y / h); rlVertex2f(x1 + cima, y0); });
            rlEnd();
            rlSetTexture(0);
        }

        void comDegrade(Degrade d, Vector2 de, Vector2 para, auto desenhar)
        {
            std::array<float, 24> cores{};
            std::array<float, 6> pontos{};
            const int n = static_cast<int>(std::min<size_t>(d.size(), 6));
            for (int i = 0; i < n; ++i)
            {
                const Vector4 v = ColorNormalize(d[static_cast<size_t>(i)].cor);
                const std::array<float, 4> rgba{v.x, v.y, v.z, v.w};
                std::copy(rgba.begin(), rgba.end(), cores.begin() + i * 4);
                pontos[static_cast<size_t>(i)] = d[static_cast<size_t>(i)].onde;
            }
            const float a = static_cast<float>(GetRenderHeight());
            const Vector2 p{de.x * g_escala + g_x, de.y * g_escala + g_y}, q{para.x * g_escala + g_x, para.y * g_escala + g_y};
            BeginShaderMode(g_degrade);
            SetShaderValueV(g_degrade, g_uCores, cores.data(), SHADER_UNIFORM_VEC4, 6);
            SetShaderValueV(g_degrade, g_uPontos, pontos.data(), SHADER_UNIFORM_FLOAT, 6);
            SetShaderValue(g_degrade, g_uQuantos, &n, SHADER_UNIFORM_INT);
            SetShaderValue(g_degrade, g_uDe, &p, SHADER_UNIFORM_VEC2);
            SetShaderValue(g_degrade, g_uPara, &q, SHADER_UNIFORM_VEC2);
            SetShaderValue(g_degrade, g_uAltura, &a, SHADER_UNIFORM_FLOAT);
            desenhar();
            EndShaderMode();
        }

        Rectangle caixa(std::span<const Vector2> p)
        {
            float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
            for (const Vector2 &v : p)
            {
                x0 = std::min(x0, v.x), x1 = std::max(x1, v.x);
                y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
            }
            return {x0, y0, x1 - x0, y1 - y0};
        }

        float cruz(Vector2 a, Vector2 b, Vector2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); }

        // Corta orelhas: serve para as formas concavas (a ponta da barra escolhida). Poucos vertices, O(n^3) nao pesa.
        void triangulos(std::span<const Vector2> p, Color c)
        {
            std::vector<Vector2> v(p.begin(), p.end());
            float area = 0.0f;
            for (size_t i = 0; i < v.size(); ++i)
                area += v[i].x * v[(i + 1) % v.size()].y - v[(i + 1) % v.size()].x * v[i].y;
            if (area < 0.0f)
                std::reverse(v.begin(), v.end());
            rlBegin(RL_TRIANGLES);
            rlColor4ub(c.r, c.g, c.b, c.a);
            for (size_t giro = 0; v.size() >= 3 && giro < v.size();)
            {
                const size_t n = v.size();
                const Vector2 a = v[giro], b = v[(giro + 1) % n], d = v[(giro + 2) % n];
                bool orelha = cruz(a, b, d) >= 0.0f;
                for (size_t k = 3; orelha && k < n; ++k)
                {
                    const Vector2 q = v[(giro + k) % n];
                    orelha = !(cruz(a, b, q) > 0.0f && cruz(b, d, q) > 0.0f && cruz(d, a, q) > 0.0f);
                }
                if (!orelha)
                {
                    ++giro;
                    continue;
                }
                rlVertex2f(a.x, a.y), rlVertex2f(b.x, b.y), rlVertex2f(d.x, d.y);
                v.erase(v.begin() + static_cast<std::ptrdiff_t>((giro + 1) % n));
                giro = 0;
            }
            rlEnd();
        }

        void traco(std::span<const Vector2> p, float grossura, Color c, bool fechado)
        {
            const size_t n = p.size();
            const float meia = grossura * 0.5f;
            std::vector<std::pair<Vector2, Vector2>> lados(n);
            const auto direcao = [&](size_t i, size_t j)
            {
                const float dx = p[j].x - p[i].x, dy = p[j].y - p[i].y, m = std::max(std::hypot(dx, dy), 1e-4f);
                return Vector2{dx / m, dy / m};
            };
            for (size_t i = 0; i < n; ++i)
            {
                const bool primeiro = i == 0 && !fechado, ultimo = i + 1 == n && !fechado;
                const Vector2 e = primeiro ? direcao(0, 1) : direcao((i + n - 1) % n, i), s = ultimo ? e : direcao(i, (i + 1) % n);
                Vector2 m{-(e.y + s.y), e.x + s.x};
                const float t = std::hypot(m.x, m.y);
                m = t > 1e-3f ? Vector2{m.x / t, m.y / t} : Vector2{-e.y, e.x};
                const float k = meia / std::max(m.x * -e.y + m.y * e.x, 0.25f); // quina viva, ate 4 vezes a meia grossura
                lados[i] = {{p[i].x + m.x * k, p[i].y + m.y * k}, {p[i].x - m.x * k, p[i].y - m.y * k}};
            }
            rlBegin(RL_TRIANGLES);
            rlColor4ub(c.r, c.g, c.b, c.a);
            for (size_t i = 0; i + (fechado ? 0 : 1) < n; ++i)
            {
                const auto &[a, b] = lados[i];
                const auto &[d, e] = lados[(i + 1) % n];
                for (const Vector2 &v : {a, b, e, a, e, d})
                    rlVertex2f(v.x, v.y);
            }
            rlEnd();
        }

        struct Brasa
        {
            float x, y, vx, vy, vida, dura, tamanho, balanco;
        };
        std::vector<Brasa> g_brasas;
        Texture2D g_ponto{};
        float sorte(float a, float b) { return a + (b - a) * static_cast<float>(GetRandomValue(0, 1 << 20)) / static_cast<float>(1 << 20); }
        Brasa nasce(bool jaNoAr)
        {
            const float angulo = sorte(0.0f, 2.0f * PI), dura = sorte(3.0f, 7.5f);
            Brasa b{1430.0f + std::cos(angulo) * sorte(180, 340), 640.0f + std::sin(angulo) * sorte(180, 320), sorte(-26, 14), sorte(-125, -45), 0.0f, dura, sorte(0.9f, 2.6f), sorte(0, 6.28f)};
            if (jaNoAr)
            {
                b.vida = sorte(0.0f, dura);
                b.x += b.vx * b.vida, b.y += b.vy * b.vida;
            }
            return b;
        }
    }

    const Degrade kOuro = ouro, kAco = aco, kBarra = dentro, kBarraEscolhida = dentroEscolhida, kTextoOuro = textoOuro, kTextoAco = textoAco, kTextoClaro = textoClaro;

    bool iniciar()
    {
        g_degrade = LoadShaderFromMemory(nullptr, kDegrade);
        g_fogo = LoadShaderFromMemory(nullptr, kFogo);
        g_uCores = GetShaderLocation(g_degrade, "cores");
        g_uPontos = GetShaderLocation(g_degrade, "pontos");
        g_uQuantos = GetShaderLocation(g_degrade, "quantos");
        g_uDe = GetShaderLocation(g_degrade, "de");
        g_uPara = GetShaderLocation(g_degrade, "para");
        g_uAltura = GetShaderLocation(g_degrade, "altura");
        g_uTempo = GetShaderLocation(g_fogo, "tempo");
        g_uLuz = GetShaderLocation(g_fogo, "luz");
        Image i = GenImageGradientRadial(32, 32, 0.0f, WHITE, BLANK);
        g_ponto = LoadTextureFromImage(i);
        UnloadImage(i);
        SetTextureFilter(g_ponto, TEXTURE_FILTER_BILINEAR);
        for (int n = 0; n < 90; ++n)
            g_brasas.push_back(nasce(true));
        return IsShaderValid(g_degrade) && IsShaderValid(g_fogo) && imagem(R_FUNDO).id != 0;
    }

    void encerrar()
    {
        for (auto &[id, t] : g_imagens)
            UnloadTexture(t);
        for (auto &[chave, f] : g_fontes)
            UnloadFont(f);
        g_imagens.clear();
        g_fontes.clear();
        UnloadTexture(g_ponto);
        UnloadShader(g_degrade);
        UnloadShader(g_fogo);
    }

    float g_sobraX = 0.0f, g_sobraY = 0.0f;
    void comecar()
    {
        const float w = static_cast<float>(GetRenderWidth()), h = static_cast<float>(GetRenderHeight()), antes = g_escala;
        g_escala = std::max(std::min(w / kLargura, h / kAltura), 0.05f);
        g_x = (w - kLargura * g_escala) * 0.5f;
        g_y = (h - kAltura * g_escala) * 0.5f;
        if (antes != g_escala) // a janela mudou de tamanho: as letras sao refeitas no tamanho novo
        {
            for (auto &[chave, f] : g_fontes)
                UnloadFont(f);
            g_fontes.clear();
        }
        g_sobraX = g_x / g_escala;
        g_sobraY = g_y / g_escala;
        BeginDrawing();
        ClearBackground({16, 6, 2, 255});
        rlDisableBackfaceCulling();
        rlPushMatrix();
        rlTranslatef(g_x, g_y, 0.0f);
        rlScalef(g_escala, g_escala, 1.0f);
    }

    void terminar()
    {
        rlPopMatrix();
        EndDrawing();
    }

    Vector2 mouse()
    {
        const Vector2 m = GetMousePosition();
        return {(m.x - g_x) / g_escala, (m.y - g_y) / g_escala};
    }

    void cena(double tempo, float passou, float luz)
    {
        // Um respiro lento da imagem inteira: poucos pixels, sem mostrar a borda.
        const float t = static_cast<float>(std::fmod(tempo, 3600.0)), z = 1.012f * (1.0f + 2.0f * std::max(g_sobraX / kLargura, g_sobraY / kAltura)), dx = std::sin(t * 0.11f) * 9.0f, dy = std::cos(t * 0.083f) * 5.0f;
        const Rectangle destino{kLargura * (1 - z) * 0.5f + dx, kAltura * (1 - z) * 0.5f + dy, kLargura * z, kAltura * z};
        const auto inteira = [](const Texture2D &i) { return Rectangle{0, 0, static_cast<float>(i.width), static_cast<float>(i.height)}; };
        const unsigned char l = static_cast<unsigned char>(255.0f * luz);
        const Texture2D fundo = imagem(R_FUNDO), fogo = imagem(R_FOGO);
        DrawTexturePro(fundo, inteira(fundo), destino, {0, 0}, 0, {l, l, l, 255});
        rlSetBlendFactors(RL_ONE, RL_ONE_MINUS_SRC_COLOR, RL_FUNC_ADD); // clarear (screen)
        BeginBlendMode(BLEND_CUSTOM);
        BeginShaderMode(g_fogo);
        SetShaderValue(g_fogo, g_uTempo, &t, SHADER_UNIFORM_FLOAT);
        SetShaderValue(g_fogo, g_uLuz, &luz, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(fogo, inteira(fogo), destino, {0, 0}, 0, WHITE);
        EndShaderMode();
        EndBlendMode();
        BeginBlendMode(BLEND_ADDITIVE);
        for (Brasa &b : g_brasas)
        {
            b.vida += passou;
            b.x += (b.vx + std::sin(b.vida * 1.7f + b.balanco) * 22.0f) * passou;
            b.y += b.vy * passou;
            if (b.vida > b.dura || b.y < -20.0f)
                b = nasce(false);
            const float a = std::min(b.vida * 2.0f, 1.0f) * std::clamp((b.dura - b.vida) * 0.8f, 0.0f, 1.0f) * luz;
            const float vx = b.vx + std::sin(b.vida * 1.7f + b.balanco) * 22.0f, angulo = std::atan2(b.vy, vx) * RAD2DEG;
            const float comprido = b.tamanho * 2.6f + std::hypot(vx, b.vy) * 0.075f;
            const auto risco = [&](float w, float h, Color c) { DrawTexturePro(g_ponto, inteira(g_ponto), {b.x, b.y, w, h}, {w * 0.5f, h * 0.5f}, angulo, c); };
            risco(comprido * 3.6f, b.tamanho * 11.0f, Fade({255, 96, 22, 255}, a * 0.26f));
            risco(comprido * 1.5f, b.tamanho * 3.4f, Fade({255, 190, 96, 255}, a));
        }
        EndBlendMode();
    }

    void logo(float x, float y, float escala)
    {
        // O recorte da arte: 800 x 270 com o meio do nome em (400, 172).
        const Texture2D t = imagem(R_LOGO);
        DrawTexturePro(t, {0, 0, static_cast<float>(t.width), static_cast<float>(t.height)}, {x - 400 * escala, y - 172 * escala, 800 * escala, 270 * escala}, {0, 0}, 0, WHITE);
    }

    void forma(std::span<const Vector2> p, Degrade d, bool horizontal, float alfa)
    {
        const Rectangle c = caixa(p);
        comDegrade(d, {c.x, c.y}, horizontal ? Vector2{c.x + c.width, c.y} : Vector2{c.x, c.y + c.height}, [&] { triangulos(p, Fade(WHITE, alfa)); });
    }
    void forma(std::span<const Vector2> p, Color c) { triangulos(p, c); }
    void contorno(std::span<const Vector2> p, float grossura, Degrade d, bool fechado)
    {
        const Rectangle c = caixa(p);
        comDegrade(d, {c.x, c.y}, {c.x, c.y + c.height}, [&] { traco(p, grossura, WHITE, fechado); });
    }
    void contorno(std::span<const Vector2> p, float grossura, Color c, bool fechado) { traco(p, grossura, c, fechado); }

    float larguraTitulo(std::string_view s, float tamanho, float espaco) { return medir(kOpcao, s, tamanho, tamanho * espaco); }
    void titulo(std::string_view s, float x, float y, float tamanho, Degrade d, Lado lado, float espaco)
    {
        constexpr float kInclina = 0.21256f; // 12 graus
        const float e = tamanho * espaco;
        if (lado != Lado::Esquerda)
            x -= medir(kOpcao, s, tamanho, e) * (lado == Lado::Meio ? 0.5f : 1.0f);
        for (const Vector2 &o : {Vector2{3, 4}, Vector2{1.5f, 4}, Vector2{4.5f, 4}, Vector2{3, 2.5f}, Vector2{3, 5.5f}}) // sombra macia
            letras(kOpcao, s, x + o.x, y + o.y, tamanho, e, kInclina, {0, 0, 0, 105});
        comDegrade(d, {x, y - 0.883f * tamanho}, {x, y + 0.181f * tamanho}, [&] { letras(kOpcao, s, x, y, tamanho, e, kInclina, WHITE); });
    }

    float largura(std::string_view s, float tamanho, bool forte) { return medir(forte ? kForte : kTexto, s, tamanho, 0.5f); }
    void escrever(std::string_view s, float x, float y, float tamanho, Color c, Lado lado, bool forte)
    {
        if (lado != Lado::Esquerda)
            x -= largura(s, tamanho, forte) * (lado == Lado::Meio ? 0.5f : 1.0f);
        letras(forte ? kForte : kTexto, s, x, y, tamanho, 0.5f, 0.0f, c);
    }

    float g_menorAperto = 1.0f;
    void tituloAte(std::string_view s, float x, float y, float t, float cabe, Degrade d, Lado lado, float espaco)
    {
        const float k = std::min(1.0f, cabe / std::max(larguraTitulo(s, t, espaco), 1.0f));
        g_menorAperto = std::min(g_menorAperto, k);
        titulo(s, x, y - t * (1 - k) * 0.35f, t * k, d, lado, espaco);
    }
    void escreverAte(std::string_view s, float x, float y, float t, float cabe, Color c, Lado lado, bool forte)
    {
        const float k = std::min(1.0f, cabe / std::max(largura(s, t, forte), 1.0f));
        g_menorAperto = std::min(g_menorAperto, k);
        escrever(s, x, y - t * (1 - k) * 0.35f, t * k, c, lado, forte);
    }

    void barra(float y, float w, float h, bool escolhida, float brilho)
    {
        const float c = h * 0.62f;
        const std::array<Vector2, 6> cheia{{{borda(-1), y}, {w - c * 0.2f, y}, {w + h * 0.62f, y - h * 0.26f}, {w + c * 0.12f, y + h * 0.42f}, {w - c * 0.55f, y + h}, {borda(-1), y + h}}};
        const std::array<Vector2, 4> simples{{{borda(-1), y}, {w, y}, {w - c * 0.55f, y + h}, {borda(-1), y + h}}};
        const std::span<const Vector2> p = escolhida ? std::span<const Vector2>(cheia) : std::span<const Vector2>(simples);
        if (escolhida)
        {
            BeginBlendMode(BLEND_ADDITIVE);
            for (int i = 1; i <= 14; ++i) // clarao em volta: contornos cada vez mais largos e fracos
                traco(p, static_cast<float>(i * i) * 0.30f + 4.0f * static_cast<float>(i), {255, 106, 26, static_cast<unsigned char>(9.0f * brilho)}, true);
            EndBlendMode();
        }
        traco(p, 10.0f, {0, 0, 0, 140}, true);
        forma(p, escolhida ? kBarraEscolhida : kBarra, true);
        contorno(p, escolhida ? 6.0f : 4.5f, escolhida ? kOuro : kAco);
        std::vector<Vector2> filete(p.begin(), p.end());
        for (Vector2 &v : filete)
            v.y -= 2.0f;
        traco(filete, 1.0f, {255, 255, 255, static_cast<unsigned char>(escolhida ? 89 : 46)}, true);
    }

    void corrente(float x, float y, int total, int cheios, float s)
    {
        const float passo = 61.0f * s;
        for (const int par : {1, 0}) // os de lado por baixo
            for (int i = par; i < total; i += 2)
            {
                const bool quente = i < cheios;
                const Texture2D t = imagem(par ? (quente ? R_ELO_LADO_QUENTE : R_ELO_LADO) : (quente ? R_ELO_FRENTE_QUENTE : R_ELO_FRENTE));
                DrawTexturePro(t, {0, 0, static_cast<float>(t.width), static_cast<float>(t.height)}, {x + static_cast<float>(i) * passo - 48 * s, y - 32 * s, 96 * s, 64 * s}, {0, 0}, 0, WHITE);
            }
    }
}
