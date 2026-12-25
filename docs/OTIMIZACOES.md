# NEAR: Otimizações para jogos

Orçamentos, regras e técnicas de desempenho. Estrutura em [ARQUITETURA.md](ARQUITETURA.md); ferramentas de medição em [FERRAMENTAL.md](FERRAMENTAL.md), seção 6.

**Estado (2026-12-25):** os orçamentos abaixo são **tetos**, não medições. O que o `near bench` mede hoje está logo depois deles e em `tests/bench/`; tudo cabe com folga.

---

## 1. Como otimizar aqui

1. **Meça antes.** Sem número antes e depois, a mudança não entra como otimização.
2. **Descubra o gargalo.** Se a GPU leva 20 ms, melhorar a CPU não muda nada.
3. **Faça menos trabalho** antes de fazer o mesmo trabalho mais rápido: descartar, agrupar, reaproveitar, adiar.
4. **Olhe os piores frames.** O jogador sente a travada, não a média. Acompanhe p50, p99 e máximo.
5. **Código simples por padrão.** Complexidade só em caminho quente comprovado, com comentário citando a medição.

Cada técnica abaixo tem um marcador:

- **[BASE]**: faça desde o início, porque mudar depois é caro.
- **[MEDIR]**: só implemente quando a medição apontar.

---

## 2. Orçamentos

Máquina de referência: GTX 1060 6 GB e Xeon E5-2680 v4. Alvo: **1080p a 60 FPS, ou 16,6 ms por frame**.

### CPU

| Etapa | Orçamento |
| --- | --- |
| Tick completo da simulação | 4,0 ms |
| – dos quais física | 2,0 ms |
| Extração para o render | 0,5 ms |
| Culling e gravação de comandos, todas as views | 3,0 ms |
| Áudio, UI e o resto | 1,5 ms |
| **Total na thread principal** | **9,0 ms** |

A folga é proposital: às vezes dois ticks caem no mesmo frame, e esta CPU tem desempenho modesto por thread.

### GPU

| Passe | 1 jogador | 2 jogadores | 4 jogadores |
| --- | --- | --- | --- |
| Pré-passo de profundidade | 1,5 ms | 1,8 ms | 2,2 ms |
| Sombras | 3,0 ms | 3,0 ms | 3,0 ms |
| Iluminação e opacos | 6,0 ms | 6,0 ms | 6,0 ms |
| Transparentes e partículas | 1,5 ms | 1,5 ms | 1,5 ms |
| Pós-processamento e UI | 2,0 ms | 2,0 ms | 2,0 ms |
| **Total** | **14,0 ms** | **14,3 ms** | **14,7 ms** |

### Memória de vídeo

O driver informa 5,89 GiB, divididos com o sistema. Teto da engine: **4,5 GB**.

| Uso | Teto |
| --- | --- |
| Texturas | 2,5 GB |
| Geometria | 0,7 GB |
| Alvos de render e sombras | 0,6 GB |
| Buffers e staging | 0,3 GB |
| Reserva | 0,4 GB |

Consulte `VK_EXT_memory_budget` em execução e reduza a qualidade das texturas antes de estourar.

### Outros

| Item | Meta |
| --- | --- |
| Alocações no heap por tick, em regime | 0 |
| Pior frame em 5 min de jogo | < 33 ms |
| Iniciar e carregar a cena de teste | < 3 s |
| Banda por cliente na rede local | < 100 KB/s |

### Proteção contra regressão

`near bench` roda cenas fixas, em que os jogadores são bots determinísticos, e compara com a referência da mesma máquina. Piora acima de **10% no p50 ou no p99** falha, fora diferenças menores que o ruído (0,01 ms no p50, 0,05 ms no p99). Cada cena roda 5 vezes e vale a mais rápida: o resto do sistema só deixa mais lento. Repetido sem mudanças, o p50 varia até 2,5% e o p99 até 8%. O `near_bench` desenha com dois quadros em voo, como o jogo: se a GPU espera entre um quadro e outro, o driver baixa o clock e tudo parece até 24% mais lento. Se até o `tonemap` piorou, que não depende da cena, outro programa está usando a GPU: meça de novo. Existem `many_bodies`, `many_meshes` (400 modelos de 16 mil triângulos), `many_lights` (300 lâmpadas com 1 câmera; `many_lights_4`, com 4 jogadores), `split_4` e `fx_heavy` (64 fogueiras com fumaça e faíscas, cerca de 7 mil partículas; `fx_heavy_4`, com 4 jogadores).

