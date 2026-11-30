Plataforma EaD — Versão Web
Este documento explica como compilar, iniciar e testar o servidor web da Plataforma EaD no Windows utilizando GCC/MinGW e PowerShell.

A versão web utiliza:
- Backend em C.
- HTML5 para as páginas.
- Winsock para comunicação HTTP.
- Windows CryptoAPI (wincrypt.h) para gerar tokens de sessão.
- Arquivos TXT existentes na pasta data/ para persistência.
Não é necessário Java, JavaScript, Node.js, CivetWeb ou outro servidor HTTP externo.
1. Estrutura necessária
Execute os comandos sempre a partir da pasta raiz do projeto, onde estão src/, include/, frontend/ e data/.
PlataformaEAD-SoftwareAED1/
├── data/
│   ├── anotacoes.txt
│   ├── aulas.txt
│   ├── avaliacoes.txt
│   ├── concluidas.txt
│   ├── cursos.txt
│   ├── modulos.txt
│   ├── respostas.txt
│   ├── topicos.txt
│   └── usuarios.txt
├── frontend/
│   ├── index.html
│   ├── login.html
│   ├── discente.html
│   ├── docente.html
│   └── demais páginas HTML
├── include/
│   └── web_server.h
└── src/
    ├── main.c
    ├── web_main.c
    ├── web_server.c
    ├── anotacao.c
    ├── avaliacao.c
    ├── curso.c
    ├── forum.c
    ├── persistencia.c
    ├── usuario.c
    └── utils.c
src/main.c é a entrada original do programa de terminal. A versão web possui uma entrada separada em src/web_main.c. Não compile os dois arquivos main no mesmo executável.
2. Pré-requisitos
No Windows, tenha instalado:
1. GCC/MinGW compatível com Windows.
2. PowerShell.
3. Headers e bibliotecas do Windows SDK/MinGW necessários para Winsock e CryptoAPI.
O compilador precisa encontrar:
- winsock2.h
- ws2tcpip.h
- windows.h
- wincrypt.h
E as bibliotecas de link:
- ws2_32
- advapi32
Confira se o GCC está disponível:
gcc --version
Se o comando não for reconhecido, instale/configure um MinGW-w64 e adicione a pasta bin do compilador ao PATH.
Observação: distribuições antigas do MinGW podem não incluir todos os headers ou bibliotecas necessários. Se aparecer erro relacionado a wincrypt.h, CryptGenRandom, -ladvapi32 ou Winsock, será necessário atualizar ou corrigir a instalação do toolchain. O projeto não depende de CivetWeb.

3. Abrir a pasta correta
Abra o PowerShell e navegue até a raiz do projeto. Ajuste o caminho se a pasta estiver em outro local:
cd "C:\Users\Pc-2021\Desktop\Trabalho Edmundo\PlataformaEAD-SoftwareAED1"
Confirme que está na pasta correta:
Test-Path .\src\web_main.c
Test-Path .\src\web_server.c
Test-Path .\include\web_server.h
Test-Path .\frontend\index.html
Test-Path .\data\usuarios.txt
Todos os comandos devem retornar True.
4. Compilar a versão web
Execute o bloco inteiro no PowerShell:
gcc -std=c99 -Wall -Wextra -Iinclude `
  src/web_main.c src/web_server.c `
  src/anotacao.c src/avaliacao.c src/curso.c src/forum.c `
  src/persistencia.c src/usuario.c src/utils.c `
  -ladvapi32 -lws2_32 `
  -o plataforma_ead_web.exe
Importante:
- No PowerShell, a continuação de linha é feita com crase: `.
- Não use barra invertida \ para continuar linhas.
- Não deixe espaços depois da crase.
- Execute o comando a partir da raiz do projeto.
- Não inclua src/main.c nessa compilação, pois ele contém o main() do terminal.
- O executável gerado será plataforma_ead_web.exe.
Confirmar que o executável foi criado
Test-Path .\plataforma_ead_web.exe
O resultado esperado é True.

Se a compilação apresentar erros, não tente iniciar um executável antigo. Corrija os erros e compile novamente.
5. Iniciar o servidor web
Ainda na raiz do projeto, execute:
.\plataforma_ead_web.exe
O programa carrega os dados da pasta data/ e inicia o servidor em 127.0.0.1, na porta 8081.

