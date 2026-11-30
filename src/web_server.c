/*
 * Servidor HTTP minimo para Windows/MinGW, usando Winsock.
 * Sem Java, JavaScript, framework ou biblioteca HTTP externa.
 *
 * Escopo: servir HTML, autenticar com a funcao original e controlar sessao.
 * Servidor sequencial para desenvolvimento local; nao publicar na internet.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "web_server.h"
#include "usuario.h"
#include "utils.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

#define TAM_REQ 16384
#define MAX_SESSOES 128
#define TOKEN_HEX 32

typedef struct {
    char token[TOKEN_HEX + 1];
    int usuario_id;
    int perfil;
    int ativa;
} Sessao;

static Sessao sessoes[MAX_SESSOES];
static Sistema *sistema_atual;
static const char *pasta_frontend;
static const char *pasta_dados;

static int enviar_tudo(SOCKET s, const char *dados, int tamanho)
{
    int enviados = 0;
    while (enviados < tamanho) {
        int n = send(s, dados + enviados, tamanho - enviados, 0);
        if (n == SOCKET_ERROR || n == 0) return 0;
        enviados += n;
    }
    return 1;
}

static void responder(SOCKET s, int status, const char *motivo,
                      const char *tipo, const char *corpo,
                      const char *cabecalhos_extra)
{
    char cab[2048];
    const char *conteudo = corpo;
    char *html_com_estilo = NULL;
    int tam;

    /* As paginas montadas pelo servidor tambem usam a folha base. */
    if (strcmp(tipo, "text/html") == 0 &&
        strstr(corpo, "</head>") != NULL &&
        strstr(corpo, "rel=\"stylesheet\"") == NULL &&
        strstr(corpo, "rel='stylesheet'") == NULL) {
        const char *fim_head = strstr(corpo, "</head>");
        const char estilo[] = "<link rel=\"stylesheet\" href=\"/base.css\">";
        size_t prefixo = (size_t)(fim_head - corpo);
        size_t tamanho = strlen(corpo) + sizeof(estilo);
        html_com_estilo = (char *)malloc(tamanho);
        if (html_com_estilo) {
            memcpy(html_com_estilo, corpo, prefixo);
            memcpy(html_com_estilo + prefixo, estilo, sizeof(estilo) - 1);
            strcpy(html_com_estilo + prefixo + sizeof(estilo) - 1, fim_head);
            conteudo = html_com_estilo;
        }
    }

    tam = (int)strlen(conteudo);
    sprintf(cab,
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s; charset=utf-8\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "%s\r\n",
        status, motivo, tipo, tam,
        cabecalhos_extra != NULL ? cabecalhos_extra : "");
    enviar_tudo(s, cab, (int)strlen(cab));
    enviar_tudo(s, conteudo, tam);
    free(html_com_estilo);
}

