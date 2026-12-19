# Slow Trail

An off-road homebrew game for New Nintendo 3DS, New Nintendo 3DS XL and New Nintendo 2DS XL. Take the lower road past the cabins, pick a shallow line through the river, or climb the gold fork into the snow. A faint traverse above the fork winds another 90 m up to the ridge. The routes meet again beyond the saddle.

See [PLAY.txt](PLAY.txt) for the SD card layout, controls, save locations and two-system setup. The game starts in the same valley on a new save. Both systems need the same build. There is no Download Play mode.

## Building

Install the devkitPro 3ds-dev group, including libctru, citro3d, citro2d, picasso and 3dsxtools. Use a devkitPro shell in the checkout. The Windows launcher also looks for MSYS2 in the usual user and system devkitPro folders.

```sh
make clean
make -j4
make test
make sanitize
python3 tests/test_package.py
python3 tools/package.py
```

The last step produces `build/Slow-Trail.zip`. The package tests check the linked image, section bounds, icon, deterministic ZIP bytes and rejection of damaged builds. The project budgets are 512 KiB for the image and 256 KiB for the ZIP. They are conservative release targets. Change them in `tools/package.py` if the distribution format changes.

For host-only work use a native C11 compiler with GNU Make. The gameplay, streaming, terrain, protocol and save tests have no SDK dependency. The additional mock UDS test uses the real SDK headers when DEVKITPRO is set. The sanitizer target needs GCC or Clang with AddressSanitizer and UndefinedBehaviorSanitizer. Run on Linux. Windows users can run these checks under WSL.

A reproducible amd64 build environment is available from devkitPro. This command mounts the checkout at a path without spaces.

```sh
docker run --rm --platform linux/amd64 -v "$PWD:/work" -w /work \
  devkitpro/devkitarm@sha256:15b79ce75822c289538d8153da5fa7aafe5e6adc32ad8a575a197beca0f0761b \
  bash -lc 'make clean && make -j4'
```

## Design and limits

- The terrain sampler works in metres. Positive Z is forward at spawn. Positive X appears on the left in the chase camera. A seed drives the valley, three road profiles, cliffs, surface materials, river and crossing locations. The gold route repeats its fork pattern every 3.6 km with changing terrain. The game streams continuously with no authored edge. Floating-point precision eventually limits very long journeys.
- Seven nested grids hold at most 252 tiles on New hardware. The finest mesh has 1.5 m spacing. The renderer changes the coordinate origin near the driver, keeps parent tiles until children arrive, reduces distant geometry and culls outside the view. Fog reaches 1.8 km on New systems. The older-system fallback uses six layers and 900 m fog. Both use one 400 × 240 top view and a 320 × 240 dashboard. Stereo is off.
- Four independent springs resolve weight transfer, bump stops, compression and rebound at a maximum step of 1/60 s. The 42 cm rolling radius and 33 cm tread sample the rock faces across each tire. A separate skid plate supports the underside. Rigid contact is approximate, particularly on tall rocks at speed. The truck carries momentum off a cliff and can tumble. X recovers on the nearest route. Shallow water reduces traction and water deeper than 0.85 m blocks travel. Cabins and trees remain solid.
- A full day lasts 900 seconds of active driving. Headlights follow body pitch and roll and light the world at mesh vertices before fog. They do not cast shadows.
- The field guide starts with 12 silhouettes. A successful photo within 30 m reveals the species and records rarity, photo count and closest distance in `guide.bin`. Wildlife reacts locally, even while framing a shot. At walking pace the four rarity tiers startle at 3, 6, 10 and 17 m. At 13 m/s and above those radii grow to 7, 12, 19 and 26 m. The legendary slot occurs once per 10,000 eligible placement rolls. Chunk reloads reuse the seed.
- Local play uses libctru UDS. A versioned beacon supplies the seed and session ID. Each driver sends 48-byte version 2 snapshots at 15 Hz including chassis pitch and roll. Receivers check role, session, sequence, checksum and numeric bounds before smoothing. A missing peer fades from the roster after 1.5 seconds. The guest exits after 5 seconds of silence. The host remains open. Join takes the first compatible open room in range, so use one host at a time. The room has no identity check. Time of day, discoveries and photos are per player.
- Before joining, the guest saves solo state. Leaving restores it. Hosts keep their progress. The game checks a new temporary save before rotating the old one to a backup. The first valley build's save is separate because the terrain and cabin coordinates changed.
- The launcher icon is original pixel art. The runtime creates the terrain, vehicle, wildlife, sky and audio in code. Audio is optional. If ndsp initialization fails, gameplay continues silently.

