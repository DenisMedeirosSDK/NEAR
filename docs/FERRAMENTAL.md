# NEAR: Ferramental

Compiladores, bibliotecas, comandos e processo. O porquê das escolhas estruturais está em [ARQUITETURA.md](ARQUITETURA.md), seção 11.

**Estado (2026-12-25):** fases 0 a 7 concluídas. Presets, vcpkg fixado e os comandos `doctor`, `setup`, `build`, `test`, `check`, `cook`, `sim`, `replay`, `diff-state`, `run`, `edit`, `shot`, `listen`, `net`, `bench`, `pack` e `mv` existem; o CI usa todos, menos `diff-state`, `bench` e `mv`.

---

## 1. Stack

Versões lidas no registro do vcpkg em 2026-12-20. Depois da fase 0, quem manda é o `vcpkg.json` com o baseline fixado; esta tabela é só o ponto de partida.

| Área | Escolha | Versão | Entra na fase |
| --- | --- | --- | --- |
| Linguagem | C++23, sem módulos | – | 0 |
| CLI e scripts | Python, só com a biblioteca padrão | 3.11 ou mais nova | 0 |
| Build | CMake, Ninja, CMakePresets | 4.1 / 1.11 | 0 |
| Dependências | vcpkg em manifest mode | baseline fixo | 0 |
| Testes | doctest | 2.5.3 | 0 |
| Log | spdlog | 1.17.0 | 0 |
| Matemática | GLM | 1.0.3 | 0 |
| Jobs | enkiTS | 1.12 | 0 |
| Profiler de CPU e GPU | Tracy | 0.15.0 | 0 |
| Hash / mapa rápido | xxHash / unordered-dense | 0.8.4 / 5.4.0 | 0 |
| Física | **Jolt Physics** | 5.7.0 | 1 |
| ECS | EnTT | 4.0.0 | 1 |
| JSON | Próprio (`engine/data/json.h`) | – | 1 |
| Janela e input | SDL3 | 3.4.22 | 2 |
| Vulkan | volk, VMA | 1.4.363 / 3.5.0 | 2 |
| Validation layers | vulkan-validationlayers | 1.4.363 | 2 |
| Shaders | Slang (`slangc`) | 2026.24.2 | 2 |
| glTF | fastgltf | 1.0.2 | 2 |
| UI de debug | Dear ImGui | 1.93.1 | 2 |
| PNG | stb | 2026-08-02 | 2 |
| Malhas | meshoptimizer | 1.3 | 4 |
| Texturas (só na cozinha) | Basis Universal (`basisu`) | 2.50 | 4 |
| Compressão | zstd | 1.6.0 | 4 |
| Áudio | miniaudio | 0.11.26 | 5 |
| UI de jogo | RmlUi, com FreeType para as letras | 6.3 / 2.15.0 | 5 |
| Navegação | Recast/Detour | 1.6.0 | 5 |
| Rede | ENet | 1.3.18 | 6 |
| Alças do editor | ImGuizmo | 1.10 | 7 |

Animação começa com skinning próprio de glTF. Se faltar mistura e compressão, o candidato é **ozz-animation** (0.17.0), que não está no vcpkg e exigiria overlay port.

### Avaliadas e rejeitadas

| Ferramenta | Motivo |
| --- | --- |
| SDL_GPU, bgfx, NVRHI | Com alvo só em Vulkan, seriam uma camada a mais. O SDL_GPU também não tem bindless |
| SDL_shadercross, glslang | O Slang cobre o caminho até SPIR-V |
| Vulkan-Hpp | Custo de compilação; RAII por escopo não combina com destruição adiada |
| vk-bootstrap | A escolha da GPU precisa listar o que falta em cada uma; o código próprio é curto e diz isso |
| HFSM2, BehaviorTree.CPP | FSM própria como dado resolve. Reavaliar se a IA dos inimigos crescer |
| Optick | Último release em 2022. Tracy faz o mesmo e está ativo |
| glaze | Muito rápido, mas testa apenas com MSVC 14.50 ou mais novo, e o JSON não roda no runtime final |
| KTX-Software | Não gera BC7 direto, só a partir de UASTC, e `etcdec.cxx` tem licença que não é de código aberto. O formato cozido é próprio, então o contêiner KTX2 também não faz falta |
| Conan, FetchContent | Um só gerenciador de dependências |
| YAML | JSON já atende |
| nlohmann/json | Não guarda linha e coluna de cada valor (só a posição em bytes, com `JSON_DIAGNOSTIC_POSITIONS`) e escreve `float` como `double` (0.1 vira 0.10000000149011612). Como o header não pode sair de `engine/data`, seria preciso converter para um tipo próprio de qualquer jeito. O parser próprio tem cerca de 400 linhas e testes |
| GameNetworkingSockets | Criptografia e travessia de NAT são para internet. Na rede local, ENet basta |
| FMOD, Wwise | Licença comercial e projeto em formato fechado, menos acessível à IA |
| Box2D, Tiled, LDtk, SDL_ttf | O projeto é só 3D |
| PIX | Só Direct3D 12 |

