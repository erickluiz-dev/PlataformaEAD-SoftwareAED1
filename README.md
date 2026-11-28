# Plataforma EaD - AED1

Sistema de gerenciamento acadêmico executado em terminal, desenvolvido em **C99** como projeto da disciplina **Algoritmos e Estruturas de Dados 1**, do curso de Bacharelado em Engenharia de Software do Instituto de Informática da Universidade Federal de Goiás.

O projeto modela uma plataforma de ensino a distância com perfis de **docente** e **discente**, mantendo grades curriculares, avaliações, anotações, progresso, fórum, histórico recente e persistência em arquivos de texto. A implementação prioriza Tipos Abstratos de Dados (TADs), ponteiros e listas encadeadas dinâmicas, sem o uso de estruturas contêineres de alto nível.

## Escopo acadêmico

- Disciplina: Algoritmos e Estruturas de Dados 1
- Docente: Prof. Edmundo Sérgio Spoto
- Linguagem: C, padrão C99
- Interface: terminal
- Compiladores alvo: GCC/MinGW
- Persistência: arquivos texto com delimitador `|`

## Visão geral

A plataforma separa as operações por perfil:

- **Docente:** gerencia cursos, módulos, aulas, usuários, avaliações e participa do fórum.
- **Discente:** acessa aulas, marca conteúdos como concluídos, cria anotações, acompanha o progresso, exporta um caderno, consulta o ranking e participa do fórum.

O sistema é carregado a partir da pasta `data/` na inicialização e salva as alterações em disco. Ao encerrar, libera a memória dinâmica utilizada pelas estruturas encadeadas.

## Funcionalidades

### Docente

- Gerenciar cursos: cadastrar, listar, editar e excluir.
- Gerenciar módulos: cadastrar, listar por meio da grade, editar e excluir.
- Gerenciar aulas:
  - definir título e duração em segundos;
  - diferenciar aula válida de material complementar.
- Cadastrar usuários docentes ou discentes.
- Excluir usuários com remoção das referências associadas.
- Lançar avaliações vinculadas a curso e aluno.
- Consultar o ranking da turma.
- Criar tópicos e respostas no fórum.
- Listar todos os usuários cadastrados.

### Discente

- Autenticar-se pelo email e pela senha.
- Consultar a grade curricular completa.
- Registrar o acesso a aulas.
- Marcar aulas válidas como concluídas.
- Criar, editar, listar e remover anotações próprias.
- Converter timestamps de `HH:MM:SS` para segundos e organizá-los cronologicamente.
- Consultar o progresso global e o progresso por módulo e curso.
- Exportar o caderno de estudos em Markdown.
- Consultar o ranking de desempenho.
- Criar tópicos e responder dúvidas no fórum.
- Buscar aulas por ID ou palavra-chave no título.
- Buscar palavras nas próprias anotações.
- Consultar o histórico recente das últimas aulas acessadas.

## Dados pré-cadastrados

Os registros distribuídos na pasta `data/` representam um ambiente pronto para demonstração.

### Credenciais atuais

| Perfil | Email | Senha |
|---|---|---|
| Docente | `prof@ufg.br` | `123` |
| Discente | `aluno1@ufg.br` | `123` |
| Discente | `aluno2@ufg.br` | `123` |
| Discente | `aluno3@ufg.br` | `123` |

O arquivo atual de usuários contém um docente e três discentes.

### Massa de dados atual

Os arquivos atuais carregam:

| Conteúdo | Quantidade |
|---|---:|
| Cursos | 2 |
| Módulos | 4 |
| Conteúdos/aulas | 10 |
| Aulas válidas | 8 |
| Materiais complementares | 2 |
| Discentes cadastrados | 3 |
| Anotações | 9 |
| Aulas concluídas registradas | 5 |
| Avaliações | 5 |
| Tópicos no fórum | 3 |
| Respostas no fórum | 4 |

Os cursos são:

1. Algoritmos e Estruturas de Dados 1
2. Banco de Dados Relacionais

O aluno `aluno1@ufg.br` possui 5 das 7 aulas válidas registradas como concluídas (71,4%). Os discentes `aluno2@ufg.br` e `aluno3@ufg.br` não possuem aulas concluídas pré-cadastradas.

> Observação: a massa descrita neste README foi extraída dos arquivos atuais em `data/` e pode diferir de uma versão anterior do relatório acadêmico. Em caso de divergência, prevalece a implementação.

## Estrutura dos dados

Os dados em memória são organizados em uma hierarquia encadeada:

```text
ListaCursos
└── NoCurso
    └── ListaModulos
        └── NoModulo
            └── ListaAulas
                └── NoAula
                    └── ListaAnotacoes
```

Também existem:

- `ListaUsuarios`, com sublistas de aulas concluídas e histórico recente por usuário;
- `ListaAvaliacoes`, mantida ordenada por nota decrescente;
- `ListaTopicos`, com uma sublista encadeada de respostas por tópico.

Todos os descritores principais armazenam `inicio`, `fim` e `tamanho`, quando aplicável.

## Tipos abstratos e estruturas encadeadas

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

### Complexidades principais

