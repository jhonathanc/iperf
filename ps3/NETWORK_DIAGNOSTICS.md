# Diagnóstico de rede do iPerf3 no PS3

## Memória de rede e correção do envio TCP

Em 9 de dezembro de 2026, a instrumentação do DEX identificou o recurso
que faltava durante o envio reverso com quatro fluxos. **As filas TCP
concorrem pela área de rede do kernel do GameOS.** O porte permitia que
cada worker tentasse enfileirar 128 KiB independentemente do espaço
compartilhado. Na falha, a própria pilha ficou sem espaço suficiente
para atender operações de rede. A libnet ainda tinha memória livre.

### Como distinguir as duas áreas

A documentação local do SDK 4.75, *libnet Overview*, seções sobre
memória e consumo da área do kernel, descreve 1 MiB compartilhado pela
pilha e pelo driver. A *libnet Reference*, em `sys_net_if_ctl`, documenta
as consultas de memória. O PSL1GHT exporta essa função como `netIfCtl`.
O porte usa a biblioteca já vinculada ao projeto.

| Medida | Significado |
| --- | --- |
| `kernel_free`, `kernel_min` | Bytes livres atuais e mínimo histórico na área de rede do kernel |
| `lib_free`, `lib_min` | Mesmas medidas na área de usuário da libnet, inicializada com 128 KiB |
| `sample_min` | Menor leitura antes de um envio TCP desde o último registro de memória |
| `waits`, `partial` | Rechecagens por falta de margem e pedidos de escrita reduzidos desde o último registro |

As consultas são sucessivas. Os mínimos do sistema podem incluir sessões
anteriores. Um valor de −1 indica leitura indisponível ou ausência de
amostra no intervalo. **DEBUG** registra a abertura, os sockets e as
falhas de memória no I/O. **TRACE** acrescenta amostras por segundo.

### Evidência no hardware

Com `-R -P 4 -w 256K`, cada socket reportou 262.800 bytes de capacidade
por direção. Só os quatro máximos de envio somam 1.051.200 bytes. O
GameOS aloca espaço à medida que as filas crescem. Aceitar `setsockopt`
não garante que todas as filas possam ficar cheias ao mesmo tempo.

Em uma cópia de diagnóstico baseada em `e58cf0c`, mantivemos o envio
anterior e medimos também a fila do socket com `netGetSockInfo`. P4 foi
a primeira sessão dessa execução. Os tempos abaixo vêm do mesmo log.

| Tempo | Evidência |
| --- | --- |
| +4.074 ms | Quatro sockets configurados, 379.784 bytes livres no kernel |
| +4.088 ms | Dois workers encontram 151.368 e 151.176 bytes livres e tentam enviar 131.072 bytes cada |
| +4.089 ms | Uma fila já contém 247.544 bytes. Há retornos GameOS 55 em `send`. Uma amostra registra 4.384 bytes livres no kernel e 109.696 na libnet |
| Após a sessão | O mínimo histórico do kernel caiu de 109.112 para 2.832 bytes. A libnet conservou pelo menos 109.696 bytes |

Essa execução recuperou espaço e terminou a 445,19 Mbit/s. A pressão
pode ocorrer na primeira sessão e pode ser transitória. No travamento
registrado em 8 de dezembro, o erro também atingiu `poll` e `shutdown`,
dois `netSend` continuaram pendentes com `MSG_DONTWAIT` e o servidor
ficou aguardando os workers. O SDK permite identificar a escassez
e a chamada pendente. O ponto de espera interno do firmware permanece
desconhecido. Aumentar a área de usuário da libnet não amplia o espaço
compartilhado do kernel.

[Trechos preservados no projeto](tests/dex-memory.md)
· [Log da medição sem a correção](build/diagnostics/dex-20261209121006/iperf3-current.log)
· [Registro do bloqueio anterior](build/diagnostics/dex-p4-native-trace-session.log)

### Confirmação durante um travamento persistente

Repetimos a sequência original no DEX com a medição ativa e a correção
desligada apenas na cópia de diagnóstico. O cliente expirou, a sondagem
a 64 KiB falhou e o Target Manager perdeu contato. Após reiniciar,
recuperamos a sessão 6 do disco. A queda de memória, o erro e a espera
pelos workers aparecem **na mesma execução**.

