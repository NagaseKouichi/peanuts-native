# dm/peanuts/net: online play on Nextendo Network

Games go online on [Nextendo Network](https://nextendo.network), the community replacement for Nintendo's online
services. Off unless `PN_ONLINE=1` is in the host's environment, which only the launcher writes, and then only for a game whose profile
has an `online_play` row, at the one version Nextendo's signed game catalog accepts (`dev.peanuts.online.NextendoCatalog`). The host
keeps no list of games: with `PN_ONLINE=1` and the account, the run is online. Off, every network call keeps
upstream's offline answers (`dm/host/hle_net.c`, `hle_offline.c`, `hle_account.c`). Local wireless over IP (`DM_COOP`,
`hle_coop.c`) works in the same start: a datagram socket the game makes while its LDN is open (an access point or a station, or
after `SetLocalNetworkMode(true)`) is the co-op module's virtual socket, every other socket is Android's, and each call tells them
apart by descriptor (the virtual ones, from `COOP_FD_BASE`, are never handed out for the internet).

## How

The online hooks are their own table (the `pnforce` section, `PN_FORCE` / `PN_FORCE_BIG` in `pn_net.h`), which
`dm/host/loader.c`'s `force_lookup` asks before upstream's `swforce` (one `PEANUTS` hook). The game's own network
code is left as the rewriter leaves it; what changes is the system it calls.