- Inserção no fim de cursos, módulos, aulas, usuários e respostas: utilização de ponteiro de fim, com operação em tempo médio constante na estrutura diretamente localizada.
- Inserção de anotação por timestamp: busca da posição e encadeamento em `O(n)`.
- Histórico recente: inserção na cabeça e remoção da cauda em `O(1)`; máximo de cinco elementos.
- Busca linear de aulas e anotações: `O(n)` no pior caso.
- Progresso por módulo ou curso: percurso sequencial das aulas válidas e das aulas concluídas.
- Ranking de avaliações: a lista já é mantida ordenada por nota na inserção; a leitura da classificação é direta em `O(p)`.
- Exportação do caderno: percorrimento da hierarquia curricular e das anotações em `O(C + M + A + N)`.

## Persistência

Os dados ficam em `data/` e são gravados sem armazenar endereços de memória. Os nove arquivos são:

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

Formato geral:

```text
campo1|campo2|campo3|campo4
```

Na inicialização, os arquivos são lidos na ordem hierárquica para reconstruir cursos, módulos, aulas, anotações, conclusões, avaliações e fórum em memória.

O histórico de aulas acessadas é uma estrutura da sessão atual e não possui coluna ou arquivo específico na implementação atual de persistência.

## Exportação do caderno

Na opção de exportação do menu discente, o programa gera um arquivo chamado:

```text
caderno_aluno_<id>.md
```

O arquivo é criado no diretório de execução e agrupa as anotações pelo curso, módulo e aula. Os timestamps são exibidos no formato `[HH:MM:SS]`.

Exemplo de estrutura:

```markdown
# Caderno de estudos - aluno 2

## Algoritmos e Estruturas de Dados 1 > Introducao e complexidade > Visao geral da disciplina

- [00:00:45] Revisar definicao de algoritmo antes da prova
- [00:05:20] Complexidade O(1) aparece na insercao no fim do descritor
```

## Estrutura do projeto

```text
PlataformaEAD-SoftwareAED1/
├── include/
│   ├── anotacao.h
│   ├── avaliacao.h
│   ├── curso.h
│   ├── forum.h
│   ├── persistencia.h
│   ├── usuario.h
│   └── utils.h
├── src/
│   ├── anotacao.c
│   ├── avaliacao.c
│   ├── curso.c
│   ├── forum.c
│   ├── main.c
│   ├── persistencia.c
│   ├── usuario.c
│   └── utils.c
├── data/
│   ├── usuarios.txt
│   ├── cursos.txt
│   ├── modulos.txt
│   ├── aulas.txt
│   ├── anotacoes.txt
│   ├── concluidas.txt
│   ├── avaliacoes.txt
│   ├── topicos.txt
│   └── respostas.txt
├── sistema.exe
├── README.md
└── RELATORIO_FINAL.md
```

### Responsabilidade dos módulos

| Arquivo | Responsabilidade |
|---|---|
| `main.c` | Interface textual, login, menus e chamadas às operações |
| `usuario.c` | Usuários, autenticação, aulas concluídas e histórico |
| `curso.c` | Cursos, módulos, aulas e cálculo de progresso |
| `anotacao.c` | CRUD e ordenação das anotações |
| `avaliacao.c` | Avaliações e ranking por nota |
| `forum.c` | Tópicos e respostas |
| `persistencia.c` | Carga, gravação, exclusões em cascata e exportação |
| `utils.c` | Leituras defensivas e conversão de horários |
| `*.h` | Contratos das TADs e constantes compartilhadas |

## Regras e validações

- Operações administrativas são mostradas apenas no perfil docente.
- O login exige um email e uma senha cadastrados.
- Um usuário não pode criar, editar ou remover uma anotação de outro aluno.
- Os IDs são gerados pelo maior ID utilizado na coleção correspondente.
- A exclusão de curso, módulo, aula ou usuário tenta remover referências dependentes.
- O caractere `|` é substituído por `-` nos textos para não quebrar o formato dos arquivos.
- Leituras de texto usam `fgets` e removem `\r` e `\n` antes do processamento.
- Timestamps são validados no formato `HH:MM:SS`.
- Cada alocação dinâmica deve ser verificada contra `NULL`.
- Ao finalizar, `liberar_sistema()` percorre e libera todas as estruturas.

## Compilação

Na raiz do projeto:

```bash
gcc -Wall -Wextra -std=c99 -pedantic -g src/*.c -Iinclude -o sistema
```

No Windows, o executável gerado pode ser chamado de `sistema.exe`:

```powershell
gcc -Wall -Wextra -std=c99 -pedantic -g src/*.c -Iinclude -o sistema.exe
```

## Execução

Execute a partir da raiz do projeto para que o diretório `data/` seja encontrado:

```bash
./sistema
```

No Windows:

```powershell
.\sistema.exe
```

O caderno exportado será criado na mesma pasta de onde o programa for executado.

## Integrantes

- Erick Luiz dos Santos - 202604071
- Luiz Pedro Pereira Mendes Saraiva - 202605512
- Luis Henrique Oliveira de Jesus - 202603247
- Isabella Rodrigues Mendonça Dias - 202501289