| Tempo desde a abertura | Evento |
| --- | --- |
| 13,080 s | Quatro sockets configurados. Restam 373.968 bytes na área de rede do kernel |
| 13,090 a 13,092 s | Início dos quatro workers |
| 13,093 a 13,095 s | `send` e `poll` retornam GameOS 55. Restam **4.568 bytes no kernel** e **109.696 na libnet** |
| 13,173 s | Falham o `poll` do controle e os quatro `shutdown` |
| 13,205 s | O primeiro join termina. O segundo fica pendente |
| 14,647 s | Os sockets 505, 506 e 507 seguem no caminho de `netSend` após o cancelamento |
| 66,876 s | Ainda há quatro threads ativas, contando a da sessão |
| 69,370 s | A interface ainda registra amostras. Restam 5.104 bytes no kernel e 112.908 na libnet |

Nessa sessão, o mínimo histórico de 2.832 bytes já existia na abertura.
A coluna de memória **atual** mostra a queda de 373.968 para 4.568 bytes
em 14 ms e a falta de recuperação por mais de 56 s. A instrumentação
desta cópia também consulta memória no caminho de envio. O ensaio de
8 de dezembro posicionou o marcador diretamente na importação nativa.
Os dois registros explicam por que aumentar as retentativas de `poll`
ou cancelar os workers depois da falha não basta. A rede já está sem
espaço para operações necessárias ao encerramento.

