# NEAR

Engine 3D em C++23 feita para que IAs desenvolvam jogos alterando código e arquivos de texto. A engine (`engine/`) e o jogo (`game/`) ficam no mesmo repositório e compilam juntos. Stack: Vulkan 1.3, Jolt Physics, EnTT, SDL3, Slang. Multiplayer local é requisito: até 4 jogadores na mesma tela, e depois rede local.

**Estado atual:** fases 0 a 8 concluídas, que são todas as planejadas; o que vier depois entra em `docs/PLANO.md` quando o usuário decidir. O jogo de referência, o Coroa (`docs/JOGO.md`), vai do menu à partida, ao resultado e de volta, com 2 a 4 pessoas, na mesma tela ou cada uma no seu PC da rede local, ou contra bots: `game/input` liga cada dispositivo a um slot, `game/sim/match.h` tem as regras, `game/flow` tem os menus e a pausa, e `game/present` tem a tela dividida, o placar, a animação, os efeitos e os sons. `near run` abre no menu, e `near run --play --bots 3` vai direto à partida; F1 mostra o painel e F8 grava um relato que `near replay last` refaz. `near bench` acusa perda de desempenho. `near cook` prepara modelos, texturas e sons, e o jogo só lê o resultado. A imagem tem materiais PBR, lâmpadas, sombras, personagens com esqueleto e partículas, e quase todo asset recarrega com o jogo aberto; `near mv` move um asset e corrige as referências. `near listen` mostra em texto e WAV o que se ouviria. `engine/ui` desenha documentos RML (`near shot ui/hud.rml`), e o placar e os menus são alguns deles. Os bots acham o caminho com `engine/nav` (`near shot --nav` mostra a malha). Quem abre a partida em rede é o host e joga: `engine/net` leva comandos e snapshots, `game/net` junta isso às regras e prevê o próprio jogador, e `near net` mede e prova tudo numa máquina só. `near pack` junta o jogo num `.zip` para outros PCs. `near edit` abre o editor (`editor/`), que lê e grava os mesmos arquivos de cena, mostra na hora o que muda em disco e abre o jogo com a cena como está na tela; `near edit arena --shot` o mostra numa imagem. Atualize este parágrafo ao concluir cada fase.

## Leitura obrigatória

Leia os três antes de propor ou alterar qualquer coisa:

| Documento | Responde |
| --- | --- |
| [docs/ARQUITETURA.md](docs/ARQUITETURA.md) | Como o software é organizado, por quê, e em que ordem construir |
| [docs/FERRAMENTAL.md](docs/FERRAMENTAL.md) | Quais bibliotecas e comandos usar, e as armadilhas desta máquina |
| [docs/OTIMIZACOES.md](docs/OTIMIZACOES.md) | Orçamentos de desempenho e técnicas |

Para mudar o jogo, [docs/RECEITAS.md](docs/RECEITAS.md) diz onde mexer em cada caso, com uma mecânica inteira de exemplo. [docs/GUIA.md](docs/GUIA.md) é o passo a passo para outra pessoa fazer o próprio jogo a partir daqui: mudou um comando, um caminho ou um passo que ele cita, corrija-o junto.

Para implementar, abra também [docs/PLANO.md](docs/PLANO.md): seções 1 e 2, a fase atual e as pendências. Ele define a próxima etapa, como verificá-la e quando fazer commit.

## Sua liberdade

- Você pode alterar **qualquer parte** da engine, do jogo, das ferramentas e da documentação. Não há API a preservar: se ela atrapalha, mude-a e corrija todos os usos na mesma alteração.
- Prefira consertar a causa na engine a contornar o problema no jogo.
- As decisões em `docs/` podem ser revistas. Mudou uma decisão? Atualize o documento **junto** com o código, com o motivo. Código e documentação em desacordo é bug.
- Se a mudança contraria um requisito do usuário (C++ moderno, Jolt, multiplayer local, IA sem depender de MCP ou editor), pergunte antes.

## Regras que não se quebram por acidente

1. `sim`, `physics`, `nav`, `net` e `game/sim` não dependem de janela, render, áudio ou UI.
2. Todo estado da simulação vive no `World`. Sem globais, `static` ou singletons.
3. A simulação é determinística: passo fixo, RNG do `World`, nada de tempo real, contatos do Jolt ordenados antes do uso.
4. Não existe "o jogador". Itere sobre `PlayerSlot`; a simulação só recebe `PlayerCommand`; o render recebe uma lista de `View`.
5. Evento informa o que já aconteceu e fica em fila tipada. Sem callback imediato.
6. Nenhum recurso existe só no editor. A fonte da verdade é arquivo de texto.
7. Headers de Jolt, Vulkan e SDL não saem do módulo dono.
8. Namespace `nr`. Nunca use `near` ou `far` como identificador: o Windows os define como macro.
9. Nada em `.near/` é editado à mão nem versionado.

## Como trabalhar

1. Ache o código real com busca. Não presuma que algo existe porque a documentação o descreve.
2. Faça a menor mudança completa, incluindo os usos afetados.
3. Verifique com `python tools/near.py`: `build`, `test`, `check`, `sim` com dump e `shot` (olhe a imagem). Veja FERRAMENTAL, seção 4. Antes do commit, rode `test` nos presets `dev` e `clang` e o `check`; mudanças em memória, threads ou física pedem também `asan`. O CI só roda no pull request do fim da fase, então essa verificação local é a prova de cada etapa.
4. Bug corrigido deixa um teste que falhava antes.
5. Otimização traz número antes e depois.
6. Ao concluir uma etapa do plano, marque-a e faça **um commit**, seguindo PLANO, seção 1. Nunca com build ou teste quebrado. Ao fim da fase, pull request, merge e tag seguem PLANO, seção 5: o usuário autorizou o merge quando o CI estiver verde.
7. Relate o que foi feito e o que falhou, sem arredondar.

Algumas bibliotecas são mais novas que o treinamento da maioria dos modelos (EnTT 4.0, por exemplo). Confira o header antes de usar a API de memória.

## Idioma

Converse e documente em português do Brasil. Código, comentários, nomes de arquivo e chaves JSON em inglês.
