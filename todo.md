# Super Bbattle — Roadmap

## Concluído
- Chat in-game online e no modo espectador (`T`)
- Foco automático no campo de chat do lobby/sala
- Tela cheia com `Alt+Enter` e abertura sem janela CMD
- Replays portáveis (`.sbrep`) para **Online, KOTH, Offline e Speedrun** com busca, selos coloridos, Excluir e Abrir Pasta
- Chat de voz UDP (porta `7006`) com **PCM 16-bit**, **filtro 80 Hz**, **limitador suave**, **entrada automática nas salas de `Jogos` e `Traduzidas`**, seletor de microfone/saída, tecla **PTT configurável** (somente PTT) e persistência no `profile.json`
- Aba dedicada **`Traduzidas`** com sincronização automática separada do pack principal e 100% das capas embutidas
- **Crew Battle (Time A vs Time B)** dentro da aba **`KOTH / Crew`** com eliminação KO 1v1, placar ao vivo e convites `[CREW]`
- **Amigos, DM e convites em 1 clique**
- **Torneios** (chaves de eliminação simples para 4, 8 ou 16 jogadores)
- **Rankings / Winrate** com report pós-partida 1v1 e suporte a KOTH
- **Guia Rápido** atualizado em PT/EN/ES com escala responsiva e formatação correta de tecla PTT
- Banner SNES profissional no cabeçalho + nova wordmark **`Super Bbattle`** + `ROLLBACK NETCODE / BY LIPEROCK OFICIAL`
- Script de release único: `installer\release_helper.ps1` (com validação de SHA-256 do manifesto)

## Próximas ideias
- Notificação sonora/toast para DM, convite 1-click e chamada de torneio
- Refatorar `LobbyView.cpp` extraindo `FriendsView.cpp` e `TournamentView.cpp`
- Suíte de testes automatizados para o protocolo de `server/rollback_lobby_server.py`
- Atalho para trocar a ROM diretamente na aba `KOTH / Crew`
