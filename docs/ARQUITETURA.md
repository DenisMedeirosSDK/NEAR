# NEAR: Arquitetura

Engine 3D em C++ moderno, feita para que uma IA desenvolva jogos lendo e alterando código e arquivos de texto. Este documento registra **o que foi decidido e por quê**. Bibliotecas, versões e comandos ficam em [FERRAMENTAL.md](FERRAMENTAL.md); orçamentos e técnicas de desempenho, em [OTIMIZACOES.md](OTIMIZACOES.md).

**Estado (2026-12-25):** fases 0 a 8 concluídas: build, CI, simulação headless determinística com física, snapshot e replay, imagem em janela ou PNG, input por slot, tela dividida, a partida do Coroa, relatos reproduzíveis, assets cozidos com hot reload, materiais PBR, luzes em clusters, sombras, áudio, UI de jogo com menus, animação, partículas, navegação, rede local, o editor e o guia para outras pessoas. A seção 12 traz a ordem de construção.

---

## 1. O que "AI first" significa aqui

A IA trabalha com três coisas: ler arquivos, escrever arquivos e rodar comandos. Tudo no projeto precisa ser alcançável assim, sem MCP, sem editor aberto e sem clicar em nada.

| Princípio | Consequência prática |
| --- | --- |
| **Código da engine e do jogo no mesmo repositório** | O jogo compila junto com a engine. Não existe SDK, engine binária nem API congelada. Se a API atrapalha, muda-se a API e todos os usos no mesmo commit. |
| **O texto é a fonte da verdade** | Cenas, prefabs, materiais, input, UI e configurações são arquivos de texto versionados. Binário, só malha, textura, áudio e o que for gerado. |
| **Tudo que se faz, se verifica por comando** | Compilar, testar, simular, tirar screenshot, medir desempenho e validar dados têm comando com código de saída confiável e saída legível. |
| **O erro explica o conserto** | Mensagens trazem arquivo, linha, valor recebido e valores aceitos. Falha silenciosa é bug. |
| **Explícito é melhor que mágico** | Sem registro automático por construtor estático, sem macros que escondem fluxo, sem comportamento que dependa da ordem de linkagem. `grep` tem que achar tudo. |
| **O editor é opcional** | Ele lê e grava os mesmos arquivos. Nenhum recurso pode existir só no editor. |

O maior risco para uma IA não é escrever o código, e sim **não conseguir ver o resultado**. Por isso a simulação headless, o dump de estado e a captura de imagem vêm antes dos recursos visuais avançados.

---

## 2. Visão geral

### 2.1 Pastas

```
NEAR/
  AGENTS.md  CLAUDE.md          instruções para IA
  CMakeLists.txt  CMakePresets.json  vcpkg.json  launch.vs.json
  cmake/                        funções, triplets e overlay ports
  engine/
    core/                       log, assert, memória, jobs, matemática, ids, arquivos
    data/                       reflexão, JSON, snapshot binário
    input/                      teclado, mouse e controles como dados puros
    platform/                   SDL3: janela e leitura dos dispositivos
    rhi/                        Vulkan: device, memória, comandos, pipelines
    sim/                        World, tick, comandos, eventos, FSM, cenas
    assets/                     formato cozido, carregamento, hot reload
    cook/                       importa as fontes e grava o cozido; o jogo não a inclui
    physics/                    Jolt
    nav/                        malha de navegação e caminhos
    net/                        transporte, replicação
    render/                     cena de render, passes, shaders .slang
    audio/  ui/
  game/
    sim/                        regras do jogo (não conhece tela nem som)
    net/                        o que um jogo em rede precisa saber das regras: a predição
    input/                      dispositivos → jogadores → PlayerCommand
    config/                     arquivos de configuração do próprio jogo
    flow/                       do título ao resultado: menus, pausa e quem joga
    present/                    câmera, HUD, efeitos, sons
  apps/
    near_game/                  executável com janela
    near_headless/              simulação sem GPU, para testes
    near_cooker/                cozinha os assets que mudaram
    near_listen/                grava o que se ouviria
    near_editor/                a janela do editor
  editor/                       a lógica do editor, sem janela: documento, inspetor, gizmos
  tools/                        near.py (CLI)
  assets/                       fontes: .json, .glb, .png, .wav, .rml
  tests/                        unitários, cenários, replays, imagens de referência
  docs/
  .near/                        tudo que é gerado (fora do git)
```

### 2.2 Camadas

Cada módulo é uma biblioteca estática do CMake. As dependências só descem, e quem impõe isso é o `target_link_libraries`, não a disciplina.

```
apps                near_game · near_headless · near_editor ─► editor
game                game/present · game/flow ─► game/input ─► game/sim · game/config
apresentação        render · audio · ui             │
simulação           nav · physics · net · sim ◄─────┘
base                assets · data · input · platform · rhi
                    core
só ferramentas      cook (importa as fontes; usa assets, data e core)
```

**Regra central:** `sim`, `physics`, `nav`, `net` e `game/sim` nunca dependem de `platform`, `rhi`, `render`, `audio` ou `ui`. O `near_headless` linka só o lado da simulação; se alguém quebrar a regra, ele deixa de compilar.

### 2.3 Um frame

```
1. platform    lê os dispositivos
2. input       converte em PlayerCommand, um por jogador e por tick
3. sim         roda 0..N ticks fixos de 1/60 s
                 a. aplica comandos
                 b. sistemas de jogo pré-física
                 c. física (Jolt)
                 d. contatos viram eventos, ordenados
                 e. sistemas pós-física, FSMs e consumo de eventos
                 f. criação/destruição adiada; hash do estado (quando ligado)
4. extract     copia o necessário para render, interpolando entre os 2 últimos ticks
5. render      uma passagem por View (cada jogador local tem a sua)
6. audio · ui
```

A ordem dos sistemas é uma lista escrita à mão em **uma** função (`game/sim/tick.cpp`). Lendo essa função se entende o tick inteiro.

---

## 3. Convenções fixas

Mudar qualquer uma destas depois custa caro.