Se as regras do jogo mudam, os bots fazem outra coisa. O `near bench` avisa quando o estado final não é o da referência.

Medido na fase 5, máquina de referência, preset `ship`, 1920×1080, em ms (p50 / p99). A arena é o `split_4` com 4 bots; as outras cenas estão em `tests/bench/`.

| | Arena, 4 jogadores | `many_lights`, 4 jogadores | `many_bodies`, 1 câmera | `fx_heavy`, 1 câmera |
| --- | --- | --- | --- | --- |
| Tick | 0,09 / 0,15 | 0,08 / 0,13 | 0,82 / 0,98 | 0,02 / 0,03 |
| Extração, com animação e partículas | 0,05 / 0,07 | 0,08 / 0,10 | 0,12 / 0,14 | 0,20 / 0,28 |
| Placar | 0,10 / 0,29 | – | – | – |
| Culling e gravação de comandos | 0,46 / 0,68 | 1,66 / 2,11 | 0,13 / 0,18 | 0,46 / 0,63 |
| **CPU** | **0,72 / 1,00** | **1,82 / 2,28** | **1,07 / 1,27** | **0,69 / 0,88** |
| Skinning | 0,01 / 0,02 | 0,01 / 0,01 | 0,01 / 0,01 | – |
| Sombras (sol e lâmpadas) | 0,08 / 0,10 | 0,05 / 0,06 | 0,09 / 0,10 | 0,09 / 0,10 |
| Pré-passo | 0,05 / 0,06 | 0,04 / 0,04 | 0,07 / 0,08 | 0,05 / 0,06 |
| Iluminação e opacos | 1,00 / 1,16 | 0,88 / 1,06 | 0,41 / 0,42 | 0,81 / 0,83 |
| Partículas | 0,01 / 0,02 | 0,01 / 0,02 | 0,01 / 0,01 | 0,60 / 0,64 |
| Tone mapping e UI | 0,12 / 0,13 | 0,11 / 0,12 | 0,18 / 0,18 | 0,18 / 0,19 |
| **GPU** | **1,28 / 1,44** | **1,10 / 1,28** | **0,78 / 0,80** | **1,74 / 1,80** |

Com outro programa usando a GPU, 1 jogador custa 1,43 ms de GPU no p50, e 2 jogadores, 1,57. Cinco minutos de partida com 4: pior quadro de 2,9 ms de CPU e 2,6 de GPU. Antes de o placar preparar as letras ao aparecer, uma troca de texto no meio do jogo travava a tela por 17 a 109 ms; agora tudo se paga no primeiro quadro da partida: 0,39 s com 1 jogador e 0,13 com 4. Abrir o jogo e desenhar um quadro leva 1,4 s. A memória de vídeo fica em 217 MiB com 4 jogadores e 312 com 1. No meio da partida o tick não aloca, e um teste garante.

Rede, medida na fase 6 com `near net --preset ship --clients 3 --ticks 3600`, um jogador por máquina:

| | Arena, rede perfeita | Arena, 100 ms (+20) e 5% de perda | `many_bodies`, rede perfeita |
| --- | --- | --- | --- |
| KB/s por cliente | 12,8 | 15,1 | **169,6** |
| Atraso da exibição | 17 ms | 181 a 188 ms | 17 ms |
| Host: rede por tick, p50 / p99 | 0,03 / 0,14 ms | igual | 0,66 / 0,92 ms |
| Cliente: tick inteiro, p50 / p99 | 0,04 / 0,10 ms | 0,04 / 0,23 ms | – |

