# Night Heist 3D — the Unreal Engine version

This is the same game as the web version, running inside Unreal Engine 5.9 on a Mac.

## How to play

- **Easy way:** double-click `Play Night Heist.command`. Press **Esc** to quit.
- **In the Unreal editor:** double-click `NightHeist.uproject`, then press the green **Play** button
  and click inside the game picture so it gets your keys.

The first time on a new Mac you need Unreal Engine 5.9 and Xcode. Open `NightHeist.uproject` once and say
**Yes** when Unreal asks to build it; after that the easy way works too.

Keys: **UP / DOWN** walk, **LEFT / RIGHT** turn, **SPACE** shoot (W A S D work too).
On the title screen, LEFT / RIGHT or the number keys pick a level.

## How it works

- `Content/HeistData/index.html` is a copy of the web game. Its script holds all the rules,
  the levels, the officers and the treasure, so both versions always play the same.
- `Content/HeistData/prelude.js` and `glue.js` let that script run without a web browser.
- `Source/NightHeist/HeistVM.cpp` runs the script and paints the HUD (hearts, map, words). It also
  has a fast C++ version of the game's "make a box" code, so the big levels run smoothly.
- `Source/NightHeist/HeistPawn.cpp` shows it with Unreal: the 3D picture, your flashlight with
  real shadows, the officers' flashlights, glowing treasure, the night sky and the sounds.
- `Source/NightHeist/HeistFx.cpp` is the real Unreal shooting: the flash at the gun with real shadows,
  shell casings, a light on every bullet, sparks that bounce, and officers who tumble over. The bouncing
  and tumbling is Unreal's own physics.
- `Tools/make_materials.py` makes the two materials in `Content/Heist`.

## When the web game gets a new level

Copy the web game's `index.html` over `Content/HeistData/index.html`. That's all.

## What is not in this version

- Multiplayer rooms (they need a web browser).
- It only runs on a Mac, because it uses the Mac's built-in JavaScript engine.
