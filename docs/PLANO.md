# NEAR: Plano de implementação

O que fazer, em que ordem, como provar que funcionou e **quando fazer commit**. O porquê de cada escolha está em [ARQUITETURA.md](ARQUITETURA.md); bibliotecas e comandos, em [FERRAMENTAL.md](FERRAMENTAL.md); metas de desempenho, em [OTIMIZACOES.md](OTIMIZACOES.md).

**Fase atual:** nenhuma. As fases 0 a 8 estão concluídas, e são todas as planejadas. **Próxima etapa:** a que o usuário decidir.

Como ler: leia as seções 1 e 2 e a fase atual; as outras podem esperar. Todas as fases estão detalhadas.

---

## 1. Regras de commit

### Quando fazer

**Uma etapa concluída = um commit.** Cada linha das tabelas abaixo é uma etapa e traz a mensagem sugerida. O commit é feito quando tudo isto for verdade:

1. A verificação da etapa passou.
2. `near test` passa por inteiro, não só a parte nova, nos presets `dev` e `clang`, e `near check` também. Mudança em memória, threads ou física pede ainda `asan`. É a única prova da etapa: o CI só roda no fechamento da fase.
3. Os testes da etapa estão no mesmo commit que o código.
4. A documentação afetada foi atualizada, e a etapa está marcada com `[x]` aqui.
5. `git status` e `git diff --staged` foram conferidos: nada de `.near/`, binário gerado, segredo ou arquivo alheio à etapa.

Antes de existir a CLI (etapas 0.1 a 0.3), vale a verificação escrita na própria linha.

### Commits separados, mesmo dentro de uma etapa

| Situação | Por quê |
| --- | --- |
| Adicionar ou atualizar dependência fora do previsto na etapa | Se algo quebrar, dá para reverter só ela |
| Renomear, mover ou reformatar em massa | Misturado com lógica, ninguém consegue revisar |
| Corrigir bug antigo encontrado no caminho | O conserto, com seu teste, fica localizável |
| Trocar referência de imagem, hash ou benchmark | Precisa de justificativa própria |
| Otimização | Leva os números de antes e depois na mensagem |

Se a etapa ficou grande, divida em commits menores que compilem e passem nos testes sozinhos.

### Quando não fazer

- Build quebrado, teste falhando ou teste desligado para passar.
- Trabalho pela metade. Se for preciso parar no meio, anote o ponto em "Pendências" (seção 6) e deixe as mudanças sem commit, ou use um branch `wip/`.
- "Vários ajustes" juntos sem relação entre si.

### Branch, push e tag

| Momento | Ação |
| --- | --- |
| Início da fase | Criar o branch `fase-N` a partir de `main` |
| Cada etapa concluída | Commit no branch `fase-N` |
| Cada commit | Push, como cópia de segurança. Não dispara CI |
| Dúvida sobre o Linux no meio da fase | `gh workflow run ci --ref fase-N` dispara o CI à mão |
| Fim da fase | Pull request para `main`, o que dispara o CI. Vermelho: consertar no branch, com commit `fix`. Verde: merge no GitHub (merge commit, sem squash) |
| Depois do merge | Atualizar o `main` local (`git switch main` e `git pull --ff-only`), criar a tag `fase-N-concluida` e enviá-la |

Nunca usar `push --force` em `main` nem reescrever commit já enviado.

### Mensagem

```
tipo(módulo): o que mudou, em português e no presente

Por que mudou, se não for óbvio. Como foi verificado.
```

Tipos: `feat`, `fix`, `perf`, `refactor`, `test`, `build`, `ci`, `docs`, `chore`.

---

## 2. Regras de execução

- Uma etapa por vez, na ordem. Etapa posterior pode ser antecipada só se não depender das que pulou.
- Não criar módulo vazio "para depois". A pasta nasce com o primeiro código útil.
- Se a etapa mostrar que o plano ou a arquitetura estão errados, mude o documento no mesmo commit e explique.
- **[VOCÊ]** marca o que depende do usuário: decisão, hardware ou teste manual.

---

## 3. Fases detalhadas

### Fase 0: Fundação