O jogo usa 15% do teto de banda, e nada foi otimizado. Só `many_bodies`, com centenas de caixas caindo ao mesmo tempo, passa dele, e por ser de estresse isso fica assim. Se um jogo tiver tantos corpos acordados, comece pela prioridade por distância (seção 8).

---

## 3. CPU

### Memória

- **[BASE]** Arena linear por frame e por tick para dados temporários, zerada de uma vez.
- **[BASE]** Nada de `new`, `std::string` ou `std::function` em sistema que roda todo tick. Um contador de alocações no preset `dev` acusa.
- **[BASE]** `reserve` quando se conhece o tamanho, e containers reutilizados entre ticks.
- **[BASE]** Dados contíguos. Componentes pequenos; separe o que se lê todo tick do que se lê raramente.
- **[MEDIR]** `entt::group`, SoA e SIMD manual nos laços mais quentes.

### Trabalho paralelo

- **[BASE]** Paralelize dentro do sistema (`parallel_for` sobre blocos), não sistemas entre si. A ordem continua legível e determinística.
- **[BASE]** Job escreve só na própria faixa. Resultado que depende de ordem vai para buffer por bloco, juntado em ordem de índice.
- **[BASE]** Blocos de pelo menos 50-100 µs; abaixo disso, o agendamento custa mais que o ganho.
- **[BASE]** Nunca bloquear thread do pool com E/S.
- **[BASE]** O pool tem no máximo 8 threads por padrão (`JobSystem::default_worker_count`; `--threads` muda). Acordar threads custa mais que o trabalho que elas fazem. Medido na máquina de referência, com 4 bots, em ms por tick: `many_bodies` leva 1,80 com 1 thread, 0,82 com 8, 1,07 com 14 e 3,53 com 28; `sandbox`, com cinco corpos acordados, vai de 2,85 com 28 para 0,10 com 8. Refaça a medição quando outro sistema passar a usar o pool.
- **[MEDIR]** Simular o próximo tick enquanto se renderiza o anterior. Ganha vazão e custa latência.

### Lógica de jogo

- **[BASE]** Não percorra tudo para achar um. Use consultas espaciais do Jolt ou índice mantido.
- **[BASE]** Distribua trabalho caro em ticks: com 100 inimigos, cada um decide a cada 6 ticks, escalonado por índice (nunca por tempo real, para manter o determinismo).
- **[BASE]** Malha de navegação se faz uma vez e se guarda. A da arena leva 19 ms, na contagem da partida; por isso porta é uma passagem que se fecha na busca, e não motivo para refazê-la.
- **[BASE]** Entidade parada não custa: marque como inativa e tire da consulta.
- **[BASE]** Nome e caminho viram hash no carregamento. Nenhuma comparação de string por tick.

---

## 4. Física (Jolt)

- **[BASE]** Muitos corpos de uma vez: `AddBodiesPrepare` e `AddBodiesFinalize`. Adicionar um a um degrada a broadphase. Após carregar a cena, chame `OptimizeBroadPhase`.
- **[BASE]** Formas simples: esfera, cápsula, caixa, e então casco convexo. Malha de triângulos só em geometria estática.
- **[BASE]** Compartilhe `Shape` entre corpos iguais.
- **[BASE]** Deixe os corpos dormirem. Não mexa em corpo parado sem motivo: isso o acorda, e a pilha inteira junto.
- **[BASE]** Tabela de camadas restritiva. Detrito não precisa colidir com detrito.
- **[BASE]** `LinearCast` só para objetos rápidos e pequenos; o resto em `Discrete`.
- **[BASE]** Projétil instantâneo é raycast, não corpo.
- **[BASE]** Callback de contato só copia dados para um buffer. Ele roda em várias threads, no meio do passo.
- **[BASE]** `TempAllocator` pré-alocado, e limites de corpos e pares definidos por cena. Estourar o limite é erro visível.
- **[MEDIR]** Reduzir iterações do solver, ou simplificar física distante dos jogadores. Com vários jogadores, considere a distância até **o mais próximo**.

Precisão: a 4 km da origem, um `float` já tem passo de cerca de 0,25 a 0,5 mm, e piora com a distância. Mantenha o mundo dentro disso. Mundos maiores exigem `JPH_DOUBLE_PRECISION` e render relativo à câmera, decisão de início de projeto.

