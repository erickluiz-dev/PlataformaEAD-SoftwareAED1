#include "persistencia.h"
#include "web_server.h"

#include <stdio.h>
#include <stdlib.h>

#define PASTA_DADOS "data"
#define PASTA_FRONTEND "frontend"
#define PORTA_WEB 8080

int main(void)
{
    Sistema sistema;

    if (!carregar_sistema(&sistema, PASTA_DADOS)) {
        fprintf(stderr, "Nao foi possivel carregar os dados da pasta '%s'.\n",
                PASTA_DADOS);
        return EXIT_FAILURE;
    }

    printf("Plataforma EaD carregada.\n");
    printf("Acesse: http://localhost:%d\n", PORTA_WEB);
    printf("Pressione Ctrl+C para encerrar o servidor.\n");

    if (!iniciar_servidor_web(&sistema, PASTA_FRONTEND,
                              PASTA_DADOS, PORTA_WEB)) {
        liberar_sistema(&sistema);
        return EXIT_FAILURE;
    }

    liberar_sistema(&sistema);
    return EXIT_SUCCESS;
}
