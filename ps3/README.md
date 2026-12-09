# iperf3 para PlayStation 3

## Compilar e instalar

No WSL, com `PS3DEV` e `PSL1GHT` apontando para o SDK, rode
`make -C ps3 hen` na raiz do repositório para gerar o pacote para PS3HEN.
O alvo baixa a revisão `6e565a7` do PSL1GHT, verifica o SHA-256 e compila
os objetos de inicialização e a biblioteca de runtime em um diretório
separado. As bibliotecas de rede e vídeo continuam vindo do SDK instalado.

Ative o HEN e instale `ps3/build/hen/iperf3.gnpdrm.pkg` pelo gerenciador
de pacotes do XMB. O build do runtime de 2020 usa o SDK clássico com
`ppu-gcc` 7.2 em `/usr/local/ps3dev` se ele estiver instalado ali. Para
usar outro caminho, passe `HEN_PS3DEV=/caminho/do/sdk-classico` ao
`make -C ps3 hen`. Para CFW e depuração com o SDK principal, `make -C ps3`
gera `ps3/build/iperf3.pkg` e `ps3/build/iperf3.fake.self`.

O runtime de 2020 contorna uma falha de abertura antes de `main()` observada
com versões mais recentes do PSL1GHT no PS3HEN.
[Notas de compatibilidade do PS3 Health](https://github.com/lucasdaddiego/ps3-health#build-from-source)

### Compilar no GitHub Actions

Em **Actions → PS3 packages → Run workflow**, inicie a compilação.
Ao final, baixe o artefato **iperf3-ps3** com um único `iperf3.pkg`
destinado a HEN e CFW e o arquivo de verificação `SHA256SUMS`.
O pacote usa o mesmo formato e runtime do alvo `make -C ps3 hen`.
O workflow também roda
quando arquivos do porte ou do núcleo mudam em um pull request para
`master` ou em um push nessa branch.

A compilação roda na imagem PS3 do ScummVM fixada por digest. A imagem
fornece o PS3Aqua e o PSL1GHT para o aplicativo. O script verifica o
SHA-256 da distribuição pública do GCC 7.2 antes de usá-la para compilar
o runtime HEN. O Makefile verifica a revisão de 2020 separadamente.

## Controles

A interface lê o idioma do sistema ao abrir. Há traduções para as
20 opções do PS3, incluindo as duas variantes de português, inglês e
chinês. Se o idioma não puder ser lido, a aplicação usa inglês dos EUA.
Os títulos, a navegação, as mensagens da aplicação e os campos comuns
dos resultados aparecem no idioma selecionado. O log persistente
conserva os detalhes técnicos gerados pelo iPerf3.

O ícone no XMB usa o logotipo do iPerf3 deste repositório.

| Botão | Ação |
| --- | --- |
| **X** | Inicia ou para o cliente |
| **Quadrado** | Inicia ou para o servidor |
| **Círculo** | Interrompe a operação em andamento |
| **Triângulo** | Sai para o XMB |
| **L1 / R1** | Seleciona o campo |
| **← / →** | Seleciona o dígito do endereço ou da porta |
| **↑ / ↓** | Altera o dígito ou o valor do campo |

Com o teste parado, selecione **LOG EM DISCO** com **L1 / R1** e mude o
nível com **↑ / ↓**. **OFF** desativa a gravação, **INFO** registra sessões e
resultados, **DEBUG** inclui sockets, threads e buffers, e **TRACE** inclui
transições de estado e detalhes de I/O. A tela continua mostrando as últimas
sete linhas em qualquer nível. A compilação inicia em **INFO** por padrão.

O endereço local e as medições aparecem na tela. A porta padrão é **5201**.
No modo cliente, informe o IPv4 do outro equipamento e escolha o protocolo,
a duração e o sentido. No modo servidor, o outro equipamento escolhe os
parâmetros. O PS3 volta a aguardar conexões depois de cada sessão.

O envio TCP consulta a memória livre da pilha de rede do GameOS. Quando
vários fluxos competem pelo espaço, o aplicativo alterna os envios e
divide as escritas conforme a memória disponível. O valor de `-w` é
preservado e o porte não impõe um teto em Mbit/s. O relatório descreve
[a causa e os testes no DEX](NETWORK_DIAGNOSTICS.md#memória-de-rede-e-correção-do-envio-tcp).

Para testar o PS3 como servidor, pressione **Quadrado** e execute no computador
da mesma rede, substituindo o endereço pelo IP mostrado no PS3:

```sh
iperf3 -c 192.168.1.42
iperf3 -c 192.168.1.42 -u -b 1M
iperf3 -c 192.168.1.42 -R
```

Para testar o PS3 como cliente, execute `iperf3 -s` no computador, ajuste
o destino no console e pressione **X**.

## Recuperar os logs

Depois do teste, pare o servidor e saia pelo **Triângulo** para descarregar o
log. Com o FTP do console habilitado, copie os arquivos que existirem em
`/dev_hdd0/game/IPERF0003/USRDIR/logs/`.

- `iperf3-current.log` recebe dados em sequência entre sessões e aberturas.
- `iperf3-previous.log` guarda a rotação mais recente. Cada arquivo tem
  limite de 2 MiB. O campo mostra **FALHA** se o GameOS impedir a gravação.
  Para tentar abrir o arquivo novamente, passe por **OFF** ao trocar o nível.

Envie também o CSV e o JSON do teste correspondente. No log, `boot` e `s`
identificam a abertura do aplicativo e a sessão, `+…ms` marca o tempo
monotônico e `state` indica o estado do protocolo.

## Benchmarks no Windows

Com o PS3 em modo servidor, execute estes comandos no PowerShell.

```powershell
$iperf = Join-Path $env:USERPROFILE 'Downloads\iperf-3.22.1-win64\iperf3.exe'
.\ps3\benchmark-windows.ps1 -IperfPath $iperf -Profile Baseline -Build HEN-info
.\ps3\benchmark-windows.ps1 -IperfPath $iperf -Profile Recovery -Build HEN-debug
.\ps3\benchmark-windows.ps1 -IperfPath $iperf -Profile ParallelRecovery -Seconds 120 -Build HEN-debug
```

O padrão é `192.168.15.75:5201`. Use `-PS3` e `-Port` para outro
console. Os perfis `Baseline`, `BufferSweep`, `Stress` e `Sustained`
cobrem respectivamente fluxos paralelos, janelas de 64 KiB a 1 MiB,
dez repetições por sentido a 256 KiB e sessões de 120 e 300 segundos.
`Recovery` tenta a janela de `-FailureWindowKiB` e faz um teste leve a
64 KiB. Uma falha no teste leve sinaliza que é necessário verificar o
servidor manualmente. Cada execução salva CSV, JSON, stdout e stderr em
`ps3/build/benchmarks/`.

Para verificar a correção, use **ParallelRecovery** com o pacote atualizado.
Ele executa três sessões reversas de 3 s e uma de `-Seconds` com quatro
fluxos e `-w 256K`. Após cada sessão verifica uma nova conexão a 64 KiB.
O perfil sinaliza falha se algum fluxo não receber dados. Em **DEBUG**,
procure `net memory` no log. Em **TRACE**, há também amostras periódicas.

Para comparar impacto do logger, rode o mesmo perfil primeiro com **OFF** e
depois com **INFO**, usando identificadores de build diferentes. Passe o
CSV inicial em `-CompareWithCsv` para preencher a variação da taxa recebida.
`PoolComparison` executa as mesmas quatro baterias para cada build fornecida
pelo operador. `-PoolKiB` identifica o tamanho nos resultados e serve como
metadado. As builds do projeto usam os 128 KiB do SDK. Veja a
[auditoria técnica](NETWORK_DIAGNOSTICS.md).

## Atualizar as traduções

Edite `ps3/translations.ini`. O build verifica a cobertura dos glifos antes
de compilar o catálogo. Para acrescentar caracteres ao conjunto incluído,
regenere o mapa de glifos com Python 3 e Pillow. Use Noto Sans CJK Regular
no formato TTC e DejaVu Sans para o alfabeto latino e o cirílico.

```sh
python3 ps3/tools/generate-ui.py --font /caminho/NotoSansCJK-Regular.ttc \
  --latin /caminho/DejaVuSans.ttf
```

No Linux, `sh ps3/tests/run-ui-test.sh` verifica o catálogo, os limites
dos rótulos, a leitura de UTF-8 e a formatação dos resultados.

## Recursos do porte

- TCP e UDP sobre IPv4 numérico. O cliente usa um fluxo e tem taxa de
  1 Mbit/s em UDP.
- O servidor aceita até oito fluxos por sentido quando o cliente solicita.
- A interface do PS3 omite IPv6, DNS, SCTP, MPTCP, autenticação OpenSSL,
  modo daemon, arquivos PID, transferência de arquivos, afinidade,
  envio zero-copy e métricas específicas de TCP.