---

## 5. GPU

### Geometria

- **[BASE]** Frustum culling por view, com esferas envolventes em array contíguo.
- **[BASE]** LOD escolhido pelo **tamanho na tela em pixels**, não pela distância. A tela dividida recebe LODs mais leves sem código extra.
- **[BASE]** Instanciamento e draw indireto. Transform, material e malha em storage buffers, acessados por índice.
- **[BASE]** Vértice quantizado: posição e UV em 16 bits, normal em octaedro. Malha processada pelo meshoptimizer.
- **[MEDIR]** Culling em compute com `vkCmdDrawIndexedIndirectCount`.
- **[MEDIR]** Occlusion culling com pirâmide de profundidade (Hi-Z) do frame anterior, uma por view.

### Iluminação e sombras

- **[BASE]** Forward+ em clusters. A lista de luzes é montada uma vez, e cada view faz a própria atribuição.
- **[BASE]** Luz tem raio finito e visível no dado. Luz sem limite é erro de conteúdo.
- **[BASE]** Sombra de luz pontual ou spot independe da câmera: calcule **uma vez** e use em todas as views. Atualize só se algo se moveu no raio dela.
- **[BASE]** O sol usa cascatas, que dependem da câmera. Ver a tabela da seção 6.
- **[BASE]** Iluminação indireta pré-calculada (lightmaps e probes). Sem ray tracing em tempo real nesta classe de GPU.
- **[MEDIR]** Guardar cascatas distantes e atualizá-las em frames alternados.

### Shaders e pixels

- **[BASE]** Pré-passo de profundidade e depois opacos com teste `EQUAL`.
- **[BASE]** Poucos shaders com variação por dado do material. Cada permutação custa compilação, memória e trocas de estado.
- **[BASE]** Sem aritmética de 16 bits: a GPU de referência **não suporta `shaderFloat16`**. Armazenamento em 16 bits pode.
- **[BASE]** BC7 e BC5 com mipmaps sempre. Textura sem mip é lenta e cintila.
- **[BASE]** Agrupe canais: oclusão, rugosidade e metal em uma só textura.
- **[MEDIR]** Partículas e névoa em meia resolução. Transparência sobreposta costuma ser a vilã.
- **[MEDIR]** Resolução dinâmica guiada pelo tempo de GPU.

### Vulkan

- **[BASE]** Todos os pipelines criados no carregamento, com `VkPipelineCache` em disco. Criar pipeline durante o jogo é a causa clássica de travada; em `dev`, isso gera erro no log.
- **[BASE]** Dois frames em voo. Três aumentam a latência.
- **[BASE]** Um command pool por thread e por frame, zerado inteiro.
- **[BASE]** Barreiras agrupadas e específicas. `ALL_COMMANDS` só em depuração.
- **[BASE]** Suballocação via VMA; alvos de render com alocação dedicada.
- **[BASE]** Não conte com a VRAM toda acessível à CPU. Nesta máquina, essa janela tem 214 MiB: use staging e reserve-a para dados pequenos por frame.
- **[MEDIR]** Async compute. Nessa geração de GPU o ganho tende a ser pequeno.

---

## 6. Tela dividida

O número de pixels é quase o mesmo; o que multiplica é o trabalho por view: culling, draws, vértices e cascatas.

| | 1 view | 2 views | 4 views |
| --- | --- | --- | --- |
| Resolução por view, em 1080p | 1920×1080 | 960×1080 | 960×540 |
| Cascatas do sol por view | 4 × 2048² | 3 × 1536² | 2 × 1024² |
| MSAA | 4x | 4x | 2x |
| Partículas | 100% | 75% | 50% |

- **[BASE]** Faça uma vez só: simulação, extração, animação, lista de luzes, sombras locais e envio de dados à GPU.
- **[BASE]** Faça por view: culling, LOD, clusters, cascatas e pós-processamento.
- **[BASE]** Esses limites ficam em `assets/config/quality.json`, escolhidos pelo número de views.
- **[BASE]** Todas as views em um único conjunto de alvos, com viewport e scissor, em vez de alvos por jogador.
- **[BASE]** Animação e partículas são atualizadas se **qualquer** view as enxergar.
- **[BASE]** Meça `split_4` desde a fase 3. Descobrir esse custo no fim do projeto sai caro.

