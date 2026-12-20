# The Stretchers (0100AA400A238000)

## Status

Switch 1 base 1.0.0 prepares and plays on Android with Unreal PAK v5
support, now available on dev in `87c97f2f`. The route drove from the practice house to Gone Haywire,
used both medics and the stretcher, rescued all five farmers, and drove back
toward the hospital. The hospital drop-off was not completed in this run.

Kept the game's own 30 fps. In the first rescue, 341 SurfaceFlinger present
intervals measured 33.324 ms median, 33.336 ms p99, and 49.988 ms maximum.
A separate drive with the Unreal sync interval at 1 on both threads measured
33.332 ms median, 50.006 ms p99, and 50.010 ms maximum over 342 presents.
It did not deliver 60 fps, so this profile adds no FPS override.

## Tested on

AYN Thor, Snapdragon QCS8550 / Adreno 740, Android 13, Turnip 27.0.0-R2.
The conservative gameplay window was 32:14, excluding startup, the earlier
indoor tutorial, and the pause before the drive. The highest of two sampled
PSS values was 3,203,267 KiB. No missing-shader or red runtime log line in
the game-owned run.

With the PAK v5 fix, the 4,913-key desktop full and targeted shader tables
matched byte for byte. Android Prepare matched those tables. The landed
dev reader reproduced all four profile tables byte for byte. The desktop
pack validated all 5,928 modules for Vulkan 1.3. A separate cold-cache
smoke replay on the test build based on `24f42e1b109d` started a new save
and moved both medics in the practice room. It recorded 2,788 frames by
103 seconds from launch, with a 33.34 ms on-screen p99 near the checkpoint.
The replay loaded all 4,913 shaders and recorded no missing-shader or red
runtime diagnostic. The NVN heap reservation and the 39-bit alias area are
guest virtual ranges, not resident memory.

## Builds

- 1.0.0 (base), main 14d7d1537bd5a98622e30d6d409997f7.

## Open

On the cold drive to Gone Haywire, shader `654f72b561c57f2c` requested a
single-sample 2D view of a multisampled D24S8 image at binding 257. The
renderer left it unbound. The ambulance still drove into town. The effect
on the picture is unknown.

The long run used solo control of both medics on a combined test build.
A second controller, the Qualcomm system driver and later missions remain
untested.