Resultado: um clone limpo compila e testa em Windows e Linux com poucos comandos.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **0.1** Documentação inicial: `AGENTS.md`, `CLAUDE.md`, `docs/` | Links válidos | `docs: adiciona documentação inicial e plano` |
| [x] | **0.2** `.gitignore`, `.gitattributes` (fim de linha LF, Git LFS para `.glb .png .wav .exr`), `.editorconfig`, `.clang-format`, `.clang-tidy` | `.near/` ignorado; `git check-attr` mostra LFS em um `.png` | `chore: configura git, LFS e formatação` |
| [x] | **0.3** `near.py doctor`: acha o VS via `vswhere`, ativa o MSVC 14.44, confere CMake, Ninja, Git e GPU | Relata corretamente esta máquina; retorna erro se faltar algo | `feat(tools): adiciona near.py com doctor` |
| [x] | **0.4** CMake, presets `dev` e `debug`, vcpkg fixado, triplets, doctest; `near setup`, `build` e `test` | Um teste trivial passa; um teste quebrado de propósito gera código de saída diferente de zero | `build: adiciona CMake, presets e vcpkg` |
| [x] | **0.5** CI com Windows MSVC, Linux Clang e Linux GCC, com cache do vcpkg | Os três verdes no GitHub | `ci: compila e testa em Windows e Linux` |
| [x] | **0.6** `core`: `NR_ASSERT`, log em texto e JSONL, `Error` com `std::expected` | Assert encerra com código de erro e sem abrir diálogo | `feat(core): adiciona log, assert e erros` |
| [x] | **0.7** `core`: matemática, ids, hash, tempo e arquivos | Testes de convenção: mão direita, reverse-Z, ordem do quatérnio | `feat(core): adiciona matemática, ids e arquivos` |
| [x] | **0.8** `core`: arenas e contador de alocações | Teste detecta uma alocação proposital | `feat(core): adiciona arenas e contador de alocações` |
| [x] | **0.9** `core`: jobs com enkiTS e zonas do Tracy | `parallel_for` dá o mesmo resultado com 1 e N threads | `feat(core): adiciona job system e Tracy` |
| [x] | **0.10** Presets `asan`, `clang`, `ubsan`, `tsan` e `ship`; `near check` com formatação, clang-tidy e regra de camadas; tudo no CI | Cada sanitizer acusa um erro proposital; `check` recusa uma dependência proibida | `build: adiciona sanitizers e near check` |
| [x] | **0.11** Fechamento: medir tempos de build, atualizar o estado nos documentos | Clone limpo em outra pasta passa. Incremental abaixo de 5 s e testes abaixo de 10 s, ou desvio registrado | `docs: conclui a fase 0` |

**Resolvido na 0.5:** o GCC 15 do runner não tem `<mdspan>`, que saiu da lista de recursos permitidos. Os demais funcionam.

### Fase 1: Simulação

