#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include "persistencia.h"

/* Inicia servidor HTTP local para servir frontend/ e receber formularios. */
int iniciar_servidor_web(Sistema *sistema, const char *pasta_web,
                         const char *pasta_dados, unsigned short porta);

#endif
