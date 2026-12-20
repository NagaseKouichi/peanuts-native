# Story of Seasons: A Wonderful Life

## Status

On AYN Thor with Turnip 27.0.0-R2, the isolated 1.0.2 candidate rendered the opening story, character creation, farm and barn. The player reached Spring 2, wrote a journal and reloaded it. Six active gameplay windows covering the first-day farm, barn and pasture total 610.60 s, with median 33.345 ms, p99 33.357 ms, slowest 33.365 ms and peak 4262.2 MiB PSS. Timing gaps during evidence screenshots are excluded.

The Qualcomm system driver cold-loaded the same Spring 2 journal and ran 31.04 s of farm movement, at 33.357 ms median, 33.371 ms p99 and 33.376 ms slowest. It showed incorrect layering in the journal confirmation and different foliage transparency. Turnip is preferred.

Game owned is the only mode in this profile. A temporary display pacing probe held 60 fps for 22.61 s at a 16.672 ms median and 16.680 ms slowest. The game clock advanced about one game minute per real second in both tests. The matched rightward movement ended close to a wall, so this does not establish unconstrained movement timing throughout the game. The override was removed.

## Tested on

AYN Thor, Snapdragon 8 Gen 2, Adreno 740, 12 GB RAM, Android 13. Turnip 27.0.0-R2 Vulkan 1.4.367 and Qualcomm Vulkan 1.3.128 (driver 0x802a4035). Both driver logs are from the same corrected host and shader-tool build.

The `spring-2` Android smoke loaded the copied journal and walked around the farm on AYN Thor with Turnip 27.0.0-R2. Both 90 s runs (baseline `0679f166fc63`, candidate `be6f9e6f5691`) showed movement in the farm screenshots, 30 fps in the measured window, and no new red lines or missing shaders. The full split reproduced all 479 keys and the five checked-in tables byte for byte. The short smoke did not repeat the Qualcomm run.

## Builds

- 1.0.2 / v131072, main `fdbd3a3b672290f8cc85fe3c8bbf9f9b`, sdk `2aef2cffb104ee7c9e212fd2f4c731e9`. NVN. The packaged title uses `main` and `sdk`.
- Full split 1.743 s and targeted 0.466 s. All four shader tables match byte for byte. The tested shader tool produces 479 entries and all 487 SPIR-V modules validate.
- The profile needs the [shared VertexA translator fix](https://github.com/igawa6/peanuts-native/pull/2371) for a constant page stored before VertexB. The tested merger starts C1 at the page, excluding its preceding alignment bytes. See shader identifier `5995c0a47773e3fc`. This profile alone does not fix that translator behavior.

## Open

Later seasons, crop growth, special events and other game builds. Qualcomm journal stacking and foliage differences remain. No claims for a companion or faster presentation in later play.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
