# Jogar em rede local (LAN): desenho

Pedido do dono (2026-12-24): jogadores na mesma rede no mesmo mundo, até 8, só por convite. As decisões marcadas **(minha)** foram
tomadas sem perguntar, como ele pediu.

## O que o jogador vê

1. Quem está num mundo com "Jogo online" ligado abre a lista de jogadores da rede (F2, ou "Convidar Amigos" na lista de jogadores do jogo, que também serve ao controle) e escolhe
   quem convidar. Qualquer um que esteja no mundo pode convidar.
2. O convidado, com o jogo aberto em qualquer tela, recebe "Fulano te convidou para jogar no mesmo mundo": **Aceitar** ou **Recusar**.
   Some sozinho em 60 s **(minha)**.
3. Se aceitar: "Entrar agora no mundo de Fulano?" **Entrar** ou **Agora não**.
4. O dono do mundo confere antes de deixar entrar: mundo cheio (8) ou nick já em uso (sem diferenciar maiúsculas) barram, com o motivo na tela.

## Como funciona

O jogo já traz o multijogador do Xbox 360. O runtime dá a ele, na rede local, o que o Xbox LIVE dava; nada sai da rede.

| Peça | Onde | Papel |
|---|---|---|
| `lr::net::Lan` | `runtime/net/lan.*` | acha os outros jogos (UDP, difusão e multicast), leva os datagramas, os convites e o pedido de entrada; não conhece o jogo |
| sockets | `kernel/sockets.*`, `kernel/exports/socket.cpp` | os sockets do jogo sobre a `Lan`; só datagramas |
| endereços | `kernel/exports/net.cpp` | XNADDR e IN_ADDR de cada jogo, tirados do identificador dele |
| quem está onde | `kernel/online.*` | a sessão atual, quem pode entrar, o XUID de cada um |
| sessões | `kernel/exports/session.cpp` | XSession: criar, entrar, sair, detalhes |
| LIVE | `kernel/exports/session.cpp` | o estado "conectado", convites aceitos; o que não existe falha como serviço fora do ar |
| convites | `runtime/lan_play.*` | as perguntas na tela e as regras de entrada |

- **Endereço:** `10.x.y.z` tirado do identificador sorteado a cada abertura. Nunca é um endereço da rede: a `Lan` o traduz.
- **Um soquete UDP por jogo**, em porta livre, e um de descoberta na 36360. Vários jogos na mesma máquina funcionam, e é assim que se testa.
- **Sem criptografia (minha):** a rede local é de confiança. Os pacotes são conferidos (tamanho, tipo, origem já anunciada) antes de chegar ao jogo.
- **Quem é quem:** o jogo guarda cada jogador pelo XUID. Quem cria o mundo tem sempre o mesmo XUID (o de hoje, por isso os mundos e o
  inventário de antes continuam dele, com qualquer nick). Quem entra no mundo de outro usa um XUID tirado do nick: com o mesmo nick,
  volta com o que tinha.
- **Anfitrião que some:** quem era visitante continua visitante (gancho `0x825FECB0`) e volta ao título com "Perdeste a ligação ao
  servidor". A rede do jogo promoveria um deles, que não tem o mundo e travava ou caía.
- **Os dois números:** o jogo guarda o inventário pelo XUID *online* (visto no jogo), então o dono tem o mesmo número fixo nos dois,
  offline e online, e só o visitante tem números tirados do nick.
- **Número de visitante:** vale desde que o jogador aceita entrar (o jogo lê o XUID antes de entrar na sessão) até sair; se a entrada
  não acontece em 45 s, volta o de dono.
- **Sem rede:** o mundo próprio funciona igual; a tela do Xbox LIVE continua sem aparecer.

## Testes

Unidade: `Lan` com vários no mesmo processo (descoberta, convite, recusa, cheio, nick repetido, pacotes estragados), sockets, sessões.
No jogo, com cópias de verdade nesta máquina: 1 a 8 jogadores, nick repetido, sair e voltar, dono sai, salvar e reabrir.