## Regression checks

| Test | What would fail |
| --- | --- |
| terrain_test | discontinuities, changing seed results, bad road grades, invisible bends, disagreement between ground and mesh or deep fords |
| route_drive_test | failure to follow both directions of all three routes using only normal inputs, collisions on the track, failed ford crossings |
| test_controls | stuck accelerator, reverse engaging during braking, crawl toggle or cabin chord failures |
| test_rocks | missing tire contacts, wrong rock dimensions, seams, streaming or blocked crossings |
| test_ride | wheel and chassis motion measured from rendered geometry over 432 crossings, plus 750 restarts on rocks |
| test_drops | loss of momentum in free fall, missing roll motion, cliff sticking or failed recovery |
| test_guide | lost discoveries, incorrect records, photo numbering, failed writes, backup recovery or clock drift |
| test_game | missing tiles after travel, failed memory reclamation, invalid triangles, broken brakes, reverse, winch, cabin, deep-water or recovery behavior |
| test_net | bad wire bytes, invalid fields, loss handling, angle wrap, old sessions, packet order, timeouts or signal delivery |
| test_uds | faulty discover, join, disconnect, rejoin, queue limits or error cleanup using a simulated radio |
| test_save | truncation, single-byte corruption, invalid numbers, failed writes, unavailable backups or long-distance progress loss |
| test_package.py | malformed, oversized or non-reproducible install archives |

## Handheld acceptance run

1. Install the same archive on a New 3DS and New 2DS XL. Give each a different solo position. Run Start and Select to inspect frame time, GPU time, command-buffer use, world triangles, tile count and free linear memory. Check the busy valley and the snow pass during turns and after repeated camp travel.
2. Try Join with no host, then host on one handheld and join on the other. Confirm the second truck, both map arrows, matching landmarks and correct colours. Swap host roles and repeat.
3. Separate by more than 125 m. Confirm the map marker remains when the truck leaves the 3D view. Tap Call and Meet. Pause one system while driving the other. Try camera mode and a camp jump.
4. Leave and rejoin. Close a lid, reopen it, try a link interruption and confirm that the guest's solo save survives. Check sound, touch, real C Stick travel, photo orientation and save recovery after a restart.
5. Drive a tire over a boulder in crawl and full low range. Orbit with L/R and zoom with ZL/ZR. Check rebound, brake hold, reverse, a drop and X recovery. Check the faint ridge track, nighttime lighting and photo unlocks after a reboot.
6. Record the handheld models, versions, route, worst frame times and any repeatable hitch. A simulated radio or emulator frame counter cannot establish these results.

## Technical references

- [devkitPro UDS example](https://github.com/devkitPro/3ds-examples/tree/master/network/uds) and [libctru interface](https://github.com/devkitPro/libctru/blob/master/libctru/include/3ds/services/uds.h)
- [citro3d render queue](https://github.com/devkitPro/citro3d/blob/master/source/renderqueue.c) and [citro2d state setup](https://github.com/devkitPro/citro2d/blob/master/source/base.c)
- [Nested terrain grids in GPU Gems 2](https://developer.nvidia.com/gpugems/gpugems2/part-i-geometric-complexity/chapter-2-terrain-rendering-using-gpu-based-geometry). Slow Trail generates its meshes on the CPU.