A mensagem esperada é semelhante a:
Plataforma EaD carregada.
Acesse: http://127.0.0.1:8081
Pressione Ctrl+C para encerrar o servidor.
Mantenha essa janela do PowerShell aberta enquanto utilizar a aplicação. Para encerrar o servidor, pressione Ctrl+C.
6. Acessar pelo navegador
Abra:

http://127.0.0.1:8081

O servidor disponibiliza os arquivos HTML a partir da pasta frontend/.

Fluxo inicial:
1. Abrir o menu inicial.
2. Selecionar Login.
3. Informar email e senha.
4. O backend valida as credenciais pela função original autenticar_usuario().
5. O servidor cria a sessão e redireciona para o menu correspondente ao perfil.
Use as credenciais de demonstração documentadas no README.md do projeto. Não utilize credenciais fictícias.
7. Endereço de acesso e acesso em rede
O servidor escuta em 127.0.0.1 (loopback), na porta 8081. O endereço correto de acesso é:

http://127.0.0.1:8081

Esse endereço é acessível no computador que executa o servidor. Para permitir acesso a partir de outros dispositivos da rede, altere o bind em src/web_server.c de INADDR_LOOPBACK para INADDR_ANY (0.0.0.0), libere a porta 8081 no firewall e acesse pelo IP da máquina na rede (ex.: http://192.168.0.10:8081). Faça isso apenas com as devidas proteções de segurança.
8. Executar a versão de terminal
A versão de terminal continua separada e utiliza src/main.c.

Para compilar o executável de terminal, use a configuração original do projeto. Não inclua src/web_main.c nem src/web_server.c na compilação do terminal, pois eles pertencem à entrada web.

Não execute simultaneamente processos que possam gravar nos mesmos arquivos TXT. A versão web e a versão de terminal compartilham a pasta data/, mas esta implementação não possui bloqueio ou sincronização entre processos.
9. Problemas comuns
gcc não é reconhecido
O GCC não está instalado ou sua pasta bin não está no PATH. Verifique com:
gcc --version
winsock2.h ou wincrypt.h não encontrado
A instalação do MinGW não possui os headers necessários. Utilize uma distribuição MinGW-w64 compatível com as APIs do Windows.
cannot find -lws2_32 ou cannot find -ladvapi32
O linker não encontrou as bibliotecas do Windows. Verifique a instalação/toolchain e a arquitetura utilizada.
plataforma_ead_web.exe não é reconhecido
O executável não foi criado ou o terminal está em outra pasta. Primeiro confira:
Test-Path .\plataforma_ead_web.exe
A página não abre
Verifique:
- Se o servidor continua em execução.
- Se a URL é http://127.0.0.1:8081.
- Se a porta 8081 já está sendo utilizada.
- Se o processo foi iniciado a partir da raiz do projeto.
- Se as pastas frontend/ e data/ estão presentes.
A página retorna 404
Confira se o arquivo solicitado existe dentro de frontend/ e se o nome/caminho da URL corresponde ao arquivo.
10. Limitações e cuidados de segurança
Esta versão do servidor é uma implementação inicial para desenvolvimento local, não uma implantação pronta para produção.

Limitações atuais:
- Servidor sequencial: atende uma conexão por vez.
- Sessões armazenadas em memória: são perdidas quando o processo termina.
- Comunicação HTTP sem TLS.
- Parser HTTP simplificado, destinado aos formulários pequenos utilizados pela aplicação.
- A autenticação original e o armazenamento de senhas não foram migrados nesta etapa.
- Não há sincronização entre duas instâncias que manipulem os mesmos arquivos TXT.
- Nem todas as páginas do menu possuem operações de backend implementadas; consulte o estado real das rotas e funcionalidades no código.
Não exponha o servidor diretamente à internet. Antes de qualquer implantação pública, implemente HTTPS, hash seguro de senhas, proteção CSRF, limites de tentativas, gerenciamento robusto de sessão, tratamento HTTP mais completo e sincronização/controle de concorrência da persistência.
11. Resumo rápido
Na raiz do projeto, compile:
gcc -std=c99 -Wall -Wextra -Iinclude `
  src/web_main.c src/web_server.c `
  src/anotacao.c src/avaliacao.c src/curso.c src/forum.c `
  src/persistencia.c src/usuario.c src/utils.c `
  -ladvapi32 -lws2_32 `
  -o plataforma_ead_web.exe
Inicie:
.\plataforma_ead_web.exe
Acesse:

http://127.0.0.1:8081

Mantenha o terminal aberto durante o uso.