---

## 7. Animação, áudio e UI

- **[BASE]** Skinning uma vez por frame, em compute, reaproveitado por todas as views e sombras. Medido na fase 5, com modelos de 3,3 mil vértices: 4 deles custam 0,01 ms de GPU, e 32, 0,04, tanto com 1 view como com 4.
- **[MEDIR]** Reduzir a taxa de animação de personagens pequenos na tela.
- **[BASE]** Limite de vozes com prioridade, por exemplo 64. Som distante ou mascarado é descartado.
- **[BASE]** Com vários ouvintes, cada som toca **uma vez**, pelo ouvinte mais próximo. Tocar por jogador soma volume e custo.
- **[BASE]** Música por streaming; efeitos curtos decodificados no carregamento.
- **[BASE]** A UI só recalcula layout quando o dado muda.
- **[BASE]** Letras são desenhadas antes de fazerem falta: o RmlUi rasteriza o alfabeto de cada tamanho na primeira vez que o usa, e o contorno custa 80% disso. Ver `Hud::prepare_letters`; um teste acusa letra nova no meio da partida.

---

## 8. Rede local

- **[BASE]** Envie só o que mudou desde o último snapshot confirmado pelo cliente.
- **[BASE]** Quantize: posição em milímetros dentro dos limites do mundo, rotação com os três menores componentes.
- **[BASE]** Corpo dormindo não é transmitido.
- **[BASE]** Pacote até 1200 bytes, para evitar fragmentação.
- **[BASE]** Estado vai por canal não confiável; eventos importantes, por canal confiável.
- **[MEDIR]** Prioridade por distância e relevância, se a banda apertar.

---

## 9. Carregamento e travadas

- **[BASE]** Formato cozido pronto para uso: ler, descomprimir e copiar, sem interpretar.
- **[BASE]** E/S e descompressão fora da thread principal.
- **[BASE]** Envio à GPU com limite por frame (comece em 8 MB).
- **[BASE]** Criação de muitas entidades dividida em ticks, de forma determinística.
- **[BASE]** Log assíncrono. Nenhuma escrita em disco na thread principal.

Causas de travada, na ordem em que vale investigar: pipeline compilado na hora, alocação grande, carregamento síncrono, vários ticks acumulados no frame, espera de GPU mal colocada.

**Espiral da morte:** limite a 4 ticks por frame. Se passar disso, o jogo desacelera em vez de travar, e o log avisa. Em rede, o host nunca descarta ticks em silêncio.

---

## 10. Latência

- **[BASE]** Leia o input o mais tarde possível, logo antes da simulação.
- **[BASE]** A rotação da câmera usa o input do frame atual, sem esperar o tick.
- **[BASE]** `MAILBOX` quando houver; `FIFO` como reserva. Limitador de quadros próprio.
- **[MEDIR]** `VK_KHR_present_wait`, disponível na GPU de referência, para controlar a fila de apresentação.

---

## 11. Roteiro de investigação

```
1. near bench <cena>            qual etapa passou do orçamento?
2. CPU ou GPU?                  compare os tempos; reduza a resolução:
                                  melhorou → limitado por pixel
                                  igual    → CPU ou geometria
3. tracy-capture + csvexport    qual zona? média alta ou pico?
4. uma hipótese, uma mudança
5. near bench de novo           anote antes e depois no commit
6. near test + near replay --verify   o comportamento é o mesmo?
```

### Enganos comuns

- Medir em `debug`, ou com validation layers ligadas.
- Comparar execuções com entradas diferentes: use replay.
- Comemorar ganho menor que a variação entre execuções: rode ao menos 5 vezes.
- Otimizar para 1 jogador e esquecer 4.
- Trocar determinismo por velocidade sem perceber, por exemplo ao juntar resultados de jobs na ordem de chegada.