| Tema | Convenção |
| --- | --- |
| Eixos | Mão direita, **Y para cima**, câmera olha para **-Z**. Igual ao Jolt e ao glTF, então não há conversão na importação. |
| Unidades | Metro, quilograma, segundo, radiano. Graus só em arquivo de dados, com sufixo `_deg`. |
| Profundidade | Reverse-Z, faixa 0..1, `D32_SFLOAT`, plano distante infinito. |
| Clip do Vulkan | Viewport com altura negativa, resolvido dentro do `rhi`. Nenhum shader inverte Y. |
| Cor | Iluminação em linear HDR; sRGB só na entrada de texturas de cor e na saída. |
| Quatérnio | `x, y, z, w` em arquivos e dumps. O construtor do GLM recebe `w` primeiro: converta apenas em `core/math`. |
| Namespace | `nr`. **Não use `near` nem `far`** como identificador: os headers do Windows os definem como macro. Use `z_near` e `z_far`. |
| Idioma | Código, nomes de arquivo e chaves JSON em inglês. Documentação em português. |
| Nomes | `PascalCase` para tipos, `snake_case` para funções, variáveis e arquivos, `kPascalCase` para constantes. |

---

## 4. Simulação

### 4.1 World

Todo o estado do jogo vive em `nr::World`: registro de entidades (EnTT), sistema de física (Jolt), número do tick, RNG e filas de eventos. **Não existe estado de simulação em variável global, `static` ou singleton.**

Isso permite salvar e restaurar por completo, criar dois mundos no mesmo processo (cliente e host num teste de rede) e rodar testes em paralelo. Um teste permanente cria dois `World` e confere que um não afeta o outro.

### 4.2 ECS

- Componente é `struct` de dados simples, sem métodos com regra de jogo e sem ponteiro para outra entidade; use `EntityRef`.
- Sistema é função livre: `void update_doors(World& w)`.
- Hierarquia usa um componente `Parent`, e o transform global é calculado por sistema. Não há classe `GameObject` nem herança de entidades.
- Criar e destruir entidades durante iteração passa pela fila adiada.
- O EnTT é usado direto, sem wrapper que esconda a API.

### 4.3 Determinismo

Meta: **mesmo binário, mesma cena e mesmos comandos produzem o mesmo estado, tick a tick.** Daí saem replays, testes de regressão e relatos de bug reproduzíveis, exatamente o que a IA precisa para confirmar um conserto.

- Passo fixo de 1/60 s. O tempo real nunca entra na simulação.
- RNG próprio, guardado no `World`. Proibidos `rand`, `std::random_device` e as distribuições da `std`, cujo resultado varia entre implementações.
- Não itere `unordered_map` quando a ordem afetar o resultado.
- Callbacks de contato do Jolt chegam de várias threads, em ordem não determinística. Eles só gravam num buffer, que é **ordenado** antes de virar evento. O mesmo vale para a lista de corpos ativos e para queries de broadphase.
- Corpos e constraints são criados, alterados e removidos sempre na mesma ordem.
- Compilar com `/fp:precise` (MSVC) ou `-ffp-model=precise -ffp-contract=off` (Clang/GCC).

Determinismo **entre plataformas** (Windows contra Linux) não é meta inicial. O Jolt oferece a opção por cerca de 8% de custo, mas o port do vcpkg a desativa. Só é necessária com lockstep ou rollback entre sistemas diferentes; o caminho está em FERRAMENTAL, seção 3.

### 4.4 Eventos

Evento é uma `struct` pequena que informa que algo **já aconteceu**: `CollisionBegan`, `PlayerDied`, `DoorOpened`.

- Uma fila tipada por evento, dentro do `World`. Produtores escrevem; consumidores leem em ponto definido do tick.
- Sem classe base virtual, sem `clone()` e sem callback imediato. A entrega imediata esconde quem chamou quem, muda o resultado conforme a ordem de inscrição e quebra o replay.
- Evento não é ordem. Para mandar algo acontecer, chame a função ou escreva no componente.
- Áudio, partículas e HUD consomem eventos da simulação e nunca escrevem nela.
- `--dump-events` grava tudo em JSONL: dá para ver o fluxo do jogo em texto. Cada evento tem a ordem de emissão no tick (`seq`), comum a todos os tipos.
- Referências a entidades em eventos, cenas e dumps são nomes (`"door_01"`). Entidades destruídas continuam nomeáveis até o fim do tick seguinte, para os eventos sobre elas (um corpo do Jolt sai um passo depois da entidade).

### 4.5 Máquinas de estado

O estado é um `enum class` dentro de um componente, e as transições ficam numa tabela `constexpr`:

```cpp
enum class DoorState : uint8_t { Closed, Opening, Open, Closing };

constexpr Transition<DoorState, DoorTrigger> kDoorTable[] = {
    { DoorState::Closed,  DoorTrigger::Use,      DoorState::Opening },
    { DoorState::Opening, DoorTrigger::Finished, DoorState::Open    },
    { DoorState::Open,    DoorTrigger::Use,      DoorState::Closing },
    { DoorState::Closing, DoorTrigger::Finished, DoorState::Closed  },
};
```

A tabela é lida por `advance(kDoorTable, door.state, DoorTrigger::Use)`, de `engine/sim/fsm.h`: muda o estado e devolve `true`, ou ignora o gatilho que a tabela não prevê. O exemplo completo é `game/sim/doors.cpp`.

Por ser dado puro, ela entra em snapshot, replay, rede e dump sem código extra. Hierarquia, quando necessária, é um estado pai na tabela. Servem-se disso gameplay, fluxo do app (menu, jogo, pausa) e animação.

### 4.6 Guiado por dados

- Valores de balanceamento, definições de itens, inimigos e armas ficam em `assets/`, não no código.
- Regras ficam em C++. JSON não vira linguagem de programação: se um arquivo de dados precisar de `if`, a lógica vai para um sistema.
- Dados são validados no carregamento e por `near check`: campo desconhecido, referência quebrada e valor fora da faixa são **erros**.

### 4.7 Reflexão

Cada componente é descrito uma vez, ao lado da definição:

```cpp
struct Health { float current = 100.f; float max = 100.f; };
NR_REFLECT(Health, current, max)
```