---

## 2. Máquina de referência

Levantado em 2026-12-20. Serve de referência para os orçamentos de OTIMIZACOES.

| Item | Situação |
| --- | --- |
| CPU | Xeon E5-2680 v4, 14 núcleos / 28 threads, 2,4 GHz. Muitos núcleos, desempenho por thread modesto |
| RAM | 24 GB |
| GPU | GTX 1060 6 GB, driver 582.78, Vulkan 1.4.312 |
| Sistema | Windows 10 Pro 19045. WSL só com docker-desktop, sem distribuição Linux |
| Instalado | CMake 4.1.1, Ninja 1.11.1, Git e Git LFS, Python 3.11, `gh`, VS 2022 com MSVC 14.36, 14.38 e 14.44, clang-cl 19.1.5, clang-format, clang-tidy e clangd (dentro do VS) |
| Falta | ccache, RenderDoc (opcional, para uso humano) |

**O que a GPU suporta:** todos os recursos de base do Vulkan 1.3 exigidos em ARQUITETURA, seção 8, além de BC7 e `drawIndirectCount`.
**O que não suporta:** `shaderFloat16`, mesh shaders, ray query e variable rate shading. O driver lista `ray_tracing_pipeline`, mas essa geração não tem hardware dedicado; trate como indisponível.

### Armadilhas confirmadas

- **O `vcvars64.bat` escolhe o MSVC 14.38, não o 14.44.** O 14.38 recusa `/std:c++23preview` e não tem `<mdspan>`. Passe sempre `-vcvars_ver=14.44` e fixe `VCPKG_PLATFORM_TOOLSET_VERSION` no triplet.
- **O `cl` não grava arquivo com 260 caracteres ou mais no caminho**, nem com os caminhos longos do Windows ligados. As bibliotecas usam até 187, então a pasta do projeto pode ter 70. O `doctor` e o `setup` recusam mais que isso: antes, a compilação parava depois de 12 minutos, com uma mensagem sobre o Ninja.
- **`cl`, `clang-cl` e `vcpkg` não estão no PATH.** Use `near.py`, que monta o ambiente.
- **Testes com janela usam o driver `offscreen` do SDL**, que não precisa de tela: rodam no CI e com a tela bloqueada. A exceção é o teste da swapchain (`tests/rhi/frames_test.cpp`): `offscreen` só apresenta por Vulkan com `VK_EXT_headless_surface`, então ele abre uma janela real por um instante e se pula onde não há tela ou GPU.
- **Nem todo C++23 está em todos os compiladores.** Liberados, porque passam em MSVC 14.44, GCC 15 e Clang: `<expected>`, `<print>`, `<format>` e *deducing this*. **Não use** `<flat_map>` (falta no MSVC 14.44) nem `<mdspan>` (falta na libstdc++ do GCC 15). Para liberar outro recurso, acrescente-o a `tests/toolchain_test.cpp` e veja o CI passar.

---

## 3. Build

### Presets

| Preset | Uso | Detalhes |
| --- | --- | --- |
| `dev` | Dia a dia, padrão | Otimizado (`/O2`) com asserts, símbolos e Tracy sob demanda |
| `debug` | Depuração passo a passo | Sem otimização. Usa a CRT de release, como todos os presets, para que cada dependência seja compilada uma só vez |
| `asan` | Memória | AddressSanitizer, com dependências também instrumentadas (triplet `-asan`). No Linux inclui o UndefinedBehaviorSanitizer: os dois combinam e cabem num só build |
| `clang` | Segunda opinião | clang-cl no Windows, Clang no Linux. Liga `-Wshadow-all`, que pega localmente o que o `-Wshadow` do GCC recusa no CI |
| `tsan` | Corridas | Só Linux (CI), sempre com Clang |
| `ship` | Distribuição | LTO, sem asserts e sem ferramentas |

