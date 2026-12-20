# Play together (0.2.0): Peanuts Local and Peanuts Online

Two opt-in ways to play with other people, built on the `play-0.2.0` branch and merged into `dev` together.
Off by default; with both off, nothing changes for anyone.

- **Peanuts Local:** phones on the same Wi-Fi or one phone's hotspot, playing the game's own local wireless mode (nn::ldn). No server.
- **Peanuts Online:** the game's own online mode on [Nextendo Network](https://nextendo.network), an independent community service, not affiliated with Peanuts or Nintendo.

First games: **Mario Kart 8 Deluxe 4.0.1** (Local and Online) and **Animal Crossing: New Horizons 3.0.3** (Online).

## What a start plays

Each start of a game is **Off**, **Local** (host, join, or ready for the game's own local play), **Online**, or **Local and
Online** together, with nothing to choose before Play: the game decides by what it does.

- One launcher class (`dev.peanuts.play.PlayMode`) decides what the next start plays and writes its environment lines.
- Local and Online can share one start: the co-op module keeps the sockets the game makes for its local wireless, online play gets the rest (the online host, `dm/peanuts/net`). The game decides by what it does.

## Who does what

| Area | Owner |
|---|---|
| Co-op module vendored in `dm/third_party/pokopia-coop` (with `PEANUTS.md`: source, commit, checksums, licence notice, what was left out) | davdxpx |
| Local: `hle_coop.c`, nn::ldn, sockets and pctl hooks, per-device player ID, mods fingerprint | davdxpx |
| Local: Host / Join with a room code, rooms nearby (NsdManager), Players tab | davdxpx |
| Frontend for both: `PlayMode`, the game page, Settings › Online, the online consent screen | davdxpx |
| Online host: `dm/peanuts/net`, Mbed TLS (#56, #57) | elliott-groves (rework), steward |
| Online account backend: sign-in, tokens, `Nextendo.status()` (#58, #59) | elliott-groves (rework), steward |
| Animal Crossing online (#66) | elliott-groves |

## Contracts

1. **`PlayMode` only.** Only `PlayMode` writes `DM_COOP*`, `DM_UID`, `PN_ONLINE*` and `PN_NEXTENDO_*`, and GameActivity asks it.
2. **Online's interface to the frontend.** Online gives the frontend `Nextendo.status(context, titleId)`, which returns:
   - available or not;
   - the reason: signed out, build not verified, needs update X, app suspended, Discord not linked;
   - the required version.
   
   Plus sign-in, sign-out and the consent text. Online code touches no UI files.
3. **Launcher-only settings.** Game packs and profile options can't set the settings above. The `link_play` profile key may show the Local UI, but never starts networking.
4. **One mods fingerprint** (active code-mod variants, cheats):
   - Local turns away a player whose fingerprint differs.
   - Online starts only when it's empty: no cheats online, and Animal Crossing runs at its own 30 fps online.
5. **No internet mode from the co-op module** (`DM_COOP_INTERNET`, `DM_COOP_RELAY`) in 0.2.0. It isn't encrypted, and internet play is Peanuts Online.
6. **No game-core stalls.** Blocking socket and TLS waits release the game core in 100 ms slices, as `hle_net.c` does (#610).
7. **Names.** The game shows the user's name from Settings › Users in both modes. `DM_UID` is the device's Local player ID.
8. **Logs.** Share log hides addresses, room codes, the Nextendo token and the account ID.

## Order

1. Vendor the module. Hold the launcher-only settings PR.
2. Player ID + mods fingerprint, and a `PlayMode` skeleton. Mbed TLS and the online host rework.
3. Host / Join (extending upstream's Link Play), then a Mario Kart 8 Deluxe Local run on two phones. `Nextendo.status()`.
4. Rooms nearby, the Players tab, the Online mode in `PlayMode` and Settings, Animal Crossing online.
5. Device runs for both, then docs.

Online can move to a later release without holding up Local.
