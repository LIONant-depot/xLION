# Getting started with xLION

From nothing to the editor running the example project, on Windows. Every step below was run on a clean folder on
2026-12-19 (Windows 11, Visual Studio 2022 17.14, CMake 4.2.1, Git 2.46, Vulkan SDK 1.4.335, 16 cores); the times and sizes are what that machine measured.

## 1. What you need

| Tool | Why |
|---|---|
| Windows 10 or 11, 64-bit, with a Vulkan GPU driver | the editor renders with Vulkan |
| Visual Studio 2022 with "Desktop development with C++" | the engine, the editor and the asset compilers are built with MSVC |
| The Vulkan SDK (LunarG), with its `VULKAN_SDK` environment variable set (its installer sets it; 1.4.335 was used here) | the renderer's headers and libraries come from it |
| CMake, on the PATH (4.2.1 was used here; older versions were not tried) | configures the build and fetches the dependencies |
| Git, on the PATH | CMake and the example project clone their parts from GitHub |
| Windows **Developer Mode** on (Settings > System > For developers) | the setup makes symbolic links; without Developer Mode they need an administrator prompt |
| About 12 GB of free disk (11 GB here after the first open) and an internet connection | sources, the compiled asset compilers and the editor build |

## 2. Get the source

```
git clone https://github.com/LIONant-depot/xLION.git
cd xLION
```

## 3. Configure

```
cmake -S . -B Build/xLION.vs2022 -G "Visual Studio 17 2022" -A x64
```

This one step does the whole setup, so the first time it takes a while (24 minutes here):

- it clones the example project into `xLION/example.lionprj`,
- it fetches the libraries the engine uses into `example.lionprj/Cache/dependencies`,
- it runs `example.lionprj/Install.bat`, which clones every asset plugin into `example.lionprj/Cache/Plugins` and builds its compiler,
- it links `xLION/dependencies` and `xLION/plugins` to those two folders.

Running it again later is quick: what is already on disk is reused.

## 4. Build the editor

```
cmake --build Build/xLION.vs2022 --config Debug --target xLION -- -m
```

About 4 minutes here. The editor is `Build/xLION.vs2022/Debug/xLION.exe`. You can also open `Build/xLION.vs2022/xLION.sln` in Visual Studio
and build the `xLION` project there. `--config Release` builds the faster Release editor next to it.

## 5. First launch

Start `Build/xLION.vs2022/Debug/xLION.exe`. With no project named, the editor opens the example project (`xLION/example.lionprj`)
and, in it, the **Showcase** level. Press **Play** (F5): a wrecking ball rolls into a pyramid of crates.
The first open compiles every asset of the project into its `Cache/` folder (about 8 minutes here, most of it the 4K sky textures); later opens only compile what
changed.

To open another project, name its folder: `xLION.exe D:\MyGame.lionprj` (or `--project <folder>`, or the `XLION_PROJECT`
environment variable).

## 6. A first tour

- **Asset Browser:** every asset of the project (levels, scenes, prefabs, materials, textures, script modules). Double click one to open
  its editor. The example's levels are in the folders `Showcase`, `Tutorials`, `Zoos` and `Gyms`.
- **Play / Stop:** the Play button runs the level's game (the slider next to it sets its speed); Stop ends it and puts everything back.
- **Camera:** hold the right mouse button and move to look around; W A S D fly while it is held; the wheel zooms.
- **The lessons**, in this order (folder `Tutorials`): each is a level with its steps written in it.
  1. **Lesson 1 - A Lit Scene**: the camera, the sun and the sky, point and spot lights, shadows and bounced light.
  2. **Lesson 2 - Physics**: dynamic bodies, colliders, physics materials (ice, rough, bouncy).
  3. **Lesson 3 - A Small Script**: a script module with one component and one system; edit it and press Play to rebuild it.
  4. **Lesson 4 - Prefabs and Materials**: a prefab, its instances, an override, a variant; material instances.
  5. **Lesson 5 - An Animated Character**: the xLION Humanoid playing clips made for another skeleton (a Retarget into an Anim
     Package); in Play, walk its player (W A S D, Shift runs) and motion matching picks idle, walk, jog or sprint.
- **The zoos** (folder `Zoos`): one subject each, every option side by side - materials, lights, physics joints, text.
- **The Physics Gym** (folder `Gyms`): a sandbox to knock down; in Play, B fires a box at the mouse and H drags a body.
- **The Player Gym** (folder `Gyms`): press Play, click the view and walk a character with W A S D (Shift runs, Space jumps, C crouches);
  the camera follows it ([CameraFollow](Editors/camera_follow.md)). Steps, slopes, stairs, moving platforms, crates to push, ice, jumps.
- **The Soccer level:** open `Soccer/Levels/Soccer` and press **Play**. It is a small five-a-side game made with the editor: physics
  bodies, prefabs and a script module (`SoccerGame`). The example project's `README.md` explains how it is built.
- **Console:** every editor action is also a command; see [the command line](Editors/command_line.md).

## 7. Where to read next

The manuals are in this `documentation` folder:

- [The command line](Editors/command_line.md) - the commands of the editor, typed in its console or sent by a script.
- [Save and Save All](Editors/save_and_save_all.md), [Transform hierarchy](Editors/transform_hierarchy.md),
  [Resource groups](Editors/resource_groups.md), [Disable tags](Editors/disable_tags.md),
  [System constraints](Editors/system_constraints.md), [Text component](Editors/text_component.md),
  [Expression component](Editors/expression_component.md), [Handle component](Editors/handle_component.md), [Seat component](Editors/seat_component.md).
- Linux: [the Jenkins build](Linux/jenkins.md).

## If something goes wrong

- **CMake stops with "Failed to create symlink"**: check that Developer Mode is on (step 1), then delete the `Build` folder and run step 3 again.
- **A plugin failed to build during step 3**: the output names it. Fix the cause (usually a missing Visual Studio component) and run
  `Install.bat` again from inside `xLION\example.lionprj`; it does not clone again what is already there.