Warnings em `/W4` ou `-Wall -Wextra`, sempre como erro em código próprio. Headers de terceiros entram como `SYSTEM`. O alvo de CPU é **x86-64-v3** (AVX2 e FMA), o mesmo que o Jolt assume por padrão.

### CMake

- Um target por módulo. Sem `include_directories` nem `link_libraries` globais.
- Arquivos listados explicitamente. `GLOB` esconde arquivo esquecido.
- `CMAKE_EXPORT_COMPILE_COMMANDS` ligado, para clangd e clang-tidy.

### Visual Studio

O projeto abre no Visual Studio 2022 como pasta, sem `.sln`: seria uma segunda lista de arquivos para manter. Ele usa os mesmos presets e a mesma pasta de build, e reveza com o `near`; a primeira troca recompila uma vez, porque ele traz o próprio CMake. Testado na versão 17.14.

- **O MSVC vem do preset.** `toolset`, com `"strategy": "external"`, só é lido por IDEs; no terminal, quem escolhe é o `near`. Um teste compara os dois com o triplet.
- **O primeiro preset em ordem alfabética é o que ele abre**, e seria o `asan`, que compila todas as bibliotecas de novo. Por isso o `near`, ao configurar, grava `dev` em `.vs/ProjectSettings.json`, se o arquivo não existe.
- **`launch.vs.json`** dá ao jogo e ao editor as pastas de relatos, opções e cache. Logo depois da primeira abertura da pasta, o Visual Studio ainda não o lê, e abre o programa sem argumentos na pasta `bin`. Por isso `near_game` e `near_editor` vão sozinhos à pasta do projeto (`enter_project_folder`).
- Por lá não há cozinha de assets nem hot reload, e o botão *Jogar* do editor não aparece: os três dependem do `near`.

### Shaders

- Um `.slang` por conjunto de entradas, em `engine/render/shaders/`, com `vertex_main` e `fragment_main`, ou só `compute_main`. `near_shaders` (`cmake/NearShaders.cmake`) compila cada um num módulo SPIR-V e o embute no executável; o nome é declarado em `engine/render/shaders.h`.
- Shader com aviso não compila, e o `near build` mostra arquivo, linha e motivo. Mudar um `.slang` recompila só ele: 2,3 s com os links.
- O que o driver compila fica em `.near/cache/pipelines.bin` (`near_game --cache DIR`). Com o arquivo danificado, o jogo avisa e o refaz.

### vcpkg

- `near setup` clona o vcpkg em `.near/vcpkg`, no commit fixado. Não dependa da cópia que vem com o Visual Studio.
- Triplets próprios em `cmake/triplets/`: bibliotecas estáticas, CRT dinâmica e toolset 14.44. O port do Slang não aceita biblioteca e CRT estáticas ao mesmo tempo.
- SDL3 sem as features padrão: só `vulkan` e, no Linux, `x11`. As padrão trazem áudio (o áudio é do miniaudio), D-Bus e io_uring, que custam compilação e não são usados. `wayland` entra quando for necessário. Sem `udev`, o SDL percebe controles conectados com o jogo aberto por `inotify`. No Linux, os ports do X11 no vcpkg usam os pacotes de desenvolvimento do sistema, e o resto é compilado com autotools: `sudo apt install autoconf autoconf-archive automake libtool libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxrender-dev libfribidi-dev libwayland-dev` (o último é exigido pelas validation layers; o `doctor` confere os autotools, e o CI instala tudo).
- O `freetype` está no `vcpkg.json` só para desligar as features padrão (brotli, bzip2, png), que o RmlUi não usa. Ele é baixado de `gitlab.freedesktop.org`, que às vezes recusa com o código 429: espere um minuto e repita.
- Use a feature `rtti` do `joltphysics`. A `debugrenderer` fica de fora: o renderizador de debug do Jolt é um singleton, e os dois `World` de um teste o disputariam. O `near shot --physics` lê os triângulos das próprias formas (`physics::debug_lines`), que é o que a simulação usa. Sem `rtti`, herdar de classes do Jolt pode falhar no link em GCC e Clang.
- O port do Jolt fixa `CROSS_PLATFORM_DETERMINISTIC=OFF`. Se o determinismo entre sistemas virar requisito, copie o port para `cmake/ports/joltphysics` e ligue a opção.
- Nos triplets de sanitizer, as validation layers e as bibliotecas ligadas só a elas são compiladas sem sanitizer: são uma biblioteca que o loader do Vulkan abre à parte, e sob ASan o alocador delas (mimalloc) quebra.
- Precisa alterar uma biblioteca? Overlay port com patch, em `cmake/ports/`. Nunca edite `.near/`. Hoje há um: `rmlui`, porque uma lista que encolhe lia os itens que já tinham saído (`list-before-its-items.patch`). Ao atualizar o baseline do vcpkg, copie de novo o port e reaplique o patch, se ainda for preciso.

