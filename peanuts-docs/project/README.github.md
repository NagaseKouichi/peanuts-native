<h1 align="center">Peanuts Native</h1>

<p align="center">
  Nintendo Switch games running natively on Android dual-screen handhelds, with a live companion on the second screen.
</p>

<p align="center">
  <img alt="status" src="https://img.shields.io/badge/release-0.2.2.1-brightgreen">
  <img alt="license" src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue">
  <img alt="platform" src="https://img.shields.io/badge/platform-Android%2013%2B-green">
</p>

> [!NOTE]
> Peanuts Native is in development. The current release is on the [releases page](https://github.com/igawa6/peanuts-native/releases). It is not affiliated with Nintendo.

## Contents <!-- PEANUTS -->

[Supported games](#supported-games) | [Features](#features) | [What you need](#what-you-need) | [Getting started](#getting-started) | [Settings](#settings-worth-knowing) | [Companions](#companions) | [FAQ](#faq) | [Contributing](#contributing) | [Credits](#credits-and-license) <!-- PEANUTS -->

## What it is

Peanuts Native turns a dump of a Switch 1 game you own into an Android app on your phone. It is not an emulator. The
game's own ARM64 code is rewritten to run directly on the phone's CPU, its graphics are replayed on Vulkan, and its
shaders are translated on the device. Everything happens on the phone: you pick the game file, tap Build, and play.

On a dual-screen handheld such as the AYN Thor, the game plays on the top screen and the bottom screen shows a
companion for that game: a map, your party, items or quests, read live from the running game and touchable. Companions
use the same package format as [Eden Duo](https://github.com/igawa6/eden-duo), so every Eden Duo companion works here
too.

## Supported games

<!-- PEANUTS begin: the Supported games table, written by peanuts/scripts/games_catalog.py from peanuts/games.tsv, peanuts/release-titles.txt and the profiles. Edit peanuts/games.tsv, not this table -->

Peanuts Native 0.2.2.1 includes 197 games. The Companion column shows whether a game appears in the Eden Duo Companions catalog, and Brought by the community members who brought a game to Peanuts Native. Updates are shown as version numbers or numeric update IDs.

| Game | Title ID | Game update | Companion | Brought by |
|---|---|---|---|---|
| 13 Sentinels: Aegis Rim | `01003FC01670C000` | 1.10 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Advance Wars 1+2: Re-Boot Camp | `0100300012F2A000` | 1.0.0 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| AI: THE SOMNIUM FILES - nirvanA Initiative | `0100713016CCC000` | 1.0.2 | No |  |
| Animal Crossing: New Horizons | `01006F8002326000` | 3.0.3 | Yes |  |
| AO Tennis 2 | `010047000E9AA000` | 1.7.0 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| ASTLIBRA Revision | `0100F8D01A06E000` | 1.1.0 | No | <a href="https://github.com/ydorb-design"><img src="https://img.shields.io/badge/ydorb--design-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ydorb-design"></a> |
| Astral Chain | `01007300020FA000` | 1.0.1 | No |  |
| BALL x PIT | `010086A022444000` | 1.293, 1.308 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Batman: Arkham Asylum | `0100E870163CA000` | 1.0.0 | No | <a href="https://github.com/murizada1"><img src="https://img.shields.io/badge/murizada1-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="murizada1"></a> |
| Batman: Arkham Knight | `0100ACD0163D0000` | 1.0.5 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Battle Brothers | `0100C5000F294000` | 1.14.0 | No | <a href="https://github.com/marojiro"><img src="https://img.shields.io/badge/marojiro-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="marojiro"></a> |
| Bayonetta | `010076F0049A2000` | 1.1 | No |  |
| Bayonetta 2 | `01007960049A0000` | 1.2 | No |  |
| Bayonetta 3 | `01004A4010FEA000` | 1.2.0 | No |  |
| BioShock Infinite: The Complete Edition | `0100D560102C8000` | 1.0.1 | No |  |
| Bluey: The Videogame | `01008C2019598000` | 1.0.13 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Borderlands 3 Ultimate Edition | `01009970122E4000` | 1.0.3 | No |  |
| Broforce | `010060A00B53C000` | 1.1.3167 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Brotato | `01002EF01A316000` | 1.1.14.5a | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Burnout Paradise Remastered | `0100DBF01000A000` | 1.0.0 | No | <a href="https://github.com/murizada1"><img src="https://img.shields.io/badge/murizada1-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="murizada1"></a> |
| Captain Toad: Treasure Tracker | `01009BF0072D4000` | 1.4.2 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Captain Tsubasa 2: World Fighters | `01009720213B0000` | 1.0.6 | No |  |
| Captain Tsubasa: Rise of New Champions | `0100EAE010560000` | 1048576 | No |  |
| Castlevania: Belmont's Curse | `0100BA4026E94000` | 1.1.0 | Yes |  |
| Chained Echoes | `0100C510166F0000` | 1.41 | Yes |  |
| Crash Bandicoot 4: It's About Time | `010073401175E000` | 1.2 | No | <a href="https://github.com/aaron4567891-prog"><img src="https://img.shields.io/badge/aaron4567891--prog-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="aaron4567891-prog"></a> |
| Crash Bandicoot N. Sane Trilogy | `0100D1B006744000` | 1.0.0 | No | <a href="https://github.com/Sed-El"><img src="https://img.shields.io/badge/Sed--El-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Sed-El"></a> |
| Crash Team Racing Nitro-Fueled | `0100F9F00C696000` | 1.0.15 | Yes |  |
| CRISIS CORE –FINAL FANTASY VII– REUNION | `01004BC0166CC000` | 1.0.0 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Cult of the Lamb | `01002E7016C46000` | 1.5.28 | Yes | <a href="https://github.com/bryan-era24"><img src="https://img.shields.io/badge/bryan--era24-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="bryan-era24"></a> |
| DAVE THE DIVER | `010097F018538000` | 1.0.6.1267 | Yes |  |
| Dead Cells | `0100646009FBE000` | 1.25.0 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| DEAD OR ALIVE Xtreme 3 Scarlet | `01009CC00C97C000` | 1.0.6 | No | <a href="https://github.com/marojiro"><img src="https://img.shields.io/badge/marojiro-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="marojiro"></a> |
| Demon Slayer -Kimetsu no Yaiba- The Hinokami Chronicles 2 | `0100AD80208A8000` | 1.80 | No |  |
| Diablo III: Eternal Collection | `01001B300B9BE000` | 2.7.7.92380 | Yes |  |
| Digimon Story Time Stranger | `010062E01FE0C000` | 1.2.2 | Yes | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Dispatch | `01008BA02525A000` | 1.0.19657 | No | <a href="https://github.com/delusional-png"><img src="https://img.shields.io/badge/delusional--png-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="delusional-png"></a> |
| Donkey Kong Country Returns HD | `01009D901BC56000` | 1.1.0 | No | <a href="https://github.com/aaron4567891-prog"><img src="https://img.shields.io/badge/aaron4567891--prog-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="aaron4567891-prog"></a> |
| Donkey Kong Country: Tropical Freeze | `0100C1F0051B6000` | 1.0.2 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Doraemon Story of Seasons | `010073700E412000` | 1.1.0 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Doraemon Story of Seasons: Friends of the Great Kingdom | `01009B50139A8000` | 1.3.0 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Double Dragon Revive | `01006AE02236C000` | 1.0.0, N1.10 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| DRAGON BALL FIGHTERZ | `0100A250097F0000` | 1.0.0, 1.33 | No | <a href="https://github.com/dnyan007"><img src="https://img.shields.io/badge/dnyan007-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="dnyan007"></a> |
| DRAGON BALL Z: KAKAROT + A NEW POWER AWAKENS SET | `010051C0134F8000` | 1.70 | No |  |
| DRAGON BALL: Sparking! ZERO | `010035F022078000` | 1.0.0, 2.0.76 | Yes | <a href="https://github.com/dnyan007"><img src="https://img.shields.io/badge/dnyan007-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="dnyan007"></a> |
| DRAGON QUEST I & II HD-2D Remake | `0100D7C01F254000` | 1.0.2 | No | <a href="https://github.com/KylerN45"><img src="https://img.shields.io/badge/KylerN45-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="KylerN45"></a><br><a href="https://github.com/giftederic"><img src="https://img.shields.io/badge/giftederic-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="giftederic"></a> |
| DRAGON QUEST III HD-2D Remake | `01003E601E324000` | 1.1.2 | Yes |  |
| DRAGON QUEST VII Reimagined | `0100A9D01C446000` | 1.0.0, 1.1.0, 1.2.0 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| DRAGON QUEST XI S | `01006C300E9F0000` | 1.0.4 | No |  |
| DreadOut 2 | `010032B01C6F2000` | 0.7 | No | <a href="https://github.com/ridhanwara"><img src="https://img.shields.io/badge/ridhanwara-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ridhanwara"></a> |
| EA Sports FC 27 | `0100C49025D3E000` | 1.8d.6523, 1.8d.f570, 1.8f.2caf | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Europa | `0100C8E01DD16000` | 1.4.0 | No |  |
| FANTASIAN Neo Dimension | `01001BB01E8E2000` | 1.0.0, 1.0.2 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| FANTASY LIFE i: The Girl Who Steals Time | `0100755017EE0000` | 1.5.0, 2.2.0 | Yes | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| FINAL FANTASY (Pixel Remaster) | `01000EA014150000` | 1.2.0 | Yes | <a href="https://github.com/shamonj03"><img src="https://img.shields.io/badge/shamonj03-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="shamonj03"></a> |
| FINAL FANTASY RESONANCE | `0100606026F12000` | 1.0.1 | Yes |  |
| FINAL FANTASY RESONANCE (Asian release) | `0100B8A026F14000` | 1.0.1 | No | <a href="https://github.com/joonhyuk"><img src="https://img.shields.io/badge/joonhyuk-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="joonhyuk"></a> |
| FINAL FANTASY TACTICS - The Ivalice Chronicles | `010038B015560000` | 1.2.0, 1.4.0, 1.5.0 | No |  |
| FINAL FANTASY XII THE ZODIAC AGE | `0100EB100AB42000` | 1.1.0 | No | <a href="https://github.com/shamonj03"><img src="https://img.shields.io/badge/shamonj03-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="shamonj03"></a> |
| Fire Emblem Engage | `0100A6301214E000` | 2.0.0 | Yes |  |
| Fire Emblem: Three Houses | `010055D009F78000` | 1.2.0 | Yes |  |
| GrimGrimoire OnceMore | `0100189018E56000` | 1.0.0 | No | <a href="https://github.com/ydorb-design"><img src="https://img.shields.io/badge/ydorb--design-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ydorb-design"></a> |
| Hades | `0100535012974000` | 1.0.38233 | No |  |
| Hades II | `0100A00019DE0000` | 0.0.126424, 1.0.141667 | Yes |  |
| Hogwarts Legacy | `0100F7E00C70E000` | 1.0.5 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Hollow Knight | `0100633007D48000` | 1.5.12620 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Hollow Knight: Silksong | `010013C00E930000` | 1.0.30000, 1.0.30000b, 1.1.33182 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Hyrule Warriors: Age of Calamity | `01002B00111A2000` | 1.3.0, 1.4.1 | No |  |
| Iconoclasts | `0100BC60099FE000` | 1.15p | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| INAZUMA ELEVEN: Victory Road | `0100B36008F90000` | 7.0.0 | No |  |
| Inscryption | `010027F017B12000` | 1.41.2 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| INSIDE | `0100D2D009028000` | 1.0.0, 1.0.3 | No | <a href="https://github.com/trustworthytroi"><img src="https://img.shields.io/badge/trustworthytroi-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="trustworthytroi"></a> |
| Is This Seat Taken? | `0100B1F023E08000` | 1.0.1 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| K-Pop Rising - Dream to Shine | `0100C9302832C000` | 1.0.6962 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Katamari Damacy REROLL | `0100D7000C2C6000` | 1.2 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Kingdom Hearts Final Mix | `010090C022978001` | 1.0.0 | No |  |
| Kingdom Hearts II Final Mix | `010090C022978003` | 1.0.0 | No |  |
| Kirby and the Forgotten Land | `01004D300C5AE000` | 1.1.0 | Yes | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Kirby Star Allies | `01007E3006DDA000` | 4.0.0a | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Kirby's Return to Dream Land Deluxe | `01006B601380E000` | 1.0.0 | Yes | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| LEGO 2K Drive | `0100739018020000` | 1.17 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| LEGO CITY UNDERCOVER | `010085500130A000` | 1.0.3 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| LEGO MARVEL Super Heroes | `01006F600FFC8000` | 1.0.1 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Luigi's Mansion 3 | `0100DCA0064A6000` | 1.4.0 | No |  |
| Mario & Luigi: Brothership | `01006D0017F7A000` | 1.0.1 | Yes | <a href="https://github.com/aaron4567891-prog"><img src="https://img.shields.io/badge/aaron4567891--prog-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="aaron4567891-prog"></a> |
| Mario + Rabbids Kingdom Battle | `010067300059A000` | 1.9.589692 | No | <a href="https://github.com/jhuerta27"><img src="https://img.shields.io/badge/jhuerta27-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="jhuerta27"></a> |
| Mario Kart 8 Deluxe | `0100152000022000` | 4.0.0, 4.0.1 | Yes | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Mario Tennis Aces | `0100BDE00862A000` | 3.1.0 | No | <a href="https://github.com/virizar"><img src="https://img.shields.io/badge/virizar-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="virizar"></a> |
| Mario vs. Donkey Kong | `0100B99019412000` | 1.0.0, 1.0.1 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a><br><a href="https://github.com/Kyss007"><img src="https://img.shields.io/badge/Kyss007-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Kyss007"></a> |
| Master Detective Archives: RAIN CODE | `0100149019460000` | 1.4.0 | No |  |
| Mega Man 11 | `0100B0C0086B0000` | 1.0.1 | No |  |
| Mega Man Star Force Legacy Collection | `0100C99024EDE000` | 1.0.1 | No | <a href="https://github.com/ddagent"><img src="https://img.shields.io/badge/ddagent-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ddagent"></a> |
| Melatonin | `010012301932A000` | 231013_2 | No | <a href="https://github.com/pd-phuc"><img src="https://img.shields.io/badge/pd--phuc-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="pd-phuc"></a> |
| Metroid Dread | `010093801237C000` | 2.1.0 | Yes |  |
| Metroid Prime Remastered | `010012101468C000` | 1.0.0 | Yes | <a href="https://github.com/raptaml"><img src="https://img.shields.io/badge/raptaml-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="raptaml"></a> |
| Mighty Morphin Power Rangers: Rita's Rewind | `0100CAC01C2E4000` | 1.0.7 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Mina the Hollower | `0100DCD01F306000` | 1.0.0 | No |  |
| Minecraft Dungeons II | `0100A7C01B792000` | 1.1.3.0 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Monster Hunter Rise | `0100B04011742000` | 16.0.2 | No | <a href="https://github.com/bombastompa"><img src="https://img.shields.io/badge/bombastompa-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="bombastompa"></a><br><a href="https://github.com/stiben7"><img src="https://img.shields.io/badge/stiben7-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="stiben7"></a> |
| Monster Hunter Stories 2: Wings of Ruin | `0100E21011446000` | 1.5.2, 1.6.1 | No | <a href="https://github.com/Alliance-Sky"><img src="https://img.shields.io/badge/Alliance--Sky-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Alliance-Sky"></a> |
| Monster Sanctuary | `0100A0F00DA68000` | 2.1.0 | Yes |  |
| MotoGP 25 | `01006C7021024000` | 1.0.4 | No | <a href="https://github.com/ridhanwara"><img src="https://img.shields.io/badge/ridhanwara-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ridhanwara"></a> |
| My Time at Sandrock | `0100B63016916000` | 1.4.2.0 | Yes |  |
| NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS | `01005A20190A6000` | 1.70 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS (US release) | `0100D2D0190A4000` | 1.70 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| NBA 2K26 | `0100CBF022E18000` | 1.03, 1.10 | No |  |
| New Pokémon Snap | `0100F4300BF2C000` | v0 | No | <a href="https://github.com/ssv0225"><img src="https://img.shields.io/badge/ssv0225-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ssv0225"></a> |
| NieR:Automata The End of YoRHa Edition (Asian release) | `0100B8E016F76000` | 1.0.3 | No |  |
| No More Heroes 3 | `01007C600EB42000` | 1.1.1 | No |  |
| OCTOPATH TRAVELER | `010057D006492000` | 1.0.5 | No | <a href="https://github.com/Alliance-Sky"><img src="https://img.shields.io/badge/Alliance--Sky-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Alliance-Sky"></a> |
| OCTOPATH TRAVELER 0 | `01005270232F2000` | 1.0.5 | Yes |  |
| OCTOPATH TRAVELER II | `0100A3501946E000` | 1.1.1 | No | <a href="https://github.com/zelkibuilds"><img src="https://img.shields.io/badge/zelkibuilds-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zelkibuilds"></a> |
| Ōkami HD | `0100276009872000` | 1.0.0 | No | <a href="https://github.com/darth0n3"><img src="https://img.shields.io/badge/darth0n3-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="darth0n3"></a> |
| Once Upon a Katamari | `0100BDF0197C8000` | 2.0.2 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| One Piece Odyssey Deluxe Edition | `0100D9601A994000` | 1.0.0 | No |  |
| One Piece: Pirate Warriors 4 | `01008FE00E2F6000` | 1.0.0, 1.8.7 | No |  |
| Ori and the Blind Forest: Definitive Edition | `010061D00DB74000` | 1.0.2 | No | <a href="https://github.com/ltkien0105"><img src="https://img.shields.io/badge/ltkien0105-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="ltkien0105"></a> |
| Ori and the Will of the Wisps | `01008DD013200000` | 1.2.1 | No |  |
| Outer Wilds | `01003DC0144B6000` | 1.1.14, 1.1.15.1027 | No | <a href="https://github.com/murizada1"><img src="https://img.shields.io/badge/murizada1-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="murizada1"></a> |
| Paper Mario: The Thousand-Year Door | `0100ECD018EBE000` | 1.0.1 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Pepper Grinder | `0100B98019068000` | 1.0.4 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Persona 4 Golden | `010062B01525C000` | 1.0.2 | No | <a href="https://github.com/Alliance-Sky"><img src="https://img.shields.io/badge/Alliance--Sky-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Alliance-Sky"></a> |
| Persona 5 Royal | `01005CA01580E000` | 1.0.2 | Yes |  |
| PICROSS S | `0100BA0003EEA000` | 1.6.2 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S GENESIS & Master System edition | `010089701567A000` | 1.1.0 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S2 | `0100C9600A88E000` | 1.5.3 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S3 | `010079200D330000` | 1.5.3 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S4 | `0100C250115DC000` | 1.4.2 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S5 | `0100AC30133EC000` | 1.3.2 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S6 | `010025901432A000` | 1.3.0 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S7 | `01009B2016104000` | 1.2.0 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S8 | `01002CE017D26000` | 1.0.0 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| PICROSS S9 | `010021A0197BA000` | 1.0.0 | No | <a href="https://github.com/zeedif"><img src="https://img.shields.io/badge/zeedif-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zeedif"></a> |
| Pokémon Brilliant Diamond | `0100000011D90000` | 1.3.0 | Yes |  |
| Pokémon Legends: Arceus | `01001F5010DFA000` | 1.1.1 | Yes |  |
| Pokémon Legends: Z-A | `0100F43008C44000` | 2.0.2 | Yes |  |
| Pokémon Mystery Dungeon: Rescue Team DX | `01003D200BAA2000` | 1.0.0 | Yes | <a href="https://github.com/shamonj03"><img src="https://img.shields.io/badge/shamonj03-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="shamonj03"></a> |
| Pokémon Scarlet | `0100A3D008C5C000` | 4.0.0 | No |  |
| Pokémon Shield | `01008DB008C2C000` | 1.3.2 | Yes |  |
| Pokémon Shining Pearl | `010018E011D92000` | 1.3.0 | Yes |  |
| Pokémon Sword | `0100ABF008968000` | 1.3.2 | Yes |  |
| Pokémon Violet | `01008F6008C5E000` | 4.0.0 | No |  |
| Pokémon: Let's Go, Eevee! | `0100187003A36000` | 1.0.2 | No | <a href="https://github.com/fireworksordie"><img src="https://img.shields.io/badge/fireworksordie-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="fireworksordie"></a> |
| Pokémon: Let's Go, Pikachu! | `010003F003A34000` | 1.0.2 | No | <a href="https://github.com/fireworksordie"><img src="https://img.shields.io/badge/fireworksordie-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="fireworksordie"></a> |
| Professor Layton and the New World of Steam | `01007E301AA90000` | 1.0.1 | No |  |
| Red Dead Redemption | `01007820196A6000` | 1.0.7 | No |  |
| Resident Evil 4 | `010099A00BC1E000` | 131072 | Yes |  |
| Resident Evil 6 | `01002A000CD48000` | 2.0.0 | No | <a href="https://github.com/aldotms89"><img src="https://img.shields.io/badge/aldotms89-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="aldotms89"></a> |
| Rhythm Heaven Groove | `0100D9F01D474000` | 1.0.0 | No | <a href="https://github.com/Coolaaron88"><img src="https://img.shields.io/badge/Coolaaron88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Coolaaron88"></a> |
| Sea of Stars | `01008C0016544000` | 1.0.45861, 2.0.59001, 3.0.60151 | No | <a href="https://github.com/Alliance-Sky"><img src="https://img.shields.io/badge/Alliance--Sky-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Alliance-Sky"></a> |
| SHIN MEGAMI TENSEI V: Vengeance | `010069C01AB82000` | 1.0.3 | No |  |
| SONIC X SHADOW GENERATIONS | `01005EA01C0FC000` | 1.1.0 | No |  |
| SPY×ANYA: Operation Memories | `010089B01AB44000` | 1.0.1 | No | <a href="https://github.com/nomnomab"><img src="https://img.shields.io/badge/nomnomab-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="nomnomab"></a> |
| Star Ocean The Second Story R | `010065301A2E0000` | 1.1.0 | Yes |  |
| STEINS;GATE RE:BOOT | `01008BC024FDE000` | 1.0.3, 1.0.4 | No | <a href="https://github.com/skyhong2002"><img src="https://img.shields.io/badge/skyhong2002-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="skyhong2002"></a> |
| Steven Universe: Save the Light | `010008C00B2F2000` | 1.0.2 | No | <a href="https://github.com/JosiahHumphrey"><img src="https://img.shields.io/badge/JosiahHumphrey-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="JosiahHumphrey"></a> |
| Steven Universe: Unleash the Light | `0100599012F08000` | 4.0.2 | No | <a href="https://github.com/JosiahHumphrey"><img src="https://img.shields.io/badge/JosiahHumphrey-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="JosiahHumphrey"></a> |
| Story of Seasons: A Wonderful Life | `010076801929A000` | 1.0.2 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Story of Seasons: Friends of Mineral Town | `0100ED400EEC2000` | 1.0.5 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| STORY OF SEASONS: Grand Bazaar | `0100DAE01E4C8000` | v655360 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Stray | `010075101EF84000` | 1.0.0 | No | <a href="https://github.com/dnyan007"><img src="https://img.shields.io/badge/dnyan007-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="dnyan007"></a> |
| Super Mario 3D World + Bowser's Fury | `010028600EBDA000` | 1.2.2 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Super Mario Bros. Wonder | `010015100B514000` | 1.2.0, 1.2.1 | Yes |  |
| Super Mario Odyssey | `0100000000010000` | 1.3.0, 1.4.1 | Yes |  |
| Super Mario RPG | `0100BC0018138000` | 1.0.1 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| Super Smash Bros. Ultimate | `01006A800016E000` | 13.0.5 | No | <a href="https://github.com/bryan-era24"><img src="https://img.shields.io/badge/bryan--era24-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="bryan-era24"></a> |
| Tales of Eternia Remastered | `010006E0230AC000` | 2.1.0 | No |  |
| Tetris Effect: Connected | `0100DE501433A000` | 2.0.2.2 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| The Binding of Isaac: Afterbirth+ | `010021C000B6A000` | 1.7.9b | Yes |  |
| THE HOUSE OF THE DEAD 2: Remake | `01007A3024D10000` | 1.0.0, 1.0.2 | No | <a href="https://github.com/Sed-El"><img src="https://img.shields.io/badge/Sed--El-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Sed-El"></a> |
| THE HOUSE OF THE DEAD: Remake | `010088401495E000` | 1.0.0, 1.1.0 | No | <a href="https://github.com/Sed-El"><img src="https://img.shields.io/badge/Sed--El-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Sed-El"></a> |
| The Hundred Line -Last Defense Academy- | `010093C0215B4000` | 1.2.1 | No | <a href="https://github.com/buinghia98"><img src="https://img.shields.io/badge/buinghia98-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="buinghia98"></a> |
| The Legend of Heroes: Trails beyond the Horizon | `01007B102141A000` | 1.0.6 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| The Legend of Heroes: Trails through Daybreak II | `0100F6701FED4000` | 1.0.0 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| The Legend of Zelda: Breath of the Wild | `01007EF00011E000` | 1.6.0, 1.9.0 | Yes |  |
| The Legend of Zelda: Echoes of Wisdom | `01008CF01BAAC000` | 1.1.0 | Yes |  |
| The Legend of Zelda: Link's Awakening | `01006BB00C6F0000` | 1.1.0 | Yes |  |
| The Legend of Zelda: Skyward Sword HD | `01002DA013484000` | 1.0.1 | Yes |  |
| The Legend of Zelda: Tears of the Kingdom | `0100F2C0115B6000` | 1.4.3 | Yes |  |
| The Witcher 3: Wild Hunt — Complete Edition | `01003D100E9C6000` | 4.04b | No |  |
| Tiebreak: Official Game of the ATP and WTA | `010008301AA96000` | 1.5.0 | No |  |
| Tomodachi Life: Living the Dream | `010051F0207B2000` | 1.0.4 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a><br><a href="https://github.com/davdxpx"><img src="https://img.shields.io/badge/davdxpx-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="davdxpx"></a> |
| Trails in the Sky 1st Chapter | `01002C9022770000` | 1.0.7, 1.0.8 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Trails in the Sky 2nd Chapter | `01007A2027548000` | 1.0.3 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| TRIANGLE STRATEGY | `0100CC80140F8000` | 1.1.1 | No | <a href="https://github.com/zelkibuilds"><img src="https://img.shields.io/badge/zelkibuilds-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="zelkibuilds"></a> |
| TUNIC | `0100DA801624E000` | 1.0.3 | No | <a href="https://github.com/rossmessing"><img src="https://img.shields.io/badge/rossmessing-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="rossmessing"></a> |
| Unicorn Overlord | `010069401ADB8000` | 1.05 | No |  |
| Untitled Goose Game | `010082400BCC6000` | 458752 | No | <a href="https://github.com/Alliance-Sky"><img src="https://img.shields.io/badge/Alliance--Sky-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Alliance-Sky"></a> |
| Viewfinder | `0100F9D023176000` | 1.0.0 | No | <a href="https://github.com/dnyan007"><img src="https://img.shields.io/badge/dnyan007-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="dnyan007"></a> |
| WarioWare: Get It Together! | `0100563010E0C000` | 1.0.0 | No | <a href="https://github.com/intermission88"><img src="https://img.shields.io/badge/intermission88-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="intermission88"></a> |
| We Love Katamari REROLL + Royal Reverie | `010089D018D18000` | 1.0.2, 1.0.3 | No | <a href="https://github.com/Filip722"><img src="https://img.shields.io/badge/Filip722-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="Filip722"></a> |
| Xenoblade Chronicles 2 | `0100E95004038000` | 2.1.0 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Xenoblade Chronicles 3 | `010074F013262000` | 2.2.1 | Yes | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Xenoblade Chronicles X: Definitive Edition | `0100453019AA8000` | 1.0.2 | Yes |  |
| Xenoblade Chronicles: Definitive Edition | `0100FF500E34A000` | 1.1.2 | No | <a href="https://github.com/tapionallanaire"><img src="https://img.shields.io/badge/tapionallanaire-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="tapionallanaire"></a> |
| Yoru, Tomosu | `0100C2901153C000` | Base game (v0) | Yes |  |
| Yoshi's Crafted World | `01006000040C2000` | 1.0.1 | No | <a href="https://github.com/999sian"><img src="https://img.shields.io/badge/999sian-181717?style=flat-square&logo=github&logoColor=white" style="vertical-align: middle;" alt="999sian"></a> |

<!-- PEANUTS end: the Supported games table -->

0.2.2.1 was checked on an AYN Thor (Adreno 740): a build from scratch of DAVE THE DIVER, the game 0.2.2 stopped at "Making shaders for this phone", made its shaders and finished. 0.2.2 was checked there before: the update from 0.2.1 kept every build kit and the games' history, and Super Mario Odyssey and Mario Kart 8 Deluxe were played at 60 fps along their whole test route.

## Features <!-- PEANUTS -->

What Peanuts Native has beyond running a game, and who made it. Everyone's work is under [Credits](#credits-and-license). <!-- PEANUTS: the features table -->

<details> <!-- PEANUTS: folded -->
<summary><b>All features and who made them</b></summary>

<!-- PEANUTS begin: the features, written by peanuts/scripts/credits.py from peanuts/contributors.tsv. Edit that file, not this part -->

| Feature | What it is | Made by | Pull requests |
|---|---|---|---|
| .pchtxt patches | Applied as they are, no PC and no IPS, and Ryujinx zips install as they are packed. | [davdxpx](https://github.com/davdxpx) | #1092 |
| A mod's own shaders | Models and effects a mod brings draw completely, its shaders are translated once. | [davdxpx](https://github.com/davdxpx) | #1147 |
| amiibo | A stand of the host's own with no keys, the amiibo area of a game's page with import, and the card, tab and show while a game looks for one. | [davdxpx](https://github.com/davdxpx) | #711 to #713, #1329 |
| App updates | A page with the whole notes, a download that goes on where it stopped, every failure in words, and a Changelog in Settings. Hotfix versions and a Beta channel: the update page marks a beta, and the switch works at once. | [davdxpx](https://github.com/davdxpx) | #1344, #1345, #1481, #1502 |
| Build from the game page | Base, update and DLC as cards, the Builds page that follows every build, a percent that follows the time, Only while charging and Overnight. | [davdxpx](https://github.com/davdxpx) | #1037, #1039, #1131 |
| Build kit versions | Every game's build kit says what each of its versions brought and who made it. | [davdxpx](https://github.com/davdxpx) | #1347 |
| Build kits | Each game's tables as a signed kit with no code in it, fetched only once the player allows it, for an app of 35 MB instead of 86. From 0.2.0 each app line reads its own kits release, each kit names the oldest app that reads it, and an unsigned kit brings no code. | [davdxpx](https://github.com/davdxpx) | #1104, #1140, #1228, #1261, #1845, #2097, #2063 |
| Build queue | Games build one after the other while you are away, wait for heat, battery and play, and a game that crashes, hangs or fills the storage never holds the next one. | [davdxpx](https://github.com/davdxpx) | #448, #555, #813 |
| Building from .nsz and .xcz | Compressed files in the app and in the desktop builder, rebuilt below the reader. | [davdxpx](https://github.com/davdxpx) | #186 |
| Cheats after a game update | A cheat file keeps working on a newer version of the game: each place is found again by the code around it and checked before a cheat writes there. | [davdxpx](https://github.com/davdxpx) | #677 |
| Cheats for every game | Code cheats on Android, live status and reload, import of zip, txt and folders in every common layout, the Mods & Cheats page, the in-game tab and number fields. | [davdxpx](https://github.com/davdxpx) | #436 to #441 |
| Code mods with hooks | exlaunch modules start, their hooks work and the Mods card says so (Pokémon Compass), and Cobalt for Fire Emblem Engage gets an SD card and its plugins. | [davdxpx](https://github.com/davdxpx) | #1101, #1133, #1497 |
| Companion versions | A page for each version with its notes as text, and a companion screen without system bars or a frozen Back. | [davdxpx](https://github.com/davdxpx) | #104, #191 |
| Companions on every device | From the in-game menu, beside the game with a controller, on a TV, and Settings, Screens that fits the device. | [davdxpx](https://github.com/davdxpx) | #1134, #1146, #1200 |
| Controllers | Each controller drawn as it really looks and live, every controller in one place with Test every button, and a Players window: the handheld is player 1, and a friend joins with L and R. | [davdxpx](https://github.com/davdxpx) | #2015, #2043, #2044 |
| Crash-safe saves | A save is written in place with a recovery journal, and only changed files are copied. | [vhoxha08](https://github.com/vhoxha08) | #732, #733 |
| CTGP Deluxe in Mario Kart 8 Deluxe | Converts the original download on the device: all 64 tracks, 16 extra cups beside the game's own, title screen, speedometer, second music, song titles, records and trophies of their own. Add again and a picked atmosphere folder never make a second copy. | [davdxpx](https://github.com/davdxpx) | #1135, #1256, #1489, #1493 |
| DLC mods and the order of mods | A mod for a DLC changes that DLC, and you choose which mod wins. | [davdxpx](https://github.com/davdxpx) | #1091, #1253 |
| EGL and OpenGL ES | Forwarded on Android and shared with NVN, for STORM CONNECTIONS. | [tapionallanaire](https://github.com/tapionallanaire) | #843, #844, #847, #850, #853 |
| Faster shader split and rewrite | Yaz0 in C (Mario Kart 8 Deluxe's split from 8:09 to 16 s on the phone), the walk of a .nup by its nodes, and the code rewrite on the fast cores. | [davdxpx](https://github.com/davdxpx) | #150 |
| First-run setup | One question at a time, and the peanut cracks open as you go. After an update Set up works and built games stay, and a phone whose folder picker shows nothing has a way past. | [davdxpx](https://github.com/davdxpx) | #698, #1464, #1504 |
| From the big app to the small one | Built games keep playing without a kit and without internet, and the first build asks in plain words. | [davdxpx](https://github.com/davdxpx) | #1346 |
| Frontends | The Frontend folder for Cocoon and others, and covers and banners from ES-DE and Cocoon. | [davdxpx](https://github.com/davdxpx) | #681, #1137 |
| Game page | The game at the left and its areas at the right, the same on phones, explained on the second screen, opened with a quick Y, with the shader update as one quiet line. | [davdxpx](https://github.com/davdxpx) | #445 to #447, #704, #840 |
| Get mods | The mods tried in Peanuts Native, from their makers' own sites, in a game's Mods tab. | [davdxpx](https://github.com/davdxpx) | #2099 |
| GPU driver page | Picking and adding a driver, and Mali phones pointed to a PanVK build that can run games. | [davdxpx](https://github.com/davdxpx) | #106, #296 |
| Guest Vulkan | The presentation path for games that bring their own Vulkan renderer. | [tapionallanaire](https://github.com/tapionallanaire) | #996 |
| Home | Five views, the phone dock, filter tabs only where there are games, Continue and New, the jump by letter, the tablet split, the pad's own buttons, and long libraries that stay quick. | [davdxpx](https://github.com/davdxpx) | #897, #1115 |
| Import pack | A pack made on a computer or another phone, before the first build. | [davdxpx](https://github.com/davdxpx) | #260, #404 |
| In-game menus | The game menu for the session, the quick menu with its tabs, two menus, one menu or the bottom screen, and a quick menu button of your own. | [davdxpx](https://github.com/davdxpx) | #678 to #680 |
| Incremental builds | Each stage of a phone build keeps what an earlier build made, by its exact inputs, checks a sample byte for byte and makes again only what changed, with a full check later while the phone charges. An Import again of Animal Crossing: New Horizons went from 7 min 31 s to 1 min 2 s on an AYN Thor. | [davdxpx](https://github.com/davdxpx) | #150 |
| Issue forms and the game catalog | Seven forms and the Supported games table from one source, kept up to date by themselves. | [davdxpx](https://github.com/davdxpx) | #175 |
| Load NSP and XCI directly | Uncompressed files build and play in place, without a second copy. | [tapionallanaire](https://github.com/tapionallanaire) | #1183 |
| Menu sounds | A soft tone for each step, choice and Play, with one switch shared with the in-game menus. | [davdxpx](https://github.com/davdxpx) | #1019 |
| Mod kits | A ported mod's conversion as a signed kit with versions, What's new, Update and Go back, CTGP Deluxe first. | [davdxpx](https://github.com/davdxpx) | #1343 |
| On-screen controller | Every button, stick and the D-pad on its own: drag it, size it from 0.5x to 4x, hide it or reset it, with touches that feel right between buttons and on the D-pad. A settings page with a live preview, a layout for each game, colours and a flat, bold look, sticks that sit under your thumb or turn the camera with a swipe, controls that hide while a controller is in use, Home, Capture and buttons that press several at once, a game's own settings, and layouts shared as .pnc files or brought over from RetroArch. | [davdxpx](https://github.com/davdxpx) | #2302, #2303, #2309, #2419 to #2423, #2426, #2427 |
| Online play in the host | Mario Kart 8 Deluxe signs in, matches and finishes races on Nextendo Network, Animal Crossing: New Horizons signs in and hosts, each host's certificate pinned, and network waits that never hold the game's core. The Nextendo provider is switched off for now, since Nextendo has shut down its servers, and its code stays. | [elliott-groves](https://github.com/elliott-groves) | #2267 |
| Peanuts Local | Local wireless play on the same Wi-Fi: the co-op module, the host's side, player IDs, rooms to host and join, the Players tab with Remove, and the guide. Big packets go over the room's own link, and every player runs on the host's clock, so phones with different screens stay in step. Just press Play, then make or join a room in the game, for every game Home shows. | [davdxpx](https://github.com/davdxpx) | #1221 to #1226, #1483, #1505, #1663, #2173 |
| Peanuts Online | Online play on Nextendo Network with each user's own account. The game page and the quick menu's Online card say whether and as whom a game plays online, and your Nextendo friends, play history and what friends see are in the app. Mario Kart 8 Deluxe is the first game. The Nextendo provider is switched off for now, since Nextendo has shut down its servers, and its code stays. | [davdxpx](https://github.com/davdxpx) | #2267, #2269 to #2276 |
| Play beside other apps' sound | Music or a video goes on while a game runs. | [beep124214eaw](https://github.com/beep124214eaw) | #819 |
| Pop-ups | Short messages that slide in over the game and go on their own, with a second line, ones that stay until you act, and the app's look. Every dialog has the same clean spacing and edges. | [davdxpx](https://github.com/davdxpx) | #1139, #1868, #2432, #2433 |
| Save cheats as a ZIP | The cheats you added leave the app again, byte for byte, in the folders a Switch with Atmosphère reads. | [davdxpx](https://github.com/davdxpx) | #1330 |
| Saves folder | One folder for every game's save, which sync apps and save editors can reach. | [aaron4567891-prog](https://github.com/aaron4567891-prog) | #1770 |
| Saves for each user | The Saves tab and Settings work on the save of the user you pick, and a save can be copied to another user. | [davdxpx](https://github.com/davdxpx) | #432, #442 |
| Settings | Ten sections, one search, the bottom screen that explains each row, About with Peanuts cracked, and an icon of its own for every row and folder. On a phone every section is on one screen with what it is set to. | [davdxpx](https://github.com/davdxpx) | #312, #315, #405, #827, #1118, #2359 |
| Several game folders | Games, updates and DLC from the phone and the SD card in one library. | [davdxpx](https://github.com/davdxpx) | #696, #1024 |
| Shader updates | After an app update, a game with a shader delta prepares only the shaders that changed: Tomodachi Life kept 14,271 of its 14,469 on an AYN Thor. | [davdxpx](https://github.com/davdxpx) | #1812, #2072 |
| Share build log | One zip with everything a build left. | [davdxpx](https://github.com/davdxpx) | #139 |
| Smooth Experience | Games start with their cover instead of logs and notices, and tester messages only in Developer view. | [davdxpx](https://github.com/davdxpx) | #852 |
| Sort on Home | By last played, name, recently added and play time. | [intermission88](https://github.com/intermission88) | #557 |
| Stats on the bottom screen | Play time, the stats page, its console mode and frame rate cap, its new look, frame generation's pill and a pause button. It follows the app's theme. | [intermission88](https://github.com/intermission88) | #282, #289, #523, #955 to #957, #1410, #1789, #1853, #2457 |
| Swap screens | The game on the other display and the companion on the built-in one, also after Recents. | [davdxpx](https://github.com/davdxpx) | #136 |
| The builder for PC, Mac and Linux | With packs on every thread on Windows, and Oodle and Unreal shaders on macOS and Apple Silicon. | [intermission88](https://github.com/intermission88) | #13, #70, #72, #328, #481, #889 |
| The cover lifts into the game | It grows out of Home into the start screen. | [davdxpx](https://github.com/davdxpx) | #1099 |
| The CRT filter | Scanlines, CRT and Curved CRT, live from the in-game menu. | [danielcamilo1](https://github.com/danielcamilo1) | #397 |
| The launcher on the second screen | The focused game, its build or the logo on the bottom screen, with motion, a start page and the pad's buttons. | [davdxpx](https://github.com/davdxpx) | #94 |
| The overlay | A live frame-time graph, 1% low and chip temperature. | [intermission88](https://github.com/intermission88) |  |
| The overlay's pill | And an overlay that hides while the stats page shows, the in-game menu's look, its settings on one row each, and the table in the same look. | [intermission88](https://github.com/intermission88) | #516, #538, #1201, #1419, #1658 |
| Themes and pictures | Ten themes beside Classic over both screens, and a cover and banner of your own for every game. Themes can redesign almost every part of the app, with a Glass switch and the Lens look, and the bottom screen's start frame and stats follow the theme. | [davdxpx](https://github.com/davdxpx) | #1095, #1107, #1938, #2324, #2457 |
| TV and monitors | A TV is never taken for the second screen, Play on the TV is a choice, and the AYN Odin 2's hidden screen is not used. | [davdxpx](https://github.com/davdxpx) | #407, #1217, #1342 |
| Update found | A newer update or DLC beside a built game says so on its cover, and one tap builds it in. | [davdxpx](https://github.com/davdxpx) | #150 |
| Users and Miis | Users with pictures, Miis drawn from your own firmware, an editor, import from other emulators, and the question Who's playing? at the start. Built for one screen and a controller, and a Mii editor with no dead ends. | [davdxpx](https://github.com/davdxpx) | #321, #400, #1809, #1903 |
| Xenoblade Chronicles | Definitive Edition, 2 and 3 on Android. Xenoblade Chronicles 2 and Definitive Edition at 60 fps. | [tapionallanaire](https://github.com/tapionallanaire) | #639 to #642, #645, #1538, #1539 |

<!-- PEANUTS end: the features -->

</details> <!-- PEANUTS: folded -->

## What you need

- An Android phone or handheld. A dual-screen Android handheld is recommended: the companion runs on its second
  screen. Peanuts Native is developed and tested on the AYN Thor. On a single-screen phone the game runs too, without
  the companion.
- Android 13 or later, a Snapdragon GPU with Vulkan 1.3, and 12 GB of RAM recommended (less is fine
  when the game runs fine on your phone). A Turnip Vulkan driver is
  recommended; the app can download one.
- Free storage for the game and its build. Plan for the size of the game plus a few GB.
- Your own `prod.keys`, your own firmware dump (a folder or a `.zip`) and your own game dump (NSP, XCI, either compressed
  as NSZ or XCZ, or a dump folder), with its update.

## Your keys and games

Peanuts Native only runs games you dumped from your own console, with keys from that console. It contains no Nintendo
code, firmware or keys, never downloads any, and does not link to places that offer them. Nobody from this project
will ever ask you for money, keys or game files.

## Getting started

1. Install the APK and allow All files access when asked.
2. On the first screen, add your **Keys** (`prod.keys`), pick your **Game folder**, and add your **Firmware**. Both
   keys and firmware are needed before the first build. A build folder is optional (Settings, Library, **Build
   folder**): pick one, on the phone or the microSD card, to keep every build there, organized by title ID.
3. Open a game from the library and tap **Build**. The app imports the game, rewrites its code, translates its
   shaders and installs its companion. Most games take 5 to 40 minutes on the Thor.
4. Tap the game to play. The companion starts on the bottom screen.

Hold a game's cover to open its own page: picture and speed settings, mods, the companion, saves and storage.
After an app update, rebuilding every game is strongly recommended: hold the cover, open **Storage**, tap
**Build again**, then **Rebuild**.

## Settings worth knowing

- **Console mode**: Docked or Handheld, for all games in Settings and per game on its page. It can also be changed
  while the game runs, from the in-game panel.
- **Resolution scale** (first version): 0.5x to 2x of the size the game draws at. Not every effect follows it.
- **Mods & Cheats**: hold the cover, then **Mods & Cheats**. Add cheats or mods from a file, zip or folder; each one
  has its own switch, also in the in-game panel's **Mods** tab. A mod that changes the game's code gets its own build,
  and **Play** waits for it, so a modded save never opens without its mod.
- **Saves**: back up, restore, import and **Delete save data** on the game's **Saves** tab.

A game can also be built on a computer and pushed to the device: see [BUILDER.md](../development/BUILDER.md). The builder is tested
on macOS and Linux.

## Companions

Open Settings, then Screens, then Dual-screen companions, to see every companion and every release of it. You can install, update, remove or
roll back to an earlier release, and each download is checked against its published checksum before it is used. A
game without a companion shows its live stats on the bottom screen, or its cover, or leaves the screen to Android
(Settings, Screens, **Games without a companion**). Companion screens give haptic feedback when you
tap them.

The companions themselves are published in
[eden-duo-companions](https://github.com/igawa6/eden-duo-companions), with screenshots and what each one shows.

## FAQ

**Is this piracy?** No. It runs only a dump of a game you own, made from your own console, and ships no game code,
firmware or keys.

**My game update is different from the table. Will it work?** The game's page tells you. Some games support more than
one update; others need the exact one listed. For an unsupported update the app asks before building, and the result
may not start.

**Can I share my built game or its shaders?** No. Both are made from your own game's files. Share nothing derived
from a game, and point other players to their own dump instead.

**Does the companion slow the game down?** Very little. The games above hold their frame rate with the companion
running.

More questions and troubleshooting: [Questions and answers](../players/faq/README.md).

## Contributing

See [CONTRIBUTING.md](../../CONTRIBUTING.md) for adding a game, fixing a bug and testing on a device. Run
`sh peanuts/scripts/install-hooks.sh` once after cloning.

## Credits and license

Peanuts Native is based on [Banana Native](https://git.eden-emu.dev/moceure/BananaNative) by moceure, built on
[nxnative](https://github.com/seedds/nxnative) by seedds (MIT). The companion runtime and package format come from
[Eden Duo](https://github.com/igawa6/eden-duo).

Some fixes are adapted from [nx2android](https://github.com/shirai91/nx2android) (MIT). Cheat files use the `.mncf` format
library of [Mistel](https://github.com/davdxpx/mistel) by davdxpx and the Mistel contributors (MIT). Miis are drawn with
[vee](https://github.com/j0lol/vee) and [bcdec](https://github.com/iOrange/bcdec) (both MIT). Animal Crossing: New
Horizons' 60 fps choice uses [ACNH 60 FPS + SpeedFix](https://github.com/tmouh/acnh-60fps) v1.4.5 by tmouh
(CC BY-NC 4.0). Frame generation is ported from Eden and lsfg-vk.

### Contributors <!-- PEANUTS -->

Everyone who brought code, games and tools to Peanuts Native, with what they made. The pull requests are named for the larger contributions. Thank you all. <!-- PEANUTS: the credits by person -->

<!-- PEANUTS begin: the contributors, written by peanuts/scripts/credits.py from peanuts/contributors.tsv. Edit that file, not this part -->

#### [@intermission88](https://github.com/intermission88) | Core team & community manager

- **Brought to Peanuts Native:** 13 Sentinels: Aegis Rim, Advance Wars 1+2: Re-Boot Camp, AO Tennis 2, Captain Toad: Treasure Tracker, Digimon Story Time Stranger, EA Sports FC 27, Kirby and the Forgotten Land, Kirby Star Allies, Kirby's Return to Dream Land Deluxe, LEGO 2K Drive, LEGO CITY UNDERCOVER, LEGO MARVEL Super Heroes, Mario Kart 8 Deluxe, Minecraft Dungeons II, STORY OF SEASONS: Grand Bazaar, Super Mario 3D World + Bowser's Fury, Super Mario RPG, Tetris Effect: Connected, Tomodachi Life: Living the Dream, WarioWare: Get It Together!
- **The builder for PC, Mac and Linux:** With packs on every thread on Windows, and Oodle and Unreal shaders on macOS and Apple Silicon. (#13, #70, #72, #328, #481, #889)
- **Stats on the bottom screen:** Play time, the stats page, its console mode and frame rate cap, its new look, frame generation's pill and a pause button. It follows the app's theme. (#282, #289, #523, #955 to #957, #1410, #1789, #1853, #2457)
- **The overlay's pill:** And an overlay that hides while the stats page shows, the in-game menu's look, its settings on one row each, and the table in the same look. (#516, #538, #1201, #1419, #1658)
- **Sort on Home:** By last played, name, recently added and play time. (#557)
- **Graphics:** The CRT filter's Dot matrix and LCD3x looks, and the filter on the bottom screen's companion too. (#1543, #1548)
- **Project:** The guide for adding a game (`peanuts-docs/development/NEW-GAME.md`). (#34)
- **Graphics:** Multisample resolves into a smaller texture, Resolution scale for integer targets, images viewed in the format the shader declares, and movie colours by the stream. (#629, #734, #962, #1094)
- **Speed:** Kirby and the Forgotten Land's frame limits on its own clock, caps for games that pace by whole refreshes, and a lock that can spin before it sleeps. (#624, #963, #992)
- **Games:** LEGO MARVEL Super Heroes' streets, EA SPORTS FC 27's second controller, names in STORY OF SEASONS: Grand Bazaar, small Unreal heap blocks, and the release notes popup on Android 13. (#35, #551, #729)
- **Tools:** The on-device packer keeps ptcl shaders, the Unreal shader step on exFAT drives, the NVN sampler builder's getters, and a title's icon beside its .nup. (#37, #38, #71, #268)
- **The overlay:** A live frame-time graph, 1% low and chip temperature.
- **Games:** Kirby's frame stalls through texture placement, Mario Kart 8 Deluxe packs with update 4.0.1, Tomodachi Life on the AYN Thor, Digimon Story Time Stranger's errors and Tetris Effect's launch crash. (#40, #86, #114)
- **Games:** EA SPORTS FC 27's black pictures and its update at 60 fps, Frostbite games no longer held at 30 Hz, Minecraft Dungeons II's GPU hang at the boat, and AO Tennis 2's white crowd. (#2402, #2447, #2448, #2451, #2466)
- **Graphics:** Kirby and the Forgotten Land's trees and star door frames: a vertex input no attribute feeds reads (0, 0, 0, 1). (#1702)

#### [@davdxpx](https://github.com/davdxpx) | Co-maintainer & release manager

- **Brought to Peanuts Native:** Tomodachi Life: Living the Dream
- **Peanuts Local:** Local wireless play on the same Wi-Fi: the co-op module, the host's side, player IDs, rooms to host and join, the Players tab with Remove, and the guide. Big packets go over the room's own link, and every player runs on the host's clock, so phones with different screens stay in step. Just press Play, then make or join a room in the game, for every game Home shows. (#1221 to #1226, #1483, #1505, #1663, #2173)
- **Peanuts Online:** Online play on Nextendo Network with each user's own account. The game page and the quick menu's Online card say whether and as whom a game plays online, and your Nextendo friends, play history and what friends see are in the app. Mario Kart 8 Deluxe is the first game. The Nextendo provider is switched off for now, since Nextendo has shut down its servers, and its code stays. (#2267, #2269 to #2276)
- **Controllers:** Each controller drawn as it really looks and live, every controller in one place with Test every button, and a Players window: the handheld is player 1, and a friend joins with L and R. (#2015, #2043, #2044)
- **CTGP Deluxe in Mario Kart 8 Deluxe:** Converts the original download on the device: all 64 tracks, 16 extra cups beside the game's own, title screen, speedometer, second music, song titles, records and trophies of their own. Add again and a picked atmosphere folder never make a second copy. (#1135, #1256, #1489, #1493)
- **amiibo:** A stand of the host's own with no keys, the amiibo area of a game's page with import, and the card, tab and show while a game looks for one. (#711 to #713, #1329)
- **Home:** Five views, the phone dock, filter tabs only where there are games, Continue and New, the jump by letter, the tablet split, the pad's own buttons, and long libraries that stay quick. (#897, #1115)
- **Themes and pictures:** Ten themes beside Classic over both screens, and a cover and banner of your own for every game. Themes can redesign almost every part of the app, with a Glass switch and the Lens look, and the bottom screen's start frame and stats follow the theme. (#1095, #1107, #1938, #2324, #2457)
- **Incremental builds:** Each stage of a phone build keeps what an earlier build made, by its exact inputs, checks a sample byte for byte and makes again only what changed, with a full check later while the phone charges. An Import again of Animal Crossing: New Horizons went from 7 min 31 s to 1 min 2 s on an AYN Thor. (#150)
- **Faster shader split and rewrite:** Yaz0 in C (Mario Kart 8 Deluxe's split from 8:09 to 16 s on the phone), the walk of a .nup by its nodes, and the code rewrite on the fast cores. (#150)
- **Build queue:** Games build one after the other while you are away, wait for heat, battery and play, and a game that crashes, hangs or fills the storage never holds the next one. (#448, #555, #813)
- **Build from the game page:** Base, update and DLC as cards, the Builds page that follows every build, a percent that follows the time, Only while charging and Overnight. (#1037, #1039, #1131)
- **Update found:** A newer update or DLC beside a built game says so on its cover, and one tap builds it in. (#150)
- **Build kits:** Each game's tables as a signed kit with no code in it, fetched only once the player allows it, for an app of 35 MB instead of 86. From 0.2.0 each app line reads its own kits release, each kit names the oldest app that reads it, and an unsigned kit brings no code. (#1104, #1140, #1228, #1261, #1845, #2097, #2063)
- **Shader updates:** After an app update, a game with a shader delta prepares only the shaders that changed: Tomodachi Life kept 14,271 of its 14,469 on an AYN Thor. (#1812, #2072)
- **Build kit versions:** Every game's build kit says what each of its versions brought and who made it. (#1347)
- **From the big app to the small one:** Built games keep playing without a kit and without internet, and the first build asks in plain words. (#1346)
- **Building from .nsz and .xcz:** Compressed files in the app and in the desktop builder, rebuilt below the reader. (#186)
- **Share build log:** One zip with everything a build left. (#139)
- **Import pack:** A pack made on a computer or another phone, before the first build. (#260, #404)
- **Builds:** One packer job at a time, XCI files read from their secure partition (Hyrule Warriors: Age of Calamity), damaged files named at the import, one progress bar for every build, about 10 MB less app, and the pack's pairs made on the phone. (#151, #404, #764, #1089)
- **Builds:** The 0.1.11 hotfix: Hogwarts Legacy and other big games find their shaders without running out of memory, Xenoblade Chronicles: Definitive Edition and Hades build on the phone again, DLC of a newer key generation imports, a stopped build offers the kit download and says where and why it stopped, and a game's page no longer stalls. Sparking! ZERO's code rewrite runs first and alone again, a stopped build stays stopped after a restart, Pause and Build all say what they do, and the build kit download shows how far it is, with Hide and Cancel. (#1474, #1475, #1477, #1478, #1484, #1506, #1508, #1510, #1514, #1518, #1523, #1528, #1529)
- **Storage:** Clear storage says what goes first and shows that it counts, Free up space says that it deletes, and backups leave out the keys. (#1485, #1520, #1530)
- **Builds:** A build that fails says why, with an ID of its own and Retry only where a retry can help; a game that closes is told by where it happened, and crash logs name the game's thread and the code it was in. (#1498, #1500, #1501)
- **App:** Allow file access as one row on Home, and a companion's Remove, its versions list, a mod's switch and an amiibo import that show they are working. (#1522, #1531, #1532)
- **Cheats for every game:** Code cheats on Android, live status and reload, import of zip, txt and folders in every common layout, the Mods & Cheats page, the in-game tab and number fields. (#436 to #441)
- **Cheats after a game update:** A cheat file keeps working on a newer version of the game: each place is found again by the code around it and checked before a cheat writes there. (#677)
- **Save cheats as a ZIP:** The cheats you added leave the app again, byte for byte, in the folders a Switch with Atmosphère reads. (#1330)
- **Mod kits:** A ported mod's conversion as a signed kit with versions, What's new, Update and Go back, CTGP Deluxe first. (#1343)
- **Code mods with hooks:** exlaunch modules start, their hooks work and the Mods card says so (Pokémon Compass), and Cobalt for Fire Emblem Engage gets an SD card and its plugins. (#1101, #1133, #1497)
- **.pchtxt patches:** Applied as they are, no PC and no IPS, and Ryujinx zips install as they are packed. (#1092)
- **A mod's own shaders:** Models and effects a mod brings draw completely, its shaders are translated once. (#1147)
- **DLC mods and the order of mods:** A mod for a DLC changes that DLC, and you choose which mod wins. (#1091, #1253)
- **In-game menus:** The game menu for the session, the quick menu with its tabs, two menus, one menu or the bottom screen, and a quick menu button of your own. (#678 to #680)
- **Smooth Experience:** Games start with their cover instead of logs and notices, and tester messages only in Developer view. (#852)
- **Pop-ups:** Short messages that slide in over the game and go on their own, with a second line, ones that stay until you act, and the app's look. Every dialog has the same clean spacing and edges. (#1139, #1868, #2432, #2433)
- **On-screen controller:** Every button, stick and the D-pad on its own: drag it, size it from 0.5x to 4x, hide it or reset it, with touches that feel right between buttons and on the D-pad. A settings page with a live preview, a layout for each game, colours and a flat, bold look, sticks that sit under your thumb or turn the camera with a swipe, controls that hide while a controller is in use, Home, Capture and buttons that press several at once, a game's own settings, and layouts shared as .pnc files or brought over from RetroArch. (#2302, #2303, #2309, #2419 to #2423, #2426, #2427)
- **The cover lifts into the game:** It grows out of Home into the start screen. (#1099)
- **Game page:** The game at the left and its areas at the right, the same on phones, explained on the second screen, opened with a quick Y, with the shader update as one quiet line. (#445 to #447, #704, #840)
- **Settings:** Ten sections, one search, the bottom screen that explains each row, About with Peanuts cracked, and an icon of its own for every row and folder. On a phone every section is on one screen with what it is set to. (#312, #315, #405, #827, #1118, #2359)
- **Users and Miis:** Users with pictures, Miis drawn from your own firmware, an editor, import from other emulators, and the question Who's playing? at the start. Built for one screen and a controller, and a Mii editor with no dead ends. (#321, #400, #1809, #1903)
- **Saves for each user:** The Saves tab and Settings work on the save of the user you pick, and a save can be copied to another user. (#432, #442)
- **First-run setup:** One question at a time, and the peanut cracks open as you go. After an update Set up works and built games stay, and a phone whose folder picker shows nothing has a way past. (#698, #1464, #1504)
- **Several game folders:** Games, updates and DLC from the phone and the SD card in one library. (#696, #1024)
- **Frontends:** The Frontend folder for Cocoon and others, and covers and banners from ES-DE and Cocoon. (#681, #1137)
- **Menu sounds:** A soft tone for each step, choice and Play, with one switch shared with the in-game menus. (#1019)
- **App updates:** A page with the whole notes, a download that goes on where it stopped, every failure in words, and a Changelog in Settings. Hotfix versions and a Beta channel: the update page marks a beta, and the switch works at once. (#1344, #1345, #1481, #1502)
- **GPU driver page:** Picking and adding a driver, and Mali phones pointed to a PanVK build that can run games. (#106, #296)
- **The launcher on the second screen:** The focused game, its build or the logo on the bottom screen, with motion, a start page and the pad's buttons. (#94)
- **Swap screens:** The game on the other display and the companion on the built-in one, also after Recents. (#136)
- **Companions on every device:** From the in-game menu, beside the game with a controller, on a TV, and Settings, Screens that fits the device. (#1134, #1146, #1200)
- **TV and monitors:** A TV is never taken for the second screen, Play on the TV is a choice, and the AYN Odin 2's hidden screen is not used. (#407, #1217, #1342)
- **Companion versions:** A page for each version with its notes as text, and a companion screen without system bars or a frozen Back. (#104, #191)
- **App:** Covers that outlive their NSP, controller focus on Home's filters, dump folders in every layout, mod folders kept out of the library, builds known by their build, and a wrong keys file that changes nothing. (#101, #105, #171, #249, #404, #862)
- **App:** The Games page in About with search and a page for each game, the quick menu's Peanuts tab, the PC link to the desktop builder, Add mod from the browser, the second screen's brightness, decrypted amiibo dumps with their game data, the SD card and USB folder picker, and pages without the status bar in landscape, and a frame rate cap list that before a game's first run shows only the caps it takes. A game without Display Fill says so. (#1768, #1776, #1777, #2017, #2064, #2098, #2299, #2431, #2424, #2068)
- **Sound:** Sound that follows the game's pace, so games that slow down no longer drop it. (#399)
- **Speed:** The GPU clock floor that reaches 8 Gen 2 and 8 Gen 3, and pipelines and transform feedback captures learned and made before the next start. (#457, #710)
- **Graphics:** Breath of the Wild's blocky glow. (#178)
- **Games:** Tomodachi Life: Living the Dream: its clock through sleep and restarts, and its boot crash. (#336, #345, #365)
- **Issue forms and the game catalog:** Seven forms and the Supported games table from one source, kept up to date by themselves. (#175)
- **Project:** Reviews of pull requests and answers to issues, the publishing checks in CI and for a contributor's clone, the pull request template, tests that never reach the real repository, the list of protected files, the launcher icon, and this list. (#102, #1111 to #1113, #1129, #1262, #1337)
- **Games:** A fix for Hades on Android 15 and later, for Super Smash Bros. Ultimate's Adventure crash, and for the stall of games whose sound renderer has no effects. (#1905, #1917, #2016)
- **Get mods:** The mods tried in Peanuts Native, from their makers' own sites, in a game's Mods tab. (#2099)
- **App:** Frame generation on for one game and off for another, Landscape (fixed) and Reverse landscape (fixed), skins for the on-screen controller with ARMSX2's layouts and skins taken as they are and one .pnc file that keeps everything, a floating stick that starts under the thumb, a cross D-pad and each button's own opacity and color, Home's buttons as one compact bar, and an icon for every new row. (#2527, #2534, #2567, #2568, #2700, #2702)
- **Builds:** The 0.2.1 fixes: a card that no longer asks to build again after a good build, a game with a second program made into one .nup, mods that reach the game, Luigi's Mansion 3 and Tears of the Kingdom with their settings of 0.1.11 again, Monster Hunter Rise at the merchant, run logs with only what the player changed, What's new only while a newer build kit waits, Settings' sidebar at full height on a wide screen, and touch on MediaTek phones. (#2655 to #2659, #2661, #2664, #2669, #2673, #2678, #2681, #2684, #2717, #2719, #2803)

#### [@tapionallanaire](https://github.com/tapionallanaire) | Core team & backend developer

- **Brought to Peanuts Native:** Batman: Arkham Knight, CRISIS CORE –FINAL FANTASY VII– REUNION, Double Dragon Revive, DRAGON QUEST VII Reimagined, FANTASIAN Neo Dimension, FANTASY LIFE i: The Girl Who Steals Time, Hogwarts Legacy, NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS, NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS (US release), The Legend of Heroes: Trails beyond the Horizon, The Legend of Heroes: Trails through Daybreak II, Trails in the Sky 1st Chapter, Trails in the Sky 2nd Chapter, Xenoblade Chronicles 2, Xenoblade Chronicles 3, Xenoblade Chronicles: Definitive Edition
- **Load NSP and XCI directly:** Uncompressed files build and play in place, without a second copy. (#1183)
- **Guest Vulkan:** The presentation path for games that bring their own Vulkan renderer. (#996)
- **EGL and OpenGL ES:** Forwarded on Android and shared with NVN, for STORM CONNECTIONS. (#843, #844, #847, #850, #853)
- **Xenoblade Chronicles:** Definitive Edition, 2 and 3 on Android. Xenoblade Chronicles 2 and Definitive Edition at 60 fps. (#639 to #642, #645, #1538, #1539)
- **Graphics:** Texture and sampler handles against the executing pools, bindless handles from local memory, 64 KB packaged tiles, small layered targets that wait for their pipeline, cheaper texel buffers, and no NaN in FINAL FANTASY RESONANCE's light. (#567, #572, #785, #838, #1079, #1172)
- **Games:** Hogwarts Legacy with its thermal cap and Hogsmeade at 60 fps, the Trails games, FANTASY LIFE i, Batman: Arkham Knight's roads, and groundwork for Trails beyond the Horizon and Borderlands 3. (#513, #580, #657, #1157 to #1159, #1173)
- **Import:** An update that carries the whole game imports over a base without its own, and a game starts in a language it has. (#639, #881)
- **Tools:** Readers for Level-5 and PH3 archives, the APK built on Windows, and the pull request readiness checks. (#54, #836, #1000, #1128)
- **Games:** FINAL FANTASY TACTICS 1.2.0, Advance Wars 1+2's memory pool, the Unreal 4.27 allocator's page alignment, new versions of Trails in the Sky 1st Chapter and FANTASY LIFE i, and code builds and notes for DRAGON QUEST VII, CRISIS CORE and FANTASIAN. (#228, #231, #236, #575, #578, #579, #783, #800)
- **Host:** Occlusion and flush options, and pausing a thread that waits inside the system. (#818, #1214)
- **Graphics:** Integers read as floats on Qualcomm's driver, freed and overwritten textures in the GPU pool, compute storage images through uniform buffers, descriptors updated when an image is replaced mid-frame, copies clamped to their mip level, and occlusion counts from the first report. (#1536, #1737, #1738, #1794, #1873, #1874)
- **Builds:** Shaders found in Unreal Engine 3 packages, Oodle LZNA and Bitknit streams, Visual Concepts 2K and RAGE archives and unencrypted PAK v9 caches, code areas that flush after their control section, and the first launch's shader parts from a stated depth mode. (#1411, #1412, #1537, #1759, #1801, #1877, #2094, #2096)
- **Sound:** Audio paced to the frame rate cap with the same-core handoff on Android, and an audio clock that counts real time for a game that steps by measured time. (#1535, #1945)
- **Host:** SDK 19's symbol lookup and the offline web page's answer. (#1739, #1872)
- **Project:** Device evidence tiers for a game's pull request, and pr_ready checks the device runs a pull request links. (#2089, #2090)
- **Speed:** Less CPU work per frame for every game on the Android replay: pending GPU writes and CPU-written textures found by address, uniform copies and GPU addresses remembered per thread, placed pools not scanned again, storage buffer writes tracked within their size, and 120 Hz for a frame limit the panel has no mode for. (#3005, #3185, #3233)
- **Games:** DOOM Eternal on Android, Monster Hunter Rise at 30 fps by default, Xenoblade Chronicles: Definitive Edition's scenes and party above 30 fps, NBA 2K26's Offline MyCAREER and update 1.10, Castlevania: Belmont's Curse's frame limits and Fire Emblem Engage's water on Turnip. (#1373, #2724, #3206, #3221, #3222, #2743, #3219, #3239, #3186, #2917)
- **Sound:** A held audio update clears its frame's signal (Xenoblade Chronicles 2's menus). (#3210)

<details>
<summary><b>g0giberry</b></summary>

[github.com/g0giberry](https://github.com/g0giberry)

- **Speed:** A Vulkan series for Android: push descriptor updates that write only what changed, scoped barriers, deferred uniform updates, remembered descriptors, and the GPU clock floor under a cap. (#503 to #506, #562, #563, #1145)
- **Graphics:** Super Mario Odyssey's flashing samplers, bright flashes outdoors, DOOM's depth passes, primitive restart and geometry shaders. (#521, #978, #982, #1142, #1143)
- **Controls:** Stick anti-deadzone. (#1055)
- **Host:** Frame generation pacing, unmounting add-on content, an unfenced sync, and quieter logs. (#526, #528, #976, #1144)
- **Games:** Hyrule Warriors: Age of Calamity finds its Expansion Pass.
- **App:** The overlay shows the power draw on battery and the GPU's load and clock. (#1796)
- **Speed:** A GPU clock floor without false boosts, and shader preparation that pauses its background workers and takes bursts of new shaders in steps. (#1799, #1509, #1515)

</details>

<details>
<summary><b>elliott-groves</b></summary>

[github.com/elliott-groves](https://github.com/elliott-groves)

- **Tools:** Development builds beside the app. (#60)
- **Online play in the host:** Mario Kart 8 Deluxe signs in, matches and finishes races on Nextendo Network, Animal Crossing: New Horizons signs in and hosts, each host's certificate pinned, and network waits that never hold the game's core. The Nextendo provider is switched off for now, since Nextendo has shut down its servers, and its code stays. (#2267)
- **Host:** The command memory size read safely while another thread records (Super Smash Bros. Ultimate). (#1350)

</details>

<details>
<summary><b>dnyan007</b></summary>

[github.com/dnyan007](https://github.com/dnyan007)

- **Brought to Peanuts Native:** DRAGON BALL FIGHTERZ, DRAGON BALL: Sparking! ZERO, Stray, Viewfinder
- **Games:** DRAGON BALL: Sparking! ZERO's start and 60 fps, and Stray and Viewfinder at 60 fps. (#167, #168, #290, #379, #426)
- **Graphics:** GPU-written terrain in block-compressed textures. (#302)

</details>

<details>
<summary><b>skyhong2002</b></summary>

[github.com/skyhong2002](https://github.com/skyhong2002)

- **Brought to Peanuts Native:** STEINS;GATE RE:BOOT
- **App:** Standalone .nup updates in the library, and Prepare surviving a missed status read. (#181, #185)

</details>

<details>
<summary><b>ssv0225</b></summary>

[github.com/ssv0225](https://github.com/ssv0225)

- **Brought to Peanuts Native:** New Pokémon Snap
- **Tools:** DRPF archives, and the shader tools on Linux. (#307 to #310)

</details>

<details>
<summary><b>999sian</b></summary>

[github.com/999sian](https://github.com/999sian)

- **Brought to Peanuts Native:** Yoshi's Crafted World
- **Graphics:** Samplers by the view's format, streamed mip levels and buffer-texture classes (Yoshi's Crafted World). (#140)

</details>

<details>
<summary><b>ts-miller</b></summary>

[github.com/ts-miller](https://github.com/ts-miller)

- **Speed:** The frame rate cap in the GPU clock floor, and textures written one texel at a time without stalls. (#220, #403)
- **Graphics:** Occlusion query opcodes. (#263)
- **Games:** Metroid Dread's long black screens on loading, and games that watch textures they write.

</details>

<details>
<summary><b>shamonj03</b></summary>

[github.com/shamonj03](https://github.com/shamonj03)

- **Brought to Peanuts Native:** FINAL FANTASY (Pixel Remaster), FINAL FANTASY XII THE ZODIAC AGE, Pokémon Mystery Dungeon: Rescue Team DX
- **Graphics:** Textures filled before their first use, dual-source outputs, handles split over two words, and FINAL FANTASY XII's sharp picture. (#419, #420, #950, #951)
- **Tools:** Virtuos archives and programs embedded in a game's code. (#417, #418)

</details>

<details>
<summary><b>fireworksordie</b></summary>

[github.com/fireworksordie](https://github.com/fireworksordie)

- **Brought to Peanuts Native:** Pokémon: Let's Go, Eevee!, Pokémon: Let's Go, Pikachu!
- **Graphics:** Depth and stencil state set again in each render pass on Qualcomm's driver. (#252)

</details>

<details>
<summary><b>nomnomab</b></summary>

[github.com/nomnomab](https://github.com/nomnomab)

- **Brought to Peanuts Native:** SPY×ANYA: Operation Memories

</details>

<details>
<summary><b>danielcamilo1</b></summary>

[github.com/danielcamilo1](https://github.com/danielcamilo1)

- **The CRT filter:** Scanlines, CRT and Curved CRT, live from the in-game menu. (#397)
- **Host:** Socket waits that no longer hold up a stop of all threads. (#611)

</details>

<details>
<summary><b>gerdguerrero</b></summary>

[github.com/gerdguerrero](https://github.com/gerdguerrero)

- **Games:** Fire Emblem Engage 2.0.0's memory alignment. (#540)

</details>

<details>
<summary><b>thehobbit85</b></summary>

[github.com/thehobbit85](https://github.com/thehobbit85)

- **Import:** Games with more than 64 add-on files, files cut off in the copy named on the card, shaders on a microSD card, and solid .nsz files on every shared storage. (#689, #692, #697, #877)
- **App:** Home-screen shortcuts with the whole cover, Fill only where it works, and the console's own controls that stay connected. (#701, #874, #875)
- **Tools:** Shader libraries only with the package they were built from, and the upstream marker check. (#690, #708)
- **Builds:** Hades and the other games without shader_groups build again, Polish and Thai only for a game that can list them, and each version once in the issue forms. (#1465, #1467, #1468)
- **Import:** A file that is no dump names itself on the card, a dump whose last entry only looks cut off imports, a meta NCA that does not read says why, and Display Fill follows the build of the card you opened. The importer's check reads only inside the block. (#1319, #1561, #1563, #1928, #1935)
- **Builds:** Load NSP / XCI directly reads an archive's slices instead of copying it for each job (Super Smash Bros. Ultimate), and a guest Vulkan game's other version stops before the rewrite, with its own card (Hades). (#1929, #2294)
- **Host:** A start no longer hangs on the log lock (PICROSS S), mod ports on games played from their NSP or XCI files, and the Unreal heap's lock. (#2399, #1562, #2295)

</details>

<details>
<summary><b>zelkibuilds</b></summary>

[github.com/zelkibuilds](https://github.com/zelkibuilds)

- **Brought to Peanuts Native:** OCTOPATH TRAVELER II, TRIANGLE STRATEGY
- **Tools:** The importer and large .nup files on macOS. (#549, #1053)
- **Speed:** A game's own default frame rate at its start. (#1052)
- **Host:** Saving no longer hangs in Breath of the Wild, Super Mario Odyssey and Super Mario 3D World, multisample depth resolves and image-store passes draw right, the frame step's state page sits where it fits, and file reads keep retrying while they make progress. (#299, #1361 to #1364, #1449)

</details>

<details>
<summary><b>Tauburn42</b></summary>

[github.com/Tauburn42](https://github.com/Tauburn42)

- **Games:** Trails in the Sky 1st Chapter out of its lowest resolution. (#822)

</details>

<details>
<summary><b>Alliance-Sky</b></summary>

[github.com/Alliance-Sky](https://github.com/Alliance-Sky)

- **Brought to Peanuts Native:** Monster Hunter Stories 2: Wings of Ruin, OCTOPATH TRAVELER, Persona 4 Golden, Sea of Stars, Untitled Goose Game
- **Graphics:** Dynamic state and push descriptors on Qualcomm's driver before 512.800, and background pipelines as a recommended setting. (#767, #907, #981)
- **Speed:** Frame rates up to 120 fps in Sea of Stars and up to 60 in OCTOPATH TRAVELER, memory given back without stalls, and the memory saving mode only where it is needed. (#886, #937, #1194, #1239)
- **Games:** Persona 4 Golden's Android results.
- **Builds:** Unreal IoStore shader libraries streamed to disk, and shader results written once per batch. (#1743, #1744)
- **Controls:** The inline keyboard takes UTF-8 text. (#2383)
- **Builds:** Shader results streamed to disk while a big game's shaders are found, so Batman: Arkham Asylum and Unity games no longer run out of memory, and fewer workers after a memory abort. (#2598, #2616, #2622, #2633)
- **Speed:** OCTOPATH TRAVELER's party followers without 30 Hz jitter above 30 fps. (#1219)

</details>

<details>
<summary><b>buinghia98</b></summary>

[github.com/buinghia98](https://github.com/buinghia98)

- **Brought to Peanuts Native:** The Hundred Line -Last Defense Academy-
- **App:** Restart options as one choice, the log panel after the first frame, and caps without a variant. (#859)
- **Tools:** MVGL archives with 24-byte entries. (#751)
- **Host:** No crash on a NULL sync object (Mario + Rabbids Sparks of Hope), refused address regions in the log, and draws per shader pair in the bind log. (#724, #1289)

</details>

<details>
<summary><b>bryan-era24</b></summary>

[github.com/bryan-era24](https://github.com/bryan-era24)

- **Brought to Peanuts Native:** Cult of the Lamb, Super Smash Bros. Ultimate
- **Games:** Hyrule Warriors: Age of Calamity at 60 fps: the menu's GPU hang, cutscenes in step with their voices, and the interface's speed. (#878, #936, #964)
- **Graphics:** Cult of the Lamb's text boxes: the replay lets go of GPU-written images a newer one replaces and keeps a render target it has not drawn yet, and the picture no longer goes dark after a while of play or flashes black under the HUD. (#1992, #1993, #2065, #2652, #2667, #2720)

</details>

<details>
<summary><b>marojiro</b></summary>

[github.com/marojiro](https://github.com/marojiro)

- **Brought to Peanuts Native:** Battle Brothers, DEAD OR ALIVE Xtreme 3 Scarlet
- **Tools:** KTGL archives that carry their index. (#1244)
- **Games:** DEAD OR ALIVE Xtreme 3 Scarlet's render thread starts in the right order. (#2215)

</details>

<details>
<summary><b>aldotms89</b></summary>

[github.com/aldotms89](https://github.com/aldotms89)

- **Brought to Peanuts Native:** Resident Evil 6
- **Tools:** MT Framework archives in both forms, and the rewriter's scheduled jump tables. (#653, #654, #1031)

</details>

<details>
<summary><b>Sed-El</b></summary>

[github.com/Sed-El](https://github.com/Sed-El)

- **Brought to Peanuts Native:** Crash Bandicoot N. Sane Trilogy, THE HOUSE OF THE DEAD 2: Remake, THE HOUSE OF THE DEAD: Remake
- **Host:** Audio buffers flushed for stopped streams, and movie colours per game. (#974, #975)
- **Tools:** Alchemy archives version 12, a table base between check and load, and Devil May Cry 3 Special Edition's profile. (#793, #863, #973)

</details>

<details>
<summary><b>ridhanwara</b></summary>

[github.com/ridhanwara](https://github.com/ridhanwara)

- **Brought to Peanuts Native:** DreadOut 2, MotoGP 25
- **Graphics:** Block-compressed copies only when a read needs them. (#824)

</details>

<details>
<summary><b>darth0n3</b></summary>

[github.com/darth0n3](https://github.com/darth0n3)

- **Brought to Peanuts Native:** Ōkami HD

</details>

<details>
<summary><b>Filip722</b></summary>

[github.com/Filip722](https://github.com/Filip722)

- **Brought to Peanuts Native:** Bluey: The Videogame, Donkey Kong Country: Tropical Freeze, Doraemon Story of Seasons, Doraemon Story of Seasons: Friends of the Great Kingdom, K-Pop Rising - Dream to Shine, Katamari Damacy REROLL, Mario vs. Donkey Kong, Mighty Morphin Power Rangers: Rita's Rewind, Once Upon a Katamari, Paper Mario: The Thousand-Year Door, Story of Seasons: A Wonderful Life, Story of Seasons: Friends of Mineral Town, We Love Katamari REROLL + Royal Reverie
- **Speed:** Attachment checks reused within a draw, and descriptor updates only for what was removed. (#1054, #1059)
- **App:** The library keeps its place, its cover and the controller's focus when you come back from a game's page. (#1912)
- **Builds:** Needle shaders read from PACx405 archives.
- **Graphics:** Pokémon Sword's opening crowd at 60 fps, and compressed render targets past 16 shapes. (#2209, #2382)
- **Host:** RAM disks mount again after an unmount, so Paper Mario: The Thousand-Year Door goes on past the Glitz Pit. (#1871)
- **Speed:** No submit scans before a list records a fence, no mesh shader keys formatted with the filter off, and frame generation that no longer waits forever after a rejected frame. (#1593, #2963, #2965)
- **Builds:** Early Unreal version 8 paks, Telltale shader archives, modules in LZ4 containers (Super Mario Sunshine), Unreal shared shader paks only through their decoder (Pikmin 4), Breath of the Wild's clip depth, and Minecraft: Story Mode's thread stacks. (#1395, #1397, #2867, #2113, #1990, #1398)

</details>

<details>
<summary><b>ddagent</b></summary>

[github.com/ddagent](https://github.com/ddagent)

- **Brought to Peanuts Native:** Mega Man Star Force Legacy Collection
- **Graphics:** Virtual-pool buffers across the GPU and CPU paths. (#883)
- **Host:** The two-part gesture call. (#912)
- **Games:** Mega Man Star Force Legacy Collection's launch crash in 0.1.10. (#1527)
- **Builds:** Oodle Kraken streams with up to 63 entropy arrays, and games made of several programs as one card. (#2368, #2370)
- **Graphics:** Assassin's Creed Brotherhood and Revelations on the Vulkan replay: a BindProgram record keeps its own program, a handle that is no record is left out, a new swapchain after three acquire timeouts, and NVN's event memory getters. (#2037, #2038, #2126, #2127)

</details>

<details>
<summary><b>ArchOwlen</b></summary>

[github.com/ArchOwlen](https://github.com/ArchOwlen)

- **Project:** The first issue and discussion forms. (#5)

</details>

<details>
<summary><b>rossmessing</b></summary>

[github.com/rossmessing](https://github.com/rossmessing)

- **Brought to Peanuts Native:** BALL x PIT, Broforce, Brotato, Dead Cells, Hollow Knight, Hollow Knight: Silksong, Iconoclasts, Inscryption, Is This Seat Taken?, Pepper Grinder, TUNIC
- **Import:** Good dumps with unused hash levels are no longer called damaged. (#1149)
- **Host:** Touch history as on the console, the window's origin, the .hvp shader reader (groundwork for Brotato), and a game's own error text that no longer keeps the log open. (#1062, #1274 to #1276)
- **Tools:** The control interface asks a game to stop itself, and answers the in-game menus question. (#2304, #2305)
- **Host:** A .nup that holds one program alone starts (Hotline Miami). (#2531)
- **App:** A collection whose games' updates hold their whole program gets a card for each game (Hotline Miami Collection). (#2710)
- **Host:** Hotline Miami Collection's play history key without a user. (#1715)

</details>

<details>
<summary><b>raptaml</b></summary>

[github.com/raptaml](https://github.com/raptaml)

- **Brought to Peanuts Native:** Metroid Prime Remastered
- **Graphics:** Metroid Prime Remastered's fog and holograms, in every game that uses the same. (#924, #926)
- **Host:** H.264 movies with pictures that share a packet. (#1252)

</details>

<details>
<summary><b>ydorb-design</b></summary>

[github.com/ydorb-design](https://github.com/ydorb-design)

- **Brought to Peanuts Native:** ASTLIBRA Revision, GrimGrimoire OnceMore
- **Graphics:** Short ranges of their own for small descriptor pools. (#895)

</details>

<details>
<summary><b>aaron4567891-prog</b></summary>

[github.com/aaron4567891-prog](https://github.com/aaron4567891-prog)

- **Brought to Peanuts Native:** Crash Bandicoot 4: It's About Time, Donkey Kong Country Returns HD, Mario & Luigi: Brothership
- **Host:** Movies in decode order with low latency, and Pokémon Scarlet and Violet's pace. (#998, #1308)
- **Mods:** More memory for large mods in Pokémon Shining Pearl. (#1007)
- **Tools:** Groundwork for Spyro Reignited Trilogy. (#1309, #1310)
- **Builds:** Sonic Generations, the second game of SONIC X SHADOW GENERATIONS, gets its build kit, the full scan of an Unreal game no longer reads its paks whole, and a game whose capture start misses a few shaders keeps its pack (ASTLIBRA). (#2630, #2666, #2744)
- **Saves folder:** One folder for every game's save, which sync apps and save editors can reach. (#1770)

</details>

<details>
<summary><b>delusional-png</b></summary>

[github.com/delusional-png](https://github.com/delusional-png)

- **Brought to Peanuts Native:** Dispatch
- **Mods:** A code mod whose rtld sits beside main is taken whole. (#2116)
- **Mods:** Mods of a game added with the file picker reach the game, and a mod zip with a readme or a __MACOSX folder unpacks right. (#2636)
- **Builds:** Shaders found in Crystal Dynamics' .tiger sets and in older Unreal Engine paks. (#1438, #1852)
- **Host:** Friend lists for games that ask without a user, and an option that frees placed memory only after the GPU is done with it. (#1431, #1851)
- **Graphics:** A game option that turns feedback loops off (Tomb Raider: Definitive Edition). (#1974)

</details>

<details>
<summary><b>joonhyuk</b></summary>

[github.com/joonhyuk](https://github.com/joonhyuk)

- **Brought to Peanuts Native:** FINAL FANTASY RESONANCE (Asian release)

</details>

<details>
<summary><b>zeedif</b></summary>

[github.com/zeedif](https://github.com/zeedif)

- **Brought to Peanuts Native:** PICROSS S, PICROSS S GENESIS & Master System edition, PICROSS S2, PICROSS S3, PICROSS S4, PICROSS S5, PICROSS S6, PICROSS S7, PICROSS S8, PICROSS S9
- **Host:** Play statistics without a user, so PICROSS S4 to S9 start. (#1064)
- **App:** PanVK faux123 on the Immortalis-G925 in the GPU driver page. (#2449)

</details>

<details>
<summary><b>andradereyes</b></summary>

[github.com/andradereyes](https://github.com/andradereyes)

- **Speed:** The Vulkan replay's hot paths, and a frame rate cap that holds at once when it changes. (#1248, #1254)
- **Controls:** Rumble, and the focus after pause and continue. (#1245, #1246)
- **Games:** Pokémon Legends: Z-A's physics timing. (#1247)
- **App:** Home's split pane stays at the top through a theme switch. (#2123)
- **App:** One console language for every game, in Settings › System. (#1282)

</details>

<details>
<summary><b>vhoxha08</b></summary>

[github.com/vhoxha08](https://github.com/vhoxha08)

- **Crash-safe saves:** A save is written in place with a recovery journal, and only changed files are copied. (#732, #733)

</details>

<details>
<summary><b>2435520275</b></summary>

[github.com/2435520275](https://github.com/2435520275)

- **Graphics:** A sampler table for every pool's span. (#1002)
- **Tools:** LINKDATA archives with their own index. (#1004)

</details>

<details>
<summary><b>bombastompa</b></summary>

[github.com/bombastompa](https://github.com/bombastompa)

- **Brought to Peanuts Native:** Monster Hunter Rise
- **Graphics:** Combined-handle tables beyond 32 entries. (#1167)
- **Tools:** Compressed Retro shader records (Metroid Prime). (#1163)
- **Graphics:** The texture builder's stored swizzle (Metroid Prime 4: Beyond). (#1166)

</details>

<details>
<summary><b>catmona</b></summary>

[github.com/catmona](https://github.com/catmona)

- **Mods:** Code mods across modules at every frame rate, and a mod's copy of a variant's file. (#635, #685)

</details>

<details>
<summary><b>Eduard-Golub</b></summary>

[github.com/Eduard-Golub](https://github.com/Eduard-Golub)

- **Graphics:** Frame generation without black bands, and type-2 texture handles (The Witcher 3). (#772, #1114)

</details>

<details>
<summary><b>kenccc</b></summary>

[github.com/kenccc](https://github.com/kenccc)

- **Graphics:** Raw image views per game. (#1106)
- **Tools:** EA archives, groundwork for FIFA 18. (#1105)

</details>

<details>
<summary><b>ltkien0105</b></summary>

[github.com/ltkien0105](https://github.com/ltkien0105)

- **Brought to Peanuts Native:** Ori and the Blind Forest: Definitive Edition
- **Graphics:** Shader keys of copied programs and blending that keeps no NaN (Ori and the Will of the Wisps). (#914, #1211)
- **Tools:** bananative.ps1 hands a whole word to the tool. (#1633)
- **Games:** Ori and the Will of the Wisps starts on Qualcomm's driver and no longer crashes at the start, with a host lock a game's own code lacks. (#1212, #1213)
- **Graphics:** Compute shaders that pin a subgroup size no longer crash Qualcomm's driver. (#2705)

</details>

<details>
<summary><b>trefeon</b></summary>

[github.com/trefeon](https://github.com/trefeon)

- **Import:** Shaders in a game's DLC. (#1032)
- **Graphics:** The vertex input retype skips literal SPIR-V operands (Mario Kart 8 Deluxe and Super Mario Odyssey shaders). (#2229)

</details>

<details>
<summary><b>arlomonroe</b></summary>

[github.com/arlomonroe](https://github.com/arlomonroe)

- **Tools:** The Mac host builds and boots again. (#1278)
- **Tools:** DM_CTL drives another local player. (#1297)

</details>

<details>
<summary><b>beep124214eaw</b></summary>

[github.com/beep124214eaw](https://github.com/beep124214eaw)

- **Play beside other apps' sound:** Music or a video goes on while a game runs. (#819)
- **Graphics:** Occlusion queries finish on the completion thread. (#2390)

</details>

<details>
<summary><b>darkwuta</b></summary>

[github.com/darkwuta](https://github.com/darkwuta)

- **Speed:** Opt-in host frame pacing and handoff. (#969)

</details>

<details>
<summary><b>Ezequiel-CE</b></summary>

[github.com/Ezequiel-CE](https://github.com/Ezequiel-CE)

- **Games:** DRAGON BALL: Sparking! ZERO 2.0.76 at 60 fps. (#1086)

</details>

<details>
<summary><b>frankzzz</b></summary>

[github.com/frankzzz](https://github.com/frankzzz)

- **Games:** ANIMAL WELL's Android results. (#1080)

</details>

<details>
<summary><b>jhuerta27</b></summary>

[github.com/jhuerta27](https://github.com/jhuerta27)

- **Brought to Peanuts Native:** Mario + Rabbids Kingdom Battle
- **Games:** Mario + Rabbids Kingdom Battle's Android results. (#1238)

</details>

<details>
<summary><b>JoeGeC</b></summary>

[github.com/JoeGeC](https://github.com/JoeGeC)

- **Games:** Fire Emblem: Three Houses without black flickering tiles. (#833)

</details>

<details>
<summary><b>nckstwrt</b></summary>

[github.com/nckstwrt](https://github.com/nckstwrt)

- **Graphics:** Depth textures drawn through a colour view (Luigi's Mansion 3). (#1119)

</details>

<details>
<summary><b>Shape6253</b></summary>

[github.com/Shape6253](https://github.com/Shape6253)

- **Tools:** ZIP packages with mixed path separators. NeoStation artwork for Switch games, and short tools and deferred Prepare starts one at a time. (#1268, #1434, #2296)
- **Games:** Alien: Isolation starts: the display service opens the "Default" display by name. (#1259)
- **Import:** Builds directly from plaintext NSP files. (#2298)

</details>

<details>
<summary><b>SolberLight</b></summary>

[github.com/SolberLight](https://github.com/SolberLight)

- **Tools:** Unreal updates that delete files. (#1264)

</details>

<details>
<summary><b>Unknown15u</b></summary>

[github.com/Unknown15u](https://github.com/Unknown15u)

- **Tools:** Snowdrop shader caches. (#1005)

</details>

<details>
<summary><b>virizar</b></summary>

[github.com/virizar](https://github.com/virizar)

- **Brought to Peanuts Native:** Mario Tennis Aces
- **Host:** Movies of older SDK 4 games. (#1302)
- **Host:** Mario Golf: Super Rush's boot NRO, its movies with SDK 11's priority, and linear textures copied back per run of rows. (#1405, #1417, #1507)

</details>

<details>
<summary><b>JosiahHumphrey</b></summary>

[github.com/JosiahHumphrey](https://github.com/JosiahHumphrey)

- **Brought to Peanuts Native:** Steven Universe: Save the Light, Steven Universe: Unleash the Light

</details>

<details>
<summary><b>pd-phuc</b></summary>

[github.com/pd-phuc](https://github.com/pd-phuc)

- **Brought to Peanuts Native:** Melatonin

</details>

<details>
<summary><b>murizada1</b></summary>

[github.com/murizada1](https://github.com/murizada1)

- **Brought to Peanuts Native:** Batman: Arkham Asylum, Burnout Paradise Remastered, Outer Wilds
- **Graphics:** Room past the command encoder's ring for Qualcomm's driver. (#2372)
- **App:** A default picture for a user without one, so Burnout Paradise Remastered goes on after its intro. (#2584)
- **Speed:** Three CPU costs of the Vulkan replay that Batman: Arkham Asylum found, cut. (#2307)

</details>

<details>
<summary><b>trustworthytroi</b></summary>

[github.com/trustworthytroi](https://github.com/trustworthytroi)

- **Brought to Peanuts Native:** INSIDE

</details>

<details>
<summary><b>Coolaaron88</b></summary>

[github.com/Coolaaron88](https://github.com/Coolaaron88)

- **Brought to Peanuts Native:** Rhythm Heaven Groove

</details>

<details>
<summary><b>Kyss007</b></summary>

[github.com/Kyss007](https://github.com/Kyss007)

- **Brought to Peanuts Native:** Mario vs. Donkey Kong
- **Games:** Updates for Pikmin 4 (2.0.0), Super Mario Odyssey (1.3.0) and Super Mario Bros. Wonder (1.2.0), and Mario vs. Donkey Kong checked on Android. (#2192, #2194, #2216, #2243)

</details>

<details>
<summary><b>stiben7</b></summary>

[github.com/stiben7](https://github.com/stiben7)

- **Brought to Peanuts Native:** Monster Hunter Rise
- **Controls:** The text input box: the game's A confirms and its B cancels. (#1234)
- **Graphics:** A storage buffer over several runs of a pool is bound as one. (#2398)
- **Builds:** TT Games DAT archives with index version -12 (LEGO DC Super-Villains), Unity 5.5 layouts (Ben 10), and Unreal paks kept away from Big Ant's reader (Biomutant). (#2233, #2247, #2237)

</details>

<details>
<summary><b>KylerN45</b></summary>

[github.com/KylerN45](https://github.com/KylerN45)

- **Brought to Peanuts Native:** DRAGON QUEST I & II HD-2D Remake
- **Speed:** Patches that only limit the frame rate follow the cap you picked. (#1550)
- **Games:** Hyrule Warriors: Definitive Edition's menus and Adventure cursor in step at 30 fps and the other frame limits. (#1551)

</details>

<details>
<summary><b>giftederic</b></summary>

[github.com/giftederic](https://github.com/giftederic)

- **Brought to Peanuts Native:** DRAGON QUEST I & II HD-2D Remake
- **Builds:** Stripped Unity 2020.1 shader type trees (the Danganronpa games). (#2836)

</details>

<details>
<summary><b>tarikbc</b></summary>

[github.com/tarikbc](https://github.com/tarikbc)

- **Saves:** Import save finds the game's save inside a Switch emulator's save folder. (#1286)

</details>

<details>
<summary><b>FrenklinFish</b></summary>

[github.com/FrenklinFish](https://github.com/FrenklinFish)

- **Games:** DRAGON BALL FighterZ builds update 1.33 and draws at your screen's shape, its UI laid out for it. (#1521)

</details>

<details>
<summary><b>IbrahimMohamedAbouHalima</b></summary>

[github.com/IbrahimMohamedAbouHalima](https://github.com/IbrahimMohamedAbouHalima)

- **Controls:** Sticks under your thumb and a camera that turns with a swipe on the on-screen controller. (#2421)

</details>

<details>
<summary><b>SeverusQT</b></summary>

[github.com/SeverusQT](https://github.com/SeverusQT)

- **Mods:** CTGP Deluxe's 16 extra cups back in Mario Kart 8 Deluxe on every start. (#2625)
- **Import:** Load NSP / XCI directly where the phone refuses to rename the import's folder, and Bayonetta 3 with its update imports again. (#2547, #2852)
- **Project:** Tests that pass on Linux and Windows, and the FAQ's answer for the Thor's keyboard under the companion. (#2606 to #2610)
- **Builds:** A Frostbite game whose tables do not fit its files ends as a damaged game file (EA SPORTS FC 27), and the FAQ's answer for a GPU driver built for a newer Android. (#2631, #2639, #2856)

</details>

<details>
<summary><b>mooneyes299</b></summary>

[github.com/mooneyes299](https://github.com/mooneyes299)

- **App:** Kingdom Hearts HD 1.5+2.5 ReMIX on the phone: a card for each game of a .nup of several games, and the phone builds a collection's games from a .nup or from its NSP. (#2626, #2683)

</details>

<details>
<summary><b>JohnnyM93</b></summary>

[github.com/JohnnyM93](https://github.com/JohnnyM93)

- **Speed:** A refresh rate the game's frame rate divides evenly, whole frame steps that keep the game clock at real time, sound that follows the frame step (Super Mario Bros. Wonder), and less replay work: the completion thread, the upload query, the mesh look-ahead and shader-code pool lookups only when they are needed. (#1553, #2741, #3223, #1600, #1616, #1617)

</details>

<details>
<summary><b>CerberusRev</b></summary>

[github.com/CerberusRev](https://github.com/CerberusRev)

- **Graphics:** Linear NVN texture rows written on Android (Tsukihime's black movies). (#1433)

</details>

<details>
<summary><b>blocker-3</b></summary>

[github.com/blocker-3](https://github.com/blocker-3)

- **Sound:** Opus voices and music no longer quiet and muffled (Minecraft Dungeons). (#2144)
- **Graphics:** A block-compressed texture read back decoded (FINAL FANTASY VI's world map on the second screen). (#1641)

</details>

<details>
<summary><b>EctoInkDev</b></summary>

[github.com/EctoInkDev](https://github.com/EctoInkDev)

- **Builds:** MT Framework ARC version 9 and headed SPK records (Resident Evil HD Remaster). (#1705)

</details>

<details>
<summary><b>tronzop</b></summary>

[github.com/tronzop](https://github.com/tronzop)

- **Graphics:** Texture upload parts claimed against the active batch, a race in parallel uploads. (#2282)

</details>

<details>
<summary><b>AlexanderOttenhoff</b></summary>

[github.com/AlexanderOttenhoff](https://github.com/AlexanderOttenhoff)

- **Saves:** Saves on shared storage copy only what changed. (#3194)

</details>

<details>
<summary><b>GeigeeTech</b></summary>

[github.com/GeigeeTech](https://github.com/GeigeeTech)

- **Builds:** Zstd blocks in Unreal paks (BRAVELY DEFAULT II). (#2858)

</details>

<!-- PEANUTS end: the contributors -->

### License <!-- PEANUTS -->

The project is licensed GPL-3.0-or-later. Bundled components keep their own licenses: see `android/NOTICE.md` and
`dm/third_party/README.md`.
