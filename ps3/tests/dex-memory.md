# Registros do DEX em 9 de dezembro de 2026

Trechos do log persistente, em ordem dentro de cada execução. Os tempos
são relativos à abertura do aplicativo. As linhas intermediárias foram
omitidas. O [relatório](../NETWORK_DIAGNOSTICS.md) descreve os ensaios.

## Envio anterior com medição de memória e fila

```text
[boot=1796821861/436941493 +4074ms s=1 state=10 DEBUG] net memory socket kernel_free=379784 kernel_min=109112 lib_free=122544 lib_min=122544 sample_min=-1 waits=0 partial=0
[boot=1796821861/436941493 +4085ms s=1 state=2 TRACE] before native send raw=408 size=1 kernel_free=379784 kernel_min=109112 lib_free=122544 queued=1
[boot=1796821861/436941493 +4085ms s=1 state=2 TRACE] before native send raw=410 size=131072 kernel_free=379600 kernel_min=109112 lib_free=119332 queued=0
[boot=1796821861/436941493 +4086ms s=1 state=2 TRACE] before native send raw=410 size=131072 kernel_free=302080 kernel_min=109112 lib_free=119332 queued=131072
[boot=1796821861/436941493 +4088ms s=1 state=2 TRACE] before native send raw=411 size=131072 kernel_free=151368 kernel_min=109112 lib_free=109696 queued=0
[boot=1796821861/436941493 +4088ms s=1 state=2 TRACE] before native send raw=412 size=131072 kernel_free=151176 kernel_min=109112 lib_free=109696 queued=0
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] before native send raw=411 size=131072 kernel_free=5176 kernel_min=4424 lib_free=109696 queued=125232
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] before native send raw=410 size=131072 kernel_free=151376 kernel_min=4424 lib_free=109696 queued=247544
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] send backpressure fd=1073742235 errno=105 gameos=55
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] before native send raw=413 size=131072 kernel_free=4424 kernel_min=4424 lib_free=109696 queued=0
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] send backpressure fd=1073742234 errno=105 gameos=55
[boot=1796821861/436941493 +4089ms s=1 state=2 DEBUG] net memory ENOBUFS kernel_free=4560 kernel_min=4424 lib_free=109696 lib_min=109696 sample_min=-1 waits=0 partial=0
[boot=1796821861/436941493 +4089ms s=1 state=2 TRACE] send backpressure fd=1073742237 errno=105 gameos=55
[boot=1796821861/436941493 +4089ms s=1 state=2 DEBUG] net memory ENOBUFS kernel_free=4384 kernel_min=4384 lib_free=109696 lib_min=109696 sample_min=-1 waits=0 partial=0
[boot=1796821861/436941493 +4089ms s=1 state=2 DEBUG] net memory ENOBUFS kernel_free=4808 kernel_min=4384 lib_free=109696 lib_min=109696 sample_min=-1 waits=0 partial=0
[boot=1796821861/436941493 +5190ms s=1 state=2 DEBUG] net memory ENOBUFS kernel_free=111024 kernel_min=2832 lib_free=109696 lib_min=109696 sample_min=-1 waits=0 partial=0
```

## Envio com fila FIFO e medição periódica

```text
[boot=1796821755/330805655 +47270ms s=18 state=10 DEBUG] effective buffers role=stream fd=1073742222 raw=398 send=262800 recv=262800
[boot=1796821755/330805655 +47280ms s=18 state=10 DEBUG] effective buffers role=stream fd=1073742223 raw=399 send=262800 recv=262800
[boot=1796821755/330805655 +47290ms s=18 state=10 DEBUG] effective buffers role=stream fd=1073742224 raw=400 send=262800 recv=262800
[boot=1796821755/330805655 +47310ms s=18 state=10 DEBUG] effective buffers role=stream fd=1073742225 raw=401 send=262800 recv=262800
[boot=1796821755/330805655 +70640ms s=18 state=2 DEBUG] net memory tick kernel_free=327352 kernel_min=109112 lib_free=109696 lib_min=109696 sample_min=120096 waits=30 partial=475
[boot=1796821755/330805655 +77649ms s=18 state=15 DEBUG] net memory tick kernel_free=376088 kernel_min=109112 lib_free=122544 lib_min=109696 sample_min=168944 waits=0 partial=398
[boot=1796821755/330805655 +84445ms s=19 state=15 INFO] netFinalizeNetwork rc=0x00000000
```