### Tempo de compilação

O ciclo da IA é limitado por compilar e testar, então isto é requisito. Meta: **build incremental de um `.cpp` abaixo de 5 s e `near test` abaixo de 10 s.**

- ccache quando instalado, e `lld-link` em todos os presets menos `asan` e `ship`.
- Medido na fase 0: recompilar um `.cpp` leva de 1,5 a 2,2 s; um header incluído em quase tudo, 6 s; `near test` sem mudanças, 2,8 s.
- O `near check` lembra em `.near/tidy_cache.json` os arquivos que o clang-tidy já achou limpos e só repete os que mudaram: conteúdo, headers incluídos, flags, `.clang-tidy`, toolset ou a própria ferramenta. Do zero leva 114 s; sem mudanças, 1 s. No CI roda sempre completo.
- PCH por módulo, só com `std` estável. Nada de PCH global.
- Headers do Vulkan, Jolt, SDL e spdlog **só em `.cpp`** ou em header interno do módulo.
- Forward declaration por padrão; templates pesados instanciados em um único `.cpp`.

---

## 4. CLI `near`

Ponto de entrada único, em Python e sem dependências externas: `python tools/near.py <comando>`.

| Comando | Faz |
| --- | --- |
| `doctor` | Confere compilador, GPU e dependências, e diz como corrigir. **Existe** |
| `setup` | Baixa o vcpkg fixado e configura os presets. **Existe** |
| `build [--preset P]` | Compila e mostra só os erros, agrupados. **Existe** |
| `test [filtro] [--preset P]` | Compila e roda os testes de C++ e da CLI. **Existe** |
| `check [--fix] [--no-tidy] [--no-assets]` | Formatação, clang-tidy, camadas e `assets/`: cada cena e prefab carrega pelo próprio motor, cada modelo pode ser cozido, cada documento de `ui/` abre com o seu exemplo, e todo JSON tem de estar na forma canônica; `--fix` reescreve. **Existe** |
| `cook [--force]` | Cozinha em `.near/cooked/` os assets que mudaram, e apaga o que ficou sem fonte. `run`, `shot`, `listen`, `bench` e `check` já fazem isso antes. `--force` refaz todos. **Existe** |
| `run [cena] [--play] [--host [[ENDEREÇO:]PORTA]] [--join ENDEREÇO[:PORTA]] [--bots K] [--load-state S] [--report] [--frames N] [--size WxH] [--fps N] [--debug] [--profile] [--video-driver D] [--mute] [--no-render]` | Abre o jogo (padrão: a cena `arena`), com no máximo N quadros por segundo (padrão: a taxa do monitor). `--debug` abre o painel que **F1** abre e fecha: tempo de quadro, tempo de GPU por passe, contagens e colisores. `--profile` deixa o Tracy se conectar. Começa no menu, que também cria e acha partidas em rede; `--play` vai direto à partida, em que teclado ou controle entra ao apertar um botão. **Esc** ou Start pausa e solta o mouse. **F8** grava um relato (adiante). Alterar shader, textura, material, modelo, cena, prefab, controles, qualidade, efeito ou documento de `ui/` com o jogo aberto muda a tela em menos de um segundo, e o terminal diz o que foi recarregado ou o que está errado. `--bots K` põe jogadores que jogam sozinhos nos últimos K dos 4 slots, para treinar sem companhia. `--host` deixa outros computadores entrarem (portas UDP 47600 e, para a partida ser achada, 47601; na primeira vez, o Windows pergunta se o jogo pode usar a rede, e quem abre a partida precisa permitir), e a partida começa com dois jogadores; `--join` entra na partida de outro, com `--bots` robôs no lugar da pessoa. Sem `--frames`, roda até a janela fechar, sem tempo limite; com `--frames N`, `--video-driver offscreen` e `--no-render`, roda sem tela nem GPU, para testes. **Existe** |
| `sim <cena> --ticks N [--bots K] [--threads T] [--record R] [--dump F] [--dump-events F] [--load-state S] [--save-state S]` | Simula sem janela e escreve estado e eventos. `--bots K` põe nos slots 0..K-1 jogadores que jogam sozinhos (`game/sim/bot.h`) e começam a partida; `--record` grava o replay; `--dump-events` grava os eventos em JSONL; `--threads` muda o número de threads, sem mudar o resultado. **Existe** |
| `edit [cena] [--select ENTIDADE] [--shot [F.png]] [--size WxH] [--frames N] [--video-driver D]` | Abre o editor (padrão: a cena `arena`). Botão direito segurado olha e voa (WASD, Q, E, Shift para ir mais depressa), a roda anda para a frente e para trás, um clique na cena ou na lista escolhe uma entidade, e **F** ou um clique duplo na lista vai até ela. O que não se desenha, como lâmpada, câmera e ponto de partida, aparece como uma pequena caixa. À direita ficam os componentes da entidade escolhida: arraste um número ou dê um clique duplo nele para digitar. Em cinza está o que a cena não diz, e o **x** volta a isso. **Ctrl+S** salva, **Ctrl+Z** e **Ctrl+Y** desfazem e refazem. As setas sobre a entidade a movem; **W**, **E** e **R** escolhem mover, girar e escalar, em passos ou, com **Ctrl**, sem eles. **Nova** cria uma entidade à frente da câmera, vazia ou de um prefab; **Ctrl+D** duplica a escolhida, e **Delete** a apaga, a menos que outra a cite. Mudar o nome corrige quem a cita. **Ctrl+P**, ou **Jogar**, abre o jogo em outra janela com a cena como está ali, mesmo sem salvar; sair do editor fecha esse jogo. Cena, prefab, material, textura e modelo que mudam em disco aparecem na hora; se há mudanças por salvar no editor, ele pergunta com qual ficar, e a outra ainda volta com desfazer. `--shot` grava uma imagem do editor e sai, sem abrir janela. **Existe** |
| `shot <cena ou documento> [--data F.json] [--load-state S] [--tick N] [--camera C] [--players K] [--bots] [--physics] [--nav] [--size WxH] [-o F.png]` | Renderiza uma imagem sem janela, depois de N ticks (padrão 0). `--camera` aceita uma entidade com `viewpoint` ou `X,Y,Z:X,Y,Z` (posição e alvo); `--players K` mostra a tela dividida dos slots 0..K-1, com jogadores parados, que aparecem a partir de `--tick 1`, com o placar por cima; com `--bots`, eles jogam; `--physics` desenha os colisores em linhas, mais escuras onde algo as cobre (verde: acordado; azul: dormindo; cinza-azulado: estático; violeta: cinemático; laranja: sensor); `--nav` desenha por onde se anda (amarelo: a borda; azul: entre polígonos; magenta: portas). Com `ui/sample.rml`, desenha o documento, com os dados do `.json` ao lado ou de `--data`. **Existe** |
| `listen <cena, replay ou relato> [--ticks N] [--bots K] [--load-state S] [-o F.wav]` | Faz pelo som o que o `shot` faz pela imagem: grava em WAV o que os jogadores ouviriam e lista cada som em texto, com tick, evento, de quem é o ouvido, volume, lado e tom, e a música que toca. O mesmo replay dá o mesmo WAV. Sem jogadores, quem ouve é a primeira câmera da cena. **Existe** |
| `replay <arquivo ou relato> [--verify] [--threads T]` | Reexecuta e confere os hashes; na divergência, diz o tick e os componentes. **Existe** |
| `net [cena] [--find] [--processes] [--clients N] [--bots K] [--delay MS] [--jitter MS] [--loss PCT] [--ticks N] [--seed S]` | Joga a cena com bots num host e em N clientes, numa rede em memória com atraso, variação e perda, e diz o que cada cliente recebeu: KB/s, atraso em relação ao host, ticks de espera, erro de posição (com quem e quando foi o pior), eventos, correções do próprio jogador, tempo por tick e o que a rede custa ao host. Falha se algum tick tiver eventos diferentes dos do host. `--processes` abre, em vez disso, o próprio jogo duas vezes, um host e um convidado, sem tela, pela rede do sistema, e falha se os dois não virem a mesma partida terminar igual: uma vez pelas opções `--host` e `--join`, e outra pelos menus, com teclas dadas por `near_game --press title:down,title:enter,...`. `--find` lista as partidas abertas na rede local e os endereços desta máquina, para saber se o problema é da rede ou do jogo. **Existe** |
| `diff-state A B` | Compara dois dumps e lista entidades, componentes e campos diferentes. **Existe** |
| `bench [nome...] [--runs N] [--update] [--slow-us N]` | Mede cenas fixas (OTIMIZACOES, seção 2) em 1080p, com bots onde há jogadores, no preset `ship`, 5 vezes cada, e compara com `tests/bench/<cpu>_<gpu>.json`; falha se piorar mais de 10%. `--update` grava a referência; `--slow-us` planta uma lentidão, para provar que ela é acusada. Leva 2 minutos. Feche outros programas pesados antes. **Existe** |
| `pack` | Junta em `.near/out/pack/Coroa.zip` o que outro PC precisa para jogar: o jogo no preset `ship`, os assets, as bibliotecas do compilador e as licenças, com `Coroa.cmd` para abrir e `LEIA-ME.txt`. Antes de compactar, roda a cópia sem nada desta máquina no `PATH`. Em rede, todos precisam da mesma cópia. Só no Windows. **Existe** |
| `mv A B` | Move um asset, ou uma pasta deles, e corrige quem o cita em `assets/`, em `CREDITS.md` e no código, inclusive os links relativos de `.rml` e `.rcss`; o exemplo de um documento vai com ele. Depois carrega e cozinha tudo; se algo quebrou, desfaz a mudança inteira. Lista o que só um leitor corrige: documentos e caminhos montados em partes. **Existe** |

