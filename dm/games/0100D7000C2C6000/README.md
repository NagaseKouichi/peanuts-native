# Katamari Damacy REROLL

Switch update 1.2, SDK 5.4.0, Unity 2018.1.2f1 IL2CPP and NVN graphics. Modules: `main`, `subsdk0` and `sdk`.

## Status

Cleared both controller tutorial pages and reached the first room on Earth. Five active rolling windows on Turnip totaled 628.42 seconds, with movement, turns, item pickups and changes in ball size. Game owned held 30 fps (median 33.347 ms, p99 33.361 ms, slowest 33.370 ms). Peak sampled process PSS was 2,292.1 MiB. No freeze or crash in the final run.

A temporary display-paced test on Turnip reached 60 fps (median 16.674 ms, slowest 16.684 ms). The same 1.25-second forward input from the first room spawn moved the ball farther than at the original rate, as seen against the bowls, dice and red pushpin. No 60 fps setting is offered.

A cold-cache Turnip run on the 94-cut build passed both tutorial pages and remained responsive in the first Earth room over a 33m39s session. The ball grew from 5 to 8 cm. At its original 30 fps, SurfaceFlinger measured 33.346 ms median, 33.361 ms p99 and 33.369 ms slowest. Sampled PSS peaked at 2,377.4 MiB. Six audio underruns occurred across three initial callback windows. The session included a brief input interruption. A separate Android smoke replay started with an empty save, passed both tutorials and rolled into the first room.

## Tested on

AYN Thor, Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13, Turnip 27.0.0-R2 (git-2648b2059f). On the original eight-cut build, Qualcomm system Vulkan 1.3.128 (69e13475cb) also passed the tutorial and first room, with 30.02 seconds of recorded rolling at the original rate (median 33.356 ms, slowest 33.371 ms).

## Builds

| Update | System build | main build ID |
|---|---|---|
| 1.2 | v131072 | `b528b17ad9c71f4186a02a34622397b7` |

The full split (6.049 s) and the targeted split (8.405 s) found 7,212 shaders. The map, facts, shader pairs and pipeline pairs matched byte for byte.

## Memory

The loaded modules occupy 98 MiB, so the profile reports 104 MiB in use. The game's accepted heap request is `0xc6c00000`, without increasing the application pool.

## Stream buffer

The first room could freeze at the King's load dialogue, with both threads waiting and the graphics worker under `main+0x159e4cc`. The [Unity stream handshake](../../../peanuts-docs/reference/threads.md#unitys-stream-buffer-handshake-loses-a-wake-up-on-apple-cores) finder matched the eight original sites and 86 additional inlined release-then-load pairs. The shared rewriter applies the load-acquires. The profile checks that the 1.2 main reaches 94, and the optional real-dump test compares their offsets and replacement words against the sites verified for this build.

## Open

Later stages, multiplayer and companion support were not tested.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