Essa descrição alimenta JSON, snapshot, dump, inspetor do editor e replicação. A lista de componentes e eventos existentes fica em um único arquivo, explícita: `game/sim/schema.cpp`. A reflexão nativa do C++26 já existe no GCC 16, mas não no toolset MSVC instalado; quando houver suporte nos compiladores usados, troca-se o interior da macro sem tocar nos usos.

---

## 5. Formato de cena

```json
{
  "version": 1,
  "entities": {
    "floor": {
      "transform": { "position": [0, 0, 0] },
      "collider": { "shape": "box", "half_extents": [20, 0.5, 20] },
      "rigid_body": { "motion": "static" }
    },
    "crate_01": {
      "prefab": "prefabs/crate.json",
      "transform": { "position": [2, 4, 0] }
    }
  }
}
```

- **O id da entidade é um nome legível** e único na cena. `crate_01` diz algo à IA e ao revisor; um GUID, não.
- **Prefab** é um arquivo `{"version": 1, "components": {...}}`. A entidade da cena o cita em `"prefab"` e sobrescreve campos; `"mover": null` remove um componente que o prefab tem. Prefab não contém prefab.
- **Aparência e câmera também são da cena.** `visual` diz como a entidade é desenhada: por padrão, a forma do `collider`; ou caixa, esfera ou cápsula com `size`; ou um arquivo em `model` (`"models/crate.glb"`), que traz forma, tamanho e materiais próprios. `material` (`"materials/gold.json"`) troca o material de qualquer um deles, e `color` (sRGB) multiplica a cor. `viewpoint` faz da entidade uma câmera que olha para `target`. `light` faz dela uma lâmpada: `point` ou `spot`, com `range` obrigatório, porque o alcance é o que decide o custo. `emitter` faz sair dela, o tempo todo, as partículas de um efeito (`"effects/fire.json"`). `environment`, um por cena, diz o sol, a luz do céu, a cor do fundo e a exposição; sem ele, vale um dia comum. São dados puros em `engine/sim`: a simulação só os carrega, e quem os lê é `game/present`, que interpola os dois últimos ticks.
- **Jogador entra na cena por `player_start`.** Quando um slot começa a mandar comandos e ainda não tem entidade, o ponto de partida dele cria `player_<slot>` a partir do prefab citado, no fim do tick. Quem joga está em `World::players.active`, que também vai no snapshot.
- **Caminho de asset em componente é `AssetRef`.** Carregar a cena falha, com linha e coluna, quando o arquivo não existe.
- **Assets são referenciados por caminho lógico** (`models/crate.glb`). O arquivo cozido tem o mesmo nome, com `.cooked` no fim, e o jogo guarda o hash do caminho para não comparar texto a cada tick. `near mv` move o arquivo e corrige as referências; `near check` acusa as quebradas.
- Só se grava o que difere do padrão ou do prefab. Entidades em ordem alfabética, componentes na ordem do schema, campos na ordem da declaração.
- A escrita é **canônica** (campos na ordem da declaração, indentação de 2 espaços, números na forma exata mais curta: `0.1`, nunca `0.10000000149011612`) e sai de um único serializador, usado por CLI e editor. Salvar sem alterar nada não gera diff.
- `version` permite migração automática.

---

## 6. Multiplayer local

"Local" aqui cobre dois casos: **mesma tela** (até 4 jogadores, tela dividida ou câmera compartilhada) e **rede local**. O primeiro veio na fase 3, e o segundo, na 6. Os dois se misturam: cada PC da partida pode ter mais de uma pessoa.

### 6.1 Regras válidas desde o primeiro dia

1. **Não existe "o jogador".** Nada de `get_player()`. Existe `PlayerSlot` (0..7) e sempre se itera sobre os slots ativos, mesmo em jogo de um só.
2. **A simulação só enxerga `PlayerCommand`.** Teclado, controle, replay, bot e rede são fontes intercambiáveis.
3. **O comando é quantizado antes de ser usado**, também no jogo local. Assim, local, replay e rede processam os mesmos bits.
4. **O render recebe uma lista de `View`** (câmera, retângulo, slot). Um jogador é uma lista de tamanho 1.
5. **HUD e ouvinte de áudio são por slot**, não globais.
6. **Pausa, menu e desconexão de controle têm um slot dono.**

```cpp
struct PlayerCommand {
    uint32_t tick;
    int8_t   move_x, move_y;    // -127..127
    int16_t  yaw, pitch;        // ângulo absoluto quantizado
    uint32_t buttons;           // máscara de ações, não de teclas
};
```

A câmera local usa o input bruto do frame, para não acrescentar latência; a simulação usa o valor quantizado.

### 6.2 Mesma tela

Cada dispositivo entra em um slot ao apertar um botão (*press to join*). O mapa de ação para tecla ou botão é JSON (`assets/config/controls.json`), com nomes por posição: `w`, `south`. Teclado e mouse formam um slot; cada controle, outro. O botão que entra não age no jogo.

Controle desconectado não tira ninguém da partida: o slot fica parado, e o próximo dispositivo livre que apertar um botão o assume.

### 6.3 Rede local