Resultado: o jogo existe e é testável sem GPU nem janela.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **1.1** `data`: `NR_REFLECT`, leitura e escrita de JSON canônico | Ida e volta idêntica; campo desconhecido gera erro com arquivo e linha | `feat(data): adiciona reflexão e JSON canônico` |
| [x] | **1.2** `sim`: `World` com EnTT, tick fixo, RNG, criação e destruição adiada; `near_headless` e `near sim` | Roda 600 ticks e grava o dump em JSON | `feat(sim): adiciona World, tick fixo e near sim` |
| [x] | **1.3** Snapshot binário e hash por tick | Salvar, continuar, restaurar e repetir dá o mesmo hash; dois `World` não se afetam | `feat(sim): adiciona snapshot e hash de estado` |
| [x] | **1.4** `PlayerSlot`, `PlayerCommand` quantizado, gravação e execução de replay; `near replay` e `near diff-state` | Replay com 2 slots dá o mesmo hash; divergência proposital aponta tick e componente | `feat(sim): adiciona comandos por jogador e replay` |
| [x] | **1.5** Filas de eventos tipadas e `--dump-events` | Ordem dos eventos idêntica entre execuções | `feat(sim): adiciona filas de eventos` |
| [x] | **1.6** Cena JSON, prefabs e `near check` de assets | Carregar e salvar não gera diff; referência quebrada é acusada | `feat(sim): adiciona cenas e prefabs` |
| [x] | **1.7** `physics`: Jolt com formas básicas, camadas, adaptador de jobs e contatos ordenados | Caixa cai e repousa na altura esperada | `feat(physics): integra Jolt Physics` |
| [x] | **1.8** Jolt dentro do snapshot e do hash | Replay com centenas de corpos dá o mesmo hash 100 vezes, com 1 e N threads | `feat(physics): inclui física em snapshot e replay` |
| [x] | **1.9** Fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 1` |

**Risco:** a 1.8 é a mais delicada do projeto. `RestoreState` do Jolt não desfaz corpos criados ou removidos depois do snapshot, e os ids dos corpos precisam ser os mesmos. Não siga para a fase 2 com hash instável.

### Fase 2: Imagem

Resultado: a IA consegue ver a cena por comando.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **2.1** `platform`: janela SDL3 e laço principal em `near_game` | Abre, redimensiona e fecha sem vazamento no ASan | `feat(platform): adiciona janela SDL3 e laço principal` |
| [x] | **2.2** `rhi`: instância, device, recursos obrigatórios, validation layers e nomes de objetos | Recurso ausente gera mensagem clara; erro de validação derruba o teste | `feat(rhi): inicializa Vulkan 1.3` |
| [x] | **2.3** `rhi`: memória, frames em voo, destruição adiada e swapchain | Redimensionar e minimizar sem erro de validação | `feat(rhi): adiciona swapchain e frames em voo` |
| [x] | **2.4** Slang no CMake, pipelines e cache em disco | Triângulo na tela; alterar um `.slang` recompila só ele | `feat(render): adiciona shaders Slang e pipelines` |
| [x] | **2.5** Render sem janela, `near shot` e teste de imagem com tolerância | PNG gerado sem abrir janela; mudança de cor proposital falha | `feat(render): adiciona near shot e teste de imagem` |
| [x] | **2.6** Bindless, malhas primitivas, câmera reverse-Z e lista de `View` | `shot` mostra cubos; funciona com 1 e 2 views | `feat(render): adiciona bindless, malhas e views` |
| [x] | **2.7** Extração do `World` com interpolação | Cena da fase 1 visível; `sim` continua sem depender de `render` | `feat(render): extrai e interpola a simulação` |
| [x] | **2.8** Importação de glTF com textura e luz simples | Modelo de teste com orientação e escala corretas | `feat(assets): importa glTF` |
| [x] | **2.9** ImGui, colisores do Jolt em `shot --physics` e tempos de GPU no Tracy | Colisores alinhados com as malhas | `feat(render): adiciona ImGui e debug de física` |
| [x] | **2.10** Testes de imagem no CI com lavapipe | CI verde com referências próprias | `ci: roda testes de imagem por software` |
| [x] | **2.11** Fechamento | Critérios da fase | `docs: conclui a fase 2` |

**Na 2.1:** o ASan do Windows não tem detector de vazamento. O teste de janela roda no ASan local sem erro de memória, e o vazamento é conferido no job `linux-asan-ubsan` do CI, com o driver `offscreen` do SDL.

Na 2.8, o glTF é lido direto, pela biblioteca que vira o cozinheiro na fase 4. O runtime final só lê o formato cozido.

### Fase 3: Jogável

Resultado: de 2 a 4 pessoas jogam uma arena pequena na mesma tela.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **3.1** **[VOCÊ]** Definir o jogo da arena: objetivo, vitória e câmera | Meia página em `docs/JOGO.md` | `docs: define o jogo de referência` |
| [x] | **3.2** Dispositivos por slot, mapa de ações em JSON e entrada por botão | Teste com controles virtuais; desconectar não derruba o jogo | `feat(platform): adiciona input por jogador` |
| [x] | **3.3** Personagem com `CharacterVirtual` e câmera | Cenário: anda, pula, sobe degrau e não atravessa parede | `feat(game): adiciona personagem e câmera` |
| [x] | **3.4** Tela dividida de 2 a 4 | `near shot --players 1`, `2` e `4` com referência | `feat(render): adiciona tela dividida` |
| [x] | **3.5** FSM por tabela, usada em um objeto do jogo | Cenário percorre todas as transições; o estado entra no replay | `feat(sim): adiciona máquinas de estado` |
| [x] | **3.6** Regras da arena: início, pontuação, fim e reinício | Replay de 2 jogadores vai do início ao fim em teste | `feat(game): adiciona partida da arena` |
| [x] | **3.7** Relato F8, relato de crash e `--load-state` | Relato gerado é reproduzido com `near replay` | `feat(tools): adiciona relatos reproduzíveis` |
| [x] | **3.8** `near bench` com `split_4` e `many_bodies` | Referência gravada; lentidão proposital é acusada | `feat(tools): adiciona near bench` |
| [x] | **3.9** **[VOCÊ]** Jogar com dois controles reais; fechamento | Problemas viram relatos F8, corrigidos em commits `fix` antes de fechar | `docs: conclui a fase 3` |

### Fase 4: Conteúdo

Resultado: a arena tem materiais, luzes e sombras, tudo editável em texto, dentro do orçamento com 1, 2 e 4 jogadores.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **4.1** Detalhar a fase | Esta tabela | `docs: detalha a fase 4` |
| [x] | **4.2** Cozinha: módulo `cook`, `near cook` e formato cozido dos modelos. `run`, `shot`, `bench` e os testes cozinham antes o que mudou, e o runtime lê só o cozido | Sem mudanças, nada é cozido; mudar um modelo refaz só ele; arquivo cozido danificado gera erro claro; as imagens de referência não mudam | `feat(cook): adiciona a cozinha de assets` |
| [x] | **4.3** Texturas em BC7 (cor) e BC5 (normais), com mipmaps feitos na cozinha | Diferença para o PNG dentro do limite, em teste; memória de vídeo antes e depois | `feat(cook): comprime texturas` |
| [x] | **4.4** Malhas: ordem para o cache, vértice quantizado e LOD escolhido pelo tamanho na tela em pixels; cena `many_meshes` no `near bench` | Erro de posição dentro do limite; com 4 views, menos triângulos por view que com 1 | `feat(render): adiciona LOD e vértice quantizado` |
| [x] | **4.5** Alvo HDR, exposição e tone mapping; passes declaram o que leem e escrevem, e as barreiras saem disso | Validação de sincronização limpa; luz mais forte que 1 não estoura em branco | `feat(render): adiciona HDR e passes declarados` |
| [x] | **4.6** Materiais em JSON (`assets/materials/`) com PBR: cor, metal, rugosidade, normal e emissão, também lidos do glTF | Imagem com uma grade de esferas; nenhum material devolve mais luz do que recebe; campo errado é acusado pelo `near check` | `feat(render): adiciona materiais PBR` |
| [x] | **4.7** Hot reload de shader, textura, material, malha e cena, com o jogo aberto | Alterar cada tipo muda a imagem sem reiniciar; arquivo inválido mostra o erro e mantém o anterior | `feat(assets): adiciona hot reload` |
| [x] | **4.8** Pré-passo de profundidade e MSAA | Bordas suaves na imagem; tempo de GPU antes e depois | `feat(render): adiciona pré-passo e MSAA` |
| [x] | **4.9** Luzes pontuais e spot na cena (`light`, com alcance obrigatório) e Forward+ em clusters; cena `many_lights` no `near bench` | Imagem igual à de um cálculo sem clusters; dentro do orçamento com 1 e 4 views | `feat(render): adiciona luzes e Forward+` |
| [x] | **4.10** Sombras das luzes locais, em atlas, calculadas uma vez para todas as views e só quando algo se move no alcance | Imagem; com a cena parada, nenhuma sombra é refeita | `feat(render): adiciona sombras locais` |
| [x] | **4.11** Sombra do sol em cascatas, com perfil de qualidade em JSON por número de views | Imagem com 1, 2 e 4 views; a borda da sombra não treme quando a câmera anda | `feat(render): adiciona sombra do sol` |
| [x] | **4.12** `near mv` | Mover um modelo, uma textura ou um material corrige as referências, e `near check` passa | `feat(tools): adiciona near mv` |
| [x] | **4.13** Arena com materiais, luzes e sombras: a cena de referência, medida pelo `split_4` | `near shot` com 1 e 4 jogadores; os bots ainda terminam a partida | `feat(game): veste a arena` |
| [x] | **4.14** Ajuste ao orçamento, só do que o `near bench` apontar | Todos os passes dentro de OTIMIZACOES, seção 2, com número antes e depois | `perf(...)`, um por otimização |
| [x] | **4.15** **[VOCÊ]** Jogar e julgar o visual; fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 4` |