**Contrato para todos os comandos:**

- Código de saída 0 só em sucesso.
- Resumo curto no terminal; log completo em `.near/out/`, com o caminho impresso.
- `--json` para saída estruturada.
- Nunca pede confirmação nem abre diálogo.
- Tem tempo limite. Travar também é falha.

### Ciclo de trabalho da IA

```
editar → near build → near test → near sim (dump) → near shot (olhar o PNG) → near check
```

### Relato humano para a IA

Durante o jogo, **F8** grava `.near/reports/<data>/`. O humano diz "olhe o último relato" e a IA reproduz o problema. É a ponte entre quem joga e quem programa, sem precisar de MCP. Os comandos aceitam a pasta ou `last`, o mais recente. Um assert ou crash grava a mesma pasta, com a pilha de chamadas e sem o estado, que pode estar no meio de um tick.

| Arquivo | Conteúdo | Uso |
| --- | --- | --- |
| `input.replay` | Todos os comandos desde o início, com hash a cada 10 ticks. Em rede, só o host tem todos: o relato de quem entrou vem sem ele | `near replay <pasta> --verify` refaz a partida, inclusive o tick que quebrou |
| `now.state` | O estado naquele momento | `near run --load-state <pasta>` continua dali; `near shot arena --load-state <pasta> --players 2` mostra |
| `state.json` | O mesmo estado, em texto | Ler ou comparar com `near diff-state` |
| `screenshot.png`, `log.jsonl` | A tela e as últimas 2.000 mensagens, com o tick | Olhar |
| `info.json`, `crash.txt` | Commit, preset, GPU e jogadores; o que quebrou | Olhar |

