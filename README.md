# Plataforma EaD — AED1

Sistema acadêmico de ensino a distância em **C (C99)** para o projeto de **Algoritmos e Estruturas de Dados 1**. Interface de terminal, perfis de **docente** e **discente**, com toda a modelagem baseada em **TADs, ponteiros, alocação dinâmica e listas encadeadas** — sem contêineres de alto nível.

## Regra de progresso

O progresso é calculado pelas **aulas válidas concluídas**, conforme a regra original. Materiais complementares não entram no cálculo. O percentual, por módulo e no curso completo, é:

`aulas válidas concluídas ÷ total de aulas válidas`

## Perfis

- **Docente:** gerencia cursos, módulos, aulas, usuários, avaliações e participa do fórum.
- **Discente:** acessa aulas, conclui aulas válidas, cria anotações, acompanha o progresso, exporta o caderno, consulta o ranking e participa do fórum.

## Requisitos funcionais

**RF01 — Gestão de Estrutura Curricular por Perfil Docente**
Cadastro, edição e exclusão em cascata de Cursos, Módulos e Aulas (diferenciando aulas válidas de materiais complementares), restrito a usuários com perfil docente. Modelado por listas simplesmente encadeadas aninhadas em três níveis com nós descritores, onde cada Curso aponta para sua lista de Módulos e cada Módulo para sua lista de Aulas. Encadeamento no fim em O(1) via ponteiro de cauda após localizar o nó pai em O(C + M), e remoção em cascata com liberação recursiva de memória em O(M + A).

**RF02 — Gestão de Anotações Indexadas por Timestamp**
Criação, edição, listagem e remoção de anotações pessoais vinculadas a um segundo específico da aula (convertendo HH:MM:SS para inteiro em segundos) e ao identificador do aluno. Implementado como uma lista simplesmente encadeada ordenada crescentemente pelo tempo dentro de cada aula. Inserção ordenada, busca e remoção em O(n), e listagem cronológica em O(n), onde n é o total de anotações da aula.

**RF03 — Cálculo de Progresso Acadêmico por Módulo e Curso**
Apuração do percentual individual de conclusão do aluno por módulo e no curso completo, contabilizando apenas aulas válidas e ignorando materiais complementares. Modelado por uma lista simplesmente encadeada de identificadores de aulas concluídas vinculada a cada discente, cruzada com a lista de aulas do módulo. Travessia sequencial em O(k × c), onde k é o total de conteúdos do módulo e c é o total de aulas concluídas pelo estudante.

**RF04 — Exportação de Caderno de Estudos Estruturado**
Geração de arquivo externo legível (`caderno_aluno_<id>.md`) reunindo todas as anotações de um aluno agrupadas hierarquicamente por Curso, Módulo e Aula, com timestamps formatados em `[HH:MM:SS]`. Realiza percurso completo nas listas encadeadas aninhadas filtrando pelo identificador do discente. Execução em tempo linear O(C + M + A + N), visitando uma única vez cada curso (C), módulo (M), aula (A) e anotação (N) em memória.

**RF05 — Gestão de Avaliações e Ranking de Desempenho**
Registro de atividades avaliativas pelo docente, lançamento de notas e exibição da classificação ordenada da turma. Utiliza uma lista simplesmente encadeada de registros avaliativos mantida ordenada decrescentemente por nota na inserção. Inserção ordenada em O(p) e exibição direta do ranking em O(p) sem estruturas auxiliares de ordenação, sendo p o total de registros avaliativos.

**RF06 — Fórum Colaborativo de Dúvidas e Respostas**
Publicação de perguntas por discentes e inserção de respostas sequenciais por docentes ou colegas em cada tópico. Estruturado como uma lista simplesmente encadeada principal de tópicos com nó descritor, onde cada tópico aponta para o descritor de uma sublista simplesmente encadeada de respostas em ordem cronológica. Inserção de novo tópico no fim em O(1) e inserção de resposta no fim em O(1) após localizar o tópico em O(t), sendo t o total de tópicos.

**RF07 — Histórico de Acessos Recentes do Discente**
Registro das últimas 5 aulas acessadas pelo aluno na sessão para retomada rápida dos estudos. Implementado como uma lista duplamente encadeada limitada a 5 posições (`MAX_HISTORICO = 5`) por estudante com nó descritor. Inserção na cabeça em O(1) e remoção do registro mais antigo na cauda em O(1) real, garantida pelo ponteiro `fim->anterior`.

**RF08 — Busca Linear Filtrada de Conteúdos e Anotações**
Localização de aulas por código identificador exato ou pesquisa de anotações do estudante por palavra-chave no texto. Utiliza varredura sequencial direta nas listas encadeadas de aulas e anotações com comparação de inteiros ou substrings (`strstr`). Custo linear O(C + M + A + N) no pior caso até encontrar a correspondência ou percorrer toda a estrutura.

## Requisitos não funcionais

**RNF01 — Persistência Contínua em Disco e Reconstrução de Ponteiros**
Gravação integral de todas as listas encadeadas em 9 arquivos de texto estruturados por delimitador (`|`), salvando apenas identificadores numéricos e dados primitivos, sem gravar endereços de memória RAM. Na abertura, os arquivos são lidos em ordem hierárquica e todos os encadeamentos de ponteiros e descritores são reconstruídos dinamicamente.