- **Quem abre a partida é o host, com autoridade, e joga como os outros.** Não há servidor à parte (pedido do usuário). Se ele sai, a partida acaba para todos.
- Quem entra recebe o estado completo, o mesmo do snapshot. Por isso a conexão confere antes a versão do protocolo, o formato do estado e o hash das cenas e prefabs.
- O cliente não acerta o relógio com o do host: este tem uma fila de comandos por cliente, consome um por tick e, se falta, repete o último.
- Clientes enviam comandos a 60 Hz, repetindo os últimos para tolerar perda. O host responde com snapshots em delta a 30 Hz, contra o último que o cliente confirmou.
- O snapshot leva todos os componentes (`engine/net/world_state.h`), comparados byte a byte com o que o cliente já tem: o que não mudou não ocupa nada, e não há lista do que replicar para esquecer de atualizar. Um componente que muda sempre pode ter uma forma menor, em `engine/sim/wire.h`: o `Transform` vai em 15 bytes, com milímetros. A arena com 4 jogadores custa cerca de 12 KB/s por cliente.
- **O cliente tem um `World` comum, que não simula**: `Client::tick` o leva ao tick seguinte do host, com os eventos dele, e `game/present` não sabe que há rede (`engine/net/playback.h`). Entre dois snapshots, o que se move é interpolado; o resto e os eventos já são os do segundo. Quem anda mais de 1 m por tick foi posto em outro lugar, e não passa pelo meio.
- **Eventos vão no snapshot**: todos os que aconteceram desde o último confirmado. Quem o recebe tem todos os anteriores, e cada um acontece uma vez, no tick certo.
- O atraso da exibição se ajusta sozinho: se falta o próximo tick, o cliente espera um; se sobra por dois segundos, adianta alguns. Com 100 ms e 5% de perda, fica cerca de 180 ms atrás do host.
- **O próprio personagem não espera a rede.** O cliente interpola as outras entidades e prevê **só** os jogadores daquela máquina (`game/net/prediction.h`): um segundo `World` recebe o estado mais novo do host e refaz nele os comandos ainda não confirmados, com as mesmas funções da simulação (`walk_player`, `start_push`) e o `CharacterVirtual` do Jolt, que anda sem um passo da física. Com o caminho livre, o resultado é o do host. O que não se prevê (um empurrão, o corpo de outro jogador, uma caixa) vira correção, que some aos poucos em um quarto de segundo. Custa 0,04 ms por tick, 0,2 no p99.
- `ITransport` tem duas implementações: `Loopback`, em memória e com atraso e perda simulados, e `ENet`. O jogo em uma só máquina não passa pela rede.
- **`game::Online` (`game/net/online.h`) é tudo o que o jogo sabe da rede**: ou é o host, e soma os comandos dos outros antes de cada tick, ou entrou na partida de alguém, e segue o host em vez de simular. Cada slot é o mesmo em todas as máquinas: as pessoas ficam com os mais baixos que estão livres, e os robôs, com os mais altos.
- Só o host começa a partida e o que vem depois dela. Pausar em rede não para o jogo: quem pausou fica parado.
- **Descoberta** (`engine/net/discovery.h`): quem procura pergunta por broadcast, em cada rede da máquina, duas vezes por segundo (porta UDP 47601), e cada host responde só a quem perguntou, com nome, porta, jogadores e vagas. Assim, só o host precisa da permissão do firewall. A lista mostra também as partidas de outra versão: quem tenta entrar lê o motivo da recusa. Uma partida some 1,5 s depois de parar de responder.

**Por que não lockstep ou rollback:** exigem determinismo perfeito e, no rollback, ressimular toda a física várias vezes por frame. Na rede local a latência é baixa e o host autoritativo resolve com menos risco. O determinismo e os snapshots deixam a porta aberta se o jogo for, por exemplo, de luta.

### 6.4 Partida

As regras do jogo de referência estão em [JOGO.md](JOGO.md), e o código em `game/sim/match.h`. A cena que tem um componente `match` tem partida; sem ele, os jogadores só andam. Os valores (pontos, tempos, alcance do empurrão) são campos dos componentes `match`, `crown` e `player_controlled`, e a cena ou o prefab os muda.

O caminho do título ao resultado e de volta é uma tabela de estados em `game/flow/flow.cpp`: `title`, `network`, `address`, `connecting`, `lobby`, `playing`, `paused`, `results`, `problem` e as opções. Ela não conhece janela nem desenho: lê os dispositivos, diz o que a simulação recebe a cada tick e descreve a tela em dados, que `ui/menu.rml` mostra. Por isso um teste a percorre inteira só com input. Os menus ficam fora da simulação: pausado, nenhum tick roda, e cada partida começa de um `World` novo, para o replay ter só ela. Quem pede o início da partida à simulação é o fluxo, com `kStart`, que nenhum dispositivo envia. As opções e o último endereço digitado ficam em `.near/settings.json`.

O fluxo também não conhece a rede. Quem o usa diz, a cada quadro, o que ela mostra (`game::Network`: partidas achadas, slots de outras máquinas, se foi aceito, por que acabou), e ele responde o que fazer: abrir a partida, entrar numa ou sair (`Flow::Outcome`). Na sala de espera em rede, o `World` do host já roda, com todos parados, porque é por ele que cada um vê quem chegou; a partida começa de um `World` novo, como sempre. As pessoas de um computador entram antes de procurar a partida, que reserva um lugar para cada uma.

A simulação não vira a câmera de ninguém: ela emite `PlayerPlaced` com a direção do ponto de partida, e quem envia os comandos daquele slot (dispositivo, bot, teste) passa a olhar para lá.

O placar é um documento por `View`: `assets/ui/hud.rml` e `hud.rcss` têm as palavras e a aparência, e `game/present/hud.h` diz a cada um os dados do seu jogador. O ImGui fica só no painel do F1.

---

## 7. Física

- Jolt é usado **diretamente** dentro de `engine/physics`. O resto da engine conversa por funções e tipos próprios (`BodyDesc`, `RayHit`).
- A fronteira existe para manter headers do Jolt fora do projeto, centralizar o determinismo e poder testar. **Não é uma abstração para trocar de motor**: sem interface virtual e sem mínimo denominador comum. Se o jogo precisar de algo do Jolt, exponha.
- O Jolt usa o job system da engine, por um adaptador de `JobSystemWithBarrier`. Um só pool de threads no processo.
- Personagens usam `CharacterVirtual` com corpo interno, para que sensores, raycasts e os outros personagens os enxerguem. O componente é `character`: o jogo escreve nele a velocidade desejada, e o passo da física resolve gravidade, degraus, rampas, paredes e empurrão em caixas, antes do passo do Jolt. Ele não combina com `rigid_body` na mesma entidade.
- Camadas de colisão em uma tabela única (`engine/physics/physics.cpp`): `static`, `dynamic`, `character`, `projectile`, `sensor`, `debris`. Na cena, `rigid_body.layer` vale `default` (static ou dynamic, conforme o movimento), `character`, `projectile`, `sensor` ou `debris`.
- Entidade com `rigid_body`, `collider` e `transform` ganha corpo no passo seguinte. Corpo dinâmico escreve posição e rotação no `Transform`; o cinemático segue o `Transform`.
- Os contatos viram `CollisionBegan` e `CollisionEnded` por par de corpos, em ordem fixa. O Jolt informa como removido o contato de corpo que adormece; para o jogo, ele continua encostado até acordar sem retomar o contato ou sumir.
- **Snapshot:** a física é uma seção própria (`physics`). Os `BodyID` são escolhidos pela engine (lista livre e números de sequência salvos), não pelo Jolt. Na restauração, um `PhysicsSystem` novo recebe os corpos com os mesmos ids e as configurações da criação, e só então o `RestoreState` do Jolt devolve posições, velocidades, sono e cache de contatos. Assim, corpos criados ou removidos depois do snapshot não deixam resto.

