# NEAR: Receitas

Para a IA que muda o jogo, e para quem programa: **onde mexer** para cada tipo de mudança, e como provar que funcionou. As regras do projeto estão em [AGENTS.md](../AGENTS.md); o porquê delas, em [ARQUITETURA.md](ARQUITETURA.md). Quem quer fazer um jogo sem ler código começa pelo [GUIA.md](GUIA.md).

O código da seção 3 foi compilado e testado como está aqui em 2026-12-25. Se algo não bater com o repositório, vale o repositório: corrija a receita.

---

## 1. O ciclo

1. Diga, em uma frase, o que o jogador vai perceber.
2. Ache na seção 2 os arquivos. Leia-os antes de mudar.
3. Faça a menor mudança completa.
4. Prove, nesta ordem, parando no que falhar:

| Comando | O que prova |
| --- | --- |
| `python tools/near.py test` | Compila, e nada do que havia quebrou |
| `python tools/near.py sim CENA --ticks 600 --bots 2 --dump-events eventos.jsonl` | O que aconteceu, em texto |
| `python tools/near.py shot CENA --players 1 --tick 60` | Como ficou: **abra o PNG e olhe** |
| `python tools/near.py check` | Formatação, camadas e todos os arquivos de `assets/` |

5. Peça à pessoa que jogue: `python tools/near.py run`. Se ela vir um problema, **F8** grava um relato, e `python tools/near.py replay last` o refaz.

---

## 2. Onde mexer

### Só dados: nada compila, e muda com o jogo aberto

| Quero | Arquivo |
| --- | --- |
| Mudar o cenário | O `.json` da cena em `assets/scenes/`, ou `near edit CENA`. **A arena fica como está**: veja abaixo |
| Outra cena | Um `.json` novo em `assets/scenes/`, por exemplo uma cópia da arena; abre com `near run NOME` |
| Velocidade, pulo e empurrão do jogador | `player_controlled` em `assets/prefabs/player.json` |
| Pontos para vencer, tempo, contagem | `match`, na cena |
| Um objeto que se repete | Um prefab em `assets/prefabs/` |
| Cor, brilho, rugosidade | `assets/materials/` |
| Teclas e botões | `assets/config/controls.json` |
| Que som cada acontecimento faz | `assets/config/sounds.json` |
| Que partículas cada acontecimento solta | `assets/config/effects.json` e `assets/effects/` |
| Palavras e aparência de menus e placar | `assets/ui/menu.rml`, `hud.rml` e os `.rcss`; confira com `near shot ui/menu.rml` |
| Sol, céu e exposição | `environment`, na cena |

**Não mude a arena para fazer outro jogo: crie outra cena.** Dezenas de testes e o `near bench` jogam partidas nela, e um objeto a mais muda o que acontece neles. A cena que abre sem se dizer qual está em três lugares: `scene` em `apps/near_game/main.cpp`, `run_game` em `tools/nearlib/sim.py` e os padrões de `run`, `edit` e `net` em `tools/nearlib/cli.py`.

Os campos de cada componente estão na `struct` dele: `game/sim/components.h` para os do jogo, `engine/sim/components.h` e `engine/physics/components.h` para os da engine. Campo errado é recusado com arquivo, linha e valores aceitos.

### Regras: C++ em `game/`

| Quero | Arquivos, na ordem |
| --- | --- |
| Dado novo numa entidade | `game/sim/components.h` (`struct` e `NR_REFLECT`), `game/sim/schema.cpp` |
| Algo que acontece todo tick | Uma função em `game/sim/`, chamada em `game/sim/tick.cpp`, na posição certa |
| Avisar que algo aconteceu | `game/sim/events.h`, `game/sim/schema.cpp`, e `nr::emit` na regra |
| Objeto com estados | Tabela de transições; o modelo é `game/sim/doors.cpp` |
| Ação nova no controle | `game/sim/buttons.h` (um bit), `game/input/controls.h` (tecla e botão), `actions` em `game/input/players.cpp`, `assets/config/controls.json` |
| Som de um acontecimento novo | `game/config/sounds.h` e `.cpp`, `hear` em `game/present/sounds.cpp`, `assets/config/sounds.json` |
| Partículas de um acontecimento novo | `game/config/effects.h` e `.cpp`, `game/present/effects.cpp`, `assets/config/effects.json` |
| Dado novo no placar | `hud_data` em `game/present/hud.cpp`, `assets/ui/hud.rml` e o exemplo `hud.json` |
| Tela nova no menu | `game/flow/flow.h` e `.cpp` (a tabela de telas), `assets/ui/menu.rml` |
| O que os robôs fazem | `game/sim/bot.cpp` |
| Quando a partida começa, pontua e acaba | `game/sim/match.cpp` |
| Animação do personagem | `game/present/animation.cpp`; os clipes vêm do modelo |

