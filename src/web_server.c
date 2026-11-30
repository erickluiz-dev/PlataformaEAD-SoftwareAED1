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
    int tam = (int)strlen(corpo);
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
    enviar_tudo(s, corpo, tam);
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

    if (strcmp(uri, "/") == 0) nome = "/index.html";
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
        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
        "Content-Length: %ld\r\nCache-Control: no-store\r\n"
        "Connection: close\r\n\r\n", tamanho);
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
        "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
        "<title>Grade curricular - Plataforma EaD</title><body>"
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
            id_texto[0] == '\\0') {
            responder(cliente, 400, "Bad Request", "text/html",
                "<!doctype html><html lang='pt-BR'><meta charset='utf-8'>"
                "<h1>ID da aula invalido</h1>"
                "<a href='/concluir-aula.html'>Tentar novamente</a>", NULL);
            return;
        }

        id_longo = strtol(id_texto, &fim_numero, 10);
        if (*fim_numero != '\\0' || id_longo <= 0 || id_longo > 2147483647L) {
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