## Versão sem rastreamento especial de netSend

A sessão 7 durou 120 segundos. Na sessão 10, interrompemos o cliente.
O servidor atendeu TCP na sessão 11 e UDP na sessão 12.

```text
[boot=1796821958/533393074 +143374ms s=7 state=16 INFO] session end role=server state=16 stopped=0 i_errno=0 sent=6573764632 received=0
[boot=1796821958/533393074 +146038ms s=8 state=16 INFO] session end role=server state=16 stopped=0 i_errno=0 sent=0 received=80543744
[boot=1796821958/533393074 +153853ms s=10 state=-2 INFO] session end role=server state=2 stopped=0 i_errno=118 sent=122711432 received=0
[boot=1796821958/533393074 +156447ms s=11 state=16 INFO] session end role=server state=16 stopped=0 i_errno=0 sent=0 received=57671680
[boot=1796821958/533393074 +158513ms s=12 state=16 INFO] session end role=server state=16 stopped=0 i_errno=0 sent=0 received=251120
[boot=1796821958/533393074 +176449ms s=12 state=15 INFO] netFinalizeNetwork rc=0x00000000
```

## Travamento com medição de memória na mesma sessão

O mínimo histórico de 2.832 bytes já existia antes desta sessão.
A coluna `kernel_free` mostra a queda durante o teste.

```text
[boot=1796822151/726492120 +13080ms s=6 state=10 DEBUG] net memory socket kernel_free=373968 kernel_min=2832 lib_free=122544 lib_min=119332 sample_min=-1 waits=0 partial=0
[boot=1796822151/726492120 +13093ms s=6 state=2 TRACE] send backpressure fd=1073742328 errno=105 gameos=55
[boot=1796822151/726492120 +13094ms s=6 state=2 DEBUG] net memory ENOBUFS kernel_free=4568 kernel_min=2832 lib_free=109696 lib_min=109696 sample_min=-1 waits=0 partial=0
[boot=1796822151/726492120 +13173ms s=6 state=2 INFO] poll rc=-1 descriptors=2 timeout_ms=998 retries=3 errno=105 (No buffer space available) gameos=55
[boot=1796822151/726492120 +13173ms s=6 state=2 INFO] shutdown role=stream fd=1073742328 raw=504 rc=-1 errno=105 (No buffer space available) gameos=55
[boot=1796822151/726492120 +13173ms s=6 state=2 INFO] shutdown role=stream fd=1073742329 raw=505 rc=-1 errno=105 (No buffer space available) gameos=55
[boot=1796822151/726492120 +13173ms s=6 state=2 INFO] shutdown role=stream fd=1073742330 raw=506 rc=-1 errno=105 (No buffer space available) gameos=55
[boot=1796822151/726492120 +13173ms s=6 state=2 INFO] shutdown role=stream fd=1073742331 raw=507 rc=-1 errno=105 (No buffer space available) gameos=55
[boot=1796822151/726492120 +13205ms s=6 state=-2 DEBUG] sysThreadJoin requested name=iperf stream id=16842957
[boot=1796822151/726492120 +13205ms s=6 state=-2 DEBUG] sysThreadJoin name=iperf stream id=16842957 rc=0x00000000 active=4
[boot=1796822151/726492120 +13205ms s=6 state=-2 DEBUG] sysThreadJoin requested name=iperf stream id=16842958
[boot=1796822151/726492120 +14647ms s=6 state=-2 INFO] socket still inside native netSend raw=505 bytes=131072 flags=0x80 after cancel +1474ms
[boot=1796822151/726492120 +14647ms s=6 state=-2 INFO] socket still inside native netSend raw=506 bytes=131072 flags=0x80 after cancel +1474ms
[boot=1796822151/726492120 +14647ms s=6 state=-2 INFO] socket still inside native netSend raw=507 bytes=131072 flags=0x80 after cancel +1474ms
[boot=1796822151/726492120 +14648ms s=6 state=-2 DEBUG] net memory tick kernel_free=4992 kernel_min=2832 lib_free=112908 lib_min=109696 sample_min=-1 waits=0 partial=0
[boot=1796822151/726492120 +66876ms s=6 state=-2 DEBUG] stop requested active_threads=4
[boot=1796822151/726492120 +69370ms s=6 state=-2 DEBUG] net memory tick kernel_free=5104 kernel_min=2832 lib_free=112908 lib_min=109696 sample_min=-1 waits=0 partial=0
```