### Navegação

- `engine/nav` diz por onde se anda e o caminho de um lugar a outro. O Recast faz a malha com os triângulos dos corpos estáticos, tirados do próprio Jolt em ordem de entidade, e o Detour procura o caminho. Os mesmos corpos dão a mesma malha.
- **A malha não é estado.** Ela sai do que o `World` já tem, então não entra em snapshot: quem precisa guarda a sua e a refaz quando `Mesh::fits` diz que os corpos estáticos mudaram.
- **Porta é uma passagem (`Gate`)**: um pedaço da malha que se fecha na hora da busca, sem refazer nada. São até 15.
- Corpos dinâmicos, como as caixas, não estão nela.
- `game::Bots` (`game/sim/bot.h`) vai assim até a coroa. Fugindo com ela, ainda se guia pelo que vê à frente.

## 8. Renderização

- **Vulkan 1.3**, com dynamic rendering, synchronization2, timeline semaphores, descriptor indexing e buffer device address. São recursos de base: a engine se recusa a iniciar sem eles, dizendo qual falta.
- `rhi` é uma camada fina e **assumidamente Vulkan**: reduz repetição, cuida de sincronização e destruição adiada, e não finge ser multi-API.
- **Bindless**: um conjunto global com todas as texturas, e materiais são índices nele. Buffers não usam descritor: o shader recebe endereços (*buffer device address*) em push constants.
- **GPU-driven em etapas**: começa com culling na CPU e draw indireto; o culling em compute entra quando a medição pedir.
- **Skinning** em compute (`engine/render/shaders/skin.slang`), uma vez por quadro: a instância diz onde está a pose dela em `Frame::joints`, e o passe `skin` grava os vértices já movidos no fim do mesmo buffer das malhas. Views, sombras e níveis de detalhe os desenham como a qualquer malha, no mesmo draw. Só se move o que alguma view ou sombra mostra.
- **Forward+ em clusters**: cada view é cortada em 16×9 colunas e linhas da tela e 24 fatias de profundidade, e a CPU monta a lista das luzes que alcançam cada pedaço (`engine/render/clusters.h`). O pixel soma só as do pedaço dele. Um teste compara com o quadro em que todo pixel soma todas as luzes: são iguais. Até 1023 luzes por quadro.
- **Sombras de lâmpada** só com `"shadow": true`. A cena é vista da luz num atlas de 4096², em pedaços de 512²: um para spot de até 120°, seis para as outras (`engine/render/shadows.h`). Como não dependem da câmera, servem a todas as views, e um pedaço só é refeito quando muda o hash da luz e de tudo o que ela alcança. Cabem 64; passar disso é erro. O `visual` da própria lâmpada não faz sombra.
- **Sombra do sol em cascatas**: o que cada câmera vê é cortado em trechos de distância, e o sol olha para cada um com uma imagem própria (`engine/render/sun.h`). O tamanho do trecho não depende da câmera, e a imagem anda só em pixels inteiros, presa ao mundo: a borda da sombra não treme. Um trecho passa ao seguinte aos poucos.
- **Partículas** (`engine/render/particles.h`) são quadrados virados para a câmera, desenhados depois da cena, sem gravar profundidade, do mais distante ao mais próximo em cada view. A mistura é pré-multiplicada: `glow` 0 cobre o que está atrás, 1 só soma luz, e fogo e fumaça saem no mesmo draw. As que não têm luz própria recebem a da cena, com sombra, calculada uma vez por partícula.
- **`assets/config/quality.json`** diz, para 1, 2 e 4 views, quantas amostras, cascatas, pixels e metros de sombra cada uma tem, e que parte das partículas aparece. `near check` o valida, e ele recarrega com o jogo aberto.
- Passes declaram o que leem e escrevem, em ordem escrita à mão; as barreiras saem dessa declaração. A ordem do quadro está em `Renderer::Impl::record` (`engine/render/renderer.cpp`), e a declaração, em `engine/render/passes.h`. Um render graph completo só se a lista de passes justificar.
- O pré-passo grava só a profundidade, e o passe da cena desenha apenas o que é igual a ela: cada pixel é iluminado uma vez. Os dois usam o mesmo vertex shader, com posição `[[vk::invariant]]`.
- **MSAA** de 4 amostras com 1 ou 2 views e de 2 com mais (`assets/config/quality.json`); se a GPU não tem, vale a mais próxima acima. As amostras viram um pixel dentro do `tonemap`, já em cor de tela: misturadas ainda em luz, uma lâmpada apagaria as vizinhas e a borda continuaria serrilhada.
- A cena é desenhada como luz, sem limite, numa imagem de 16 bits por canal em ponto flutuante. O passe `tonemap` aplica a exposição e o Khronos PBR Neutral, que mantém a cor do material e só comprime o que passa de 0,8; os operadores do tipo filme mudariam as cores que identificam os jogadores.
- **Materiais PBR** com metal e rugosidade, como no glTF: GGX com sombreamento de Smith para o reflexo e Lambert para o resto, em `engine/render/shaders/brdf.slang`. Nenhum material devolve mais luz do que recebe, e um teste integra o shader real para provar. O céu entra como luz de cima e de baixo, com reflexo aproximado, até haver iluminação indireta. O relevo das normais usa as derivadas do pixel, então a malha não carrega tangentes.
- Render lê a cópia extraída da simulação, nunca o `World`: um `render::Frame` de dados puros, com instâncias, sol e a lista de `View`.
- As views são desenhadas numa imagem da própria engine, depois copiada para a janela ou para o PNG do `near shot`. Os dois mostram o mesmo quadro. Com mais de uma view, uma linha preta de 2 pixels as separa; com 3 jogadores, o quarto que sobra fica preto.
- Renderiza sem janela, o que torna `near shot` possível.
- Mesh shaders e ray tracing são opcionais e futuros. A máquina de referência não os oferece em hardware.

