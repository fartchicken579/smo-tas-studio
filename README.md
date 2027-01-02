# TAS Studio for Super Mario Odyssey

Make a TAS frame by frame, inside the real game. Press `.` to play one frame, `,` to take one back, and set each frame's input with your controller or your mouse.

It is a mod for Super Mario Odyssey **1.0.0** on the **Eden** emulator (PC). It is built on [LunaKit](https://github.com/Amethyst-szs/smo-lunakit).

![The path behind Mario, the path ahead of him, the controller and the timeline](pictures/look_ahead.png)

- [What you need](#what-you-need)
- [Install](#install)
- [Update](#update)
- [Open a script you already have](#open-a-script-you-already-have)
- [Your first TAS](#your-first-tas)
- [All keys](#all-keys)
- [Your files](#your-files)
- [Live scripts: edit in your spreadsheet](#live-scripts-edit-in-your-spreadsheet-watch-in-the-game)
- [What else is in it](#what-else-is-in-it)
- [If something goes wrong](#if-something-goes-wrong)
- [Known limits](#known-limits)
- [Uninstall](#uninstall)

## What you need

| | |
|---|---|
| Computer | Windows 10 or 11, or Linux or macOS ([new, please report](#linux-and-macos)), with at least **16 GB of RAM** (8 GB is not enough) |
| Emulator | **Eden**, already set up so that Super Mario Odyssey runs. Tested with v0.2.1 |
| Game | Super Mario Odyssey **version 1.0.0**, your own copy. If you installed an update, turn it off: right click the game in Eden, Properties, Add-Ons |
| Input | Keyboard and mouse. A controller helps, but is not needed |

It does not work on a real Switch, and other emulators are not tested. The game, keys and firmware are not included, and please don't ask for them.

## Install

### Windows

1. **[Download the zip](https://github.com/fartchicken579/smo-tas-studio/archive/refs/heads/main.zip)** and unzip it (right click, *Extract All*). Don't start anything from inside the zip.
2. **Close Eden.**
3. Double click **`Install.bat`**. If Windows warns you about it, click *More info*, then *Run anyway*.
4. Choose your **`eden.exe`** in the window that opens.
5. Pick a version. Just press Enter if you are not sure, it suggests one for your PC.

| | Normal | Light |
|---|---|---|
| Going back with `,` | about 350 frames | about 20 frames |
| Savestates | up to 24 | up to 24 |
| Memory Eden uses | about 11 GB | about 9 GB |

To change the version later, run `Install.bat` again.

### Linux and macOS

The mod is the same, only the installer is different. **It has not been tried on a real Linux PC or Mac yet**, so please [tell us](https://github.com/fartchicken579/smo-tas-studio/issues) how it went. You need Python 3, which most systems already have.

1. [Download the zip](https://github.com/fartchicken579/smo-tas-studio/archive/refs/heads/main.zip) and unzip it.
2. Close Eden.
3. Open a terminal in the unzipped folder and run:
   ```
   bash install.sh
   ```
4. Pick a version, or press Enter for the suggested one.

It finds Eden in the usual place (`~/.config/eden` and `~/.local/share/eden`) and as a Flatpak. For a portable Eden, give it the folder that has `user` in it: `bash install.sh --eden /path/to/that/folder`

To change the version later, run it again. To remove it, run `bash uninstall.sh`.

### Did it work?

Start the game and load your save. For the first few seconds in the kingdom, the top left says *"Tab opens the TAS menu"*.

<details>
<summary><b>What the installer changes</b></summary>

- It adds the mod folder `TAS Studio` to Eden's mods for this game, and the folders `TASStudio` and `smo` to Eden's SD card folder.
- Only for Super Mario Odyssey: it sets Eden's memory layout to 8 GB (Normal) or 6 GB (Light).
- It turns on Eden's emulated keyboard and mouse, and the second controller (for two player TASes).
- It clears three Eden hotkeys that clash with undo, copy and paste: `Ctrl Z` (turbo), `Ctrl C` (connect to room), `Ctrl V` (performance overlay).
- If LunaKit or another mod uses the same slot (`subsdk4`), it is moved to the folder `TAS Studio - other mods`. Nothing is deleted.

A copy of your old settings is kept next to them, as `qt-config.ini.before-tas-studio`. `Uninstall.bat` (Linux, macOS: `uninstall.sh`) puts everything back.
</details>

<details>
<summary><b>Installing by hand</b></summary>

1. In Eden, right click the game and choose *Open Mod Data Location*. Make a folder `TAS Studio` there and copy `install/mod/exefs` into it.
2. Turn off LunaKit and any other mod that has a file named `subsdk4`.
3. Copy everything in `install/sdmc` into Eden's `sdmc` folder.
4. In the game's Properties, set the memory layout to **8 GB** (or 6 GB for the light version).
5. In Eden's controller settings, under *Advanced*, turn on the emulated keyboard and mouse. For two player TASes, also connect Player 2.
6. In Eden's hotkey settings, clear `Ctrl Z`, `Ctrl C` and `Ctrl V`.
</details>

## Update

Close Eden and double click **`Update.bat`** (Linux and macOS: `bash update.sh`). It gets the newest version from here and installs it with the same settings. Your TASes stay.

If your folder has no `Update.bat` yet, download the zip once more and run `Install.bat`.

## Open a script you already have

**A `.tsv` file or a Google Sheet:**

1. In the folder you unzipped, double click **`Live script.bat`**. A black window opens.
   - `.tsv` file: drag the file into that window and press Enter. Even quicker: skip the double click and drop the `.tsv` right on top of the `Live script.bat` icon.
   - Google Sheet: share it as *Anyone with the link*, paste the link into that window and press Enter.
   - Linux and macOS: `bash live.sh your_script.tsv`, or the link in quotes.
2. The first time, it asks to download Xiivler's converter. Type `y`. You need [Python 3](https://www.python.org/downloads/).
3. In the game, load your save, press **Tab**, click **Open** and pick your script.

If you leave that window open, the game also takes in every change you make to the script. More about that under [Live scripts](#live-scripts-edit-in-your-spreadsheet-watch-in-the-game).

**A `.stas` file:** put it into Eden's `sdmc/smo/tas/scripts` folder (in Eden: *File, Open Eden Folders*), then **Tab, Open**.

**A script that begins with a race restart** (pause menu, Retry): a normal start loads the kingdom, and then there is no race. Do this instead:

1. **Tab, Open**, tick *Open without loading the kingdom*, and pick the script.
2. Bring the game to the point where the script begins: in the race, open the pause menu and go to *Retry*.
3. Press **`/`**. The script starts right there.

`/` and everything else that starts over waits for you in the same way, so put a savestate (**M**) behind the restart and use that. A TAS you already have: **Tab, Section**, *Start without loading the kingdom*.

## Your first TAS

1. Walk Mario to where the TAS should start.
2. Press **Tab** and click **New section from here**. The kingdom loads again and the game stops.
3. Set the next frame. Either hold it on your controller, or use the controller picture at the bottom left: click buttons, drag the sticks.
4. Press **`.`** to play that frame. Mario moves by exactly one frame.
5. Not good? Press **`,`** to take it back, and try something else.
6. Press **M** on a frame you want to come back to. That is a savestate. **`[`** and **`]`** jump between them.
7. Press **P** to watch the rest of what you have, and **P** again to stop.

It saves by itself two seconds after you stop.

## All keys

| Key | What it does |
|---|---|
| `.` | one frame forward (hold it to keep going) |
| `,` | one frame back |
| `/` | load the section again and replay up to this frame |
| `P` | play, or stop |
| `R` | record live from the controller, or stop |
| `T` | look ahead: draws where the next frames lead |
| `M` | savestate on this frame, or remove it |
| `[` `]` | to the savestate before, or after |
| `F` | free camera while paused |
| `L` | line from Mario where he faces, or take it away. Shows how far he is off it |
| `1` `2` | with two players: set the inputs of player 1 or player 2 |
| `Tab` | menu |
| `Ctrl Z`, `Ctrl Y` | undo, redo |
| `Ctrl C`, `Ctrl V` | copy the selected frames, paste them here (`Ctrl Shift V` pushes the rest back) |
| `Insert`, `Delete` | put an empty frame in, take frames out |

**Controller picture**

| Do this | To get this |
|---|---|
| Click a button or a shake arrow | on or off for the next frame |
| Drag a stick | aim it. With Shift: full tilt, in steps of 15 degrees |
| Right click a stick | back to the middle |
| Wheel on a stick | turn it by 1 degree, with Shift by 0.1 |
| Click the angle or magnitude under a stick | type it exactly. Enter sets it, Tab goes to the other number, Esc cancels. 0 is right, 90 is up |

**Timeline**

| Do this | To get this |
|---|---|
| Click a cell | that button on or off in that frame |
| Click a frame number | go there |
| Right click a frame number | on the current frame, place a savestate. On a savestate, remove it |
| Shift and drag over the numbers | select frames. A typed stick then goes into all of them |
| Look at the green line | that is how far `,` can still go back. The number of frames is at its left |
| Look at the small red marks | the buttons of the other player, with two players |
| Look at the orange triangles | those are savestates. Gray ones need a replay first |

**Free camera:** hold the right mouse button to look, `W A S D` to move, `E` and `Q` for up and down, Shift for faster, the wheel changes the speed.

## Your files

Everything is in Eden's SD card folder, `sdmc/smo/tas`. (In Eden: *File, Open Eden Folders*.)

| Folder | What is in it |
|---|---|
| `studio` | Your TASes. `.tsv` is the script, that is **the file to share**. `.tas` is TAS Studio's own file with your savestates |
| `scripts` | Put `.stas` scripts here to open them with **Tab, Open** |

The `.tsv` files are normal [TSV-TAS-2](https://github.com/Xiivler/TSV-TAS-2/tree/stas-dev) scripts. Its converter (from the **stas-dev** branch, the main one writes an older format) turns them into `.stas`, which LunaKit plays: `python tsv-tas.py -s your_tas.tsv your_tas.stas`. To open somebody's `.tsv` here, see [Open a script you already have](#open-a-script-you-already-have).

## Live scripts: edit in your spreadsheet, watch in the game

You can keep writing your script in Google Sheets, Excel or a text editor. The game takes in every change while it runs. Your savestates before the change stay, and the game goes back to the frame you were on, with the new inputs.

1. Open the script as described in [Open a script you already have](#open-a-script-you-already-have), and leave the black window open. For a Google Sheet, copy the link while the right tab of the sheet is open. Viewer rights are enough.
2. Edit your script. A saved file arrives in about a second, a Google Sheet within a few seconds.

If the script has a mistake, the helper says so and the game keeps the last good one. A change replaces what you changed inside the game, and `Ctrl Z` brings that back. To switch it off: Tab, Section, *Live*.

## What else is in it

**Moves** (Tab, Moves): 24 ready-made moves with good timings, such as spin pound roll, throw to quickturn roll, roll boosts and cutscene skip. *Roll cancel, 90 by itself* measures Mario's velocity and holds the stick 90 degrees beside it. *Vector, 90 by itself* does the same in the air. *Jump on landing* and *Framethrow* find the exact frame Mario lands on, put the input there and check that it worked. Both skip the stun of a long fall.

![The list of moves](pictures/moves.png)

**Free camera** (`F`): look at a paused frame from anywhere, with the path Mario takes. The game still uses its own camera, so the TAS stays the same. Things the game has hidden can be missing in the picture.

![A paused jump seen with the free camera](pictures/free_camera.png)

- **Two players**: Tab, Section, *Two players*. Then set Mario's and Cappy's inputs one after the other. Two player scripts open and save like all others.
- **Numbers**: choose what the panel shows, such as what Mario really moved, his velocity along the slope, or the angle between his velocity and facing. You can also follow up to 6 objects, for example a moon that has not appeared yet, and see how far away they are and which stick angle points at them.
- **Line to stay on** (`L`): draws a line from Mario in the direction he faces, or along his velocity, or at an angle you type. The panel shows how far he is off it, left or right, and how fast he moves along it and away from it. Good for vectoring while staying on one path.
- **Moon to take**: shows when a moon can be collected and how low Mario may be while still touching it. See [Take a moon as low as possible](#take-a-moon-as-low-as-possible).
- **Look ahead** (`T`): runs the real game ahead, draws the path and goes back. It is not an estimate.
- **Best try**: tries many stick angles, timings or button lengths in the real game and keeps the best one. You choose what counts: farthest, fastest, highest, lowest, closest to a point, lands first, gets there first, or takes the moon as low as possible.
- **Quickturn roll**: works out speed and direction after a quickturn roll.
- **Versions**: keep a version, change something, and see how many frames you are ahead or behind, with a ghost ring to race against.
- **View**: collision triangles, distance to the nearest wall, Mario's body and foot triangle, speed and facing arrows, slow motion.

### Take a moon as low as possible

Some moons, like the ones in rumble rooms, can only be collected some time after they appear. The lower Mario is on the first frame that counts, the shorter he falls afterwards.

1. Press **Tab**, open **Numbers** and click **Nearest moon**. *Next one* picks another.
2. The panel shows in how many frames it can be taken and which heights of his feet touch it. The game picture shows the moon's hitbox and the parts of Mario that can take it.
3. Set your jump, spin or ground pound, then press **`T`**. *Opens on* tells you the first frame that counts, and how much lower he could still be ("3.81 to spare"), or that he is too low or too high.
4. To find the timing by itself, open **Best try**. Choose *When it happens* and *Takes the moon as low as possible*, and set *Judged after so many frames* so that it reaches past the opening frame.

Mario still moves on the frame that gives him the moon, so he ends up a little lower than where he touched it.

**LunaKit's numbers** (Tab, Numbers, *As in LunaKit*): velocity, vel delta, speed H V S, H speed angle, quat, euler, animation frames and camera, worked out as in LunaKit's info window. The big yellow number is the observed speed: what Mario really moved over the ground in the last frame.

**Delete a TAS** (Tab, Open): *Delete* next to its name. It asks once, then the TAS and its kept versions are gone for good.

**More of the same frames:** hold Shift and drag over the frame numbers in the timeline, `Ctrl C`, go to the place, `Ctrl Shift V`.

## If something goes wrong

**Nothing happens when I press Tab.** Click into the game picture once. Then check in the game's Properties, Add-Ons, that `TAS Studio` is ticked and LunaKit is not. If it still does nothing, close Eden and run the installer again.

**`,` says "This is as far back as it goes" right away.** Eden gives the game too little memory. Run the installer again, or set the memory layout to 8 GB (Normal) or 6 GB (Light) in the game's Properties.

**The game runs far too fast.** Press `Ctrl U` in Eden. That turns its speed limit on.

**Keys do something else in the game too.** Your Eden controller is probably set to the keyboard. Use a real controller, or click the inputs with the mouse and clear those keys in Eden's controller settings.

**Eden crashed.** Start it again and open your TAS with Tab, Open. It is saved after two seconds without a change, and right before every frame with `+` or `-`.

**My PC is slow after closing Eden.** Eden sometimes stays in memory. End `eden.exe` in the Task Manager (seen on Windows).

**The game picture is black.** Your screen was asleep. Move the mouse.

Still stuck? Open an [issue](https://github.com/fartchicken579/smo-tas-studio/issues) with your Eden version, your RAM and what you did before it happened.

## Known limits

- Going back never stops inside a cutscene or a door.
- `+` one frame before a cutscene can crash the emulator now and then.
- A very long *Best try* can get stuck. Close Eden and start again, your work is saved.
- Particles are off while you TAS, because the game can't go back with them. Tab, View turns them on for watching.
- Going back while Mario has captured something is not tested yet.
- It was made and tested on one PC, so please report what happens on yours.

## Uninstall

Close Eden, start `Uninstall.bat` and choose the same `eden.exe`. On Linux and macOS, run `bash uninstall.sh`. Your settings and other mods come back, and your TASes stay.

## Source code and credits

The source is in [`source`](source), and [`BUILDING.md`](source/BUILDING.md) says how to build it. The new parts are in `source/src/studio` and `source/include/studio`.

- [LunaKit](https://github.com/Amethyst-szs/smo-lunakit) by Amethyst-szs, CraftyBoss and contributors
- [The LunaKit version with TAS tools](https://github.com/StarlessCatDev/smo-lunakit) by StarlessCat (formerly MrKatzen) and contributors, which this is built on. Some of the ready-made timings come from StarlessCat's Reverse ICC script too
- [LibHakkun](https://codeberg.org/fruityloops1/LibHakkun) by fruityloops1, [OdysseyHeaders](https://github.com/MonsterDruide1/OdysseyHeaders) by MonsterDruide1 and contributors, [Dear ImGui](https://github.com/ocornut/imgui) by ocornut
- [TSV-TAS-2](https://github.com/Xiivler/TSV-TAS-2) for the script format

TAS Studio was written with the help of AI (Claude).

Licence: [GPL 2](LICENSE), the same as LunaKit. The licences of the other parts are in [`licenses`](licenses). This is a fan project and has nothing to do with Nintendo.