O replay parte da cena, então continua servindo depois que o código muda para corrigir o bug; aí os hashes divergem, como esperado, e `--verify` sai do caminho. Já `now.state` só carrega no mesmo build. Ele guarda todos os comandos, e não os últimos 30 segundos, porque eles ocupam poucos bytes; os hashes é que custam: 1 ms por tick em `many_bodies`, e por isso só saem a cada 10.

---

## 5. Testes

| Tipo | O que garante |
| --- | --- |
| Unitário (doctest) | Matemática, serialização, FSM, containers |
| Cenário | Monta um `World`, roda N ticks e verifica: "a porta abre em 60 ticks" |
| Replay | Mesmo hash por tick. Ao divergir, mostra o primeiro tick e os componentes |
| Isolamento | Dois `World` no mesmo processo não se afetam |
| Ida e volta | Carregar e salvar a cena gera arquivo idêntico |
| Imagem | O quadro contra `tests/images/<gpu>/<nome>.png`, com tolerância. Cada GPU tem as próprias referências; sem elas, o teste se pula |
| Rede | Host e clientes por `Loopback`, com atraso e perda |
| Desempenho | `near bench`; ver OTIMIZACOES, seção 2 |

Quando uma imagem diverge, o teste diz quantos pixels mudaram e o primeiro deles, e deixa em `.near/out/images/` a imagem obtida e a diferença em vermelho. `NEAR_UPDATE_IMAGES=1` com `near test image` regrava as referências; olhe-as antes do commit.