static void redirecionar(SOCKET s, const char *destino,
                         const char *cookie_header)
{
    char cab[1024];
    sprintf(cab,
        "HTTP/1.1 303 See Other\r\n"
        "Location: %s\r\n"
        "%s"
        "Cache-Control: no-store\r\n"
        "Content-Length: 0\r\n"
        "Connection: close\r\n\r\n",
        destino, cookie_header != NULL ? cookie_header : "");
    enviar_tudo(s, cab, (int)strlen(cab));
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int url_decode(const char *origem, char *destino, size_t cap)
{
    size_t i = 0, j = 0;
    while (origem[i]) {
        unsigned char c = (unsigned char)origem[i++];
        if (c == '+') c = ' ';
        else if (c == '%') {
            int a = hex_val(origem[i]), b = hex_val(origem[i + 1]);
            if (a < 0 || b < 0) return 0;
            c = (unsigned char)((a << 4) | b);
            i += 2;
        }
        if (c == 0 || j + 1 >= cap) return 0;
        destino[j++] = (char)c;
    }
    destino[j] = '\0';
    return 1;
}

static int campo_form(const char *body, const char *nome,
                      char *saida, size_t capacidade)
{
    char copia[TAM_REQ];
    char *parte;
    size_t nlen = strlen(nome);

    if (strlen(body) >= sizeof(copia)) return 0;
    strcpy(copia, body);
    parte = copia;
    while (parte != NULL) {
        char *prox = strchr(parte, '&');
        char *igual;
        if (prox) *prox++ = '\0';
        igual = strchr(parte, '=');
        if (igual) {
            *igual++ = '\0';
            if (strlen(parte) == nlen && memcmp(parte, nome, nlen) == 0)
                return url_decode(igual, saida, capacidade);
        }
        parte = prox;
    }
    return 0;
}

static int gerar_token(char token[TOKEN_HEX + 1])
{
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[16];
    int i;
    {
        HCRYPTPROV prov = 0;
        if (!CryptAcquireContext(&prov, NULL, NULL, PROV_RSA_FULL,
                                 CRYPT_VERIFYCONTEXT))
            return 0;
        if (!CryptGenRandom(prov, (DWORD)sizeof(bytes), bytes)) {
            CryptReleaseContext(prov, 0);
            return 0;
        }
        CryptReleaseContext(prov, 0);
    }
    for (i = 0; i < 16; ++i) {
        token[i * 2] = hex[bytes[i] >> 4];
        token[i * 2 + 1] = hex[bytes[i] & 15];
    }
    token[TOKEN_HEX] = '\0';
    return 1;
}

static int criar_sessao(int usuario_id, int perfil, char token[TOKEN_HEX + 1])
{
    int i;
    if (!gerar_token(token)) return 0;
    for (i = 0; i < MAX_SESSOES; ++i) {
        if (!sessoes[i].ativa) {
            strcpy(sessoes[i].token, token);
            sessoes[i].usuario_id = usuario_id;
            sessoes[i].perfil = perfil;
            sessoes[i].ativa = 1;
            return 1;
        }
    }
    return 0;
}

static int sessao_cookie(const char *headers, int perfil_esperado,
                         int *usuario_id)
{
    const char *p = strstr(headers, "Cookie:");
    char token[TOKEN_HEX + 1];
    int i;
    if (!p) return 0;
    p += 7;
    while (*p == ' ') ++p;
    p = strstr(p, "EADSESSID=");
    if (!p) return 0;
    p += 10;
    for (i = 0; i < TOKEN_HEX && p[i] && p[i] != ';' &&
                p[i] != '\r' && p[i] != '\n'; ++i)
        token[i] = p[i];
    token[i] = '\0';
    if (i != TOKEN_HEX) return 0;
    for (i = 0; i < MAX_SESSOES; ++i) {
        if (sessoes[i].ativa &&
            strcmp(sessoes[i].token, token) == 0 &&
            (perfil_esperado == 0 || sessoes[i].perfil == perfil_esperado)) {
            *usuario_id = sessoes[i].usuario_id;
            return 1;
        }
    }
    return 0;
}

static void escapar_html(const char *entrada, char *saida, size_t cap)
{
    size_t j = 0;
    while (*entrada && j + 7 < cap) {
        const char *rep = NULL;
        if (*entrada == '&') rep = "&amp;";
        else if (*entrada == '<') rep = "&lt;";
        else if (*entrada == '>') rep = "&gt;";
        else if (*entrada == '"') rep = "&quot;";
        if (rep) {
            size_t n = strlen(rep);
            memcpy(saida + j, rep, n);
            j += n;
        } else saida[j++] = *entrada;
        ++entrada;
    }
    saida[j] = '\0';
}

static void servir_arquivo(SOCKET s, const char *uri)
{
    char caminho[MAX_PATH];
    char buffer[4096];
    FILE *f;
    long tamanho;
    char *conteudo;
    const char *nome = uri;
    const char *tipo = "text/html; charset=utf-8";

    if (strcmp(uri, "/") == 0) nome = "/index.html";
    if (strrchr(nome, '.') && strcmp(strrchr(nome, '.'), ".css") == 0)
        tipo = "text/css; charset=utf-8";
    if (strstr(nome, "..") || strchr(nome, '\\')) {
        responder(s, 400, "Bad Request", "text/plain",
                  "Caminho invalido.", NULL);
        return;
    }
    sprintf(caminho, "%s%s", pasta_frontend, nome);
    f = fopen(caminho, "rb");
    if (!f) {
        responder(s, 404, "Not Found", "text/plain",
                  "Pagina nao encontrada.", NULL);
        return;
    }
    fseek(f, 0, SEEK_END);
    tamanho = ftell(f);
    rewind(f);
    conteudo = (char *)malloc((size_t)tamanho + 1);
    if (!conteudo) {
        fclose(f);
        responder(s, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    if (fread(conteudo, 1, (size_t)tamanho, f) != (size_t)tamanho) {
        free(conteudo);
        fclose(f);
        responder(s, 500, "Internal Server Error", "text/plain",
                  "Falha ao ler arquivo.", NULL);
        return;
    }
    fclose(f);
    conteudo[tamanho] = '\0';
    sprintf(buffer,
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
        "Content-Length: %ld\r\nCache-Control: no-store\r\n"
        "Connection: close\r\n\r\n", tipo, tamanho);
    enviar_tudo(s, buffer, (int)strlen(buffer));
    enviar_tudo(s, conteudo, (int)tamanho);
    free(conteudo);
}

static void pagina_perfil(SOCKET s, int perfil, const char *headers)
{
    int id = 0;
    NoUsuario *u;
    char nome[256], html[2048];
    const char *titulo = perfil == PERFIL_DOCENTE ? "Docente" : "Discente";
    const char *arquivo = perfil == PERFIL_DOCENTE ?
                          "/docente.html" : "/discente.html";
    FILE *f;
    char caminho[MAX_PATH];
    long tam;
    char *modelo;

    if (!sessao_cookie(headers, perfil, &id)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    u = buscar_usuario_por_id(&sistema_atual->usuarios, id);
    if (!u) {
        redirecionar(s, "/login.html", NULL);
        return;
    }

    sprintf(caminho, "%s%s", pasta_frontend, arquivo);
    f = fopen(caminho, "rb");
    if (!f) {
        responder(s, 404, "Not Found", "text/plain",
                  "Menu nao encontrado.", NULL);
        return;
    }
    fseek(f, 0, SEEK_END); tam = ftell(f); rewind(f);
    modelo = (char *)malloc((size_t)tam + 1);
    if (!modelo || fread(modelo, 1, (size_t)tam, f) != (size_t)tam) {
        if (modelo) free(modelo);
        fclose(f);
        responder(s, 500, "Internal Server Error", "text/plain",
                  "Falha ao carregar menu.", NULL);
        return;
    }
    fclose(f); modelo[tam] = '\0';
    escapar_html(u->dados.nome, nome, sizeof(nome));

    /* Substitui o texto demonstrativo pelo nome do usuario autenticado. */
    {
        char *marcador = strstr(modelo, "<span>Erick</span>");
        if (marcador) {
            char final[4096];
            size_t prefixo = (size_t)(marcador - modelo);
            snprintf(final, sizeof(final), "%.*s<span>%s</span>%s",
                     (int)prefixo, modelo, nome,
                     marcador + strlen("<span>Erick</span>"));
            snprintf(html, sizeof(html), "%s", final);
            free(modelo);
            modelo = _strdup(html);
        }
    }
    if (modelo) {
        responder(s, 200, "OK", "text/html", modelo, NULL);
        free(modelo);
    } else {
        responder(s, 500, "Internal Server Error", "text/plain",
                  "Falha ao montar menu.", NULL);
    }
    (void)titulo;
}


#define HTML_CAP 65536

static int append_html(char *out, size_t cap, size_t *used,
                       const char *fmt, ...)
{
    va_list ap;
    int n;
    if (*used >= cap) return 0;
    va_start(ap, fmt);
    n = vsnprintf(out + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *used) return 0;
    *used += (size_t)n;
    return 1;
}

static int append_escaped(char *out, size_t cap, size_t *used,
                          const char *value)
{
    const unsigned char *p = (const unsigned char *)value;
    while (*p) {
        const char *rep = NULL;
        if (*p == '&') rep = "&amp;";
        else if (*p == '<') rep = "&lt;";
        else if (*p == '>') rep = "&gt;";
        else if (*p == '"') rep = "&quot;";
        if (rep) {
            if (!append_html(out, cap, used, "%s", rep)) return 0;
        } else if (!append_html(out, cap, used, "%c", *p)) return 0;
        ++p;
    }
    return 1;
}

static void pagina_grade(SOCKET cliente, const char *headers)
{
    int id_usuario = 0;
    NoUsuario *usuario;
    const NoCurso *curso;
    char *html = (char *)malloc(HTML_CAP);
    size_t used = 0;
    char horario[TAM_MAX_HORARIO];

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_usuario)) {
        redirecionar(cliente, "/login.html", NULL);
        free(html);
        return;
    }
    usuario = buscar_usuario_por_id(&sistema_atual->usuarios, id_usuario);
    if (!usuario || !html) {
        if (html) free(html);
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Nao foi possivel montar a grade.", NULL);
        return;
    }

    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
        "<title>Grade curricular - Plataforma EaD</title>"
        "<link rel='stylesheet' href='/grade.css'></head><body>"
        "<header><h1>PLATAFORMA EaD</h1><p>Bem-vindo, ");
    append_escaped(html, HTML_CAP, &used, usuario->dados.nome);
    append_html(html, HTML_CAP, &used,
        " (discente).</p></header><main><h2>Grade curricular</h2>");

    if (sistema_atual->cursos.tamanho == 0) {
        append_html(html, HTML_CAP, &used, "<p>Nenhum curso cadastrado.</p>");
    }

    curso = sistema_atual->cursos.inicio;
    while (curso) {
        const NoModulo *modulo = curso->modulos.inicio;
        append_html(html, HTML_CAP, &used, "<section><h3>Curso %d: ",
                    curso->id);
        append_escaped(html, HTML_CAP, &used, curso->titulo);
        append_html(html, HTML_CAP, &used, "</h3><p>");
        append_escaped(html, HTML_CAP, &used, curso->descricao);
        append_html(html, HTML_CAP, &used, "</p>");

        while (modulo) {
            const NoAula *aula = modulo->aulas.inicio;
            append_html(html, HTML_CAP, &used, "<h4>Modulo %d: ",
                        modulo->id);
            append_escaped(html, HTML_CAP, &used, modulo->titulo);
            append_html(html, HTML_CAP, &used, "</h4><ul>");
            while (aula) {
                segundos_para_horario(aula->duracao_segundos, horario,
                                      sizeof(horario));
                append_html(html, HTML_CAP, &used,
                    "<li>Aula %d: <a href='/aula.html?id=%d'>",
                    aula->id, aula->id);
                append_escaped(html, HTML_CAP, &used, aula->titulo);
                append_html(html, HTML_CAP, &used,
                    "</a> (%s) [%s]%s</li>", horario,
                    aula->eh_aula_valida ? "aula" : "material",
                    aula_esta_concluida(&usuario->dados.concluidas, aula->id)
                        ? " - Concluida" : "");
                aula = aula->proximo;
            }
            append_html(html, HTML_CAP, &used, "</ul>");
            modulo = modulo->proximo;
        }
        append_html(html, HTML_CAP, &used, "</section>");
        curso = curso->proximo;
    }
    append_html(html, HTML_CAP, &used,
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static int query_int(const char *uri, const char *chave)
{
    char busca[64];
    const char *p;
    snprintf(busca, sizeof(busca), "%s=", chave);
    p = strstr(uri, busca);
    if (!p) return -1;
    p += strlen(busca);
    if (!isdigit((unsigned char)*p)) return -1;
    return atoi(p);
}

static void pagina_aula(SOCKET cliente, const char *uri, const char *headers)
{
    int id_usuario = 0;
    int id_aula = query_int(uri, "id");
    NoUsuario *usuario;
    NoAula *aula;
    const NoAnotacao *anotacao;
    char *html;
    size_t used = 0;
    char horario[TAM_MAX_HORARIO];
    int encontrou_anotacao = 0;

    /* A mesma funcionalidade do terminal e exclusiva do perfil discente. */
    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_usuario)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }

    usuario = buscar_usuario_por_id(&sistema_atual->usuarios, id_usuario);
    aula = id_aula > 0
        ? buscar_aula_por_id(&sistema_atual->cursos, id_aula)
        : NULL;

    if (usuario == NULL || aula == NULL) {
        responder(cliente, 404, "Not Found", "text/html",
            "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
            "<title>Aula nao encontrada</title><body>"
            "<h1>Aula nao encontrada.</h1>"
            "<p>Confira o identificador informado.</p>"
            "<a href='/grade.html'>Voltar para a grade</a>"
            "</body></html>", NULL);
        return;
    }

    /*
     * Equivalente ao acessar_aula() do main.c:
     * registra o acesso no historico, apresenta a aula e as anotacoes
     * do aluno autenticado, e persiste o sistema.
     */
    registrar_historico(&usuario->dados.historico, id_aula);

    if (!salvar_sistema(sistema_atual, pasta_dados)) {
        responder(cliente, 500, "Internal Server Error", "text/html",
            "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
            "<h1>Erro ao salvar o historico.</h1>"
            "<a href='/grade.html'>Voltar para a grade</a>"
            "</body></html>", NULL);
        return;
    }

    html = (char *)malloc(HTML_CAP);
    if (html == NULL) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }

    segundos_para_horario(aula->duracao_segundos, horario, sizeof(horario));

    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'>"
        "<head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
        "<title>Aula - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header>"
        "<main><h2>Aula %d: ", aula->id);
    append_escaped(html, HTML_CAP, &used, aula->titulo);
    append_html(html, HTML_CAP, &used, " (%s)</h2>"
        "<p>Suas anotacoes nesta aula, em ordem cronologica:</p>",
        horario);

    /*
     * inserir_anotacao() mantem a lista em ordem crescente de timestamp.
     * Percorremos a lista original sem reordenar os dados.
     * O filtro por id_aluno reproduz imprimir_anotacoes(aula, id, 1).
     */
    if (aula->anotacoes.tamanho == 0) {
        /* Mesmo aviso exibido por imprimir_anotacoes() no terminal. */
        append_html(html, HTML_CAP, &used,
                    "<p>Nenhuma anotacao nesta aula.</p>");
    } else {
        anotacao = aula->anotacoes.inicio;
        while (anotacao != NULL) {
            if (anotacao->dados.id_aluno == usuario->dados.id) {
                char horario_anotacao[TAM_MAX_HORARIO];

                segundos_para_horario(anotacao->dados.timestamp_segundos,
                                      horario_anotacao,
                                      sizeof(horario_anotacao));

                if (!encontrou_anotacao) {
                    append_html(html, HTML_CAP, &used, "<ul>");
                    encontrou_anotacao = 1;
                }

                append_html(html, HTML_CAP, &used,
                    "<li>[%s] id %d | aluno %d | ",
                    horario_anotacao,
                    anotacao->dados.id,
                    anotacao->dados.id_aluno);
                append_escaped(html, HTML_CAP, &used, anotacao->dados.texto);
                append_html(html, HTML_CAP, &used, "</li>");
            }
            anotacao = anotacao->proximo;
        }

        if (encontrou_anotacao)
            append_html(html, HTML_CAP, &used, "</ul>");
    }

    append_html(html, HTML_CAP, &used,
        "<p><a href='/grade.html'>Voltar para a grade</a></p>"
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");

    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static int campo_int(const char *body, const char *nome, int *valor)
{
    char tmp[32];
    if (!campo_form(body, nome, tmp, sizeof(tmp))) return 0;
    *valor = atoi(tmp);
    return 1;
}

static int campo_float(const char *body, const char *nome, float *valor)
{
    char tmp[32];
    if (!campo_form(body, nome, tmp, sizeof(tmp))) return 0;
    *valor = (float)atof(tmp);
    return 1;
}

static int query_texto(const char *uri, const char *chave,
                       char *saida, size_t cap)
{
    char busca[64], bruto[512];
    const char *p, *fim;
    size_t len;

    snprintf(busca, sizeof(busca), "%s=", chave);
    p = strstr(uri, busca);
    if (!p) return 0;
    p += strlen(busca);
    fim = p;
    while (*fim && *fim != '&') ++fim;
    len = (size_t)(fim - p);
    if (len >= sizeof(bruto)) len = sizeof(bruto) - 1;
    memcpy(bruto, p, len);
    bruto[len] = '\0';
    return url_decode(bruto, saida, cap);
}

static const char *rotulo_perfil(int perfil)
{
    return perfil == PERFIL_DOCENTE ? "Docente" : "Discente";
}

static const char *menu_do_perfil(int perfil)
{
    return perfil == PERFIL_DOCENTE ? "/docente.html" : "/discente.html";
}

static void pagina_resultado(SOCKET s, const char *titulo,
                             const char *mensagem, const char *voltar)
{
    char html[1024];
    snprintf(html, sizeof(html),
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>%s</title></head><body><header><h1>PLATAFORMA EaD</h1></header>"
        "<main><h2>%s</h2><p>%s</p><p><a href='%s'>Voltar</a></p>"
        "</main></body></html>", titulo, titulo, mensagem, voltar);
    responder(s, 200, "OK", "text/html", html, NULL);
}

static void pagina_progresso(SOCKET cliente, const char *headers)
{
    int id_usuario = 0;
    NoUsuario *aluno;
    const NoCurso *curso;
    char *html;
    size_t used = 0;
    int total = 0, feitas = 0;
    double pct;

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_usuario)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    aluno = buscar_usuario_por_id(&sistema_atual->usuarios, id_usuario);
    if (!aluno) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }

    calcular_progresso_curso(&sistema_atual->cursos,
                             &aluno->dados.concluidas, &total, &feitas);
    pct = total == 0 ? 0.0 : (double)feitas * 100.0 / total;

    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Meu progresso academico - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Meu progresso academico</h2><p>Progresso global de ");
    append_escaped(html, HTML_CAP, &used, aluno->dados.nome);
    append_html(html, HTML_CAP, &used,
        ": <strong>%d/%d</strong> aulas validas (%.1f%%).</p>",
        feitas, total, pct);

    curso = sistema_atual->cursos.inicio;
    while (curso) {
        const NoModulo *modulo = curso->modulos.inicio;
        int curso_total = 0, curso_feitas = 0;
        append_html(html, HTML_CAP, &used, "<section><h3>Curso %d: ", curso->id);
        append_escaped(html, HTML_CAP, &used, curso->titulo);
        append_html(html, HTML_CAP, &used, "</h3><ul>");
        while (modulo) {
            int mt = 0, mf = 0;
            calcular_progresso_modulo(modulo, &aluno->dados.concluidas, &mt, &mf);
            curso_total += mt;
            curso_feitas += mf;
            append_html(html, HTML_CAP, &used, "<li>Modulo %d: ", modulo->id);
            append_escaped(html, HTML_CAP, &used, modulo->titulo);
            append_html(html, HTML_CAP, &used, " - %d/%d (%.1f%%)</li>",
                        mf, mt, mt == 0 ? 0.0 : (double)mf * 100.0 / mt);
            modulo = modulo->proximo;
        }
        append_html(html, HTML_CAP, &used,
            "</ul><p><em>Curso: %d/%d (%.1f%%)</em></p></section>",
            curso_feitas, curso_total,
            curso_total == 0 ? 0.0
                             : (double)curso_feitas * 100.0 / curso_total);
        curso = curso->proximo;
    }
    append_html(html, HTML_CAP, &used,
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_historico(SOCKET cliente, const char *headers)
{
    int id_usuario = 0;
    NoUsuario *aluno;
    const NoHistorico *item;
    char *html;
    size_t used = 0;

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_usuario)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    aluno = buscar_usuario_por_id(&sistema_atual->usuarios, id_usuario);
    if (!aluno) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Meu historico recente - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Meu historico recente</h2><p>%d/%d aulas acessadas nesta sessao.</p>",
        aluno->dados.historico.tamanho, MAX_HISTORICO);

    item = aluno->dados.historico.inicio;
    if (!item) {
        append_html(html, HTML_CAP, &used,
                    "<p>Nenhuma aula acessada ainda.</p>");
    } else {
        append_html(html, HTML_CAP, &used, "<ol>");
        while (item) {
            NoAula *aula = buscar_aula_por_id(&sistema_atual->cursos,
                                              item->id_aula);
            append_html(html, HTML_CAP, &used, "<li>Aula %d: ", item->id_aula);
            append_escaped(html, HTML_CAP, &used,
                           aula ? aula->titulo : "(aula removida)");
            append_html(html, HTML_CAP, &used, "</li>");
            item = item->proximo;
        }
        append_html(html, HTML_CAP, &used, "</ol>");
    }
    append_html(html, HTML_CAP, &used,
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_ranking(SOCKET cliente, const char *uri,
                           const char *headers)
{
    int id_usuario = 0, filtro;
    NoUsuario *usuario;
    const NoAvaliacao *avaliacao;
    char *html;
    size_t used = 0;
    int posicao = 0;

    if (!sessao_cookie(headers, 0, &id_usuario)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    usuario = buscar_usuario_por_id(&sistema_atual->usuarios, id_usuario);
    if (!usuario) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    filtro = query_int(uri, "curso");
    if (filtro < 0) filtro = 0;

    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Ranking da turma - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Ranking da turma</h2>"
        "<form method='get' action='/ranking.html'>"
        "Filtrar por curso (0 = todos): "
        "<input type='number' name='curso' min='0' value='%d'> "
        "<button type='submit'>Filtrar</button></form>", filtro);

    append_html(html, HTML_CAP, &used, "<ol>");
    avaliacao = sistema_atual->avaliacoes.inicio;
    while (avaliacao) {
        if (filtro == 0 || avaliacao->dados.id_curso == filtro) {
            NoUsuario *aluno = buscar_usuario_por_id(
                &sistema_atual->usuarios, avaliacao->dados.id_aluno);
            posicao++;
            append_html(html, HTML_CAP, &used, "<li>");
            append_escaped(html, HTML_CAP, &used,
                           aluno ? aluno->dados.nome : "(aluno removido)");
            append_html(html, HTML_CAP, &used, " (aluno %d) - ",
                        avaliacao->dados.id_aluno);
            append_escaped(html, HTML_CAP, &used,
                           avaliacao->dados.titulo_atividade);
            append_html(html, HTML_CAP, &used, ": <strong>%.2f</strong></li>",
                        avaliacao->dados.nota);
        }
        avaliacao = avaliacao->proximo;
    }
    append_html(html, HTML_CAP, &used, "</ol>");
    if (posicao == 0)
        append_html(html, HTML_CAP, &used,
                    "<p>Nenhuma avaliacao encontrada.</p>");
    append_html(html, HTML_CAP, &used,
        "<p><a href='%s'>Voltar ao menu</a></p></main></body></html>",
        menu_do_perfil(usuario->dados.perfil));
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_usuarios(SOCKET cliente, const char *headers)
{
    int id_sessao = 0;
    const NoUsuario *atual;
    char *html;
    size_t used = 0;

    if (!sessao_cookie(headers, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Usuarios - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Usuarios cadastrados (%d)</h2>"
        "<table border='1' cellpadding='4'>"
        "<tr><th>ID</th><th>Nome</th><th>Email</th><th>Perfil</th></tr>",
        sistema_atual->usuarios.tamanho);
    atual = sistema_atual->usuarios.inicio;
    while (atual) {
        append_html(html, HTML_CAP, &used, "<tr><td>%d</td><td>",
                    atual->dados.id);
        append_escaped(html, HTML_CAP, &used, atual->dados.nome);
        append_html(html, HTML_CAP, &used, "</td><td>");
        append_escaped(html, HTML_CAP, &used, atual->dados.email);
        append_html(html, HTML_CAP, &used, "</td><td>%s</td></tr>",
                    rotulo_perfil(atual->dados.perfil));
        atual = atual->proximo;
    }
    append_html(html, HTML_CAP, &used,
        "</table><p><a href='/docente.html'>Voltar ao menu docente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_anotacoes(SOCKET cliente, const char *headers)
{
    int id_sessao = 0;
    NoUsuario *aluno;
    const NoCurso *curso;
    char *html;
    size_t used = 0;
    int encontrou = 0;

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    aluno = buscar_usuario_por_id(&sistema_atual->usuarios, id_sessao);
    if (!aluno) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Minhas anotacoes - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Minhas anotacoes</h2>"
        "<form method='post' action='/api/anotacoes/criar'>"
        "<p>Aula <input type='number' name='id_aula' min='1' required> "
        "Horario <input type='text' name='horario' placeholder='HH:MM:SS' "
        "required> Texto <input type='text' name='texto' maxlength='200' "
        "required> <button type='submit'>Criar anotacao</button></p></form>");

    curso = sistema_atual->cursos.inicio;
    while (curso) {
        const NoModulo *modulo = curso->modulos.inicio;
        while (modulo) {
            const NoAula *aula = modulo->aulas.inicio;
            while (aula) {
                const NoAnotacao *anotacao = aula->anotacoes.inicio;
                int tem = 0;
                while (anotacao) {
                    if (anotacao->dados.id_aluno == aluno->dados.id) {
                        char horario[TAM_MAX_HORARIO];
                        if (!tem) {
                            append_html(html, HTML_CAP, &used,
                                "<section><h3>Aula %d: ", aula->id);
                            append_escaped(html, HTML_CAP, &used, aula->titulo);
                            append_html(html, HTML_CAP, &used, "</h3><ul>");
                            tem = 1;
                        }
                        segundos_para_horario(
                            anotacao->dados.timestamp_segundos, horario,
                            sizeof(horario));
                        append_html(html, HTML_CAP, &used,
                                    "<li>[%s] id %d: ", horario,
                                    anotacao->dados.id);
                        append_escaped(html, HTML_CAP, &used,
                                       anotacao->dados.texto);
                        append_html(html, HTML_CAP, &used, "</li>");
                    }
                    anotacao = anotacao->proximo;
                }
                if (tem) {
                    append_html(html, HTML_CAP, &used,
                        "</ul><form method='post' "
                        "action='/api/anotacoes/excluir'>"
                        "<input type='hidden' name='id_aula' value='%d'>"
                        "ID da anotacao <input type='number' "
                        "name='id_anotacao' min='1' required> "
                        "<button type='submit'>Excluir</button>"
                        "</form></section>", aula->id);
                    encontrou = 1;
                }
                aula = aula->proximo;
            }
            modulo = modulo->proximo;
        }
        curso = curso->proximo;
    }
    if (!encontrou)
        append_html(html, HTML_CAP, &used,
                    "<p>Voce ainda nao possui anotacoes.</p>");
    append_html(html, HTML_CAP, &used,
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_forum(SOCKET cliente, const char *headers)
{
    int id_sessao = 0;
    NoUsuario *usuario;
    const NoTopico *topico;
    char *html;
    size_t used = 0;

    if (!sessao_cookie(headers, 0, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    usuario = buscar_usuario_por_id(&sistema_atual->usuarios, id_sessao);
    if (!usuario) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Forum - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main><h2>Forum</h2>"
        "<form method='post' action='/api/forum/topico'>"
        "<p>Novo topico: curso <input type='number' name='id_curso' min='1' "
        "required> Titulo <input type='text' name='titulo' maxlength='100' "
        "required> Pergunta <input type='text' name='pergunta' "
        "maxlength='300' required> "
        "<button type='submit'>Criar topico</button></p></form>");

    topico = sistema_atual->topicos.inicio;
    if (!topico)
        append_html(html, HTML_CAP, &used, "<p>Nenhum topico aberto.</p>");
    while (topico) {
        const NoResposta *resposta = topico->respostas.inicio;
        NoUsuario *autor = buscar_usuario_por_id(&sistema_atual->usuarios,
                                                 topico->id_autor);
        append_html(html, HTML_CAP, &used,
                    "<article><h3>Topico %d (curso %d): ",
                    topico->id, topico->id_curso);
        append_escaped(html, HTML_CAP, &used, topico->titulo);
        append_html(html, HTML_CAP, &used, "</h3><p><em>por ");
        append_escaped(html, HTML_CAP, &used,
                       autor ? autor->dados.nome : "(removido)");
        append_html(html, HTML_CAP, &used, "</em></p><p>");
        append_escaped(html, HTML_CAP, &used, topico->pergunta);
        append_html(html, HTML_CAP, &used, "</p>");
        if (resposta) {
            append_html(html, HTML_CAP, &used, "<ul>");
            while (resposta) {
                NoUsuario *a = buscar_usuario_por_id(
                    &sistema_atual->usuarios, resposta->id_autor);
                append_html(html, HTML_CAP, &used, "<li>Resposta %d (",
                            resposta->id);
                append_escaped(html, HTML_CAP, &used,
                               a ? a->dados.nome : "(removido)");
                append_html(html, HTML_CAP, &used, "): ");
                append_escaped(html, HTML_CAP, &used, resposta->texto);
                append_html(html, HTML_CAP, &used, "</li>");
                resposta = resposta->proximo;
            }
            append_html(html, HTML_CAP, &used, "</ul>");
        }
        append_html(html, HTML_CAP, &used,
            "<form method='post' action='/api/forum/resposta'>"
            "<input type='hidden' name='id_topico' value='%d'>"
            "Resposta <input type='text' name='texto' maxlength='300' "
            "required> <button type='submit'>Responder</button>"
            "</form></article>", topico->id);
        topico = topico->proximo;
    }
    append_html(html, HTML_CAP, &used,
        "<p><a href='%s'>Voltar ao menu</a></p></main></body></html>",
        menu_do_perfil(usuario->dados.perfil));
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_busca(SOCKET cliente, const char *uri, const char *headers)
{
    int id_sessao = 0;
    NoUsuario *aluno;
    char chave[128] = "";
    int tem_chave;
    char *html;
    size_t used = 0;

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    aluno = buscar_usuario_por_id(&sistema_atual->usuarios, id_sessao);
    if (!aluno) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    tem_chave = query_texto(uri, "q", chave, sizeof(chave));
    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Buscar aula ou anotacao - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Buscar aula ou anotacao</h2>"
        "<form method='get' action='/busca.html'>"
        "<input type='text' name='q' value='");
    append_escaped(html, HTML_CAP, &used, chave);
    append_html(html, HTML_CAP, &used,
        "' required> <button type='submit'>Buscar</button></form>");

    if (tem_chave && chave[0] != '\0') {
        const NoCurso *curso;
        int achou_aula = 0;
        append_html(html, HTML_CAP, &used, "<h3>Aulas</h3><ul>");
        curso = sistema_atual->cursos.inicio;
        while (curso) {
            const NoModulo *modulo = curso->modulos.inicio;
            while (modulo) {
                const NoAula *aula = modulo->aulas.inicio;
                while (aula) {
                    if (strstr(aula->titulo, chave) != NULL) {
                        append_html(html, HTML_CAP, &used,
                            "<li><a href='/aula.html?id=%d'>Aula %d: ",
                            aula->id, aula->id);
                        append_escaped(html, HTML_CAP, &used, aula->titulo);
                        append_html(html, HTML_CAP, &used,
                            "</a> (curso %d, modulo %d)</li>",
                            curso->id, modulo->id);
                        achou_aula = 1;
                    }
                    aula = aula->proximo;
                }
                modulo = modulo->proximo;
            }
            curso = curso->proximo;
        }
        append_html(html, HTML_CAP, &used, "</ul>");
        if (!achou_aula)
            append_html(html, HTML_CAP, &used,
                "<p>Nenhuma aula tem essa palavra no titulo.</p>");

        {
            const NoCurso *c2 = sistema_atual->cursos.inicio;
            int achou_anot = 0;
            append_html(html, HTML_CAP, &used,
                        "<h3>Minhas anotacoes</h3><ul>");
            while (c2) {
                const NoModulo *m2 = c2->modulos.inicio;
                while (m2) {
                    const NoAula *a2 = m2->aulas.inicio;
                    while (a2) {
                        const NoAnotacao *an = a2->anotacoes.inicio;
                        while (an) {
                            if (an->dados.id_aluno == aluno->dados.id &&
                                strstr(an->dados.texto, chave) != NULL) {
                                char horario[TAM_MAX_HORARIO];
                                segundos_para_horario(
                                    an->dados.timestamp_segundos, horario,
                                    sizeof(horario));
                                append_html(html, HTML_CAP, &used,
                                            "<li>Aula %d [%s]: ",
                                            a2->id, horario);
                                append_escaped(html, HTML_CAP, &used,
                                               an->dados.texto);
                                append_html(html, HTML_CAP, &used, "</li>");
                                achou_anot = 1;
                            }
                            an = an->proximo;
                        }
                        a2 = a2->proximo;
                    }
                    m2 = m2->proximo;
                }
                c2 = c2->proximo;
            }
            append_html(html, HTML_CAP, &used, "</ul>");
            if (!achou_anot)
                append_html(html, HTML_CAP, &used,
                    "<p>Nenhuma anotacao sua tem essa palavra.</p>");
        }
    }
    append_html(html, HTML_CAP, &used,
        "<p><a href='/discente.html'>Voltar ao menu discente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void pagina_exportar(SOCKET cliente, const char *headers)
{
    int id_sessao = 0;
    NoUsuario *aluno;
    char arquivo[80];
    int quantidade;
    FILE *f;
    long tam;
    char *conteudo;
    char extra[160];

    if (!sessao_cookie(headers, PERFIL_DISCENTE, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    aluno = buscar_usuario_por_id(&sistema_atual->usuarios, id_sessao);
    if (!aluno) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }

    snprintf(arquivo, sizeof(arquivo), "caderno_aluno_%d.md",
             aluno->dados.id);
    quantidade = exportar_caderno(sistema_atual, aluno->dados.id, arquivo);
    if (quantidade < 0) {
        pagina_resultado(cliente, "Falha na exportacao",
            "Nao foi possivel gerar o caderno.", "/discente.html");
        return;
    }
    f = fopen(arquivo, "rb");
    if (!f) {
        pagina_resultado(cliente, "Falha na exportacao",
            "O caderno nao pode ser lido.", "/discente.html");
        return;
    }
    fseek(f, 0, SEEK_END);
    tam = ftell(f);
    rewind(f);
    conteudo = (char *)malloc((size_t)tam + 1);
    if (!conteudo) {
        fclose(f);
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }
    if (fread(conteudo, 1, (size_t)tam, f) != (size_t)tam) {
        free(conteudo);
        fclose(f);
        pagina_resultado(cliente, "Falha na exportacao",
            "Nao foi possivel ler o caderno.", "/discente.html");
        return;
    }
    fclose(f);
    conteudo[tam] = '\0';
    snprintf(extra, sizeof(extra),
        "Content-Disposition: attachment; filename=\"%s\"\r\n", arquivo);
    responder(cliente, 200, "OK", "text/markdown", conteudo, extra);
    free(conteudo);
}

static void pagina_gerenciar_grade(SOCKET cliente, const char *headers)
{
    int id_sessao = 0;
    const NoCurso *curso;
    char *html;
    size_t used = 0;
    char horario[TAM_MAX_HORARIO];

    if (!sessao_cookie(headers, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(cliente, "/login.html", NULL);
        return;
    }
    html = (char *)malloc(HTML_CAP);
    if (!html) {
        responder(cliente, 500, "Internal Server Error", "text/plain",
                  "Memoria insuficiente.", NULL);
        return;
    }

    append_html(html, HTML_CAP, &used,
        "<!doctype html><html lang='pt-BR'><head><meta charset='utf-8'>"
        "<title>Gerenciar grade - Plataforma EaD</title></head><body>"
        "<header><h1>PLATAFORMA EaD</h1></header><main>"
        "<h2>Gerenciar grade curricular</h2><section><h3>Grade atual</h3>");
    if (sistema_atual->cursos.tamanho == 0)
        append_html(html, HTML_CAP, &used, "<p>Nenhum curso cadastrado.</p>");
    curso = sistema_atual->cursos.inicio;
    while (curso) {
        const NoModulo *modulo = curso->modulos.inicio;
        append_html(html, HTML_CAP, &used, "<div><strong>Curso %d: ",
                    curso->id);
        append_escaped(html, HTML_CAP, &used, curso->titulo);
        append_html(html, HTML_CAP, &used, "</strong><ul>");
        while (modulo) {
            const NoAula *aula = modulo->aulas.inicio;
            append_html(html, HTML_CAP, &used, "<li>Modulo %d: ", modulo->id);
            append_escaped(html, HTML_CAP, &used, modulo->titulo);
            append_html(html, HTML_CAP, &used, "<ul>");
            while (aula) {
                segundos_para_horario(aula->duracao_segundos, horario,
                                      sizeof(horario));
                append_html(html, HTML_CAP, &used, "<li>Aula %d: ", aula->id);
                append_escaped(html, HTML_CAP, &used, aula->titulo);
                append_html(html, HTML_CAP, &used, " (%s) [%s]</li>", horario,
                            aula->eh_aula_valida ? "aula" : "material");
                aula = aula->proximo;
            }
            append_html(html, HTML_CAP, &used, "</ul></li>");
            modulo = modulo->proximo;
        }
        append_html(html, HTML_CAP, &used, "</ul></div>");
        curso = curso->proximo;
    }
    append_html(html, HTML_CAP, &used,
        "</section><hr>"
        "<h3>Novo curso</h3>"
        "<form method='post' action='/api/grade/curso'>"
        "Titulo <input type='text' name='titulo' maxlength='100' required> "
        "Descricao <input type='text' name='descricao' maxlength='200' "
        "required> <button type='submit'>Criar curso</button></form>"
        "<h3>Novo modulo</h3>"
        "<form method='post' action='/api/grade/modulo'>"
        "ID do curso <input type='number' name='id_curso' min='1' required> "
        "Titulo <input type='text' name='titulo' maxlength='100' required> "
        "<button type='submit'>Criar modulo</button></form>"
        "<h3>Nova aula</h3>"
        "<form method='post' action='/api/grade/aula'>"
        "ID do modulo <input type='number' name='id_modulo' min='1' required> "
        "Titulo <input type='text' name='titulo' maxlength='100' required> "
        "Duracao <input type='text' name='duracao' placeholder='HH:MM:SS' "
        "required> Valida (1 aula, 0 material) <input type='number' "
        "name='valida' min='0' max='1' required> "
        "<button type='submit'>Criar aula</button></form>"
        "<h3>Excluir</h3>"
        "<form method='post' action='/api/grade/excluir'>"
        "<select name='tipo'><option value='curso'>Curso</option>"
        "<option value='modulo'>Modulo</option>"
        "<option value='aula'>Aula</option></select> "
        "ID <input type='number' name='id' min='1' required> "
        "<button type='submit'>Excluir</button></form>"
        "<p><a href='/docente.html'>Voltar ao menu docente</a></p>"
        "</main></body></html>");
    responder(cliente, 200, "OK", "text/html", html, NULL);
    free(html);
}

static void post_cadastrar_usuario(SOCKET s, const char *req,
                                   const char *body, int cl)
{
    int id_sessao = 0, perfil = 0;
    char nome[TAM_NOME], email[TAM_EMAIL], senha[TAM_SENHA];
    NoUsuario *novo;

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_form(body, "nome", nome, sizeof(nome)) ||
        !campo_form(body, "email", email, sizeof(email)) ||
        !campo_form(body, "senha", senha, sizeof(senha)) ||
        !campo_int(body, "perfil", &perfil)) {
        pagina_resultado(s, "Dados invalidos",
            "Preencha todos os campos corretamente.",
            "/cadastrar-usuario.html");
        return;
    }
    if (perfil != PERFIL_DOCENTE && perfil != PERFIL_DISCENTE) {
        pagina_resultado(s, "Perfil invalido",
            "Use 1 (docente) ou 2 (discente).", "/cadastrar-usuario.html");
        return;
    }
    if (buscar_usuario_por_email(&sistema_atual->usuarios, email) != NULL) {
        pagina_resultado(s, "Email ja cadastrado", "Informe outro email.",
                         "/cadastrar-usuario.html");
        return;
    }
    novo = inserir_usuario(&sistema_atual->usuarios,
                           gerar_id_usuario(&sistema_atual->usuarios),
                           nome, email, senha, perfil);
    if (!novo) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/cadastrar-usuario.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    pagina_resultado(s, "Usuario cadastrado",
        "Novo usuario criado com sucesso.", "/docente.html");
}

static void post_excluir_usuario(SOCKET s, const char *req,
                                 const char *body, int cl)
{
    int id_sessao = 0, id = 0;

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || !campo_int(body, "id", &id)) {
        pagina_resultado(s, "Dados invalidos", "Informe o ID do usuario.",
                         "/excluir-usuario.html");
        return;
    }
    if (id == id_sessao) {
        pagina_resultado(s, "Operacao recusada",
            "Voce nao pode excluir o proprio login.", "/excluir-usuario.html");
        return;
    }
    if (!excluir_usuario_cascata(sistema_atual, id)) {
        pagina_resultado(s, "Usuario nao encontrado", "Confira o ID.",
                         "/excluir-usuario.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    pagina_resultado(s, "Usuario removido",
        "O usuario e os dados associados foram removidos.", "/docente.html");
}

static void post_lancar_avaliacao(SOCKET s, const char *req,
                                  const char *body, int cl)
{
    int id_sessao = 0, id_curso = 0, id_aluno = 0;
    char titulo[TAM_ATIVIDADE];
    float nota = 0.0f;
    NoAvaliacao *nova;

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_curso", &id_curso) ||
        !campo_int(body, "id_aluno", &id_aluno) ||
        !campo_form(body, "titulo", titulo, sizeof(titulo)) ||
        !campo_float(body, "nota", &nota)) {
        pagina_resultado(s, "Dados invalidos", "Preencha todos os campos.",
                         "/lancar-avaliacao.html");
        return;
    }
    if (!buscar_curso_por_id(&sistema_atual->cursos, id_curso) ||
        !buscar_usuario_por_id(&sistema_atual->usuarios, id_aluno)) {
        pagina_resultado(s, "Dados inexistentes",
            "Curso ou aluno nao encontrado.", "/lancar-avaliacao.html");
        return;
    }
    if (nota < 0.0f || nota > 10.0f) {
        pagina_resultado(s, "Nota invalida",
            "A nota deve ficar entre 0 e 10.", "/lancar-avaliacao.html");
        return;
    }
    nova = inserir_avaliacao(&sistema_atual->avaliacoes,
                             gerar_id_avaliacao(&sistema_atual->avaliacoes),
                             id_curso, id_aluno, titulo, nota);
    if (!nova) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/lancar-avaliacao.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    pagina_resultado(s, "Nota lancada", "A avaliacao foi registrada.",
                     "/docente.html");
}

static void post_forum_topico(SOCKET s, const char *req,
                              const char *body, int cl)
{
    int id_sessao = 0, id_curso = 0;
    char titulo[TAM_TITULO_TOPICO], pergunta[TAM_PERGUNTA];

    if (!sessao_cookie(req, 0, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_curso", &id_curso) ||
        !campo_form(body, "titulo", titulo, sizeof(titulo)) ||
        !campo_form(body, "pergunta", pergunta, sizeof(pergunta))) {
        pagina_resultado(s, "Dados invalidos", "Preencha todos os campos.",
                         "/forum.html");
        return;
    }
    if (!buscar_curso_por_id(&sistema_atual->cursos, id_curso)) {
        pagina_resultado(s, "Curso inexistente", "Confira o ID do curso.",
                         "/forum.html");
        return;
    }
    if (!inserir_topico(&sistema_atual->topicos,
                        gerar_id_topico(&sistema_atual->topicos),
                        id_curso, id_sessao, titulo, pergunta)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.", "/forum.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/forum.html", NULL);
}

static void post_forum_resposta(SOCKET s, const char *req,
                                const char *body, int cl)
{
    int id_sessao = 0, id_topico = 0;
    char texto[TAM_RESPOSTA];
    NoTopico *topico;

    if (!sessao_cookie(req, 0, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_topico", &id_topico) ||
        !campo_form(body, "texto", texto, sizeof(texto))) {
        pagina_resultado(s, "Dados invalidos",
            "Informe o topico e a resposta.", "/forum.html");
        return;
    }
    topico = buscar_topico_por_id(&sistema_atual->topicos, id_topico);
    if (!topico) {
        pagina_resultado(s, "Topico nao encontrado",
            "Confira o ID do topico.", "/forum.html");
        return;
    }
    if (!inserir_resposta(topico, gerar_id_resposta(&sistema_atual->topicos),
                          id_sessao, texto)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.", "/forum.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/forum.html", NULL);
}

static void post_anotacao_criar(SOCKET s, const char *req,
                                const char *body, int cl)
{
    int id_sessao = 0, id_aula = 0;
    char horario[TAM_MAX_HORARIO], texto[TAM_TEXTO_ANOTACAO];
    NoAula *aula;

    if (!sessao_cookie(req, PERFIL_DISCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_aula", &id_aula) ||
        !campo_form(body, "horario", horario, sizeof(horario)) ||
        !campo_form(body, "texto", texto, sizeof(texto))) {
        pagina_resultado(s, "Dados invalidos", "Preencha todos os campos.",
                         "/anotacoes.html");
        return;
    }
    if (!validar_horario(horario)) {
        pagina_resultado(s, "Horario invalido", "Use o formato HH:MM:SS.",
                         "/anotacoes.html");
        return;
    }
    aula = buscar_aula_por_id(&sistema_atual->cursos, id_aula);
    if (!aula) {
        pagina_resultado(s, "Aula nao encontrada", "Confira o ID da aula.",
                         "/anotacoes.html");
        return;
    }
    if (!inserir_anotacao(&aula->anotacoes,
                          gerar_id_anotacao(&aula->anotacoes),
                          id_sessao, horario_para_segundos(horario), texto)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/anotacoes.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/anotacoes.html", NULL);
}

static void post_anotacao_excluir(SOCKET s, const char *req,
                                  const char *body, int cl)
{
    int id_sessao = 0, id_aula = 0, id_anotacao = 0;
    NoAula *aula;
    NoAnotacao *anotacao;

    if (!sessao_cookie(req, PERFIL_DISCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 ||
        !campo_int(body, "id_aula", &id_aula) ||
        !campo_int(body, "id_anotacao", &id_anotacao)) {
        pagina_resultado(s, "Dados invalidos",
            "Informe a aula e a anotacao.", "/anotacoes.html");
        return;
    }
    aula = buscar_aula_por_id(&sistema_atual->cursos, id_aula);
    if (!aula) {
        pagina_resultado(s, "Aula nao encontrada", "Confira o ID da aula.",
                         "/anotacoes.html");
        return;
    }
    anotacao = buscar_anotacao_por_id(&aula->anotacoes, id_anotacao);
    if (!anotacao || anotacao->dados.id_aluno != id_sessao) {
        pagina_resultado(s, "Anotacao nao encontrada",
            "A anotacao nao pertence a voce.", "/anotacoes.html");
        return;
    }
    remover_anotacao(&aula->anotacoes, id_anotacao);
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/anotacoes.html", NULL);
}

static void post_grade_curso(SOCKET s, const char *req,
                             const char *body, int cl)
{
    int id_sessao = 0;
    char titulo[TAM_TITULO], descricao[TAM_DESCRICAO];

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_form(body, "titulo", titulo, sizeof(titulo)) ||
        !campo_form(body, "descricao", descricao, sizeof(descricao))) {
        pagina_resultado(s, "Dados invalidos",
            "Preencha titulo e descricao.", "/gerenciar-grade.html");
        return;
    }
    if (!inserir_curso(&sistema_atual->cursos,
                       gerar_id_curso(&sistema_atual->cursos),
                       titulo, descricao)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/gerenciar-grade.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/gerenciar-grade.html", NULL);
}

static void post_grade_modulo(SOCKET s, const char *req,
                              const char *body, int cl)
{
    int id_sessao = 0, id_curso = 0;
    char titulo[TAM_TITULO];
    NoCurso *curso;

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_curso", &id_curso) ||
        !campo_form(body, "titulo", titulo, sizeof(titulo))) {
        pagina_resultado(s, "Dados invalidos",
            "Informe o curso e o titulo.", "/gerenciar-grade.html");
        return;
    }
    curso = buscar_curso_por_id(&sistema_atual->cursos, id_curso);
    if (!curso) {
        pagina_resultado(s, "Curso nao encontrado", "Confira o ID do curso.",
                         "/gerenciar-grade.html");
        return;
    }
    if (!inserir_modulo(curso, gerar_id_modulo(&sistema_atual->cursos),
                        titulo)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/gerenciar-grade.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/gerenciar-grade.html", NULL);
}

static void post_grade_aula(SOCKET s, const char *req,
                            const char *body, int cl)
{
    int id_sessao = 0, id_modulo = 0, valida = 0;
    char titulo[TAM_TITULO], duracao[TAM_MAX_HORARIO];
    NoModulo *modulo;

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 || cl >= TAM_REQ ||
        !campo_int(body, "id_modulo", &id_modulo) ||
        !campo_form(body, "titulo", titulo, sizeof(titulo)) ||
        !campo_form(body, "duracao", duracao, sizeof(duracao)) ||
        !campo_int(body, "valida", &valida)) {
        pagina_resultado(s, "Dados invalidos", "Preencha todos os campos.",
                         "/gerenciar-grade.html");
        return;
    }
    if (!validar_horario(duracao)) {
        pagina_resultado(s, "Duracao invalida", "Use o formato HH:MM:SS.",
                         "/gerenciar-grade.html");
        return;
    }
    if (valida != 0 && valida != 1) {
        pagina_resultado(s, "Valor invalido",
            "Use 1 para aula ou 0 para material.", "/gerenciar-grade.html");
        return;
    }
    modulo = buscar_modulo_por_id(&sistema_atual->cursos, id_modulo);
    if (!modulo) {
        pagina_resultado(s, "Modulo nao encontrado",
            "Confira o ID do modulo.", "/gerenciar-grade.html");
        return;
    }
    if (!inserir_aula(modulo, gerar_id_aula(&sistema_atual->cursos), titulo,
                      horario_para_segundos(duracao), valida)) {
        pagina_resultado(s, "Falha", "Memoria insuficiente.",
                         "/gerenciar-grade.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/gerenciar-grade.html", NULL);
}

static void post_grade_excluir(SOCKET s, const char *req,
                               const char *body, int cl)
{
    int id_sessao = 0, id = 0, ok = 0;
    char tipo[16];

    if (!sessao_cookie(req, PERFIL_DOCENTE, &id_sessao)) {
        redirecionar(s, "/login.html", NULL);
        return;
    }
    if (cl <= 0 ||
        !campo_form(body, "tipo", tipo, sizeof(tipo)) ||
        !campo_int(body, "id", &id)) {
        pagina_resultado(s, "Dados invalidos", "Informe o tipo e o ID.",
                         "/gerenciar-grade.html");
        return;
    }
    if (strcmp(tipo, "curso") == 0)
        ok = excluir_curso_cascata(sistema_atual, id);
    else if (strcmp(tipo, "modulo") == 0)
        ok = excluir_modulo_cascata(sistema_atual, id);
    else if (strcmp(tipo, "aula") == 0)
        ok = excluir_aula_cascata(sistema_atual, id);
    else {
        pagina_resultado(s, "Tipo invalido",
            "Escolha curso, modulo ou aula.", "/gerenciar-grade.html");
        return;
    }
    if (!ok) {
        pagina_resultado(s, "Nao encontrado", "Confira o ID informado.",
                         "/gerenciar-grade.html");
        return;
    }
    salvar_sistema(sistema_atual, pasta_dados);
    redirecionar(s, "/gerenciar-grade.html", NULL);
}

static void tratar_cliente(SOCKET cliente)
{
    char req[TAM_REQ + 1];
    int recebidos = 0, n;
    char metodo[8] = "", uri[256] = "";
    char *fim_headers, *body;
    int content_length = 0;
    char *cl;
    int body_len, usuario_id;
    char email[TAM_EMAIL] = "", senha[TAM_SENHA] = "";
    NoUsuario *usuario;

    memset(req, 0, sizeof(req));
    while (recebidos < TAM_REQ) {
        n = recv(cliente, req + recebidos, TAM_REQ - recebidos, 0);
        if (n <= 0) return;
        recebidos += n;
        req[recebidos] = '\0';
        fim_headers = strstr(req, "\r\n\r\n");
        if (fim_headers) {
            cl = strstr(req, "Content-Length:");
            if (cl && cl < fim_headers) content_length = atoi(cl + 15);
            body = fim_headers + 4;
            body_len = recebidos - (int)(body - req);
            if (body_len >= content_length) break;
        }
    }

    if (sscanf(req, "%7s %255s", metodo, uri) != 2) {
        responder(cliente, 400, "Bad Request", "text/plain",
                  "Requisicao invalida.", NULL);
        return;
    }
    fim_headers = strstr(req, "\r\n\r\n");
    if (!fim_headers) {
        responder(cliente, 400, "Bad Request", "text/plain",
                  "Cabecalhos incompletos.", NULL);
        return;
    }
    body = fim_headers + 4;

    if (strcmp(metodo, "GET") == 0) {
        if (strcmp(uri, "/concluir-aula.html") == 0) {
            int id_discente = 0;
            if (!sessao_cookie(req, PERFIL_DISCENTE, &id_discente)) {
                redirecionar(cliente, "/login.html", NULL);
            } else {
                servir_arquivo(cliente, uri);
            }
        }
        else if (strcmp(uri, "/grade.html") == 0)
            pagina_grade(cliente, req);
        else if (strncmp(uri, "/aula.html?", 11) == 0)
            pagina_aula(cliente, uri, req);
        else if (strcmp(uri, "/docente.html") == 0)
            pagina_perfil(cliente, PERFIL_DOCENTE, req);
        else if (strcmp(uri, "/discente.html") == 0)
            pagina_perfil(cliente, PERFIL_DISCENTE, req);
        else if (strcmp(uri, "/progresso.html") == 0)
            pagina_progresso(cliente, req);
        else if (strcmp(uri, "/historico.html") == 0)
            pagina_historico(cliente, req);
        else if (strncmp(uri, "/ranking.html", 13) == 0)
            pagina_ranking(cliente, uri, req);
        else if (strcmp(uri, "/usuarios.html") == 0)
            pagina_usuarios(cliente, req);
        else if (strcmp(uri, "/anotacoes.html") == 0)
            pagina_anotacoes(cliente, req);
        else if (strcmp(uri, "/forum.html") == 0)
            pagina_forum(cliente, req);
        else if (strncmp(uri, "/busca.html", 11) == 0)
            pagina_busca(cliente, uri, req);
        else if (strcmp(uri, "/exportar-caderno.html") == 0)
            pagina_exportar(cliente, req);
        else if (strcmp(uri, "/gerenciar-grade.html") == 0)
            pagina_gerenciar_grade(cliente, req);
        else if (strcmp(uri, "/cadastrar-usuario.html") == 0 ||
                 strcmp(uri, "/excluir-usuario.html") == 0 ||
                 strcmp(uri, "/lancar-avaliacao.html") == 0) {
            int tmp_id = 0;
            if (!sessao_cookie(req, PERFIL_DOCENTE, &tmp_id))
                redirecionar(cliente, "/login.html", NULL);
            else
                servir_arquivo(cliente, uri);
        }
        else servir_arquivo(cliente, uri);
        return;
    }

    if (strcmp(metodo, "POST") != 0) {
        responder(cliente, 405, "Method Not Allowed", "text/plain",
                  "Metodo nao permitido.", "Allow: GET, POST\r\n");
        return;
    }

    if (strcmp(uri, "/api/auth/login") == 0) {
        char token[TOKEN_HEX + 1], cookie[256];
        usuario = NULL;
        if (content_length <= 0 || content_length >= TAM_REQ ||
            !campo_form(body, "email", email, sizeof(email)) ||
            !campo_form(body, "senha", senha, sizeof(senha))) {
            responder(cliente, 400, "Bad Request", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>Formulario invalido</h1><a href='/login.html'>Voltar</a>",
                NULL);
            return;
        }
        usuario = autenticar_usuario(&sistema_atual->usuarios, email, senha);
        if (!usuario) {
            responder(cliente, 401, "Unauthorized", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>Email ou senha incorretos</h1>"
                "<a href='/login.html'>Tentar novamente</a>", NULL);
            return;
        }
        if (!criar_sessao(usuario->dados.id, usuario->dados.perfil, token)) {
            responder(cliente, 503, "Service Unavailable", "text/plain",
                      "Limite de sessoes atingido.", NULL);
            return;
        }
        sprintf(cookie, "Set-Cookie: EADSESSID=%s; Path=/; HttpOnly; SameSite=Lax\r\n",
                token);
        redirecionar(cliente,
            usuario->dados.perfil == PERFIL_DOCENTE ?
            "/docente.html" : "/discente.html", cookie);
        return;
    }

    if (strcmp(uri, "/api/aulas/concluir") == 0) {
        int id_discente = 0;
        char id_texto[32] = "";
        char *fim_numero;
        long id_longo;
        NoUsuario *discente;
        NoAula *aula;

        if (!sessao_cookie(req, PERFIL_DISCENTE, &id_discente)) {
            redirecionar(cliente, "/login.html", NULL);
            return;
        }

        if (content_length <= 0 || content_length >= TAM_REQ ||
            !campo_form(body, "id_aula", id_texto, sizeof(id_texto)) ||
            id_texto[0] == '\0') {
            responder(cliente, 400, "Bad Request", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>ID da aula invalido</h1>"
                "<a href='/concluir-aula.html'>Tentar novamente</a>", NULL);
            return;
        }

        id_longo = strtol(id_texto, &fim_numero, 10);
        if (*fim_numero != '\0' || id_longo <= 0 || id_longo > 2147483647L) {
            responder(cliente, 400, "Bad Request", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>Informe um ID de aula valido.</h1>"
                "<a href='/concluir-aula.html'>Voltar</a>", NULL);
            return;
        }

        discente = buscar_usuario_por_id(&sistema_atual->usuarios,
                                         id_discente);
        aula = buscar_aula_por_id(&sistema_atual->cursos, (int)id_longo);

        if (!discente || !aula) {
            responder(cliente, 404, "Not Found", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>Aula nao encontrada.</h1>"
                "<a href='/concluir-aula.html'>Tentar novamente</a>", NULL);
            return;
        }

        if (marcar_aula_concluida(&discente->dados.concluidas,
                                  (int)id_longo)) {
            if (!salvar_sistema(sistema_atual, pasta_dados)) {
                /* Reverte a alteracao em memoria se a persistencia falhar. */
                remover_aula_concluida(&discente->dados.concluidas,
                                       (int)id_longo);
                responder(cliente, 500, "Internal Server Error", "text/html",
                    "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                    "<h1>Falha ao salvar a conclusao da aula.</h1>"
                    "<a href='/concluir-aula.html'>Tentar novamente</a>", NULL);
                return;
            }
            responder(cliente, 200, "OK", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<title>Aula concluida</title><body>"
                "<h1>Aula marcada como concluida.</h1>"
                "<p><a href='/grade.html'>Voltar para a grade</a></p>"
                "<p><a href='/discente.html'>Menu discente</a></p>"
                "</body></html>", NULL);
        } else {
            responder(cliente, 200, "OK", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<title>Aula ja concluida</title><body>"
                "<h1>Essa aula ja estava concluida.</h1>"
                "<p><a href='/grade.html'>Voltar para a grade</a></p>"
                "<p><a href='/discente.html'>Menu discente</a></p>"
                "</body></html>", NULL);
        }
        return;
    }

    if (strcmp(uri, "/api/auth/logout") == 0 ||
        strcmp(uri, "/api/sair") == 0) {
        const char *p = strstr(req, "EADSESSID=");
        char token[TOKEN_HEX + 1] = "";
        int i;
        if (p) {
            p += 10;
            for (i = 0; i < TOKEN_HEX && p[i] && p[i] != ';' &&
                        p[i] != '\r' && p[i] != '\n'; ++i)
                token[i] = p[i];
            token[i] = '\0';
            for (i = 0; i < MAX_SESSOES; ++i) {
                if (sessoes[i].ativa &&
                    strcmp(sessoes[i].token, token) == 0)
                    memset(&sessoes[i], 0, sizeof(sessoes[i]));
            }
        }
        if (strcmp(uri, "/api/sair") == 0) {
            if (!salvar_sistema(sistema_atual, pasta_dados)) {
                responder(cliente, 500, "Internal Server Error", "text/plain",
                          "Nao foi possivel salvar os dados.", NULL);
                return;
            }
            redirecionar(cliente, "/index.html",
                "Set-Cookie: EADSESSID=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0\r\n");
        } else {
            redirecionar(cliente, "/index.html",
                "Set-Cookie: EADSESSID=; Path=/; HttpOnly; SameSite=Lax; Max-Age=0\r\n");
        }
        return;
    }

    if (strcmp(uri, "/api/usuarios/cadastrar") == 0) {
        post_cadastrar_usuario(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/usuarios/excluir") == 0) {
        post_excluir_usuario(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/avaliacoes/lancar") == 0) {
        post_lancar_avaliacao(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/forum/topico") == 0) {
        post_forum_topico(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/forum/resposta") == 0) {
        post_forum_resposta(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/anotacoes/criar") == 0) {
        post_anotacao_criar(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/anotacoes/excluir") == 0) {
        post_anotacao_excluir(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/grade/curso") == 0) {
        post_grade_curso(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/grade/modulo") == 0) {
        post_grade_modulo(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/grade/aula") == 0) {
        post_grade_aula(cliente, req, body, content_length);
        return;
    }
    if (strcmp(uri, "/api/grade/excluir") == 0) {
        post_grade_excluir(cliente, req, body, content_length);
        return;
    }

    /* Rotas de formulario desconhecidas nao sao aceitas. */
    usuario_id = 0;
    (void)usuario_id;
    responder(cliente, 404, "Not Found", "text/plain",
              "Rota nao encontrada.", NULL);
}

int iniciar_servidor_web(Sistema *sistema, const char *web_dir,
                         const char *data_dir, unsigned short porta)
{
    WSADATA wsa;
    SOCKET servidor;
    struct sockaddr_in endereco;
    int opt = 1;

    if (!sistema || !web_dir || !data_dir) return 0;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        fprintf(stderr, "Falha ao inicializar Winsock.\n");
        return 0;
    }

    sistema_atual = sistema;
    pasta_frontend = web_dir;
    pasta_dados = data_dir;

    servidor = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (servidor == INVALID_SOCKET) {
        fprintf(stderr, "Falha ao criar socket.\n");
        WSACleanup();
        return 0;
    }
    setsockopt(servidor, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt,
               sizeof(opt));
    memset(&endereco, 0, sizeof(endereco));
    endereco.sin_family = AF_INET;
    endereco.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    endereco.sin_port = htons(porta);

    if (bind(servidor, (struct sockaddr *)&endereco, sizeof(endereco)) ==
        SOCKET_ERROR || listen(servidor, 8) == SOCKET_ERROR) {
        fprintf(stderr, "Nao foi possivel abrir a porta %u.\n", porta);
        closesocket(servidor);
        WSACleanup();
        return 0;
    }

    for (;;) {
        SOCKET cliente = accept(servidor, NULL, NULL);
        if (cliente == INVALID_SOCKET) continue;
        tratar_cliente(cliente);
        shutdown(cliente, SD_SEND);
        closesocket(cliente);
    }

    closesocket(servidor);
    WSACleanup();
    return 1;
}