**Ordem:** a cozinha vem primeiro porque textura, malha e material passam por ela. O HDR vem antes do PBR, senão os materiais seriam ajustados duas vezes.

**Já existe:** draw indireto com culling na CPU, desde a 2.6. O culling em compute só entra na 4.14, se a medição pedir.

**Fica de fora:** iluminação indireta pré-calculada, transparência e reflexos. O Coroa não precisa deles agora. Skinning e partículas são da fase 5.

**Riscos:**
- Toda etapa de render muda imagens de referência. As locais são regravadas na própria etapa, depois de olhadas. As do lavapipe, com `gpu_only`, depois da 4.6 e da 4.11, para o CI do fechamento não falhar por elas.
- O lavapipe pode não oferecer MSAA 2x, que o perfil de 4 views usa. A engine escolhe a contagem mais próxima que a GPU oferece, e o log diz qual.
- Compilar o codificador de texturas custa tempo de CI: ele fica só na cozinha, e o jogo não o inclui.

---

### Fase 5: Sistemas

Resultado: o Coroa tem som, menus, personagens animados e partículas, e vai do menu ao fim de jogo e de volta sem reiniciar o programa.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **5.1** Detalhar a fase | Esta tabela | `docs: detalha a fase 5` |
| [x] | **5.2** Módulo `audio`: cozinha de `.wav`, mixer próprio com até 64 vozes e prioridade, e miniaudio como saída. Sem placa de som, o jogo segue mudo e avisa | O mixer é função pura: testes conferem amostras, volume, vozes cheias e fim do som, sem dispositivo; mixar não aloca | `feat(audio): adiciona o mixer` |
| [x] | **5.3** Sons do jogo: `assets/config/sounds.json` liga evento a som, e cada som toca uma vez, pelo ouvinte mais próximo. `near listen <cena>` grava em WAV o que se ouviria e lista em texto cada som, com tick, volume e lado | Com 4 jogadores, um som não toca 4 vezes; o mesmo replay dá o mesmo WAV; evento ou arquivo errado é acusado pelo `near check` | `feat(game): adiciona sons` |
| [x] | **5.4** Música por streaming e volumes (geral, efeitos, música) | A música repete sem emenda; a leitura do disco fica fora da thread de áudio e da principal | `feat(audio): adiciona música` |
| [x] | **5.5** Módulo `ui` com RmlUi, desenhado pelo `render`, com fonte de licença livre em `assets/` | Imagem de referência de um documento; `.rml` errado diz arquivo e linha; sem mudança de dado, o layout não é refeito | `feat(ui): adiciona RmlUi` |
| [x] | **5.6** Placar por jogador em `.rml` e `.rcss`, com hot reload. O ImGui fica só no painel do F1 | Imagens com 1, 2 e 4 jogadores; mudar o `.rcss` muda a tela com o jogo aberto | `feat(game): refaz o placar em RmlUi` |
| [x] | **5.7** Fluxo do programa em tabela de estados: menu, entrada dos jogadores, partida, pausa com slot dono, opções de volume, fim e volta ao menu, por teclado ou controle | Teste percorre o fluxo inteiro só com input; o controle que cai pausa em nome do seu slot; o replay de uma partida não muda | `feat(game): adiciona menus` |
| [x] | **5.8** Esqueleto e animação do glTF na cozinha, com amostragem dos clipes | A pose num instante é a do arquivo, em teste; arquivo com ossos demais dá erro claro | `feat(cook): importa animações` |
| [x] | **5.9** Skinning em compute, uma vez por quadro, para todas as views e sombras | Imagem igual à do mesmo cálculo na CPU; custo com 1 e 4 views | `feat(render): adiciona skinning` |
| [x] | **5.10** Mistura e estados de animação em `game/present`, e um personagem no lugar da cápsula: parado, andar, correr, pular, empurrar, cair e vencer | A simulação tem o mesmo hash com e sem animação; imagem de cada estado; as cores dos jogadores continuam legíveis | `feat(game): anima os personagens` |
| [x] | **5.11** Partículas e transparência: emissores em JSON, ligados a eventos; cena `fx_heavy` no `near bench` | Imagem de referência; dentro do 1,5 ms de GPU com 1 e 4 views, seguindo o `quality.json` | `feat(render): adiciona partículas` |
| [x] | **5.12** Módulo `nav` (Recast/Detour): malha de navegação feita dos colisores estáticos, e bots que contornam obstáculos | Caminho conhecido em teste; `near shot --nav` mostra a malha; o replay com bots continua determinístico | `feat(nav): adiciona navegação` |
| [x] | **5.13** Ajuste ao orçamento, só do que o `near bench` apontar | OTIMIZACOES, seção 2, com número antes e depois | `perf(...)`, um por otimização |
| [x] | **5.14** **[VOCÊ]** Jogar do menu ao fim, ouvir e julgar; fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 5` |

**Ordem:** o som vem primeiro porque não depende de nada e muda mais o jogo. Os menus precisam da UI, e as opções de volume, do som. A animação vem antes das partículas, para que os efeitos sejam ajustados sobre o personagem final.

**Som e IA:** quem desenvolve pode não ouvir. O `near listen` faz pelo som o que o `near shot` faz pela imagem.

**O que não muda:** áudio, UI, animação e partículas leem eventos e estado da simulação e nunca escrevem nela. Só a navegação fica do lado da simulação, porque decide para onde o bot vai.

**Fica de fora:** eco e oclusão do som, cinemática inversa, tecido e chat. O Coroa não precisa deles agora.

**Riscos:**
- Os testes não podem depender de placa de som: os runners do CI não têm nenhuma.
- O RmlUi traz FreeType, e o tempo de compilação do CI cresce na primeira execução.
- A saída do Detour depende da ordem dos triângulos de entrada: os colisores entram em ordem de entidade.
- Mudar os bots muda o hash final do `split_4`. As referências do `near bench` são regravadas na própria etapa.
- Sons e personagem são gerados por script em `assets/_source/`, como os modelos atuais. Se não agradarem na 5.14, troca-se o arquivo sem mexer no código.

### Fase 6: Rede local

Resultado: até 4 pessoas jogam o Coroa, cada uma no seu PC ou dividindo a tela de algum, na mesma rede. Quem abre a partida joga e é o host: não há servidor à parte (pedido do usuário em 2026-12-25). O jogo em uma só máquina continua sem passar pela rede.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **6.1** Detalhar a fase | Esta tabela | `docs: detalha a fase 6` |
| [x] | **6.2** Módulo `net` com `ITransport`: mensagens confiáveis em ordem e não confiáveis, até 1200 bytes nestas. `Loopback`, em memória, com atraso, variação e perda sorteados por semente. O tempo entra por parâmetro | Tudo o que é confiável chega uma vez e em ordem com 30% de perda; a mesma semente dá a mesma entrega | `feat(net): adiciona transporte em memória` |
| [x] | **6.3** ENet como segunda implementação de `ITransport` | Os testes da 6.2 passam nos dois, com o ENet em `127.0.0.1`; host ausente e queda são percebidos dentro do prazo | `feat(net): adiciona ENet` |
| [x] | **6.4** Conexão: versão do protocolo, hash dos dados e do formato do estado; o host distribui os slots, de 1 a 4 por máquina, e manda o estado completo a quem entra | Versão ou dados diferentes, partida cheia e pacote corrompido são recusados com o motivo em texto; quem entra no meio da partida tem o mesmo hash do host | `feat(net): adiciona conexão` |
| [x] | **6.5** Comandos do cliente a 60 Hz, repetindo os últimos, e fila por cliente no host. Quem cai deixa o slot parado, e o próximo a entrar o assume | Com 5% de perda, quase nenhum tick do host fica sem comando; o replay gravado no host dá o mesmo hash | `feat(net): envia comandos ao host` |
| [x] | **6.6** Snapshots em delta a 30 Hz, contra o último que o cliente confirmou, com posição e rotação quantizadas. Vai tudo o que está em componentes, comparado byte a byte: o que não mudou não ocupa nada | Depois de perdas, o estado replicado do cliente é o do host; abaixo de 100 KB/s por cliente, medido na arena com 4 bots | `feat(net): adiciona snapshots em delta` |
| [x] | **6.7** O `World` do cliente: interpola os outros e repete os eventos do host no tick certo, para que placar, som, animação e partículas funcionem sem mudança. `near net <cena>` roda host e clientes em memória e diz em texto banda, atraso e erro | Com 100 ms e 5% de perda, o movimento não salta e cada evento acontece uma vez | `feat(net): adiciona interpolação e near net` |
| [x] | **6.8** Predição do próprio personagem: anda na hora e, quando o host responde, refaz os comandos ainda não confirmados | Sem obstáculo, o erro de predição é zero; ao ser empurrado, a correção é suave; o custo cabe no tick | `feat(net): adiciona predição` |
| [x] | **6.9** O jogo aberto como host ou cliente: `near run --host` e `near run --join <endereço>` | Dois processos do `near run`, sem tela, um host e um cliente, jogam uma partida até o fim, no CI | `feat(game): joga em rede` |
| [x] | **6.10** Descoberta por broadcast UDP | Um host aparece em menos de 2 s e some quando fecha; pacote estranho é ignorado | `feat(net): descobre partidas na rede` |
| [x] | **6.11** Menus: criar partida, entrar numa da lista ou por endereço, sala de espera, e os avisos de recusa e de queda. Em rede, o menu de pausa não para o jogo | Teste vai do título ao resultado e de volta com dois `Flow` ligados por `Loopback`; imagens de cada tela | `feat(game): adiciona partida em rede` |
| [x] | **6.12** Ajuste ao orçamento, só do que a medição apontar | OTIMIZACOES, seções 2 e 8, com número antes e depois | `feat(net): mede o custo da rede`: tudo coube, e nada foi otimizado |
| [x] | **6.13** `near pack`: o jogo num `.zip`, para quem não tem o repositório | A cópia roda da própria pasta, sem nada desta máquina no `PATH` | `feat(tools): empacota o jogo para outros PCs` |
| [x] | **6.14** **[VOCÊ]** Jogar com dois PCs; fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 6` |