Todo bug corrigido deixa um teste que falhava antes. Atualizar referência de imagem ou hash é decisão consciente, explicada no commit, nunca um jeito de fazer o teste passar.

---

## 6. Diagnóstico

| Ferramenta | Uso | Serve à IA? |
| --- | --- | --- |
| Validation layers, com sync validation | Erros de Vulkan; ligadas em `debug`, `dev` e testes. Um erro derruba o teste | Sim, texto |
| ASan, UBSan, TSan | Memória, UB e corridas | Sim, texto |
| Tracy | Tempo de CPU e GPU, memória e locks. Desligado sem `near run --profile`, e só em localhost. Cada passe do render é um `rhi::GpuZone`, que aparece também no painel do F1 | Sim: `tracy-capture -o t.tracy -s 3` e `tracy-csvexport -g t.tracy` para a GPU (feature `cli-tools`, fora do `vcpkg.json` até o `near bench` usá-la) |
| Colisores | `near shot --physics`, ou a caixa `colliders` do painel. Os contatos estão nos eventos (`near sim --dump-events`) | Sim, imagem e texto |
| RenderDoc | Inspecionar um frame | Parcial: captura por API, análise sobretudo humana |
| Nsight Graphics | Desempenho fino da GPU | Humano. Confirme antes se a versão ainda suporta a série 10 |
| Visual Studio | Depurador | Humano |

Nomeie todo objeto e passe do Vulkan com `VK_EXT_debug_utils` (`Device::set_name`): as mensagens passam a citar `shadow_atlas` em vez de um endereço.

As validation layers vêm do vcpkg e não são registradas no sistema: o `rhi` aponta `VK_ADD_LAYER_PATH` para elas, liga a validação de sincronização e encerra o processo no primeiro erro de validação. As camadas implícitas que outros programas instalam (overlays do RivaTuner, Steam, OBS, Epic) ficam desligadas com `VK_LOADER_LAYERS_DISABLE=~implicit~`, para não desenharem sobre o `near shot` nem mudarem tempos; quem quiser uma delas define a variável antes. Testes de GPU se pulam quando não há Vulkan utilizável, a menos que `NEAR_REQUIRE_GPU=1` esteja definido.

As últimas mensagens do log ficam na memória em JSONL, com tick, módulo e nível, e vão para os relatos.

---

## 7. Conteúdo

| Etapa | Ferramenta |
| --- | --- |
| Modelos e animação | Blender, exportando `.glb`. A IA pode usar `blender --background --python script.py` |
| Texturas | Qualquer editor que salve PNG ou EXR |
| Cozinha de malha | fastgltf e meshoptimizer: índices, LODs, quantização |
| Cozinha de textura | `basisu`: BC7 em cor, BC5 em normais |
| Áudio | WAV na fonte, em `sounds/` e `music/`. A música cozida também não é comprimida: 5,5 MB por minuto, em mono. Comprimir quando isso pesar |
| UI | `.rml` e `.rcss`, texto que a IA edita direto. Fonte em `ui/fonts/`, declarada em `ui/base.rcss`; o caminho dela parte de `assets/`, e o dos outros links, da pasta do arquivo |

O glTF já usa metro, +Y para cima e triângulos anti-horários, e nada é convertido. As entidades olham para **-Z**: modele com a frente nesse sentido. Para conferir, ponha `models/axes.glb` na cena: 1 m em +X (vermelho), 2 m em +Y (verde), 3 m em +Z (azul) e um bloco branco na frente. Entram malha, normais, cor base, metal, rugosidade, oclusão, relevo e emissão, com texturas PNG ou JPEG, e também um esqueleto e as animações dele. São no máximo 128 ossos, contando os nós acima deles, e 4 por vértice; exporte as curvas amostradas, como lineares. O cabeçalho de `engine/cook/gltf.h` diz o que ainda é ignorado.

Modelos simples podem ser código: `python assets/_source/make_models.py` gera os `.glb` de `assets/models/`, sem depender do Blender, `make_character.py`, o boneco dos jogadores com esqueleto e animações, `make_textures.py`, as texturas de `assets/textures/`, e `make_sounds.py`, os sons de `assets/sounds/` e a música de `assets/music/`.

