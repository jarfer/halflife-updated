# Resonance Catscade: Phase 1 (cats, criticality, placeholders)

Phase 1 is the core mechanic, using placeholder assets. Cats use the houndeye model and sounds until your cats are ready, so the AI and the chain reaction can be tuned now.

**Status:** compiles cleanly against this repo's own SDK headers (GCC syntax check on Linux). It hasn't been built with MSVC or playtested yet.

## What's in the box

| File | What it is |
|---|---|
| `dlls/catscade.h` | Shared declarations, including the `CCat` class |
| `dlls/cat.cpp` | `monster_cat`: wandering, startle, panic, yowl, flee, petting, teleport |
| `dlls/catscade.cpp` | `catscade_spawner`, `catscade_controller`, `env_cat_disturbance`, tuning cvars, console commands |
| `catscade.fgd` | Entity definitions for bspguy |
| `liblist.gam` | Mod definition |

---

## Phase 0: mod folder (if you haven't already)

1. Create `Steam\steamapps\common\Half-Life\catscade\` and put `liblist.gam` in it.
2. Build the SDK solution in Visual Studio, **Win32 / Release**.
3. Copy `hl.dll` to `catscade\dlls\` and `client.dll` to `catscade\cl_dlls\`. The TWHL "Half-Life Programming - Getting Started" guide shows a post-build step that copies them automatically. It's worth setting up.
4. Launch with `hl.exe -game catscade -dev -console`, or restart Steam and pick "Resonance Catscade" from the library.

There's no special Steam development flag. `-dev` (or `developer 1`) turns on console messages, and `sv_cheats 1` enables `give`, `noclip` and `notarget`. The mod uses all the content from `valve\` automatically, so you don't copy any game files.

## Adding the Phase 1 code

On the `catscade` branch this is already done: the files are in `dlls/`, they're added to `hldll.vcxproj` and `dlls/CMakeLists.txt`, `GameDLLInit()` calls `Catscade_RegisterCvars()`, and `CWorld::Precache()` precaches `monster_cat`. Pull, build **Win32 / Release**, and copy the DLLs.

## Sandbox testing (no map edits needed)

Load any map with some floor space. The test chamber works: `map c1a0e`. Then run:

```
sv_cheats 1
cat_debug 2                 // HUD monitor + startle meters above each cat
give catscade_controller    // criticality monitor at your feet (just for the HUD)
cat_spawn 12                // release 12 cats in front of you
notarget                    // cats ignore you while you watch (toggle)
```

Then try:
- Stand still and they settle and wander off towards the walls.
- Walk up slowly (hold walk) and they get uneasy.
- Run at them: panic, yowls and a chain reaction.
- `+use` on a calm cat pets it and it purrs. Petting a nervous cat makes things worse.
- `cat_startle`: frighten every cat. `cat_calm`: reset them all.
- `cat_vanish`: teleport them all away. `cat_status`: print the counts.

Startle meters: green means relaxed, yellow is uneasy, and a thick red bar means panicking.

## How the catscade works

Each cat has a **startle** level that rises from three things:
- **Sounds** (player footsteps, yowls, gunfire, `env_cat_disturbance`), using Kleiner's Law of Feline Alarm: gain = `cat_sound_gain × (V/d)²`. V is the sound's loudness and d is the distance.
- **Player proximity** inside `cat_personal_space`. Standing still is silent, and walking is quieter than running, so you can sneak.
- **Being bumped**, or petted when it's already nervous.

It decays at `cat_calm_rate`. Past `cat_panic_threshold` the cat **panics**: it bolts away from the source (faster the more scared it is) and **yowls every 1.2 to 3 s** until it drops below `cat_calm_threshold`. Each yowl is an AI sound of loudness `cat_yowl_volume`, which startles nearby cats.

That gives a real criticality threshold. With few, spread-out cats, a yowl startles fewer than one neighbour into panic and the reaction dies out. As the spawner adds cats, density rises until each panic causes more than one more, and it runs away by itself. The controller fires the original cascade once `critical` cats are panicking at the same time for `sustain` seconds.

## Tuning cheat sheet

| Symptom | Turn these |
|---|---|
| Fizzles out, never goes critical | ↑ `cat_yowl_volume`, ↑ `cat_sound_gain`, ↓ `cat_panic_threshold`, ↓ `cat_panic_calm_rate`, more cats |
| Goes critical too early | the reverse, or ↑ the controller's `critical` |
| Cats too jumpy around the player | ↓ `cat_near_gain`, ↓ `cat_personal_space` |
| Cats ignore the player | ↑ `cat_near_gain`, ↑ `cat_hearing` |
| Panic not frantic enough | ↑ `cat_panic_speedup`, ↓ `cat_yowl_min` / `cat_yowl_max` |
| Cats too clingy to walls | ↓ `cat_wander_max` |

All the cvars and their defaults are at the top of `catscade.cpp`. Once we've found good values, I'll bake them in as the defaults.

## Hooking it into c1a0e

1. Find `c1a0e.bsp`. It's either loose in `valve\maps\` or inside `valve\pak0.pak` (if so, extract it with a PAK tool). Copy it to `catscade\maps\c1a0e.bsp`. The mod's copy overrides the original, and the original stays untouched.
2. Open the copy in bspguy and load `catscade.fgd` alongside `halflife.fgd`.
3. Find two things in the original logic:
   - the trigger that brings the sample cart up, and
   - the trigger the cart sets off in the beam, which starts the cascade. bspguy's entity-connection view lets you trace back from the cascade sequence.
4. Add a `catscade_spawner` where the cart appears. Point the cart-raising event at the spawner (by targetname) instead of the cart.
5. Add a `catscade_controller` in the middle of the chamber. Set its `target` to whatever the cascade trigger used to fire, then disconnect the old trigger.
6. Optional: add `env_cat_disturbance` entities and point alarms, machinery start-ups and the like at them.

**Easier route:** export c1a0e's entity list from bspguy as text and send it to me. I'll write the exact edits: which entities to retarget, the new entities' keyvalues, and where to put them.

## Swapping in your cats

- **Model:** change `CAT_DEFAULT_MODEL` in `cat.cpp` to `models/cat.mdl`, or set the spawner's `catmodel` keyvalue. Size is about 24 × 24 × 24 units, facing +X.
- **Required sequences** (as named in the QC), each mapped to an activity:
  ```
  $sequence idle "idle" loop fps 15 ACT_IDLE 1
  $sequence walk "walk" LX loop fps 24 ACT_WALK 1
  $sequence run  "run"  LX loop fps 30 ACT_RUN 1
  ```
  Animate the walk and run cycles **actually moving forward along +X** over the loop. `LX` extracts that motion, and the engine uses it as the cat's movement speed. Send me the SMDs and I'll write the full QC.
- **Skins:** several coat textures in one model, plus the spawner's `skins` keyvalue, give you a mixed bunch of cats cheaply.
- **Sounds:** replace the paths in `pCatYowlSounds` / `pCatPurrSounds` with `cat/yowl1.wav` and so on. Use 8- or 16-bit mono PCM WAVs at 22,050 Hz, placed in `catscade\sound\cat\`.