## 9. Assets

- Fonte em `assets/`, resultado cozido em `.near/cooked/`. O runtime carrega só o cozido, e os importadores (glTF) ficam em `engine/cook`, que o jogo não inclui.
- Cozinha incremental, como biblioteca (`cook::cook`) e como CLI (`near cook`). Cada arquivo cozido guarda o hash da fonte, dos arquivos que ela usa e da versão da cozinha (`kCookVersion`, `kCookedFormat`); não há um índice à parte. Um teste acusa mudança no resultado sem versão nova.
- O arquivo cozido leva o hash do próprio conteúdo. Danificado ou de outra versão, o jogo diz qual é e manda rodar `near cook`, que o refaz.
- Malha cozida tem vértices de 16 bytes (`assets::PackedVertex`): posição em 16 bits por eixo dentro de um cubo que as partes do modelo dividem, para que as bordas continuem se encontrando, e normal em octaedro. Vem com até 6 níveis de detalhe, cada um com o erro da superfície em unidades da malha. O render escolhe, por instância e por view, o mais simples cujo erro não passa de um pixel.
- **Modelo que se move** traz esqueleto e clipes no arquivo cozido, e `engine/assets/skeleton.h` dá a pose num instante, mistura duas e calcula as matrizes, por funções puras. A esfera envolvente de cada parte vale para todas as poses dos clipes, para o culling não cortar um braço esticado.
- **Material** é um JSON em `assets/materials/`, que o jogo lê direto, como cena e prefab (`engine/assets/material.h` lista os campos). `near check` acusa campo desconhecido, valor fora da faixa e textura que não existe.
- **`tile_meters`** no material repete as texturas a cada tantos metros em cada face de uma caixa, seja qual for o tamanho dela: a mesma pedra serve ao degrau e ao muro. Sem ele, vale o que a malha traz.
- **O fim do nome diz o que a textura guarda**: `_normal` são normais (verde para cima); `_surface` traz oclusão, rugosidade e metal em vermelho, verde e azul; qualquer outro nome é cor. Usar uma no lugar da outra é erro.
- Textura cozida é BC7 (cor em sRGB, ou dados) ou BC5 (normais), com todos os mipmaps: um quarto da memória do original. A média dos mipmaps é feita em luz, e a das normais, em direção.
- `near run`, `shot`, `bench`, `check` e os testes cozinham antes o que mudou. Executáveis chamados direto leem o que houver em `.near/cooked/`.
- **Hot reload** de shader, textura, material, malha, cena, prefab, controles, qualidade, sons, efeitos e documentos de UI com o jogo aberto pelo `near run`. Quem vigia os arquivos é a CLI (`tools/nearlib/watch.py`), porque o jogo não tem importador nem compilador: ela cozinha ou compila e avisa por um arquivo (`game/present/changes.h`). O jogo troca o recurso no lugar, com o mesmo id; se o novo é inválido, fica o anterior e o erro aparece na tela até ser corrigido.
- **Som** é `.wav` na fonte, de qualquer taxa, e cozido em 48 kHz e 16 bits. Com um canal, o mixer o põe no lado certo.
- Mudar a cena ou um prefab que ela usa começa outra partida: o replay precisa partir de uma cena só. Os jogadores continuam nos seus slots.
- **C++ não tem hot reload.** O jogo reinicia rápido e retoma com `--load-state`. Ver ADR-08.
- Malhas simples (caixas, rampas, terrenos) podem ser geradas por código ou por script Python do Blender em modo background, para a IA criar conteúdo sem interface.

### Animação dos jogadores

- `game/present/animation.h` decide a pose de cada jogador depois de cada tick, lendo o estado e os eventos, e nada volta para a simulação: um teste compara o hash com e sem ela. `Extractor` guarda um `Animator` por jogador e interpola a pose entre os dois últimos ticks.
- O corpo tem quatro estados (`Motion`), em tabela: no chão, pulo, queda e vitória. Parado, andando e correndo são um só: a velocidade mistura os clipes, e a distância andada move os passos. As pernas viram para onde o corpo vai, e o peito segue o olhar. O empurrão entra por cima, só da cintura para cima.
- De um estado a outro, a pose passa em 0,12 s; ao voltar a um ponto de partida, muda de uma vez.
- O modelo do jogador precisa dos clipes `idle`, `walk`, `run`, `jump`, `fall`, `push` e `win` e das juntas `hips` e `spine`; se falta algum, o erro lista os que há. `python assets/_source/make_character.py` gera o do Coroa. Um modelo com esqueleto que não segue um jogador aparece parado, como foi feito.

### Partículas do jogo

- **`assets/effects/*.json`** descreve um efeito: até 4 emissores, com quantidade, velocidade, queda, tamanho, cor e luz (`engine/assets/effect.h` lista os campos). **`assets/config/effects.json`** liga cada acontecimento do jogo a um deles (`game/config/effects.h`), e o componente `emitter` põe um numa entidade. `near check` valida todos, e eles recarregam com o jogo aberto.
- `game::Effects` (`game/present/effects.h`), dentro do `Extractor`, lê os eventos e os emissores depois de cada tick. De cada partícula guarda só onde e quando nasceu; onde ela está sai de uma fórmula, então qualquer instante entre dois ticks pode ser desenhado. O sorteio é dela, não o do `World`, e um teste compara o hash com e sem ela.
- São até 20 mil ao mesmo tempo; passar disso vira aviso no log. Elas não colidem com nada.

### Áudio