Componente novo entra também na mensagem esperada em `tests/sim/world_test.cpp`, que lista todos, na ordem do schema. Arquivo `.cpp` novo entra em `game/CMakeLists.txt`; teste novo, em `tests/CMakeLists.txt`. Nada é achado sozinho.

---

## 3. Uma mecânica inteira: o trampolim

Quem pisa numa placa é lançado para cima. O exemplo passa por tudo: componente, evento, sistema, prefab, som e teste. Os trechos com `...` mostram onde encaixar.

**`game/sim/components.h`**, antes do `} // namespace game` do fim:

```cpp
// Throws upwards whoever steps on it. Needs a body in layer sensor.
struct JumpPad {
    float speed = 9.f; // upwards, in meters per second
};
NR_REFLECT(JumpPad, speed)
nr::Result<void> nr_validate(const JumpPad& pad);
```

**`game/sim/components.cpp`**, antes do `} // namespace game` do fim. A mensagem de erro diz o que se aceita:

```cpp
nr::Result<void> nr_validate(const JumpPad& pad) {
    if (!(pad.speed > 0.f)) {
        return nr::fail("speed must be more than 0, got {}", pad.speed);
    }
    return {};
}
```

**`game/sim/events.h`**, antes do `} // namespace game` do fim. Evento conta o que já aconteceu; som e partículas leem dele:

```cpp
// A pad threw a player upwards.
struct PadUsed {
    nr::Entity pad = nr::kNoEntity;
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(PadUsed, pad, player)
```

**`game/sim/schema.cpp`**, em `make_schema`, junto dos outros. Sem isso, a cena recusa o componente:

```cpp
    schema.components.add<JumpPad>(); // depois de FloorButton
    ...
    schema.events.add<PadUsed>();
```

**`game/sim/pads.h`**, novo:

```cpp
#pragma once

#include "sim/world.h"

namespace game {

// After the physics: throws upwards the players who stepped on a JumpPad in this tick.
void use_pads(nr::World& world);

} // namespace game
```

**`game/sim/pads.cpp`**, novo. Ele não mexe na posição: muda a velocidade, e o próximo passo da física faz o resto:

```cpp
#include "game/sim/pads.h"

#include "game/sim/components.h"
#include "game/sim/events.h"
#include "physics/components.h"

namespace game {

namespace {

void throw_up(nr::World& world, nr::Entity pad, nr::Entity player) {
    // Either may have been destroyed since they touched.
    if (!world.registry.valid(pad) || !world.registry.valid(player)) {
        return;
    }
    const auto* jump_pad = world.registry.try_get<JumpPad>(pad);
    auto* character = world.registry.try_get<nr::physics::Character>(player);
    if (jump_pad == nullptr || character == nullptr) {
        return;
    }
    character->velocity.y = jump_pad->speed;
    nr::emit(world, PadUsed{pad, player});
}

} // namespace

void use_pads(nr::World& world) {
    // Contacts come sorted, always in the same order; which of the two is the pad, they do not say.
    for (const auto& [sequence, contact] : nr::events<nr::physics::CollisionBegan>(world)) {
        throw_up(world, contact.a, contact.b);
        throw_up(world, contact.b, contact.a);
    }
}

} // namespace game
```

**`game/sim/tick.cpp`**: o `#include "game/sim/pads.h"` no alto e, em `tick`, depois da física, porque os contatos saem dela:

```cpp
    nr::physics::step(world);
    use_pads(world);
```

**`game/CMakeLists.txt`**, na lista de `near_game_sim`:

```cmake
    sim/pads.cpp
```

**`assets/prefabs/jump_pad.json`**, novo. `sensor` percebe quem encosta, sem empurrar:

```json
{
  "version": 1,
  "components": {
    "transform": {},
    "jump_pad": {},
    "rigid_body": {
      "motion": "static",
      "layer": "sensor"
    },
    "collider": {
      "half_extents": [0.8, 0.05, 0.8]
    },
    "visual": {
      "color": [0.2, 0.85, 0.6]
    }
  }
}
```

**`tests/game/pads_test.cpp`**, novo, e `game/pads_test.cpp` na lista de `tests/CMakeLists.txt`. O teste monta um mundo pequeno e joga nele:

```cpp
#include "core/jobs.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

// The player starts at 0.9 m, walks forward, which is -Z, and finds the pad on the way.
TEST_CASE("pads: whoever steps on one is thrown up, and lands again") {
    constexpr std::string_view kScene = R"({
      "version": 1,
      "entities": {
        "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
                  "collider": {"half_extents": [20, 0.5, 20]}},
        "pad": {"prefab": "prefabs/jump_pad.json", "transform": {"position": [0, 0.05, -2]}},
        "player": {"prefab": "prefabs/player.json", "transform": {"position": [0, 0.9, 0]}}
      }
    })";
    JobSystem jobs{1};
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    physics::initialize();
    physics::attach(world, jobs);
    world.assets = &assets;
    REQUIRE(load_scene_text(world, kScene, "pads.json"));

    const std::vector<SlotCommand> forward{{0, quantize({.move = {0.f, 1.f}})}};
    std::string events;
    float highest = 0.f;
    for (int tick = 0; tick < 180; ++tick) {
        game::tick(world, forward);
        events += write_events(world);
        highest = std::max(highest, world.registry.get<Transform>(world.find("player")).position.y);
    }
    CHECK(events.contains(R"("type":"pad_used","data":{"pad":"pad","player":"player"})"));
    CHECK(highest > 4.f); // 9 m/s go up about 4 m; a jump, 1.3 m
    CHECK(world.registry.get<Transform>(world.find("player")).position.y < 1.f);
}
```