Binários de origem (`.glb`, `.png`, `.wav`, `.exr`) vão para **Git LFS**. O `.blend` fica em `assets/_source/`. Todo asset externo tem origem e licença anotadas em `assets/CREDITS.md`.

---

## 8. CI

GitHub Actions, **uma vez por fase**: no pull request para `main` e quando disparado à mão (`gh workflow run ci --ref <branch>`). Os pushes de etapa no branch da fase são cópia de segurança e não disparam nada, nem o merge no `main`, que não traz código novo. `-f gpu_only=true` roda só os dois jobs que renderizam. Mudanças só em `docs/` ou em `.md` também não disparam. Antes era a cada push: na fase 1 foram 12 execuções de cerca de 33 minutos de runner cada.

Cada etapa se prova na máquina local (PLANO, seção 1). O que só o CI pega, o Linux, fica para o pull request; o preset `clang` local com `-Wshadow-all` cobre a diferença que já apareceu.

Jobs:

1. Windows: MSVC `dev`, `asan` e `ship`.
2. Linux: GCC `dev`, Clang `clang`, Clang `asan` (com UBSan) e Clang `tsan`.
3. `check` no Windows: formatação, camadas, `assets/` e clang-tidy, com todos os núcleos do runner.
4. Em todos os jobs de teste: `near sim` com replay verificado, também com outro número de threads.
5. Em todos os jobs de teste: `near run` com bots, o driver `offscreen` e `--no-render`, para abrir e fechar o jogo sem tela nem GPU; ele grava um relato, que o `near replay` confere.
6. Em todos os jobs de teste: `near listen` de uma partida, sem placa de som. E `near net`, uma partida com três clientes, 100 ms e 5% de perda, e outra entre dois processos do jogo. O job `windows-ship` também empacota o jogo.
7. Em `linux-gcc` e `linux-clang`: Vulkan por software (lavapipe) com `NEAR_REQUIRE_GPU=1`. Rodam os testes de GPU e de imagem, `near shot` e `near run` com render, sem tela. Os sanitizers ficam sem ele, porque vigiariam também o driver.
8. Os testes cozinham os assets em todos os jobs, e o `check` também.

O cache do vcpkg é por branch, e o do `main` serve a todos. Sem CI no `main`, dependência nova é compilada do zero na primeira execução do pull request da fase; as seguintes reaproveitam, mesmo que a primeira falhe: o cache é gravado antes de compilar o projeto. No CI o build segue após o primeiro erro, para mostrar todos de uma vez.

Os runners padrão não têm GPU. As referências do lavapipe ficam em `tests/images/llvmpipe/`. Quando uma imagem muda de propósito, o job falha e deixa a obtida no artefato `logs-linux-*`, em `images/`: baixe com `gh run download`, olhe e guarde como referência. Medição de desempenho só vale na máquina de referência.

Como não há Linux local, **o CI é a única prova de que o código funciona lá**, e deve existir desde a fase 0.

---

## 9. Regras para dependências

1. Só entra se resolver um problema da fase atual e se escrever à mão for claramente pior.
2. Licença permissiva: MIT, BSD, zlib, Apache 2.0.
3. Uma biblioteca por finalidade.
4. Fica atrás de um módulo. Só `engine/physics` inclui Jolt; só `engine/rhi` e `engine/render` incluem Vulkan.
5. Atualizar é um commit isolado, com todos os testes rodando.
6. Ao adicionar ou trocar, atualize a tabela da seção 1 no mesmo commit.
7. Os scripts em Python usam só a biblioteca padrão, e um teste acusa qualquer outro import. Por isso não há `requirements.txt`. Se uma biblioteca valer a pena, crie-o com a versão exata e faça o `setup`, o CI e o `docs/GUIA.md` a instalarem.

**Onde cada versão é fixada:** as bibliotecas de C++, no `builtin-baseline` do `vcpkg.json`; o MSVC, em `tools/nearlib/toolchain.py`, nos triplets e no `CMakePresets.json`; o CMake mínimo, em `CMakeLists.txt`; o Python mínimo, em `tools/nearlib/python_version.py`. A 3.11 é a mais antiga em que os scripts são testados; com uma anterior, o `near` para e diz o que instalar.

**Aviso para IAs:** algumas destas versões são mais novas que o seu treinamento. O EnTT 4.0, por exemplo, removeu e renomeou partes da API 3.x. Na dúvida, leia o header em `.near/` em vez de confiar na memória.