- `engine/audio` tem um mixer próprio, sem thread, dispositivo nem relógio: as mesmas chamadas dão as mesmas amostras, e os testes o escutam assim. O miniaudio só abre a saída e lê arquivos.
- São até 64 vozes. Cheio, sai a de menor prioridade e, entre iguais, a mais baixa.
- O jogo manda ordens (`audio::Sounds`) por uma fila sem trava à thread de áudio. Nenhuma espera a outra, e um som trocado só é destruído quando a thread de áudio já não o usa.
- **`assets/config/sounds.json`** liga cada acontecimento do jogo a um som, com volume, alcance em metros, variação de tom e prioridade (`game/config/sounds.h` lista os campos). `near check` o valida, e ele recarrega com o jogo aberto, assim como cada `.wav`.
- `game::hear` (`game/present/sounds.h`) lê os eventos do tick e decide o que se ouve, em números. Cada som toca **uma vez**, pelo ouvido mais próximo: as caixas de som são as mesmas para todos. O ouvido fica no corpo do jogador e gira com a câmera dele. `near listen` grava e lista o resultado.
- **Música** (`engine/audio/music.h`) é lida do disco enquanto toca, 0,4 s à frente, por uma thread própria; a de áudio só pega o que já está na memória, e disco lento vira silêncio, nunca espera. Repete sem emenda, e uma dá lugar à outra depois de sumir em meio segundo. `music_waiting` e `music_match`, no `sounds.json`, dizem qual toca fora e dentro da partida. O arquivo é aberto só a cada leitura, para que `near cook` possa trocá-lo.
- **Volumes:** geral, efeitos e música (`audio::Volumes`), no menu de opções.
- Sem placa de som, `Output::open` falha e o jogo segue em silêncio, com aviso.

### UI de jogo

- **Documentos** em `assets/ui/`, em RML e RCSS, parecidos com HTML e CSS. O RmlUi os lê e os dispõe, e os headers dele não saem de `engine/ui`. `ui/base.rcss` traz a fonte e o básico que o RmlUi não supõe; `ui/sample.rml` mostra o que dá para fazer.
- **O documento só mostra dados.** Quem o abre dá um objeto JSON, e `{{ points }}` no texto é um membro dele; `data-for`, `data-if` e `data-class-x` fazem listas e condições. O documento não lê o `World` nem muda os dados. Todos usam `<body data-model="data">`.
- **`sample.json` ao lado de `sample.rml`** é o exemplo do que ele mostra: com ele, `near shot ui/sample.rml` desenha o documento sem jogo, e `near check` o abre sem GPU.
- **Problema em documento é erro**: tag trocada, propriedade que não existe, dado que falta, figura que não foi cozida ou efeito que a engine não desenha. `Ui::open` recusa o documento e lista tudo como `ui/menu.rml:12: motivo`. Quando o RmlUi não diz a linha, ela só aparece se o trecho citado estiver em uma única.
- **Sai do módulo como dado puro**: `render::UiLayer`, uma lista de triângulos em pixels, com recorte e textura. O passe `ui` a desenha depois do tone mapping, e por cima dela o ImGui, com o mesmo código. Texto e figuras são texturas do renderer.
- **Mudar um `.rml` ou `.rcss` muda a tela com o jogo aberto.** Se o novo tem problema, fica o anterior, e o motivo aparece na tela (`ui/notes.rml`). Trocar a fonte pede reiniciar.
- **Sem mudança de dado, nada é refeito**: `Document::set_data` compara com o que já tinha, e um teste conta os layouts e os triângulos.
- Cada documento ocupa um retângulo da tela (`Place`), e `1dp` é um pixel numa view de 1080 de altura (`ui::scale_for`).
- Faltam sombra, filtro, máscara, gradiente livre e recorte em canto redondo. A transparência é misturada em luz, então o branco translúcido clareia mais do que num navegador.

### Editor

- **O documento é um `World` que nunca simula** (`editor/document.h`). Cada mudança altera a cena em JSON, monta um `World` novo pelo leitor de cenas do jogo e grava pelo serializador de sempre. Por isso o que o jogo recusaria, o editor também recusa, com o mesmo motivo, e salvar sem mudar nada não gera diff. Custa 1 ms na arena.
- **Desfazer guarda o texto da cena** a cada passo, até 64 MB. Um arrasto inteiro é um passo só.
- **O inspetor não conhece componente nenhum.** A reflexão diz o tipo de cada campo (`engine/data/describe.h`), e um componente novo aparece por estar em `game/sim/schema.cpp`. Se os valores padrão dele não são aceitos, `nr_start` diz com quais começar.
- **O arquivo pode mudar por fora**, por exemplo por uma IA, com o editor aberto. Sem nada por salvar, o editor mostra o novo; com mudanças dos dois lados, pergunta com qual ficar. Salvar nunca escreve por cima do que não foi visto.
- **Jogar abre o `near_game` em outro processo**, com a cena como está na tela. Uma queda do jogo não leva o editor. O que não foi salvo vai para `.near/drafts/`, um arquivo por conteúdo, para que o relato de uma partida continue podendo ser refeito.
- A lógica fica em `editor/`, sem janela, e os testes a usam com mouse e teclado feitos de código. O jogo e a engine não incluem nada dela.

## 10. Erros, memória e threads

- **Erro esperado** (arquivo ausente, dado inválido, rede): `std::expected<T, Error>`, e `Error` traz contexto.
- **Bug**: `NR_ASSERT`, que registra condição, valores e pilha e encerra. Em headless, o processo sai com código diferente de zero, sem abrir diálogo.
- Exceções não são usadas no fluxo. Se uma biblioteca lançar, captura-se na fronteira do módulo.
- Dono único por padrão (`std::unique_ptr` ou handle). `shared_ptr` exige comentário justificando.
- Recursos de GPU usam handle com geração, e a destruição espera os frames em voo.
- Um job system (enkiTS). Nada de `std::thread` avulsa, fora a E/S de arquivo e as threads internas do áudio.

---

## 11. Decisões (ADR)

Origem: **M1** e **M2** = os dois documentos de referência que deram início ao projeto (modelo_01 e modelo_02, já avaliados e removidos), **N** = conclusão própria.