**RNF02 — Encapsulamento Estrito de TADs**
Separação entre definição de structs e assinaturas em `include/*.h`, implementação das operações de ponteiros em `src/*.c` e interface em `src/main.c`. Nenhuma função interna de manipulação de lista executa leitura de teclado (`scanf`, `fgets`) ou impressão em tela (`printf`).

**RNF03 — Integridade e Saneamento de Memória Dinâmica**
Verificação obrigatória de retorno nulo (`NULL`) após cada alocação dinâmica (`malloc`) e liberação explícita de memória (`free`) nas exclusões em cascata e em `liberar_sistema()` ao encerrar, evitando vazamentos.

**RNF04 — Segregação de Perfis e Controle de Acesso**
Identificação obrigatória do usuário na entrada, diferenciando Docente (`perfil = 1`) e Discente (`perfil = 2`), bloqueando operações administrativas (cadastro/exclusão de cursos, módulos, aulas, usuários e lançamento de notas) para contas de aluno.

**RNF05 — Validação Defensiva de Entradas e Compatibilidade**
Leitura de textos em `utils.c` e `persistencia.c` com `fgets` e `strcspn(linha, "\r\n")` para compatibilidade CRLF/LF, descarte de resíduos de buffer, substituição automática do caractere delimitador `|` por `-` e validação do formato temporal `HH:MM:SS`.

## Estruturas encadeadas

| Estrutura | Implementação |
|---|---|
| Usuários | Lista simplesmente encadeada |
| Cursos | Lista simplesmente encadeada |
| Módulos dentro de cursos | Lista simplesmente encadeada aninhada |
| Aulas dentro de módulos | Lista simplesmente encadeada aninhada |
| Anotações dentro de aulas | Lista simplesmente encadeada ordenada por timestamp |
| Aulas concluídas por usuário | Lista simplesmente encadeada |
| Histórico recente | Lista duplamente encadeada limitada a 5 elementos |
| Avaliações | Lista simplesmente encadeada ordenada por nota decrescente |
| Tópicos do fórum | Lista simplesmente encadeada |
| Respostas de cada tópico | Lista simplesmente encadeada aninhada |

Hierarquia curricular em memória:

```text
ListaCursos
└── NoCurso
    └── ListaModulos
        └── NoModulo
            └── ListaAulas
                └── NoAula
                    └── ListaAnotacoes
```

Os descritores armazenam `inicio`, `fim` e `tamanho` quando aplicável.

## Persistência

Os dados ficam em `data/` e são gravados sem endereços de memória, reconstruindo os ponteiros na inicialização. Os nove arquivos são:

| Arquivo | Conteúdo |
|---|---|
| `usuarios.txt` | id, nome, email, senha e perfil |
| `cursos.txt` | id, título e descrição do curso |
| `modulos.txt` | id do curso, id e título do módulo |
| `aulas.txt` | id do módulo, id, título, duração e validade |
| `anotacoes.txt` | aula, anotação, aluno, timestamp e texto |
| `concluidas.txt` | usuário e aula concluída |
| `avaliacoes.txt` | avaliação, curso, aluno, atividade e nota |
| `topicos.txt` | tópico, curso, autor, título e pergunta |
| `respostas.txt` | tópico, resposta, autor e texto |

Formato geral: `campo1|campo2|campo3|campo4`.

## Compilação

A partir da raiz do projeto, compile **apenas o terminal** (sem os arquivos `web_*`):

```bash
gcc -Wall -Wextra -std=c99 -pedantic -g src/main.c src/anotacao.c src/avaliacao.c src/curso.c src/forum.c src/persistencia.c src/usuario.c src/utils.c -Iinclude -o sistema
```

No Windows, o executável gerado pode ser chamado de `sistema.exe`.

## Execução

Execute a partir da raiz do projeto para que o diretório `data/` seja encontrado:

```bash
./sistema
```

No Windows:

```powershell
.\sistema.exe
```

O caderno exportado é criado na pasta de onde o programa for executado.

## Versão web

Há também uma versão web (backend em C com Winsock + CryptoAPI e páginas HTML em `frontend/`). Ela usa uma entrada separada (`src/web_main.c` + `src/web_server.c`) e **não deve ser compilada junto com `src/main.c`**. O passo a passo de compilação, execução em `http://127.0.0.1:8081` e limitações está em [`README_EXECUCAO_WEB.md`](README_EXECUCAO_WEB.md).

## Estrutura do projeto

```text
PlataformaEAD-SoftwareAED1/
├── include/      # contratos das TADs e constantes compartilhadas
├── src/          # implementações C99 (main.c = terminal; web_main.c/web_server.c = web)
├── frontend/     # páginas HTML da versão web
├── data/         # 9 arquivos texto de persistência
├── README.md
├── README_EXECUCAO_WEB.md
└── RELATORIO_FINAL.md
```

## Credenciais de demonstração

| Perfil | Email | Senha |
|---|---|---|
| Docente | `prof@ufg.br` | `123` |
| Discente | `aluno1@ufg.br` | `123` |
| Discente | `aluno2@ufg.br` | `123` |
| Discente | `aluno3@ufg.br` | `123` |

## Integrantes

- Erick Luiz dos Santos - 202604071
- Luiz Pedro Pereira Mendes Saraiva - 202605512
- Luis Henrique Oliveira de Jesus - 202603247
- Isabella Rodrigues Mendonça Dias - 202501289
