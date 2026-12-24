# NEAR: Coroa, o jogo de referência

O jogo pequeno que a fase 3 constrói para provar a engine: uma arena, de 2 a 4 pessoas na mesma tela. É a etapa 3.1 do [PLANO.md](PLANO.md).

**Estado:** definido pelo usuário em 2026-12-24. Os itens com ◇ são detalhes que as regras deixavam em aberto, propostos na redação. Os números são pontos de partida e ficam em `assets/`, não no código.

**Ideia:** cada um tenta ficar com a coroa pelo maior tempo, empurrando os outros para fora da plataforma.

## 1. Regras

| Tema | Regra |
| --- | --- |
| Formato | Todos contra todos, de 2 a 4. Com 1 jogador, treino livre, sem vitória |
| Objetivo | Quem está com a coroa ganha 1 ponto por segundo |
| Vitória | Chegar primeiro a 60 pontos, ou ter mais pontos aos 3 minutos |
| Empate no tempo | Vence o primeiro dos empatados que estiver com a coroa |
| Cair | Solta a coroa e volta em 2 segundos, num ponto de partida |
| Pegar a coroa | ◇ Encostar nela quando está solta |
| Perder a coroa | ◇ Ser empurrado também a solta: ela cai perto e fica livre para todos |
| Coroa fora da arena | ◇ Volta ao centro. É onde ela começa |

## 2. Personagem

Cápsula com a cor do jogador. A câmera é em terceira pessoa, atrás dele, com a tela dividida.

| Ação | Controle | Teclado e mouse |
| --- | --- | --- |
| Andar | Analógico esquerdo | WASD |
| Girar a câmera | Analógico direito | Mouse |
| Pular | A | Espaço |
| Empurrar | X | Botão esquerdo |
| Correr | B | Shift |

◇ O empurrão alcança quem está logo à frente e tem 1 segundo de espera. Quem está com a coroa não corre, para os outros o alcançarem.

## 3. Arena

- Plataforma de 30 × 30 m, com rampas e degraus. O perigo é cair da borda.
- Porta que abre e fecha por um botão no chão: é o objeto com estados da etapa 3.5.
- Entardecer: lampiões nos cantos, tochas na porta e um foco sobre a plataforma do centro. O friso amarelo marca a borda.
- Caixas que se empurram. As que caem voltam ao lugar.

## 4. Uma partida

1. **Entrada:** cada jogador aperta um botão para entrar.
2. **Início:** com dois ou mais, qualquer um aperta Start (Enter no teclado). Contagem de 3 segundos, com todos nos pontos de partida.
3. **Jogo:** as regras da seção 1.
4. **Fim:** mostra o vencedor e o placar.
5. **Reinício:** qualquer jogador aperta um botão, e a partida recomeça.

## 5. Fora do escopo da fase 3

Som, menus, animação e rede local ficaram para as fases 5 e 6. As sombras chegaram na fase 4, e os sons, na 5: pular, empurrar, cair, coroa, ponto, botão, porta, contagem, início e fim, mais uma música de espera e outra de partida (`assets/config/sounds.json`). Sem itens, armas nem outros modos.

## 6. Pronto quando

- Duas pessoas com controles jogam uma partida inteira, do início ao reinício.
- Um replay de 2 jogadores vai do início ao fim em teste, com o mesmo resultado.
- `near shot --players 4` mostra as quatro telas.
