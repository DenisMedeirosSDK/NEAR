# NEAR: Guia para fazer o seu jogo

Do computador vazio ao seu jogo num `.zip`, conversando com uma IA. Não é preciso saber programar. É preciso ter paciência na instalação, jogar o que a IA fizer e dizer com clareza o que está errado.

Você não começa do zero: começa com um jogo que já funciona, o **Coroa**, e o transforma no seu, um pedaço de cada vez, sempre com algo que abre e roda.

**Quem faz o quê**

| Você | A IA |
| --- | --- |
| Decide que jogo é, e o que é divertido | Escreve o código, os cenários e os testes |
| Joga e diz o que achou | Compila, testa e olha imagens do resultado |
| Aprova antes de publicar ou apagar algo | Explica o que fez e o que falhou |

**Como ler:** faça os passos 1 a 4 uma vez, na ordem. Do 5 em diante é o dia a dia. Os blocos cinza com `powershell` são comandos para colar no terminal, um de cada vez. Os blocos **Peça à IA** são textos para copiar, trocando o que está em MAIÚSCULAS.

---

## 1. Preparar o computador

**Precisa ter:** Windows 10 ou 11 de 64 bits, placa de vídeo com Vulkan 1.3 (a NEAR é medida numa GTX 1060), processador com AVX2 (quase todos desde 2015) e uns 25 GB livres para o projeto, além do que o Visual Studio pedir. No Linux o projeto compila e passa nos testes, mas este guia só foi seguido no Windows.

1. Abra o **PowerShell** (menu Iniciar, digite `powershell`) e instale os programas:

```powershell
winget install --id Git.Git -e
```

```powershell
winget install --id Python.Python.3.12 -e
```

```powershell
winget install --id Kitware.CMake -e
```

```powershell
winget install --id Ninja-build.Ninja -e
```

   Não é preciso usar `pip`: os comandos da NEAR só usam o que vem com o Python, da versão 3.11 em diante. As bibliotecas do jogo se instalam sozinhas no passo 3, sempre nas mesmas versões, fixadas no arquivo `vcpkg.json`.