| File | What it serves |
|---|---|
| `pn_net.c` | nifm (the network is up, the phone's address), the SDK's socket calls on Android's sockets, the resolver with Nextendo's DNS redirect (both forms of `addrinfo`, below), nsd's server names, pctl's communication with others (allowed, as on a console without parental controls; upstream refuses it offline) |
| `pn_ssl.c` | `nn::ssl` and the `nnssl*` C interface on Mbed TLS (`dm/peanuts/third_party/mbedtls`), with the server certificate buffer and ALPN that the SDK's libcurl uses |
| `pn_npns.c` | `npns:u`, push notifications, as a console whose push channel never delivers anything (a host session of upstream's `hle_sf.c`: `sf_new_session`) |
| `pn_trust.c`, `pn_nextendo_ca.h` | which server certificates a connection trusts (below); Nextendo Network's published root CA |
| `pn_account.c` | the network service account as the Nextendo account (PID, id_token with the game's installed version in `tv`); the error applet on the host stack |
| `pn_friends.c` | the friends calls a game makes around online play: they succeed and change nothing |
| `pn_mbedtls_config.h` | Mbed TLS's threading, for the library and this folder alike |

The SDK's socket API (Mario Kart 8 Deluxe's SDK 4.4, on musl) mixes numberings: socket option levels and names and
`sockaddr` are FreeBSD's, but error numbers, `fcntl`'s `O_NONBLOCK`, poll events and `MSG_*` flags are Linux's. The
host replaces the SDK's client functions, so it speaks the game's side of that API, not the bsd service's behind it
(which yuzu / Eden / Lemon emulate). See the comment at the top of `pn_net.c`.

The SDK has two forms of `addrinfo`. The C library's `struct addrinfo` has BSD's order (`ai_canonname` at +0x18, `ai_addr` at
+0x20); `nn::socket::AddrInfo`, which the typed `GetAddrInfo` overload fills, has `ai_addr` at +0x18 and `ai_canonname` at +0x20, and a
one-byte family. Animal Crossing's Pia reads the typed form (`main+0x1270f0`); filled in BSD's order, it took the host name for the
address and its NAT check sent to `49.45.37.46` ("1-%." of `nncs1-%.n.n.srv.nintendo.net`), failing with 2618-0201.

## Servers and certificates

The DNS redirect sends Nintendo's online hosts to Nextendo Network's server, `51.178.29.194`, and the NAT check's second host
(`nncs2-*.n.n.srv.nintendo.net`) to its second server, `164.132.111.120`. Both are Nextendo Network's: they are the addresses its
official Switch client [Prelude-Nextendo](https://git.nextendo.network/NextendoNetwork/Prelude-Nextendo) uses
(`source/nextendo_config.h`: `NEXTENDO_SERVER_IP_DEFAULT`, and `NEXTENDO_SERVER_IP_NNCSD2`, the OVH server that runs Nextendo's
[NAT-check responder](https://git.nextendo.network/NextendoNetwork/nextendo-nncs)), and the certificates they present are
Nextendo's. `PN_NEXTENDO_SERVER` and `PN_NEXTENDO_NAT` replace them.

Every TLS connection verifies the server's certificate, with its host name (`pn_trust.c`):

- **A connection to an address of the redirect** trusts Nextendo Network's root CA (`pn_nextendo_ca.h`: `romfs/sd/rootCA.pem` of
  Prelude-Nextendo, the certificate Nextendo publishes for its clients; SHA-256 fingerprint `A6:54:C0:EF:…:C6:6D:49`, as Nextendo's
  [integration guide](https://wiki.nextendo.network/integration) lists `nextendo-network-ca.pem`). Its account, `znc` and NAT-check servers
  present certificates that CA issued for their names, and so do the NEX secure servers (`*.s.n.srv.nintendo.net`). Some of Nextendo's
  game services still present a self-signed certificate with no host name (`CN=nintendo-private-server`), under none of the guide's roots.
  A redirected connection to such a host, and to that host alone, takes it by the public key pinned to it (SHA-256 of the
  SubjectPublicKeyInfo; more with `PN_NEXTENDO_PIN`): `770551f1…74b8` for Mario Kart 8 Deluxe's `g2b309e01-lp1.s.n.srv.nintendo.net`
  (on both addresses), `02baa0f9…b925` for Animal Crossing: New Horizons' island services `api.hac.lp1.acbaa.srv.nintendo.net` (checked
  2026-11-16; ACNHRecomp pins the same key). The pin forgives only what a self-signed server cannot avoid (an issuer no CA vouches for, no
  host name in it): an expired certificate, or one not valid yet, still fails. Nothing else is accepted there: another self-signed key, the
  pinned key for another host, a wrong name or an expired certificate fails.
- **Any other connection** trusts the phone's system CAs (`/apex/com.android.conscrypt/cacerts`, else
  `/system/etc/security/cacerts`), and neither Nextendo's CA nor the pins.

A refused certificate fails the handshake, and the log says what it was checked against and why. The game's own verification
settings are not taken (the certificates it expects are Nintendo's, which none of these servers present).

## Credits

The DNS redirect, the token layout and the ssl fixes follow citron-nextendo and
[Lemon](https://github.com/Ghael-V/Lemon-Project) (GPL-3.0-or-later). Ryujinx-Nextendo (PolyForm Shield) is a
reference only; none of its code is here. Prelude-Nextendo (PolyForm Shield) gives Nextendo's root CA certificate and its
two server addresses: Nextendo's public data for its clients, not its code (none of that is here either).

This folder began with elliott-groves' Nextendo pull requests (#56, #57 and #66) and was reworked here. Peanuts Online as a whole,
from this host to the launcher's account, pages and quick menu, was designed and built by davdxpx; the players' guide is
`peanuts-docs/multiplayer/online/README.md`.

## The account (sign-in)

The host takes the signed-in Nextendo account from `PN_NEXTENDO_PID` and `PN_NEXTENDO_TOKEN`, which only the launcher
writes, from its own sign-in (the next change of this series). Without them online play stays off for the run (a `[RED]`
line says so), even with `PN_ONLINE=1`.

The launcher signs players in as one Nextendo application. Its public client ID is not in the source: the release build reads it from
`NX_NEXTENDO_CLIENT_ID`, a test build gives its own with `-PnxNextendoClientId`, and any other build cannot sign in. Nextendo is off unless the build passes
`-PnxNextendo=true` (`BuildConfig.NEXTENDO`): off, the app shows and starts nothing of it, carries no client ID and never sets `PN_ONLINE`, and stored sign-ins stay.
Peanuts Online's surfaces show only while some provider is available (`OnlineArea.anyProvider`).
Forks and unofficial builds must register their own Nextendo client ID: Nextendo's third-party rules require an app to sign in with its own client ID,
never under another app's name.

The country (`PN_NEXTENDO_COUNTRY`, from the launcher with the account): an ISO 3166-1 alpha-2 code for the flag Mario Kart 8
Deluxe shows by a player's name (`pn_account.c` answers `LoadCachedNintendoAccountInfo` with it). The player's name is not online
play's: games take it from Settings › Users (`DM_USERS`, `hle_account.c`) online and offline.

The id_token (`pn_account.c`) carries the game's installed version in its `tv` claim: the profile's display version for this
exact main, as `GetDisplayVersion` answers it, and no claim for a build the profile does not know. Nextendo's servers check it
and refuse any version but the one they serve the game at ([integration guide](https://wiki.nextendo.network/integration),
"Per-game requirements").

## Settings

`PN_ONLINE*` and `PN_NEXTENDO_*` are the launcher's alone (Play together, `peanuts-docs/multiplayer/PLAY-TOGETHER.md`, contract 3): a line that names one in `env.txt`,
`env-<id>.txt`, Settings › Advanced, Link Play or a game's own lines is refused at the start (`GameActivity.guard`, `dev.peanuts.online.OnlineEnv`), so no file a
game or a pack brings can start networking or stand in for the account. `PN_NET_TRACE` is a diagnostic switch and may come from `env.txt`.

| Key | Meaning |
|---|---|
| `PN_ONLINE=1` | online on (the launcher writes it for a game and version its signed catalog accepts) |
| `PN_NET_TRACE=1` | every socket and ssl call on the game's connections, with its result and the game's call site |
| `PN_NEXTENDO_SERVER`, `PN_NEXTENDO_NAT` | the redirect's addresses (default: Nextendo Network's) |
| `PN_NEXTENDO_PIN` | more pinned server keys, each for one host: `host=key`, comma-separated (the key: SHA-256 of the SubjectPublicKeyInfo, 64 hex digits), for a Nextendo server whose self-signed key changed |
| `PN_NEXTENDO_PID`, `PN_NEXTENDO_TOKEN` | the signed-in account, from the launcher; never logged |
| `PN_NEXTENDO_COUNTRY` | the account's country, an ISO 3166-1 alpha-2 code (`US`, `GB`, ...): Mario Kart 8 Deluxe's flag |

## Threads

A game calls these from several threads at once, and closes or destroys what another thread still waits in:

- A socket call holds the game's socket for the call (`fd_get` and `fd_put` in `pn_net.c`). A Close during a call frees the game's
  number at once and shuts Android's socket down while it still holds the lock, so no new socket can have taken that number; the
  waiting call wakes with EBADF, and the last call's end closes Android's socket. Until then neither the slot nor Android's number is
  handed out again. Poll and Select hold each of their sockets the same way: one closed during the wait reports POLLNVAL (Poll) or
  readable (Select), never another socket's state.
- An ssl connection (`pn_ssl.c`) has a reference count and a lock. Mbed TLS's context is used under the lock alone; the waits for
  the socket, Poll's among them, let the lock go. Destroy frees the connection after the last call has left it, and shuts its socket
  down under the global lock. A second writer waits while another writer's record is half sent: Mbed TLS finishes a record only
  with its own writer's data.
- Blocking waits release the game core in 100 ms slices (`pn_wait`), as `hle_net.c` does.

`dm/host/tests/t_pn_net_coop.c` and `t_pn_ssl_destroy.c` (built with the address and undefined-behaviour sanitizers) check these
on Linux; each check failed against the code before its fix.

## The quick menu

The quick menu's Online card asks the host two things (`dm/peanuts/peanuts_services.c`, Android only):

- `Bridge.onlineState`: `tls_ok N tls_failed N connect_failed N tls_open N session 0|1`. The run's finished and failed TLS
  handshakes, the game's failed connects, the TLS connections open now (Mario Kart 8 Deluxe keeps one to Nextendo through its online
  menus and closes it when the player leaves them), and whether the game has declared its online play open
  (`DeclareOpenOnlinePlaySession` until `DeclareCloseOnlinePlaySession`, `pn_friends.c`).
- `Bridge.onlinePlayers`: the in-game names of the players the game registered (`AddPlayHistory`), one a line, at most the last 12,
  until the game closes its session. They come from other players: kept as printable text of the Basic Multilingual Plane only (no
  controls, line breaks, zero-width or direction marks, no 4-byte forms), without repeats or the player's own name, and never logged.

## Status

- 2026-11-13: Mario Kart 8 Deluxe 4.0.1 on the AYN Thor reaches Nextendo's login server: DNS redirect, TCP 443,
  TLS 1.3 (certificate `CN=nintendo-private-server`; not verified then, see 2026-11-16), the WebSocket upgrade (`101 Switching
  Protocols`) and the login exchange. Without a signed-in account the server turns the login away (error
  2306-0805). Next: sign-in (a Nextendo client ID for Peanuts), then matchmaking and Pia's peer-to-peer.
- 2026-11-13: signed in (with the launcher's sign-in that follows this change), Mario Kart 8 Deluxe logs in and reaches its
  online menu: the game-server session stays up, and Pia's NAT check gets its answers from both of Nextendo's
  responders (UDP, `MSG_DONTWAIT` as FreeBSD's 0x80).
- 2026-11-13: with the friends calls answered (`pn_friends.c`: `DeclareOpenOnlinePlaySession`, `AddPlayHistory`, ...;
  upstream's failures showed "An error has occurred" at character select), Mario Kart 8 Deluxe joins a Worldwide room and
  finishes a race against other players over Pia's peer-to-peer (about 750 KB each way). Mii heads draw nothing (the
  host's MiiModel stand-in, as offline).
- 2026-11-16: server certificates are verified (`pn_trust.c`, above). Checked on the PC against the live servers with the same code
  and Mbed TLS build: 14 of 14 cases as expected (Nextendo's account, `znc` and NAT-check hosts by its CA, Mario Kart's game server
  by its pinned key on both addresses; a wrong name, another self-signed key, an untrusted root and an expired certificate refused;
  Nextendo's CA and the pin refused off the redirect; github.com by the system's CAs). The AYN Thor's Android 13 store
  (`/system/etc/security/cacerts`, 125 certificates) parses whole.
- 2026-11-16, on the AYN Thor with Mario Kart 8 Deluxe 4.0.1 on Peanuts Native 0.1.3: three online runs (Turnip Gen8 V39 twice,
  the system driver once) each verify Nextendo's account server (`api-lp1.znc.srv.nintendo.net`) by its CA and the game server
  (`g2b309e01-lp1.s.n.srv.nintendo.net`) by its pinned key, log in, and join Worldwide rooms with 8 to 10 other players
  (0.5 to 1.6 MB of Pia traffic in). No certificate was refused. With Online play off (Turnip, 65 s of play at 60 fps) the log
  has no line of this folder's and no `[RED]` line that a run from before it lacks.
- 2026-11-16, on the AYN Thor with Animal Crossing: New Horizons 3.0.3 (Happy Home Paradise, Turnip Gen8 V39), on a copy of an
  island past its first day: it signs in, registers the island with its island services (`api.hac.lp1.acbaa.srv.nintendo.net`,
  `POST /api/v1/lands`, 200), logs in on its game server (`g2ee2e300-lp1.s.n.srv.nintendo.net`, the CA's `*.s.n.srv.nintendo.net`
  on 443 and 60007), passes Pia's NAT check, and hosts: Orville gives a Dodo Code. Five things stood in the way, each fixed for every
  game: pctl refused communication with others ("enable Communicate with Others in Parental Controls"); the SDK's libcurl gave
  the ssl connection a certificate buffer and an ALPN list, whose calls reached the SDK's own code and failed (2219-1035 before
  a byte was sent; `GetServerCertDetail` reads the certificate's size from the SDK's Connection object, which this handshake never
  fills, so it is answered here too); once online the game connects to `npns:u` itself and aborted on upstream's "not registered";
  the typed `addrinfo` above; and the island services' own self-signed key, pinned. Mario Kart 8 Deluxe 4.0.1 online again
  afterwards: the same sign-in, NAT check and races (5.7 MB of Pia traffic each way), and the same `[RED]` lines as before.
- Open (Animal Crossing): visiting another island is not tested (it needs another player). Nextendo has no push server, so
  best-friend messages and requests show only when the game reads its lists again. The network service account ID is the
  Nextendo PID; ACNHRecomp gives the account's `baasUserID` (`nsa` of `/api/me`), which friend lists match on. The SDK's libcurl
  calls a non-blocking `DoHandshake` in a loop without polling: about 57,000 calls (0.4 s) for one handshake to
  `api-lp1.znc.srv.nintendo.net`.
- 2026-12-08, Mario Kart 8 Deluxe 4.0.1 on the AYN Thor (Android 13) and a phone (Android 17), each with its own Nextendo account:
  Worldwide races, first the Thor alone, then both devices in one room. A race moved about 4.9 MB of Pia traffic each way. The quick
  menu's card says Connected in the online menus and Playing online in a room. Error 2618-0201 came twice, each time when the NAT
  check's UDP got only part of its answers or none (1280 bytes out and 320 in; 640 out and none in); the next try passed. One race
  ended with the game's communication error and no socket error on this side: the game closed its UDP socket itself.
- Open: a Poll that mixes the game's sockets with upstream's eventfds reports nothing for the eventfds; ssl calls on
  a connection after its Destroy fail (`cn_id`), which Mario Kart only does while tearing down.
- Open: friends in the game. `GetFriendList` answers an empty list, so Mario Kart 8 Deluxe's Friends menu shows nobody and rooms
  with friends don't work. It needs the launcher's Nextendo friends handed to the host, and the game's presence data
  (`UserPresence::SetAppField`) carried through Nextendo, which is not checked yet.
- Open, not tested on a device: Peanuts Local and Online in one start on two devices; standby and quitting in the middle of an online
  race. `onlinePlayers` takes `AddPlayHistory`'s first name as the other player's (switchbrew's order); the first device run listed
  nobody, and the log of the next one says per name whether it was kept or why not.