**Ordem:** o ENet vem logo depois do `Loopback` para que a interface nasça servindo aos dois, e para o CI do Linux ver cedo o código de soquetes. Todo o resto é desenvolvido e testado em memória, com atraso e perda à vontade.

**Decisões:**
- **O cliente tem um `World` comum**, e a rede escreve nele. `game/present` continua lendo um `World` e não sabe que há rede.
- **Quem entra recebe um snapshot completo**, o mesmo de `--save-state`: 14,7 KB na arena com 4 jogadores. Ele só carrega no mesmo formato, e por isso a conexão confere isso antes.
- **Se o host sai, a partida acaba para todos**, com aviso. Se outro sai, o jogo continua.
- **O host não espera ninguém.** Se falta o comando de um tick, repete o último. O cliente não precisa acertar o relógio com o dele: o host consome um comando por tick de cada fila e diz qual foi.
- **Só o próprio personagem é previsto.** Coroa, portas, caixas e os outros jogadores são sempre os do host, com cerca de 100 ms de atraso.
- **O replay do host serve para tudo**, porque grava os comandos que ele usou, venham de onde vierem.

**Fica de fora:** servidor dedicado, internet (criptografia, NAT), migração de host, compensação de atraso no empurrão e chat.

**Riscos:**
- O `CharacterVirtual` previsto encosta em caixas e jogadores que estão no passado. Se a correção aparecer, o cliente ignora esses contatos.
- Firewall do Windows: a primeira execução como host pede permissão, e sem ela ninguém entra. O jogo precisa dizer isso.
- Os headers de soquete do Windows definem `near` e `far`; eles não saem de `engine/net`.
- Broadcast não funciona em toda rede (Wi-Fi com isolamento de clientes, por exemplo). Por isso existe a entrada por endereço.
- Windows e Linux jogando juntos não é testado: o host tem a autoridade, então não exige determinismo, mas o estado completo pede o mesmo formato do Jolt.