2. Instale o compilador, o [Visual Studio Community 2022](https://visualstudio.microsoft.com/vs/older-downloads/). Leia a licença dele: a edição Community é gratuita para uso individual, com limites para empresas. No instalador, marque a carga de trabalho **Desenvolvimento para desktop com C++** e, em *Componentes individuais*, dois itens. Os nomes podem aparecer traduzidos; a busca do instalador os acha pelo que está em negrito:
   - MSVC v143 - VS 2022 C++ x64/x86 build tools (v**14.44**);
   - C++ **Clang** Compiler for Windows.
3. Atualize o driver da placa de vídeo.
4. Instale uma **IA que trabalhe na pasta do projeto**: ela precisa ler e escrever arquivos e rodar comandos. Um chat no navegador, sem acesso à pasta, não serve. A NEAR foi feita com o [Claude Code](https://claude.com/claude-code), que lê o `CLAUDE.md`; outras costumam ler o `AGENTS.md`, com as mesmas regras, mas não foram testadas. Todas são serviços com conta e limites próprios.
5. Crie uma conta no [GitHub](https://github.com), se quiser guardar o jogo fora do seu computador. É o recomendado.

**Feche e abra o PowerShell** antes de continuar, para ele enxergar o que foi instalado.

---

## 2. Fazer a sua cópia

Use uma pasta de caminho curto, sem espaços nem acentos, porque o compilador não aceita caminhos longos. `C:\Jogos` serve; a Área de Trabalho e o OneDrive, não:

```powershell
mkdir C:\Jogos
```

```powershell
cd C:\Jogos
```

Troque `MeuJogo` pelo nome que quiser, também sem espaços nem acentos:

```powershell
git clone https://github.com/DenisMedeirosSDK/NEAR.git MeuJogo
```

```powershell
cd MeuJogo
```

A NEAR passa a se chamar `near` na sua cópia, para você poder receber melhorias dela depois:

```powershell
git remote rename origin near
```

**Para guardar no GitHub**, crie lá um repositório vazio, sem README nem licença, privado ou público, e use o endereço dele no segundo comando. O primeiro baixa também as versões antigas de imagens e sons; sem ele, o GitHub recusa o envio.

```powershell
git lfs fetch near --all
```

```powershell
git remote add origin https://github.com/SEU_USUARIO/MeuJogo.git
```

```powershell
git push -u origin main
```

Não use o botão *Fork* se o jogo for privado: a cópia de um repositório público é sempre pública.

---

## 3. Abrir o jogo

Confira o computador. O comando lista o que falta e como instalar. Só o que está como `fail` impede de continuar:

```powershell
python tools/near.py doctor
```

Abra o jogo. **A primeira vez demora**, porque baixa e compila todas as bibliotecas: 26 minutos num computador de 14 núcleos, e talvez mais de uma hora num de quatro. Quase nada aparece na tela enquanto isso, e o computador fica pesado; deixe-o ligado. As seguintes levam segundos:

```powershell
python tools/near.py run
```

Jogue uma partida: escolha *Jogar*, entre com um botão e ponha robôs nos lugares livres. WASD anda, o mouse gira a câmera, espaço pula, o botão esquerdo empurra. **Esc** pausa.

Por fim, confira se tudo está inteiro. Todos os testes devem passar:

```powershell
python tools/near.py test
```

### Se quiser usar o Visual Studio

É opcional: serve para ler o código, compilar por botão e parar o jogo num ponto para ver o que acontece. Não há arquivo `.sln`; o Visual Studio abre a própria pasta. Faça isso **depois** de o jogo ter aberto uma vez pelo comando acima, porque é ele que baixa as bibliotecas.

1. No Visual Studio 2022, escolha *Arquivo > Abrir > Pasta* (*File > Open > Folder*) e a pasta do projeto. Espere aparecer *Pronto* (*Ready*) embaixo.
2. Na barra de cima, a lista de configurações deve mostrar `dev`. Se mostrar outra, troque: a `asan`, por exemplo, compila todas as bibliotecas de novo.
3. Na lista ao lado do botão verde, escolha `near_game.exe`, ou `near_editor.exe` para o editor.
4. **F5** compila e abre. Na primeira vez ele refaz parte da compilação, um ou dois minutos.

Você e a IA podem se revezar: os comandos `near` e o Visual Studio usam a mesma pasta de compilação. Só não compile pelos dois ao mesmo tempo. Aberto por lá, o jogo não prepara modelos, texturas e sons novos nem se atualiza sozinho quando um arquivo muda. Para isso, use `python tools/near.py run`, ou rode antes:

```powershell
python tools/near.py cook
```

---

## 4. Passar o projeto para o seu nome

Os documentos dizem à IA como trabalhar, e ainda falam do dono da NEAR: do computador dele, do jogo dele e **das autorizações que ele deu**, como a de juntar código sozinha ao fim de cada fase. Troque isso antes de qualquer outra coisa.

Abra a IA na pasta do jogo.

> **Peça à IA:**
> Este repositório é uma cópia da engine NEAR, e nela vou fazer o meu próprio jogo. Leia o AGENTS.md e os documentos que ele manda ler, e o docs/GUIA.md. Ainda não mude regras do jogo. Adapte os documentos a mim:
> 1. No AGENTS.md, "Estado atual" passa a dizer que o projeto partiu da NEAR e que o jogo ainda é o Coroa.
> 2. As autorizações do antigo dono, no AGENTS.md e no docs/PLANO.md, não valem. Pergunte-me o que você pode fazer sem pedir: commit, push, pull request e merge.
> 3. No docs/PLANO.md, guarde as fases já feitas em docs/HISTORICO.md, e deixe no plano só as regras, uma lista de fases vazia e as pendências que ainda valem.
> 4. No docs/FERRAMENTAL.md, seção 2, troque a máquina de referência pela minha, levantando os dados com comandos.
> Rode `python tools/near.py test` e `check`, e mostre o que mudou antes do commit.

O teste automático no GitHub (CI) roda quando se abre um pull request. Em repositório privado ele gasta minutos do seu plano: pergunte à IA quanto, ou peça que o desligue.

---

## 5. Decidir o jogo

Escreva pouco e decida o essencial. A IA faz as perguntas.

> **Peça à IA:**
> Quero que o meu jogo seja: IDEIA EM DUAS OU TRÊS FRASES. Entreviste-me, uma pergunta por vez, até saber: objetivo, como se ganha e se perde, quantas pessoas, o que cada uma pode fazer, onde se passa e quanto dura uma partida. Aponte o que a NEAR já tem e o que teria de ser criado. Depois reescreva o docs/JOGO.md com as regras, no formato que ele já tem, marcando com ◇ o que você propôs. Não mexa no código.

Leia o resultado e corrija. **Este é o documento mais importante do projeto**: o que não está nele, a IA vai inventar.

**Comece pequeno.** A NEAR serve bem a jogos 3D de 1 a 4 pessoas, vistos por trás do personagem, em lugares do tamanho de uma arena. Custam bem mais, porque ainda não existem nela: mundo aberto, jogo pela internet, celular, câmera em primeira pessoa ou de cima e jogos 2D.

Com as regras aprovadas, peça o plano.

> **Peça à IA:**
> Com o docs/JOGO.md aprovado, escreva em docs/PLANO.md as fases para ir do Coroa ao meu jogo, seguindo docs/RECEITAS.md, seção 4. Cada etapa deve deixar o jogo abrindo e trazer o que eu consigo ver ou experimentar no fim dela. A primeira fase é a menor versão que já dá para jogar com outra pessoa. Mostre-me antes de começar.

---

## 6. Primeira mudança: sem código

Vale fazer uma vez à mão, para ver como tudo se liga.

```powershell
python tools/near.py edit arena
```

1. Segure o botão direito do mouse e use WASD para voar pela arena.
2. Clique numa caixa e arraste uma das setas.
3. **Ctrl+P** abre o jogo com a cena como está. Feche o jogo para voltar.
4. **Ctrl+Z** desfaz, e **Ctrl+S** grava em `assets/scenes/arena.json`.

Esse arquivo é o mesmo que a IA escreve. Com o editor aberto, peça a ela "ponha mais três caixas perto da porta" e veja-as aparecer. Para desistir do que gravou:

```powershell
git checkout -- assets/scenes/arena.json
```

Isso apaga de vez as mudanças desse arquivo que ainda não têm commit.

---

## 7. Primeira mecânica

O [RECEITAS.md](RECEITAS.md) tem um trampolim completo. Use-o para aprender o ciclo.

> **Peça à IA:**
> Siga o docs/RECEITAS.md, seção 3, e e ponha um trampolim com som numa cópia da arena chamada quintal, perto do ponto de partida do jogador 1. Rode os testes e mostre-me uma imagem.

A arena original fica como está, porque muitos testes jogam nela; o seu jogo cresce na cópia. Abra-a:

```powershell
python tools/near.py run quintal
```

Pise nele e diga o que achou: "alto demais", "não percebi que era um trampolim". Quando gostar:

> **Peça à IA:**
> Gostei. Faça o commit.

**O commit é o seu ponto de volta.** Faça um a cada coisa que funcionou. Se a mudança seguinte der errado, peça "volte ao último commit", e ela diz o que vai ser perdido antes.

---

## 8. Fazer o seu jogo, etapa por etapa

> **Peça à IA:**
> Faça a próxima etapa do docs/PLANO.md. Antes, diga em uma frase o que eu vou notar no jogo. Verifique como o AGENTS.md manda, e no fim diga como experimentar e o que não ficou bom.

Repita: pedir, jogar, comentar, commit.

**Pedidos que funcionam** dizem o que acontece na tela, não como programar:

| Em vez de | Peça |
| --- | --- |
| "Melhore o pulo" | "O pulo parece lento na descida. Quero cair mais rápido, sem pular mais baixo" |
| "Está bugado" | "Apertei F8 quando atravessei a parede. Olhe o último relato" |
| "Faça os inimigos" | "Um inimigo que anda entre dois pontos e, se me vir a menos de 8 metros, corre atrás de mim" |
| "Deixe bonito" | "A arena está escura demais no canto da porta. Mostre duas opções em imagem" |

**Trocar o nome do jogo.** "Coroa" está no título do menu e no pacote.

> **Peça à IA:**
> O jogo se chama NOME. Troque em assets/ui/menu.rml, em tools/nearlib/pack.py (no `NAME`, sem espaços nem acentos) e onde mais aparecer. Mostre-me o menu em imagem.

**Abrir na sua cena.** `near run`, sem dizer a cena, e o pacote abrem a arena.

> **Peça à IA:**
> O jogo deve abrir na cena quintal, também no pacote. O docs/RECEITAS.md, seção 2, diz onde. A arena continua existindo, para os testes.

---

## 9. Aparência e sons

Os modelos, texturas e sons do Coroa são gerados por programas em `assets/_source/`. A IA pode mudar esses programas, ou você pode trazer arquivos seus:

| O quê | Formato | Onde |
| --- | --- | --- |
| Modelo 3D | `.glb`, em metros, com a frente para -Z | `assets/models/` |
| Textura | `.png` | `assets/textures/` |
| Som curto | `.wav` | `assets/sounds/` |
| Música | `.wav` | `assets/music/` |

O personagem precisa de esqueleto e das animações `idle`, `walk`, `run`, `jump`, `fall`, `push` e `win`; o jogo recusa um modelo sem elas e diz qual falta.

**Só use o que você pode usar.** Arquivo achado na internet tem dono. Prefira os de licença CC0, guarde o endereço de onde veio e peça à IA para anotá-lo em `assets/CREDITS.md`.

> **Peça à IA:**
> Pus ARQUIVO em assets/models/. A origem é ENDEREÇO, com licença LICENÇA. Anote em CREDITS.md, confira se o modelo serve e use-o no lugar de TAL COISA. Mostre-me uma imagem.

---

## 10. Jogar com outras pessoas e contar o que houve

- **Na mesma tela:** cada controle ou teclado entra ao apertar um botão, até 4.
- **Cada um no seu computador, na mesma rede:** uma pessoa escolhe *Jogar em rede* e *Criar partida*, e as outras a veem na lista. Todos precisam da **mesma versão** do jogo. Na primeira vez, o Windows de quem criou pergunta se o jogo pode usar a rede.

Viu algo errado? **Aperte F8 na hora.** O jogo grava tudo o que aconteceu até ali.

> **Peça à IA:**
> Olhe o último relato. O que eu esperava era ISTO, e aconteceu AQUILO. Ache a causa, escreva um teste que falhe por causa dela e só então conserte.

O relato traz o fim do log e uma imagem do jogo, e fica só no seu computador, em `.near/reports/`.

---

## 11. Entregar

```powershell
python tools/near.py pack
```

Ele cria um `.zip` em `.near/out/pack/`. Quem o recebe descompacta e abre o arquivo `.cmd`, sem instalar nada; precisa de Windows e de Vulkan 1.3. Como o programa não é assinado, o Windows pode avisar que não o conhece.

**Teste em outro computador antes de espalhar.** O texto do `LEIA-ME.txt` está em `tools/nearlib/pack.py`: peça à IA para adaptá-lo ao seu jogo.

**Licença.** A NEAR usa a [Apache 2.0](../LICENSE): você pode vender o seu jogo e manter o código fechado, desde que as licenças continuem no pacote, em `LICENSES.txt`. As regras, os modelos e os sons que você criar são seus. Isto é um resumo, não um parecer jurídico.

---

## 12. Receber melhorias da NEAR

Quanto mais você mudar a engine, mais trabalho dá juntar as duas.

> **Peça à IA:**
> Num branch novo, junte as novidades de `near/main` (`git fetch near`). Em conflito, valem as regras do meu jogo e os meus documentos. Rode todos os testes e conte o que muda para mim antes de juntar ao `main`.

---

## 13. Quando algo dá errado

| O que se vê | O que fazer |
| --- | --- |
| `MSVC 14.44 not found` | Falta o componente **v14.44** do passo 1. Outra versão do compilador não serve |
| `path too long` no `doctor` | Mova a pasta do projeto para um lugar curto, como `C:\Jogos\MeuJogo` |
| `python` não é reconhecido, ou abre a loja da Microsoft | Feche e abra o terminal. Se continuar, desligue o `python.exe` em *Aliases de execução do aplicativo*, nas configurações do Windows |
| `NEAR needs Python 3.11 or newer` | Instale o Python do passo 1 e abra o terminal de novo. Se a mensagem continuar, outro Python, mais antigo, vem antes: ela diz em que pasta ele está. Desinstale-o, ou ponha o novo antes dele no `PATH` |
| O Visual Studio abre um programa que fecha na hora | O item ao lado do botão verde é outro, como `near_bench.exe`. Escolha `near_game.exe` |
| O Visual Studio não acha `vcpkg.cmake` | Rode `python tools/near.py run` uma vez, e depois *Projeto > Excluir cache e reconfigurar* (*Project > Delete Cache and Reconfigure*) |
| O jogo não abre e fala de Vulkan | Atualize o driver. O `doctor` mostra a versão; se for menor que 1.3 com o driver novo, a placa não serve |
| A primeira compilação para no meio de um download | Rode o mesmo comando de novo: ele continua de onde parou |
| Texturas ou modelos não carregam depois de copiar | `git lfs pull` baixa os arquivos grandes |
| `git push` recusado com `missing or corrupt local objects` | Faltou `git lfs fetch near --all`, do passo 2 |
| Um teste de imagem é pulado | Normal: cada placa de vídeo tem as próprias imagens de referência, e a sua ainda não tem |
| Um teste falha depois de mudar uma regra | Pergunte à IA: "esse teste protege uma regra que eu mudei ou achou um erro?" Não aceite apagar o teste sem resposta |
| A IA diz que terminou, mas o jogo não mudou | Peça a imagem e o que ela rodou. "Mostre o resultado do teste" vale mais que "está pronto?" |
| A IA se perdeu numa conversa longa | Peça um resumo do que falta, faça o commit do que funciona e comece outra conversa. Os documentos guardam o contexto |

Se nada disso resolver, dê à IA a mensagem inteira e o caminho do log que o comando imprimiu.