| # | Decisão | Origem | Por quê | Rever quando |
| --- | --- | --- | --- | --- |
| 01 | Monorepo, engine e jogo compilados juntos | N | É o requisito central: a IA altera os dois lados no mesmo commit | Houver vários jogos com ciclos próprios |
| 02 | Vulkan 1.3 direto | M2 | M1 propõe SDL_GPU, mais simples, mas sem bindless nem contagem de draws vinda da GPU, e ray tracing e mesh shaders não estão nos planos próximos deles. As validation layers ainda devolvem erro em texto, ideal para IA | Console ou macOS virarem alvo |
| 03 | API C do Vulkan com volk e VMA, sem Vulkan-Hpp nem vk-bootstrap | N | M2 sugere Vulkan-Hpp com RAII. Ele pesa na compilação, e RAII por escopo não resolve recurso ainda em uso pela GPU. O vk-bootstrap saiu na 2.2: a escolha da GPU com a lista do que falta em cada uma é o centro da criação do device, e o código próprio tem cerca de 300 linhas | Não previsto |
| 04 | SDL3 só como plataforma | M1 | Janela, controles e vários dispositivos prontos em Windows e Linux | Não previsto |
| 05 | Slang para shaders | M2 | Módulos e generics; com SPIR-V como único alvo, o SDL_shadercross do M1 perde a razão de ser | Não previsto |
| 06 | EnTT | M1 | Simples, sem framework por cima. flecs foi considerado: tem JSON e relações prontos, mas traz modelo de execução próprio | Consultas por relação virarem gargalo |
| 07 | FSM própria como dado; sem HFSM2 | M2 alterado | A ideia do M2 é boa. A biblioteca guarda o estado em objeto próprio, fora do ECS, e erra com mensagens longas de template | FSMs hierárquicas ficarem complexas |
| 08 | Sem DLL recarregável nem Live++ | N | M1 sugere. Estado estático, vtables e mudança de layout quebram de forma sutil. Reiniciar em segundos com estado salvo é confiável e serve a humano e IA | Reinício passar de 5 s |
| 09 | Eventos como filas tipadas | M2 alterado | O `EventBus` virtual com entrega imediata é difícil de rastrear e quebra o determinismo | Não previsto |
| 10 | Jolt com fronteira fina, sem interface trocável | M1/M2 alterado | Os dois pedem isolamento para trocar de motor. Essa troca quase nunca ocorre, e a abstração custa todo dia | Não previsto |
| 11 | Host autoritativo na rede local | N | Os modelos quase não tratam de multiplayer. Ver 6.3 | O jogo exigir rollback |
| 12 | Reflexão por macro explícita | M1 | Legível, sem etapa de geração de código | MSVC, Clang e GCC tiverem reflexão estável |
| 13 | JSON como único formato de texto estruturado | N | M2 mistura JSON e YAML; dois formatos, dois parsers e duas classes de erro | Não previsto |
| 14 | Nome e caminho legíveis em vez de GUID | N | M1 sugere GUID ou hash. A IA lê e escreve nomes, e o hash é gerado na cozinha | Renomeações em massa virarem problema |
| 15 | Sem linguagem de script | N | Lua ou AngelScript duplicaria a API. O ganho seria evitar compilação, então otimizamos a compilação | Houver suporte a mods |
| 16 | Simulação headless antes do render | N | Sem ela a IA não consegue se verificar | Não previsto |
| 17 | Editor separado, por último | N | Pedido do projeto. Ele é cliente dos mesmos arquivos e do mesmo serializador | Não previsto |
| 18 | C++23, sem módulos | M1/M2 alterado | `expected`, `print` e *deducing this* testados no toolset. Módulos (citados no M2) ainda complicam clangd, builds incrementais e bibliotecas | Ferramentas amadurecerem |

### Avaliação dos modelos

| | modelo_01 | modelo_02 |
| --- | --- | --- |
| **Melhor parte** | Visão completa: pipeline de conteúdo, sanitizers, testes, CI, armadilhas e roadmap | Direção técnica 3D: Vulkan, Slang, e os três pilares (estados, dados e eventos) |
| **Fraquezas** | Guiado por equivalências com Unreal; inclui 2D; SDL_GPU limita a engine | Não cobre testes, CI, áudio, cozinha de assets nem sanitizers; recomenda Optick, sem release desde 2022; eventos com alocação e virtual |
| **Falta nos dois** | Fluxo de trabalho para IA, verificação headless, multiplayer local, animação, navegação, orçamento de desempenho | (idem) |

---

## 12. Ordem de construção

As etapas de cada fase e os pontos de commit estão em [PLANO.md](PLANO.md). Cada fase termina com algo jogável ou executável e com testes. Não comece a próxima com a atual quebrada.

| Fase | Entrega | Pronto quando |
| --- | --- | --- |
| **0. Fundação** | CMake, presets, vcpkg, `near.py`, `core`, testes, CI | `near build` e `near test` passam em Windows e Linux a partir de um clone limpo |
| **1. Simulação** | `World`, tick, reflexão, cena JSON, comandos, eventos, replay, Jolt, dump | Uma caixa cai em headless; o replay dá o mesmo hash 100 vezes; dois `World` coexistem |
| **2. Imagem** | SDL3, Vulkan, Slang, glTF, câmera, ImGui, `near shot` | `near shot` gera um PNG da cena sem abrir janela |
| **3. Jogável** | Personagem, input por slot, **tela dividida para 2 a 4**, FSM | Dois controles jogam uma arena pequena; um replay de 2 jogadores roda em teste |
| **4. Conteúdo** | Cozinha, texturas comprimidas, materiais, hot reload, sombras, Forward+ | Cena de referência dentro do orçamento |
| **5. Sistemas** | Áudio, RmlUi, animação com skinning, partículas, navegação | Menu, partida e fim de jogo completos |
| **6. Rede local** | ENet, snapshots, predição, descoberta | Dois PCs jogam; testes passam com 100 ms e 5% de perda simulados |
| **7. Editor** | App separado: hierarquia, inspetor por reflexão, gizmos | Abrir e salvar sem mudanças não gera diff; alteração da IA no arquivo aparece no editor aberto |
| **8. Guia** | README, guia para a pessoa e receitas para a IA dela | Num clone limpo, seguir o guia leva a um jogo diferente do Coroa, que abre e passa nos testes |

Regra de escopo: só entra na engine o que o jogo da fase precisa.