### Fase 7: Editor

Resultado: `near edit arena` abre uma janela em que uma pessoa vê a cena, escolhe uma entidade, muda seus valores ou a arrasta, desfaz, salva e joga. O que ele grava é o mesmo `.json` que a IA escreve, e o que a IA grava aparece nele na hora.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **7.1** Detalhar a fase | Esta tabela | `docs: detalha a fase 7` |
| [x] | **7.2** Documento de cena, sem janela (`editor/document.h`): abrir, mudar campo, desfazer, refazer e salvar | Toda cena de `assets/` aberta e salva fica idêntica, byte a byte; mudança inválida é recusada com o motivo e nada muda; desfazer tudo volta ao texto original | `feat(editor): adiciona documento de cena` |
| [x] | **7.3** Digitação, atalhos, área de transferência e cursor nas janelas de ferramenta (ImGui) | Teste digita num campo, com acento, copia e cola, sem tela | `feat(platform): leva o teclado às ferramentas` |
| [x] | **7.4** `near edit <cena>`: a cena com câmera livre, a lista de entidades e a seleção por clique ou pela lista. `--select` e `--shot F.png` mostram o editor sem abrir janela | Clicar no centro de uma entidade a seleciona; imagem de referência do editor | `feat(editor): abre e mostra a cena` |
| [x] | **7.5** O arquivo muda em disco: sem mudança por salvar, recarrega e mantém a seleção; com mudança, avisa e deixa escolher. Asset e prefab também recarregam | Teste grava a cena por fora nos dois casos; nenhum trabalho se perde sem aviso | `feat(editor): recarrega a cena` |
| [x] | **7.6** Inspetor por reflexão: cada componente e campo, com o tipo certo (número, vetor, cor, lista de opções, asset, entidade), e o que vem do prefab distinto do que a cena mudou | Todo componente do schema aparece, sem código por componente; um campo mudado volta ao valor do prefab | `feat(editor): adiciona inspetor` |
| [x] | **7.7** Criar, duplicar, renomear e apagar entidades; pôr e tirar componentes | Renomear corrige quem cita a entidade; apagar uma que é citada diz por quem | `feat(editor): cria e apaga entidades` |
| [x] | **7.8** Gizmos de mover, girar e escalar, com encaixe em passos; um arrasto é um só desfazer | Teste arrasta um eixo e confere posição e histórico | `feat(editor): adiciona gizmos` |
| [x] | **7.9** Jogar a partir do editor, com o que está na tela, mesmo sem salvar | O jogo abre a cena mudada, em outro processo; fechá-lo ou uma queda dele não afeta o editor | `feat(editor): joga a cena aberta` |
| [x] | **7.10** **[VOCÊ]** Usar o editor; fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 7` |

**Ordem:** o documento vem antes da janela porque é nele que um erro estraga arquivo, e ali tudo se testa sem tela. A recarga vem antes do inspetor para que nenhuma edição exista sem a proteção contra sobrescrever o trabalho da IA.

**Decisões:**
- **O documento é um `World` parado.** Mudar um campo passa pelo mesmo leitor do arquivo, com as mesmas validações e mensagens. O texto sai de `save_scene`, o serializador de sempre. A cena inteira é refeita a cada mudança, o que leva 1 ms na arena e 3,4 ms na maior cena que temos: cabe num quadro, mesmo arrastando.
- **Desfazer guarda o texto canônico de cada passo**, não comandos inversos: não há operação que se possa esquecer de saber desfazer. A arena tem 13 KB.
- **A lógica fica em `editor/`**, uma biblioteca que os testes usam, e a janela, em `apps/near_editor/`. O jogo não inclui nenhuma das duas.
- **O editor não simula.** Quem joga é o `near_game`, em outro processo.
- **Interface em ImGui**, que já existe na engine. Gizmos com ImGuizmo (MIT, no vcpkg), que entra na 7.8.

**Fica de fora:** editar prefab, material, efeito e UI, que continuam em texto e recarregam no editor aberto; edição por várias pessoas; painéis que se encaixam.

**Riscos:**
- O editor e a IA gravam o mesmo arquivo. Antes de salvar, ele confere se o do disco ainda é o que leu.
- O ImGuizmo precisa entender a nossa projeção, com profundidade invertida e plano distante infinito. Se não entender, recebe uma projeção comum só para ele.
- Uma cena com erro não abre. O editor diz a linha e abre quando ela for corrigida.

---

### Fase 8: Guia para outros jogos

Resultado: uma pessoa que nunca viu o projeto copia o repositório, prepara o computador e faz o próprio jogo conversando com uma IA, só com o que está escrito aqui.

| ✓ | Etapa | Verificação | Commit |
| --- | --- | --- | --- |
| [x] | **8.1** Detalhar a fase | Esta tabela | `docs: detalha a fase 8` |
| [x] | **8.2** `README.md`: o que é, uma imagem, o que é preciso e os comandos até o jogo abrir | Os comandos funcionam num clone limpo do GitHub | `docs: adiciona o README` |
| [x] | **8.3** `docs/RECEITAS.md`, para a IA: onde mexer para cada tipo de mudança, com uma mecânica inteira de exemplo | O exemplo, copiado do documento para um clone, compila, e o teste dele passa | `docs: adiciona receitas` |
| [x] | **8.4** `docs/GUIA.md`, para a pessoa: do computador vazio ao jogo empacotado, com o que pedir à IA em cada passo | Cada comando e cada passo que não depende de outra pessoa é feito no clone | `docs: adiciona o guia` |
| [x] | **8.5** Um teste acusa link quebrado e comando inexistente nos documentos | Falha com um link e um comando errados | `test(tools): confere links e comandos dos documentos` |
| [x] | **8.6** **[VOCÊ]** Ler o guia; fechamento | Critérios da fase em ARQUITETURA, seção 12 | `docs: conclui a fase 8` |

**Decisões:**
- **Dois documentos, porque são dois leitores.** O guia fala com a pessoa, que pode não programar; as receitas falam com a IA dela, que vai escrever o código.
- **O Coroa fica como exemplo, e se muda a partir dele.** Um modelo vazio à parte seria um segundo jogo para manter funcionando.
- **Só documentação.** Defeito da engine ou da CLI achado ao seguir o guia vira commit `fix` separado, com teste.
- **Sem `requirements.txt`** (o usuário perguntou, e concordou): nenhum script usa biblioteca de fora do Python, e um teste garante. O que faltava fixar era a versão do próprio Python, que o `near` agora confere.
- **O Visual Studio abre a pasta, sem `.sln`** (pedido do usuário): com os presets e um `launch.vs.json`, ele compila e depura o mesmo build do `near`. Detalhes em FERRAMENTAL, seção 3.

**Fica de fora:** tradução para outros idiomas, vídeo, e tutorial de C++.

**Risco:** documento envelhece calado. O teste da 8.5 pega links e comandos; o código do exemplo só foi provado na data em que se escreveu, e o documento diz isso.

---

## 4. Fases em linhas gerais

Cada item abaixo equivale a pelo menos um commit. O primeiro commit de cada fase é `docs: detalha a fase N`, com a tabela completa neste arquivo.

A fase 8 é a última planejada. O que vier depois entra aqui quando o usuário decidir.

---

## 5. Fechamento de fase

1. Critérios "Pronto quando" de ARQUITETURA, seção 12, conferidos um a um.
2. Testes locais, também no preset `ship`, e CI do pull request verdes, sem teste desligado. O CI roda só aqui (FERRAMENTAL, seção 8).
3. Da fase 3 em diante, `near bench` sem regressão.
4. "Estado atual" no `AGENTS.md`, "Estado" nos documentos e "Fase atual" aqui atualizados.
5. Commit de fechamento, push e pull request para `main`.
6. Com o CI do pull request verde, merge no GitHub; depois, `main` local atualizado e tag `fase-N-concluida` criada e enviada (não `fase-N`, que é o nome do branch e deixaria os comandos do git ambíguos). Só então criar o branch da fase seguinte, a partir desse `main`.

O usuário autorizou o merge automático ao fim de cada fase (2026-12-20). Se o CI não estiver verde ou houver conflito, não force: conserte no branch da fase ou pergunte.

---

## 6. Pendências

Trabalho interrompido, desvios do plano e decisões em aberto. Remova ao resolver.

- **Dois controles ao mesmo tempo:** em 2026-12-24 o usuário jogou contra bots e com 2 jogadores em tela dividida, e funcionou. Não ficou registrado quais dispositivos usou. Falta confirmar dois controles juntos, e a troca quando um deles é desconectado.
- **Quedas raras nos testes, no driver de vídeo:** só ocorreram com os quatro presets testando ao mesmo tempo. Em 2026-12-24, uma no `dev`, no teste da janela, e uma no `clang`, num teste de `ui`, sem pilha útil. Em 2026-12-25, no `dev`, num teste de imagem, o relato mostrou onde: uma thread do próprio driver da NVIDIA (`nvoglv64`, 582.78) chamou o endereço 0 durante a criação de pipelines, sem código nosso na pilha. No mesmo momento, o `ship` travou num teste de imagem até o tempo limite; dele não há pilha, então a causa não está provada. Os dois passaram em seguida. Rode no máximo dois presets ao mesmo tempo; se voltar assim, ou com código nosso na pilha, investigue.
- **Pior quadro da GPU no `near bench`:** varia sem que o código mude, e o comando falha em algumas execuções. No fechamento da fase 8, em 2026-12-25, os códigos das fases 7 e 8 foram medidos alternados, na mesma hora: a fase 8 passou inteira numa de três execuções, e a 7 falhou nas duas dela. O `tonemap`, que não depende da cena, também variou, sinal de outro programa usando a GPU (havia navegador e editor de código abertos). A referência não mudou. Se ele falhar, meça também o código anterior antes de culpar a mudança.
- **Som, personagem e efeitos:** o usuário aprovou o fechamento da fase 5 em 2026-12-25, sem comentar sons, música, personagem, partículas nem bots. Se algo não agradar, troca-se o arquivo em `assets/` ou o script em `assets/_source/`.
