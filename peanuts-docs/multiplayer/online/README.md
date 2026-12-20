# Peanuts Online: play a game's own online mode

Switched off for now: Nextendo has shut down its servers, so Peanuts Native 0.2.0 ships with the Nextendo provider switched off,
and the app shows none of what this page describes. The code stays.

Peanuts Online lets a game play its own online mode, the one that needs Nintendo's servers on a Switch, on
[Nextendo Network](https://nextendo.network). Nextendo is an independent community service: it is not part of Peanuts Native or
Nintendo, and its own rules and privacy policy apply there. In Mario Kart 8 Deluxe that is Online Play: worldwide and regional races
against everyone on Nextendo, whether they play on a console, a PC or another phone.

Every device runs the game itself. Peanuts gives the game what a console's system gives it online: the network, the account and
the secure connections to Nextendo's servers. The races themselves go between the players' devices, as on a Switch.

Labels in bold are the words the app shows. For a game's local wireless mode on the same Wi-Fi, see [Peanuts Local](../local/README.md).

## What you need

- A Nextendo account: make one on [nextendo.network](https://nextendo.network). Nextendo may ask for more before it lets an account
  play online, for example a confirmed e-mail address or a linked Discord account. Peanuts says which, and **Open nextendo.network**
  takes you there.
- The game at the version Nextendo plays it at: the base game and the update, built from your own dump. Nextendo keeps a signed list
  of the games and versions it serves, and Peanuts reads it. Mario Kart 8 Deluxe plays at 4.0.1.
- The game without mods and cheats. Turn them off for the game under **Mods & Cheats** before you play online.
- An internet connection. Wi-Fi is steadier than mobile data in a race.

## Which games

Peanuts Online is offered for a game when Nextendo's list has it and Peanuts knows the game's online play. The game page says
**Tested** for the games that were played this way, and **Not tested yet** for the others.

| Game | Version | State |
|---|---|---|
| Mario Kart 8 Deluxe | 4.0.1 | Tested: Worldwide races on an AYN Thor (Android 13) and a phone (Android 17), also both devices in one race |
| Animal Crossing: New Horizons | 3.0.3 | Tested: signs in and opens the island to visitors (a Dodo Code); visiting another island is not tested |

## Connect your Nextendo account

Every Peanuts user connects their own Nextendo account, so each player on a shared device plays as themselves.

1. Open Settings › Users and pick the user.
2. Under **Online account**, tap **Connect**. The first time on a device, Peanuts first says what goes where
   (**Online play with Nextendo**); read it and continue.
3. Nextendo's sign-in page opens in the browser. Sign in there and allow what it asks. Peanuts never asks for your password, and
   never sees it.
4. Peanuts comes back to the front by itself, says the user is connected and opens the account's page. If the browser page stays,
   tap **Back to Peanuts**.

A sign-in that does not finish changes nothing: **The sign-in didn't finish in the browser. Nothing changed.** A running sign-in
has **Cancel**. After you add a user, Peanuts asks once whether to connect the new user's account (**Later** connects nothing).

The account's page shows the **Nextendo name**, the **Friend code**, **Your flag in games** with **Change** (the flag Mario Kart 8
Deluxe shows beside your name; the phone's country unless you pick another) and the games of your library that play online.
**Disconnect** asks once, then removes the sign-in from the device and ends it at Nextendo too, unless another user on the device
plays with the same Nextendo account.

When Nextendo holds an account back from online play, the account stays connected. Its page shows a red **Held back by Nextendo**
and the way out, for example: **Nextendo needs a linked Discord account. Link it on nextendo.network.**
When a sign-in ran out, the user's row and the page say **Sign in again**.

## Friends and activity

The account's page has **Friends and activity**, from Nextendo:

- **Show friends what I play** is off until you turn it on. While it is on and a game plays online, your friends on Nextendo see which game.
  Turned off, Peanuts tells Nextendo at once that you stopped.
- **Friends** lists your friends on Nextendo. A **Favorite** has a star before its name and comes first; with several, the one you
  played with last comes first. The others follow by what they do (playing, online, offline), then by name.
  - **Friend requests** to you have Accept and Decline; yours that are open say **Waiting for an answer**.
  - **Add a friend** takes your friend's code, two letters and twelve digits like SW-1234-5678-9012, then **Send request**. Your own
    code is at the top of the page.
  - A friend's menu has **Make a favorite** (or **No longer a favorite**), **Remove friend** and **Block**. Every change asks first.
- **Play history** lists every game Nextendo saw the account play, newest first.

When you change **Your flag in games**, Peanuts asks whether your Nextendo profile shows it too: **Show on Nextendo**, or
**Not now** to keep the profile as it is.

A sign-in from before Peanuts showed friends and play history says **This needs one more sign-in**: sign in again and allow them
on Nextendo's page.

## On a game's page

The game's **Peanuts Online** tile and area say whether the game goes online, as whom, and if not, why and what to do:

- **Online play** switches it for this game. Off, the game stays offline.
- **Playing as** names the user and their Nextendo account. Who plays is chosen on Home, as always.
- **Game version** says which version Nextendo plays the game at and whether yours is the same. If not, the area says
  **Needs another version** and which one: import that update, then build the game again.
- **Friends playing now** shows your friends who play this game right now.
- Without an account the area says so and **Connect** signs that user in. **Build the game first** comes before a game's first
  build. **Online play needs the game without mods and cheats** names how many are on, with **Mods & Cheats** as the way out.

## Play online

Start the game with Play as always; there is nothing to choose before. In the game, open its online mode (in Mario Kart 8
Deluxe: "Online Play"). Peanuts Local works in the same start: the game decides by what you pick in it.

The quick menu's Players tab shows **Online with Nextendo**:

| Pill | Means |
|---|---|
| **Not connected yet** | Pick the game's online mode to connect. |
| **Connected** | The game reached Nextendo, for example in Mario Kart 8 Deluxe's online menus. |
| **Playing online** | The game plays online now, in a room or a race. |
| **No answer** | Nextendo didn't answer. Check the internet connection, then try again in the game. |

While the game plays online, **Playing with you** lists the players of your room, by the names they set in their game. While
the game is in its online menus, the tab shows the online part alone; while a Peanuts Local room has someone else in it, it shows
the local part alone.

If online play became possible only after the game started (you connected the account meanwhile), the card offers
**Restart online**. Progress since the last save is lost.

A long session keeps working: Peanuts renews the game's online pass in the background while the game runs.

## Who sees what

- Nextendo gets your Nextendo account, the game and its version, and your internet address.
- The other players in a match connect to your device directly, as on a Switch, and see your name and your internet address.
- Your friends on Nextendo see which game you play online while **Show friends what I play** is on.
- Your device keeps the sign-in encrypted, one per user, with a key that never leaves the device. A copy of the app's data does not
  open on another phone.
- Peanuts' logs, also the ones you share, never contain the Nextendo token, the account ID or the country.

## Known limits

- Nextendo's sign-in renewal can fail on Nextendo's side. On 2026-12-08, Nextendo's server stopped answering renewals for about
  half an hour, and afterwards refused the sign-ins that had waited. Peanuts then signs the account out on the device, and its row
  says **Sign in again**. Signing in again fixes it; nothing else is lost.
- The game's own friend list stays empty: Mario Kart 8 Deluxe's Friends menu shows nobody yet, also friends you have on Nextendo,
  so rooms with friends don't work there. Worldwide and Regional races do.
- Error 2618-0201 means the game's own network test got no answer from Nextendo. Try again; it went through on the next try in
  every case seen so far.
- A race can end with a communication error when a player's connection drops, as on a Switch.
- Mii heads draw nothing online, as offline.
- Not tested yet: Peanuts Local and Online in one start on two devices, standby and quitting in the middle of an online race, and
  visiting another island in Animal Crossing: New Horizons.

## How it is built

| Part | Where |
|---|---|
| The app: the Nextendo account, the start lines and the online parts of the game page and the quick menu | `android/app/src/main/java/dev/peanuts/online/` |
| The host's online layer for Nextendo: sockets, TLS, the account | [dm/peanuts/net/README.md](../../../dm/peanuts/net/README.md) |
| Rooms, room codes, the player list and the player ID that Online reuses | [Peanuts Local](../local/README.md), `android/app/src/main/java/dev/peanuts/local/` |
| The Co-op module: its files, protocol and tests | [dm/peanuts/coop/README.md](../../../dm/peanuts/coop/README.md) |
| The host's nn::ldn, nn::socket and nn::pctl hooks over it | `dm/host/hle_coop.c` |

Online rooms, a game's local wireless mode with other Peanuts players over the internet by a room code, are in progress. The
Co-op module's internet mode (`DM_COOP_INTERNET=1`: every link proves the host's room code and every frame and datagram carries a
tag, `coop_auth.c`; a relay, `DM_COOP_RELAY`) is compiled only in a build with `COOP_INTERNET_PLAY` defined. The APK plays on the
LAN only and logs that it ignores the switch ([dm/peanuts/coop/README.md](../../../dm/peanuts/coop/README.md), The protocol).

For how it works inside, see [dm/peanuts/net](../../../dm/peanuts/net/README.md) (the online host) and
[Play together](../PLAY-TOGETHER.md) (how Peanuts Local and Peanuts Online share a start).

---

Peanuts Online was designed and built by [davdxpx](https://github.com/davdxpx).
