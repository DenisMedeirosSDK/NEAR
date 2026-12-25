# NEAR

Engine 3D em C++23 para fazer jogos conversando com uma IA. Você diz o que quer; a IA altera o código e os arquivos de texto, compila, testa, olha uma imagem do resultado e corrige.

![Partida do Coroa com quatro jogadores na mesma tela](docs/images/coroa.png)

A engine e o jogo ficam no mesmo repositório e compilam juntos, então a IA pode mudar qualquer parte. Tudo o que se faz tem um comando e um arquivo de texto: nada depende de clicar num editor, embora exista um.

**O que já vem pronto**

- Um jogo completo para partir dele, o Coroa: de 2 a 4 pessoas, com menus, partida, placar, sons e robôs.
- Tela dividida para até 4 jogadores e partida pela rede local, sem servidor à parte.
- Física (Jolt), personagens animados, luzes, sombras, partículas, som, interface e caminhos para robôs.
- Um editor de cenas, que grava os mesmos arquivos que a IA escreve.
- Um botão que grava o que aconteceu (**F8**), para a IA refazer o problema que você viu.

## Quero fazer o meu jogo

Siga o **[guia passo a passo](docs/GUIA.md)**. Ele vai do computador vazio ao seu jogo num `.zip`, com o que pedir à IA em cada etapa. Não é preciso saber programar para seguir; é preciso experimentar o jogo e dizer o que está errado.

## Quero só ver funcionando

É preciso Windows 10 ou 11, placa de vídeo com Vulkan 1.3, e os programas listados no [passo 1 do guia](docs/GUIA.md#1-preparar-o-computador).

```powershell
git clone https://github.com/DenisMedeirosSDK/NEAR.git
cd NEAR
python tools/near.py doctor
python tools/near.py run
```

O `doctor` diz o que falta no computador e como instalar. O primeiro `run` baixa e compila as bibliotecas e demora de meia hora a mais de uma hora; os seguintes abrem o jogo em segundos. Depois dele, o projeto também abre no [Visual Studio](docs/GUIA.md#se-quiser-usar-o-visual-studio), por *Abrir > Pasta*.

![O editor de cenas](docs/images/editor.png)

## Documentos

| Documento | Para quem | O que responde |
| --- | --- | --- |
| [docs/GUIA.md](docs/GUIA.md) | Pessoa | Como fazer o próprio jogo, do começo ao fim |
| [docs/RECEITAS.md](docs/RECEITAS.md) | IA e quem programa | Onde mexer para cada tipo de mudança |
| [AGENTS.md](AGENTS.md) | IA | Regras do projeto, lidas antes de qualquer alteração |
| [docs/ARQUITETURA.md](docs/ARQUITETURA.md) | IA e quem programa | Como tudo é organizado, e por quê |
| [docs/FERRAMENTAL.md](docs/FERRAMENTAL.md) | IA e quem programa | Bibliotecas, comandos, testes e armadilhas |
| [docs/OTIMIZACOES.md](docs/OTIMIZACOES.md) | IA e quem programa | Metas e técnicas de desempenho |
| [docs/JOGO.md](docs/JOGO.md) | Todos | As regras do Coroa |
| [docs/PLANO.md](docs/PLANO.md) | IA e quem programa | Como a engine foi construída, etapa por etapa |

## Situação

O jogo foi feito e é medido em Windows, com uma GTX 1060. No Linux, os testes automáticos compilam o projeto, rodam tudo e desenham imagens, mas ninguém jogou nele ainda, e `near pack` só existe no Windows. Não há versão para macOS, celular ou navegador.

## Licença

[Apache 2.0](LICENSE). A origem de cada arquivo de `assets/` está em [assets/CREDITS.md](assets/CREDITS.md).
