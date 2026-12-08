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

## Controles

| Botão | Ação |
| --- | --- |
| **X** | Inicia ou para o cliente |
| **Quadrado** | Inicia ou para o servidor |
| **Círculo** | Interrompe a operação em andamento |
| **Triângulo** | Sai para o XMB |
| **L1 / R1** | Seleciona o campo |
| **← / →** | Seleciona o dígito do endereço ou da porta |
| **↑ / ↓** | Altera o dígito ou o valor do campo |

O endereço local e as medições aparecem na tela. A porta padrão é **5201**.
No modo cliente, informe o IPv4 do outro equipamento e escolha o protocolo,
a duração e o sentido. No modo servidor, o outro equipamento escolhe os
parâmetros. O PS3 volta a aguardar conexões depois de cada sessão.

Para testar o PS3 como servidor, pressione **Quadrado** e execute no computador
da mesma rede, substituindo o endereço pelo IP mostrado no PS3:

```sh
iperf3 -c 192.168.1.42
iperf3 -c 192.168.1.42 -u -b 1M
iperf3 -c 192.168.1.42 -R
```

Para testar o PS3 como cliente, execute `iperf3 -s` no computador, ajuste
o destino no console e pressione **X**.

## Recursos do porte

- TCP e UDP sobre IPv4 numérico. O cliente usa um fluxo e tem taxa de
  1 Mbit/s em UDP.
- O servidor aceita até oito fluxos por sentido quando o cliente solicita.
- A interface do PS3 omite IPv6, DNS, SCTP, MPTCP, autenticação OpenSSL,
  modo daemon, arquivos PID, transferência de arquivos, afinidade,
  envio zero-copy e métricas específicas de TCP.
