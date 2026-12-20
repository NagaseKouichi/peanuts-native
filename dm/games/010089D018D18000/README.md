# We Love Katamari REROLL + Royal Reverie

Unity 2021.3.16f1 IL2CPP, SDK 14.3.1, FMOD and NVN. Modules: `main`, `subsdk0` and `sdk`.

## Status

On 1.0.3, a 30m47s Turnip session covered the Select Plaza and the tutorial through “Roll Up Ace,” its final objective. SurfaceFlinger measured 33.342 ms median, 33.356 ms p99 and 333.558 ms slowest, with five intervals over 33.5 ms around the tutorial load. Peak sampled game PSS was 2,608 MiB. A separate boot from a tutorial-clear save loaded **As Large As Possible 1** and verified rolling, pickups and countdown.

Game owned only. The game steps by frames, and forcing 60 in the 1.0.2 probe doubled the clock speed.

## Tested on

AYN Thor, Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13. The 1.0.3 APK reports runtime commit `20f119d99f69`. Turnip 27.0.0-R2 (git-2648b2059f, Vulkan 1.4.367) used an empty pipeline cache for the tutorial session. On 1.0.2, Turnip cleared the tutorial and logged 606.94 seconds of rolling in four attempts of the first timed stage. Qualcomm Vulkan 1.3.128 (69e13475cb) also reloaded that save and ran 24.7 sampled seconds of stage play.

## Builds

| Update | System build | main build ID |
|---|---|---|
| 1.0.2 | v65536 | `e32265e56ee025fbcf364d140bd35f05` |
| 1.0.3 | v131072 | `9fc7af389b98f61a4a7dca719a0e61f4` |

The package build is v131072. The app prepared the base combined with update 1.0.3. The targeted scan matches the full scan (8,245 shaders).

## Memory

With a 4.375 GiB alias, Unity exhausted virtual address space after the logos and faulted while adding a 2 MiB pool (`main+0x8804b4`, fault `0x1fffe0`). The 8 GiB reservation gives it a 7.375 GiB alias with the same physical app pool. The 1.0.3 tutorial run logged a +6.25 GiB alias high-water threshold. In a separate 30m40s cold-cache Turnip R2 session on runtime `6a19f2aad431`, five first-stage attempts with plaza returns and a tutorial replay raised the mark to +7.26 GiB. It did not cross a higher threshold or fail an allocation before the run ended. That marks address reach, not live use. Sampled PSS was 2,610 MiB at the first gameplay sample and 2,780 MiB at both peak and end.

## Open

- Alias high-water across multiple timed stages and Royal Reverie, and the 1.0.3 system-driver run.
- Two audio underruns at boot and one during the first 1.0.3 tutorial run. In the timed-stage replay, two were logged at boot and none later. Music was not checked by ear.
- First timed-stage clear, multiplayer and companions.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