### Com som

**`game/config/sounds.h`**: um campo em `SoundBook`, o nome dele no `NR_REFLECT(SoundBook, ...)`, e um a mais no tamanho do `std::array` de `cues`:

```cpp
    SoundCue pad_used;
```

**`game/config/sounds.cpp`**: `&book.pad_used` na lista de `cues`, e o tamanho de novo. **`game/present/sounds.cpp`**, em `hear`:

```cpp
    for (const nr::Event<PadUsed>& event : nr::events<PadUsed>(world)) {
        emitter.play_at("pad_used", book.pad_used, event.data.pad);
    }
```

**`assets/config/sounds.json`**, com um som que já existe até haver outro:

```json
  "pad_used": {
    "sound": "sounds/jump.wav",
    "gain": 0.4,
    "range": 25
  }
```

Partículas seguem o mesmo caminho, com `game/config/effects.h`, `game/present/effects.cpp` e `assets/config/effects.json`.

**`tests/sim/world_test.cpp`**: `jump_pad` na lista de componentes aceitos, depois de `floor_button`, onde ele está no schema.

### Na cena

Numa cópia da arena, `assets/scenes/quintal.json`, no caminho de quem sai do primeiro ponto de partida. Abra com `python tools/near.py run quintal`:

```json
    "pad_01": {
      "prefab": "prefabs/jump_pad.json",
      "transform": {
        "position": [-9.5, 0.05, 4]
      }
    }
```

### Conferir

`python tools/near.py check --fix` ajeita a formatação; depois, `test`. `near shot quintal --players 1 --tick 60` mostra a placa, e `near listen quintal --bots 4 --ticks 900` lista `pad_used` cada vez que um robô pisa nela:

![A placa do trampolim à frente do jogador](images/trampolim.png)

---

## 4. Trocar as regras do Coroa

A coroa, os pontos e a partida ficam em `game/sim/match.cpp`. O resto do jogo as lê em poucos lugares. Mude nesta ordem, com o jogo compilando a cada passo:

1. **Regras novas** em [JOGO.md](JOGO.md), aprovadas pela pessoa.
2. **`game/sim/`**: componentes, eventos e `match.cpp`. Mantenha `Match` e os seus estados (`waiting`, `countdown`, `playing`, `finished`) se o jogo tiver começo e fim: os menus, a música e o placar dependem deles. Uma cena sem `match` não tem partida, e todos só andam.
3. **`bot.cpp`**: os robôs perseguem a coroa. Sem ela, precisam de outro objetivo.
4. **`game/present/`**: `hud.cpp`, `sounds.cpp`, `effects.cpp` e `animation.cpp` citam a coroa e os pontos.
5. **`game/net/prediction.cpp`** refaz no computador de cada um o andar e o empurrão do próprio jogador. Regra nova que muda a velocidade dele funciona sem isso, mas quem não é o host a vê com o atraso da rede.
6. **Testes.** `match_test`, `hud_test`, `sounds_test`, `animation_test` e outros provam as regras do Coroa. Um teste de regra que deixou de existir sai junto com ela; um que falha por outro motivo achou um bug. Nunca apague um teste só para passar.

`grep -rn "Crown\|crown\|Score\|coroa" game apps assets tests` mostra o que falta.

---

## 5. Erros que custam caro

| Erro | Consequência | Certo |
| --- | --- | --- |
| Variável global ou `static` com estado do jogo | Replay e rede divergem | Componente no `World` |
| `rand`, relógio ou `std::random_device` numa regra | O mesmo jogo dá resultados diferentes | `world.rng` e `world.tick` |
| Regra escrita em `game/present/` | Vale só para quem vê; em rede, cada um vê um jogo | Regra em `game/sim/` |
| `get_player()`, ou só o slot 0 | Quebra com 2 a 4 pessoas | Iterar os jogadores |
| Criar ou destruir entidade dentro de um laço | Memória inválida | `spawn_later` e `destroy_later` |
| Mudar `Transform` de corpo dinâmico | A física o desfaz | `nr::physics::place`, ou velocidade |
| Som tocado pela regra | A simulação passa a depender de áudio | Emitir evento; `hear` o lê |
| Componente fora do `schema.cpp` | A cena o recusa, e ele não entra no snapshot | Uma linha em `make_schema` |