[Sessão recuperada](build/diagnostics/dex-memory-confirm-session.log)
· [Evidência preservada](tests/dex-memory.md#travamento-com-medição-de-memória-na-mesma-sessão)

### Correção e limites

O caminho TCP de dados em `platform.c` usa um mutex FIFO entre a leitura
de memória e o retorno de um envio não bloqueante. Assim, o próximo
worker consulta o saldo atualizado. A primeira experiência, com disputa
livre pelo acesso, completou os testes, mas dois fluxos receberam apenas
3,13 Mbit/s cada em uma sessão. A ordem FIFO melhorou a distribuição.

A função em `tx_budget.h` deixa uma margem de 128 KiB, sugerida pelo SDK,
e oferece até metade do excedente à escrita para acomodar metadados,
arredondamentos e atividade concorrente. Esse fator é uma escolha
conservadora do porte. Se só couber um fragmento inferior a 8 KiB,
o worker aguarda 250 µs e consulta novamente, salvo quando o pedido
inteiro já cabe. A espera respeita cancelamento e o prazo de I/O. Uma
falha na consulta encerra o envio com erro registrado. A trava é liberada
antes de `poll`. O canal de controle, a recepção e os datagramas UDP
ficam fora dessa fila.

O tamanho de bloco negociado, os buffers de `-w` e a taxa solicitada
são preservados. A margem é uma estimativa. O driver e outros usuários
da rede ainda podem consumir espaço entre a consulta e o envio. O
aplicativo não consegue interromper à força uma chamada que já ficou
retida no firmware. A correção atua antes dessa chamada e cobre a
pressão gerada pelo próprio envio TCP.

### Validação da correção

O DEX executou um SELF temporário com início automático do servidor
e saída programada. Os PKGs conservam o controle manual. O Windows
3.22.1 usou a porta 5201, sem `-b` nas medições TCP. As taxas são do
receptor. Os links para `build/diagnostics` apontam para artefatos locais.

Com FIFO e TRACE, seis sessões P4 de 3 s atingiram de 428,13 a 445,88
Mbit/s. Uma sétima de 30 s atingiu **438,36 Mbit/s**, com 109,48 a
109,76 Mbit/s por fluxo. As sete sondagens seguintes a 64 KiB passaram.
O menor valor amostrado antes dos envios na bateria foi 120.096 bytes.
O mínimo histórico do kernel permaneceu em 109.112 bytes. O pedido
separado de 1 MiB foi recusado durante a configuração e o servidor
aceitou a sessão seguinte. A finalização da rede retornou zero.

[JSON de 30 s](build/diagnostics/dex-20261209120820/p4-256k-extended.json)
· [Log FIFO](build/diagnostics/dex-20261209120820/iperf3-current.log)

Com o código final de rede, nível INFO e sem o wrapper de rastreamento
de `netSend`, o perfil `ParallelRecovery` concluiu os oito testes.

| Sessão reversa P4, 256 KiB | Receptor em Mbit/s | Sondagem P1 seguinte, 64 KiB, em Mbit/s |
| --- | ---: | ---: |
| 3 s, primeira | 430,75 | 273,51 |
| 3 s, segunda | 437,45 | 309,10 |
| 3 s, terceira | 432,91 | 246,46 |
| 120 s | **438,17** | 320,33 |

O receptor contabilizou 6.573.260.800 bytes em 120 s, com tráfego
em todos os intervalos e taxas por fluxo entre 109,50 e 109,60 Mbit/s.
Uma sessão reversa P1 a 256 KiB atingiu 432,39 Mbit/s em cinco segundos.
Também interrompemos o cliente Windows durante P4 a 256 KiB. A sessão
seguinte a 64 KiB completou a 229,34 Mbit/s, UDP completou a 1 Mbit/s
e o processo saiu normalmente. No host, passaram os cinco testes
upstream, sete injeções de falha com recuperação, o teste de cálculo da
escrita e os testes do logger. A execução física foi no DEX. O novo
pacote HEN ainda requer validação no console HEN.

[CSV de regressão](build/diagnostics/dex-20261209121142/20261209T121148821Z/release/pool-128KiB/results.csv)
· [JSON de 120 s](build/diagnostics/dex-20261209121142/20261209T121148821Z/release/pool-128KiB/007-ParallelRecovery-reverse-p4-w256k-r4.json)
· [Log da execução](build/diagnostics/dex-20261209121142/iperf3-current.log)

Para repetir, use o perfil `ParallelRecovery` do [README](README.md).
Para testar o cálculo no host, execute na raiz do projeto
`cc -std=c11 ps3/tests/tx_budget_test.c -o /tmp/tx-test && /tmp/tx-test`.
O teste inclui a queda de memória observada no DEX e a retomada depois
que há espaço. As seções seguintes preservam o histórico da investigação.

## Revisões e arquitetura

O porte partiu de `804dcb8a01073b10af32d781410d6ba3678d66b0` (iPerf3
3.22+), cujo pai upstream é `ba34adc`. O Git no Windows estava limpo no
início da auditoria. A comparação com o pai usou
`git diff --ignore-space-at-eol ba34adc..804dcb8` para filtrar diferenças
de CRLF. O porte vincula o núcleo do iPerf3 à interface RSX, ao controle do
PS3 e à adaptação GameOS em `ps3/platform.c`. A thread principal cuida da
interface, uma thread joinable conduz a sessão e há uma thread joinable de
128 KiB de stack para cada fluxo. A interface aceita rede IPv4 numérica,
TCP e UDP. O canal de controle usa TCP nos dois protocolos.

O SDK em uso no WSL é `~/.local/ps3aqua-sdk`, com árvore PSL1GHT na revisão
`af9d3d964c8faa69abce4961a269f9582e05a33f`. Essa árvore tem ajustes locais
de runtime. O `libnet.a` efetivamente consultado tem SHA-256
`42e83e89ae7cf09785707f0bc15d62176d19d677bcb001792c27a6359457538a`.
`make -C ps3` usa o runtime do SDK principal. `make -C ps3 hen` usa o CRT
e o `librt.a` da revisão `6e565a70e927f55813babe86dc6f64149535f908`, com
as mesmas bibliotecas de rede e vídeo da build CFW. O arquivo-fonte pinado
foi verificado pelo SHA-256 especificado no Makefile.

## Inicialização do libnet

A desmontagem de `init.o` confirma `malloc(0x20000)`, gravação da área
em `__netMemory` e chamada a `netInitializeNetworkEx` com tamanho
`0x20000` e flags zero. `netInitialize` carrega `SYSMODULE_NET`.
`netDeinitialize` chama `netFinalizeNetwork`, libera a memória,
limpa `__netMemory` e descarrega o módulo. Os wrappers do SDK usam esse
ponteiro para verificar se a biblioteca iniciou.

No DEX, o GameOS aceitou **131.072 bytes, alinhados a 16 bytes** no endereço
observado `0x40900010`, com retorno zero. O logger registra os parâmetros
reais e o resultado nativo da finalização. O endereço varia entre
execuções. As medições separadas com `netIfCtl` justificam manter
o tamanho padrão da área da libnet.

## Falhas e correções

| Evidência | Correção |
| --- | --- |
| O listener TCP permanecia armazenado depois de fechar para aplicar `-w`, MSS ou `TCP_NODELAY`. Na verificação posterior de buffers, um erro podia fechar o descritor já pertencente ao servidor. | O campo é invalidado no primeiro fechamento. Depois de publicado, o listener tem um único caminho de limpeza. Descritores compartilhados pelos campos TCP são fechados uma vez. |
| O handshake UDP podia perder o socket após substituir o listener ou após erro no cliente. | O endpoint temporário é fechado em falhas de alocação, configuração ou handshake. `errno` é preservado. |
| O servidor podia tratar um socket já fechado por cookie incompatível como um stream recém-aceito. | O PS3 usa um retorno específico para descartar o socket e continuar escutando. |
| O erro enviado em `SERVER_ERROR` podia usar `errno` e `i_errno` alterados pelo próprio envio. | Os códigos são capturados antes da limpeza e enviados antes de fechar o controle. A espera pelo FIN tem limite de 250 ms. |
| No DEX, uma conexão imediata após um teste TCP recebeu reset antes da negociação de parâmetros. O listener anterior ainda podia ter conexões na fila durante a limpeza. | Após uma sessão bem-sucedida, o listener padrão permanece aberto para a sessão seguinte. Falhas fecham os descritores da sessão antes de rearmar a escuta. |
| Os workers podiam escrever em `i_errno` ao mesmo tempo que a thread de sessão. A Newlib vinculada obtinha `errno` por `__getreent()`, que retornava `_impure_ptr` compartilhado. | O worker publica um erro por stream e a thread de sessão é dona de `i_errno` e de `iperf_strerror`. Os dois ELFs passam pelo wrapper de `__getreent`. O wrapper associa um contexto Newlib por worker ao ID nativo PPU e o libera no fim. |
| O timer de duração podia fechar e liberar streams fora do cleanup comum. Cancelamento no cliente podia pular o join se o stream já estava marcado como concluído. No DEX, `shutdown` retornou `ENOBUFS` e um worker ficou ativo. | O timer no PS3 sinaliza a thread de sessão. O cancelamento é solicitado a todos os workers antes do primeiro join. A espera de I/O consulta o cancelamento de cada socket mesmo após falha de `shutdown`. A thread de sessão aguarda o término antes de liberar as estruturas. |
| Ler e zerar um contador de intervalo em operações distintas permitia perder os bytes contabilizados entre as duas. Campos UDP também eram lidos enquanto o worker atualizava as medições. | A coleta de intervalos usa troca atômica no PS3. Os contadores UDP e o jitter acessados pelas duas threads são atômicos. |
| A segunda tentativa após `poll()` podia receber outro `EAGAIN`. Um erro TCP após progresso parcial podia descartar os bytes já transferidos no retorno do wrapper. | O I/O repete a espera sob o mesmo prazo de cinco segundos e preserva o progresso parcial dos streams TCP. A espera consulta o cancelamento em fatias de até 50 ms. O caminho de sucesso de `send` e `recv` não gera registros individuais. |
| O parser upstream de `-w` aceitava `256Km` como `256K`. | O parser dessa opção agora exige que a entrada termine após um único sufixo válido e rejeita valores não finitos. As outras opções que usam unidades conservam sua semântica. O cliente Windows 3.22.1 pré-compilado ainda usa o parser dele. |

`SOCKET_FD_MASK` vale `0x40000000` no SDK. O porte verifica o índice
antes de usar `fd_set`, e o wrapper do SDK retira a marca ao chamar
`netPoll`. `POLLERR` e `POLLHUP` tornam os descritores relevantes
prontos para o núcleo obter o erro ou EOF. `POLLNVAL` vira `EBADF`.
As mensagens incluem o código GameOS quando o SDK o fornece e o
`errno` traduzido. Um timeout calculado pelo aplicativo tem apenas o
código POSIX. Em **DEBUG**, o log inclui tamanho solicitado, leitura
efetiva e diferença para cada lado do buffer.

A build final aplica até três retentativas de 10 ms diante de
`ENOBUFS` em `poll`, respeitando o prazo original da espera. O erro que
persistir é registrado com o número de descritores e encerra o caminho de
envio, que antes devolvia `NET_SOFTERROR` ao worker e podia reiniciar a
espera repetidamente. O log registra o início e o retorno do join para
identificar o worker que ainda estiver ativo.

O servidor distingue falha de sessão, falta temporária de recursos,
cancelamento e erro de configuração. Falha durante uma sessão encerra
aquele teste. Falhas temporárias ao abrir a escuta têm até três
retentativas com pausa de 250 ms. Falha permanente ou esgotamento das
tentativas devolve a interface ao estado de falha. A biblioteca de rede
é finalizada ao sair. Ainda não há evidência de um caso que exija
reinicializar o libnet automaticamente.

A GUI não chama o parser CLI nem instala os handlers de sinais e de PID
do executável de desktop. A fonte de entropia no PS3 propaga erro para a
sessão. A saída antecipada de servidor one-off foi convertida em retorno
no PS3. `iperf_errexit` e `iperf_exit` mantêm o contrato da CLI.

## Buffers e desempenho

`-w` solicita **SO_SNDBUF** e **SO_RCVBUF**, com leitura separada por
socket e por direção. A janela TCP anunciada também depende da negociação
e da ocupação no receptor. A janela de congestionamento é controlada
pelo algoritmo TCP e não está disponível pelas interfaces do SDK em uso.
`-l` ajusta o bloco de I/O alocado pelo aplicativo por stream. Blocos,
stacks PPU, buffers dos sockets e área inicial do libnet são recursos
distintos. Se o SDK recusar o tamanho solicitado, a resposta mantém o
erro em vez de reduzir o valor pedido.

Perda de progresso parcial de envio poderia contribuir para um total
menor no sender em um teste com erro. Coletar estatísticas ou mudar de
estado antes de receber bytes em trânsito também altera os totais, e a
taxa depende do relógio e do intervalo de cada lado. Os dados históricos
de **417 MiB contra 442 MiB** em 192 KiB, por si só, não identificam a
causa. Compare `SentBytes` e `ReceivedBytes` no CSV e guarde o JSON,
as transições e o horário no PS3 para localizar uma repetição.

O logger grava em lote, com um buffer de até 32 KiB, descarregado na
interface aproximadamente a cada segundo, no fim da sessão e na saída.
As linhas da GUI são recebidas antes da tradução e do corte visual. Os
diagnósticos que usam stdout e stderr passam pelo logger, e o arquivo de
saída da GUI entra uma vez pelo callback de `fwopen`. O código registra
falhas de disco em stderr e no campo da interface. Bloquear a gravação
com **OFF** permite medir o custo do logger na mesma build.

## Validação

### Referência HEN instalada em 192.168.15.75

O Windows 3.22.1, em `192.168.15.72`, recebeu timeout nas duas primeiras
tentativas de 5201 após os travamentos relatados. Quando o servidor
voltou, as seis sessões TCP de dois segundos completaram. As taxas abaixo
são as do receptor, em Mbit/s.

| Fluxos | PC → PS3 | PS3 → PC |
| --- | ---: | ---: |
| P1 | 46,47 | 64,12 |
| P2 | 100,84 | 102,59 |
| P4 | 146,98 | 135,07 |

Uma sessão separada de cinco segundos no sentido PS3 → PC com P1 e
`-w 256K` obteve **107,78 Mbit/s**, com 67.764.224 bytes no sender e
67.502.080 no receiver. São amostras curtas da versão instalada. A
referência histórica fornecida pelo usuário inclui média de 146,8 Mbit/s
em dez sessões reversas e aproximadamente 154 Mbit/s em 120 s. A medição
após a troca de build no HEN ainda é necessária para comparar esse cenário.

### Builds e testes no host

- CFW e HEN geraram PKGs. Também foi recompilada a referência CFW do
  commit original e preservado o PKG HEN anterior.
- `make check` no WSL passou em 5/5 testes upstream, incluindo os casos
  novos do parser de `-w`.
- `python3 ps3/tests/recovery.py /caminho/do/iperf3-linux` injetou falhas em
  `socket`, `accept`, `bind`, `listen`, `setsockopt`, `getsockopt` e
  criação de thread. Cada erro foi seguido por TCP nos dois sentidos e UDP
  em loopback. A detecção de duplo fechamento cobre os caminhos injetados.
- `sh ps3/tests/run-log-test.sh` passou com e sem ASan e UBSan. Os casos
  incluem escrita concorrente, mensagens longas, rotação, alternância de
  nível, recuperação da configuração, falha de alocação, disco cheio,
  diretório inválido e preservação de `errno`.
- O script PowerShell foi executado no Windows PowerShell 5 com o perfil
  Recovery e no PowerShell atual com a bateria curta no PS3 instalado.

### CFW executado no PS3 DEBUG em 192.168.15.76

O Target Manager iniciou um SELF temporário. O controle remoto virtual
iniciou e parou o servidor e encerrou a aplicação no primeiro teste. O
Target Manager recuperou o log do caminho de instalação após a saída.

| Teste curto | Resultado no receptor |
| --- | ---: |
| TCP P1, PC → DEX, 64 KiB | 353,47 Mbit/s na primeira passagem e 305,88 Mbit/s no reteste |
| TCP P1, DEX → PC, 256 KiB | 479,01 Mbit/s na primeira passagem e 491,52 Mbit/s no reteste |
| TCP P1, 1 MiB | `SO_RCVBUF` recusado com `ENOBUFS` (GameOS 55), valor efetivo 65.535 bytes |
| TCP P1, 64 KiB, após o erro | 316,19 Mbit/s na primeira passagem e 256,94 Mbit/s no reteste |
| UDP PC → DEX a 1 Mbit/s | 1 Mbit/s após a correção da transição do listener |
| TCP P4 reverso, 256 KiB | `ENOBUFS` durante `select`, que usa `poll` no PS3 |

Na sequência imediata do teste P4, o cliente de 120 s ficou sem resultado e
foi encerrado no Windows após o prazo. O DEX ainda respondeu ao ping
enquanto o Target Manager retornava erro de comunicação. Esse episódio
mantém em aberto a causa do travamento sob pressão de buffers. As taxas
curtas do DEX descrevem a rota dele e não são uma comparação de
throughput com a rota usada pelo HEN.

Após o reinício do DEX, o Target Manager recuperou o segundo log e
removeu o SELF temporário anterior. Nesse log, os quatro fluxos haviam
recebido 262.800 bytes efetivos de buffer em cada direção. Cerca de
550 ms depois de iniciar os workers, `poll` retornou `ENOBUFS`
(GameOS 55). A limpeza aguardou três workers e o último
(`id=16777384`, socket 80) continuava ativo quando o controle solicitou
parada. O último evento desse socket foi uma falha de `shutdown`
com GameOS 55. O log delimita onde a limpeza parou e deixa em aberto
qual chamada impediu o último worker de terminar.
[Log recuperado](build/diagnostics/dex-live-snapshot.log)

Depois do reinício, o teste TCP isolado DEX → PC com um fluxo, 256 KiB
e duração de 120 s completou a **422,27 Mbit/s** no receptor. O sender
registrou 6.335.234.048 bytes e o receiver 6.334.578.688 bytes. O controle
encerrou o aplicativo e o Target Manager recuperou a saída do disco.
[JSON](build/diagnostics/dex-20261208194129/sustained.json)

A build recompilada com cancelamento por socket repetiu o mesmo teste
isolado e completou a **447,61 Mbit/s** no receptor, com 6.715.080.704
bytes enviados e 6.714.294.272 recebidos. O join do worker e a saída
pelo Triângulo completaram, e `netFinalizeNetwork` retornou zero.
[JSON da build final](build/diagnostics/dex-20261208194421/sustained.json)

Em uma sessão separada da build final, o cliente Windows foi interrompido
durante um teste reverso com quatro fluxos a 50 Mbit/s por fluxo e buffers
padrão. O DEX registrou o reset do controle e quatro joins com retorno
zero. A sessão seguinte, de um fluxo com 64 KiB, concluiu a **325,19
Mbit/s** e o aplicativo saiu pelo Triângulo. O PKG novo para HEN ainda
aguarda execução física.
[Log do teste de interrupção](build/diagnostics/dex-20261208194641/iperf3-current.log)

### Reprodução P4 a 256 KiB

O comando `iperf3 -c 192.168.15.76 -R -P 4 -w 256K -t 3 -J`
reproduziu a falha sem limite de taxa. O cliente abriu os quatro fluxos,
recebeu zero bytes durante três segundos e perdeu o controle TCP. A
sondagem a 64 KiB expirou. No log recuperado após reiniciar o DEX, o
GameOS aceitou todos os buffers e iniciou os quatro workers. Cerca de
80 ms depois, `poll` falhou com GameOS 55 e os quatro `shutdown`
devolveram o mesmo erro. A limpeza completou o primeiro join e
parou ao aguardar o segundo worker.
[JSON antes do ajuste](build/diagnostics/dex-20261208210458/p4-256k-1.json)
· [Log recuperado](build/diagnostics/dex-p4-exact-snapshot.log)

Uma tentativa com escritas de até 32 KiB e espera sem `poll` nos workers
permitiu recuperar a primeira sessão P4 depois de `ENOBUFS`. Na segunda
sessão, o receptor recebeu cerca de 24 MB no primeiro intervalo e zero
nos seguintes. A sondagem expirou e o Target Manager voltou a falhar.
A redução das escritas, sozinha, não foi suficiente.
[Primeira tentativa](build/diagnostics/dex-20261208210841/p4-256k-1.json)
· [Segunda tentativa](build/diagnostics/dex-20261208210841/p4-256k-2.json)
· [Log após o reinício](build/diagnostics/dex-p4-chunked-snapshot.log)

No segundo log, os quatro workers permaneceram ativos depois do
cancelamento, mesmo com a espera de envio em espaço de usuário. As
chamadas de `poll` no controle e `shutdown` nos sockets de dados
falharam com GameOS 55. Isso concentra a investigação no envio nativo
e no esgotamento de recursos do GameOS. Naquela etapa ainda faltava
identificar o recurso e a chamada que reteve cada worker.
O novo modo **TRACE** registra a operação nativa pendente por socket
depois de um segundo de espera no cancelamento.

Uma build experimental aplicou um teto de 160 Mbit/s ao envio TCP
paralelo com janelas grandes, usando escritas de até 8 KiB. O conjunto
de mudanças permitiu completar as sessões abaixo. Esse ensaio indica
que a carga de envio afeta a reprodução. Ele não separa o efeito do
ritmo do efeito do tamanho de cada escrita. O teto e o caminho
especial de envio foram removidos das builds distribuídas.

O controle virtual deixou de entregar os botões após o segundo reinício.
O ensaio usou um SELF temporário com a mesma rotina de servidor, início
automático, TRACE e saída após 80 segundos. Os PKGs usam o início pelo
controle. Na mesma instância, as quatro sessões P4 passaram e todas as
sondagens TCP de 64 KiB passaram. O GameOS reportou 262.800 bytes
efetivos de envio e recepção em cada fluxo P4.

| Sessão P4, TCP reverso, 256 KiB | Receptor |
| --- | ---: |
| 3 s, primeira | 144,98 Mbit/s |
| 3 s, segunda | 144,75 Mbit/s |
| 3 s, terceira | 144,18 Mbit/s |
| 30 s | 144,96 Mbit/s e 543.686.656 bytes |

A sessão reversa de um fluxo com 256 KiB mediu 487,15 Mbit/s nessa
mesma bateria. UDP completou a 1 Mbit/s, e o pedido de 1 MiB continuou
a devolver `ENOBUFS`, seguido de uma conexão bem-sucedida. A sondagem
depois dos 30 s atingiu 375,16 Mbit/s. O Target Manager coletou o log
após a saída e o GameOS retornou zero ao finalizar a rede.
[JSON de 30 s com saída do servidor](build/diagnostics/dex-20261208211955/p4-256k-extended.json)
· [Log do ensaio](build/diagnostics/dex-20261208211955/iperf3-current.log)

### Rastreamento de `netSend`

A desmontagem de `socket.o` no `libnet.a` local confirma que
`send` chama `netSend` antes de traduzir o erro nativo para
`errno`. A build opcional envolve somente essa chamada e grava
descritor, comprimento e flags se ela ainda estiver pendente mais de
um segundo depois do pedido de cancelamento. As chamadas bem-sucedidas
atualizam marcadores em memória sem registrar os dados transmitidos.

```sh
make -C ps3 BUILD=build/native-trace TRACE_NET_SEND=1 LOG_DEFAULT=PS3_LOG_TRACE
```

Use um diretório de build separado, selecione **TRACE** e reproduza o
caso P4 a 256 KiB. Os pacotes regulares conservam apenas a indicação
dos pontos de espera na camada do SDK.

O ensaio sem teto com `TRACE_NET_SEND=1` reproduziu o travamento no
DEX. As quatro conexões completaram o handshake e cada uma obteve
262.800 bytes em ambos os buffers. Dois workers saíram depois de
`poll` devolver GameOS 55 (`ENOBUFS`). O `poll` do controle e
`shutdown` dos quatro sockets também devolveram o código 55.

| Tempo desde a abertura no DEX | Evento observado |
| ---: | --- |
| 12,884 s | Criação do quarto worker TCP |
| 12,886 s | Primeiras retentativas de `poll` após `ENOBUFS` |
| 12,965 s | O servidor solicita cancelamento e `shutdown` falha nos quatro sockets |
| 12,997 s | Dois joins completam, e o servidor aguarda o terceiro worker |
| 14,424 s | Os sockets brutos 60 e 61 seguem dentro de `netSend`, 1.458 ms após o cancelamento |
| 30,345 s | A interface solicita encerramento com a thread da sessão e dois workers ainda ativos |

As duas chamadas pendentes tinham 131.072 bytes e flags `0x80`
(`MSG_DONTWAIT` no SDK verificado). O marcador foi gravado imediatamente
antes da chamada importada e só é restaurado quando ela retorna.
Assim, o cancelamento cooperativo ficou sem efeito nesses dois workers
porque o GameOS ainda tinha o controle da chamada. A thread de sessão
ficou no join, e o cliente seguinte não conseguiu conectar. O Target
Manager também perdeu comunicação. O log persistido foi recuperado após
reiniciar o console. [Trecho da sessão](build/diagnostics/dex-p4-native-trace-session.log)
· [Log integral](build/diagnostics/dex-p4-native-trace-snapshot.log)

Esse ensaio localizou o bloqueio em `netSend`. A medição posterior com
`netIfCtl`, descrita no início do relatório, identificou a área de
memória sob pressão. O motivo interno pelo qual o firmware pode reter
uma chamada com `MSG_DONTWAIT` continua em aberto.

## Reproduzir no console

1. Selecione **DEBUG** antes de iniciar o servidor e execute `Recovery`. Guarde
   o erro do cliente, a tentativa a 64 KiB e o log que registra o listener.
2. Rode `Baseline`, `BufferSweep`, `Stress` e `Sustained` a partir do
   mesmo computador. Registre a revisão, o modo de firmware, a rota de rede
   e o nível de log de cada execução.
3. Use **OFF** e **INFO** com o mesmo PKG para comparar throughput. Para
   investigar paralelismo, altere uma variável por vez e guarde a evidência
   do primeiro erro e da recuperação.
4. Ao fim, saia pelo **Triângulo** e recupere o log e os resultados conforme
   o [README](README.md). Compare timestamps, os bytes dos dois lados e
   `SO_SNDBUF` e `SO_RCVBUF` efetivos.
