<div align="center">

<img src="docs/images/icon.png" width="84" alt="">

# unpauz0r

**Keeps your game running on one screen while you use the other.**

Click over to your browser, and the game carries on instead of pausing.<br>
You keep playing with your controller, whether it is an Xbox controller or a Steam Controller.<br>
The game's sound comes from the screen it plays on, or from any output you pick. Your other apps keep playing where they were.<br>
For Windows 11, with a launcher you can use from the sofa. Free to use.

[Download](../../releases/latest) | [Shortcuts](#two-shortcuts-to-remember) | [Monitors](#move-all-your-games-at-once) | [Launcher](#the-launcher) | [Limits](#good-to-know) | [Build it](#build-it-yourself)

<img src="docs/images/launcher.gif" width="900" alt="The launcher: a strip of game icons along the bottom of the TV, with the cursor gliding from one game to the next">

</div>

## The problem

Many games stop as soon as you click somewhere else. They pause, go silent, or no longer listen to your controller. With a Steam Controller, the stick even starts to scroll your browser instead of steering the game.

unpauz0r sits in the tray and keeps the game going, so you can play on the TV with your controller while somebody else uses the PC, or while you do something else yourself. You set a game up once, and it is applied every time the game starts.

![The main window: a list of games on the left, and for the chosen game which screen it plays on, where its sound comes from, what happens on that screen, and what happens while other apps are used](docs/images/games.png)

| Tick this | and the game |
|---|---|
| fill the screen | plays borderless on the screen you picked, even if it only knows windowed mode |
| keep the mouse on this screen | holds the mouse until you switch to another app |
| stay above other windows | is not covered by anything |
| keep the game running | does not pause when you click somewhere else |
| controller stays with the game | keeps your Steam Controller while you type in another app, if it was started through Steam. An Xbox controller does not need this |
| load the helper | gets extra help if it still pauses or goes silent. Experimental, see [good to know](#good-to-know) |

### Pick where the sound comes from

A game can play through the speakers of its screen, through whatever Windows uses at the moment, or always through the one output you pick: your headphones, the speakers on your desk, or the TV while the picture is somewhere else. Everything else on your PC keeps playing where it was.

<div align="center">
<img src="docs/images/sound.png" width="760" alt="The page of a game with the list of sound outputs open. Each one is shown with the name of its device">
</div>

If you unplug it, the game uses the Windows default until it is back.

## Two shortcuts to remember

<table>
<tr>
<td nowrap><kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>P</kbd></td>
<td><b>P for projection.</b> The game fills the screen you picked, without a border. Press it again, and the game goes back to its own window.</td>
</tr>
<tr>
<td nowrap><kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>M</kbd></td>
<td><b>M for mute.</b> Silences the game and nothing else. The music in your browser keeps playing, and so does everything else on your PC.</td>
</tr>
</table>

Both work from any window, so you don't have to click back into the game first. If your keyboard has an <kbd>AltGr</kbd> key, you can use that instead of <kbd>Ctrl</kbd> + <kbd>Alt</kbd>. You can change both in the settings.

## Move all your games at once

Got a new TV, or want everything on the other screen tonight? The **monitors** tab does it for all your games in one go. Pick where they come from and where they go. You can move:

- all your games, or only those of one screen
- the games of a screen that is no longer connected
- the games that have no screen yet

You can also swap the games of two screens, and change **fill the screen** and the sound along the way. You see what will happen to each game before you click, and **Undo** takes it all back.

![The monitors tab: the games of the TV are about to move to another screen, with a list of what will change for each of them](docs/images/monitors.png)

## The launcher

Hold **Select** on a Steam Controller or an Xbox controller, and your games appear on the TV. Pick one and press **A**. If a game is already running, the launcher asks before it closes it, waits until it is really gone, and then starts the other one. It never forces a game to close. **B** closes the launcher.

A short press of **Select** switches between three looks: the strip at the top of this page, a list, and a grid. If holding **Select** gets in the way of a game, pick another button in the settings, or turn the launcher off.

<table>
<tr>
<td width="36%"><img src="docs/images/launcher-list.png" alt="The launcher as a list at the left side of the screen, with the battery of both controllers at the bottom"></td>
<td width="64%"><img src="docs/images/launcher-grid.png" alt="The launcher as a grid of games that fills the screen, with the battery of both controllers at the top"></td>
</tr>
</table>

### How much battery is left

The launcher and the main window show the battery of each controller that is on, so you know before you start a game whether it will last. A Steam Controller tells its percentage, and whether it is charging. For an Xbox controller Windows only knows full, medium, low and empty, and nothing at all while it is on a cable. It turns yellow when it is low. If no controller is on, it says that instead.

### Covers

Games from Steam show their Steam cover, everything else its icon. If you want something better, press **Find Cover…** on the page of a game and click one from [SteamGridDB](https://www.steamgriddb.com). You need a key of your own for that. It is free, and unpauz0r asks for it the first time. A picture of yours works too.

<div align="center">
<img src="docs/images/covers.png" width="680" alt="Choosing a cover: a search for Dave the Diver, and seven square covers with the names of the people who made them">
</div>

## Getting started

1. Download the setup from the [latest release](../../releases/latest) and run it.
2. Open **add games**. It finds what you have in Steam and GOG, and in any folder you point it at. A game that is running shows up by itself.
3. Pick the screen, tick what you want, and add the games.

![The add games page: six games found in Steam, two of them ticked, and the setup they will get](docs/images/add-games.png)

The setup is not signed, so Windows may warn about an unknown publisher.

unpauz0r has been tested with games made in various engines, among them Unreal, Unity, Godot and LÖVE. Every game is a little different, though. Start with **keep the game running**, and try the helper only if a game still pauses or goes silent.

## Good to know

> [!WARNING]
> Don't turn on **load the helper** for games that you play online. It puts a small piece of unpauz0r into the running game, and anti-cheat software may take that for a cheat. It is off unless you turn it on.

- Without the helper, nothing is loaded into a game. unpauz0r looks for anti-cheat, and if it finds any, keeping the game running stays off until you accept the risk. Nobody can promise how an anti-cheat reacts.
- An Xbox controller works with games from anywhere, and there is nothing to set up. It goes straight to the game, which only has to keep listening. A few games may not. Other controllers have not been tested.
- Some games only pick their sound output when they start. unpauz0r tells you if you have to restart a game for that. A few games ignore it and have a sound setting of their own.
- The Steam Controller only stays with games that are started through Steam. You can add games from elsewhere to your Steam library, and start them from there. For this, unpauz0r uses a Steam command that Valve has not documented, so a Steam update could break it.
- If Steam runs as administrator, unpauz0r has to as well. There is a setting for that.
- It only goes online for covers, and only when you ask for them. Then steamgriddb.com gets the name of the game and your key, which unpauz0r stores encrypted. Settings and logs stay on your PC.
- If you move or rename the folder of a game, its page tells you and helps you find it again, with all its settings.
- It is small: the setup is 3.3 MB, and in the tray it uses about 4 MB of memory.
- You can uninstall it in the Windows settings, like any other app.

<details>
<summary><b>How it works</b></summary>

<br>

- **Running on:** when you switch away, the game gets the same messages Windows sends when you switch back to it. For many engines that is enough.
- **The helper:** some games ask Windows which window is in front instead. Inside such a game, the helper answers that it is the game.
- **Borderless:** the window loses its frame and is fitted to the screen you picked. Turning it off gives the game its old window back.
- **Sound:** the game gets its own output in Windows, like in the volume mixer. If Windows gives a device a new ID, as it does with TVs now and then, unpauz0r recognises it by what it is.
- **Controller:** Windows passes an Xbox controller on to a game whichever window is in front. For the Steam Controller, Steam is told to keep the controller setup of the game, and to go back to normal once the game ends. unpauz0r reads the buttons for its launcher and the battery directly, and sends the controllers nothing.

</details>

## Build it yourself

You need Visual Studio 2026 with C++ and CMake. Everything else is in the repository.

```
cmake --preset dev
cmake --build --preset release
ctest --preset release
```

If [Inno Setup](https://jrsoftware.org/isinfo.php) is installed, `cmake --build --preset release --target setup` makes the setup.

<div align="center">
<br>
<sub>© 2026 bmr. Free to use, all rights reserved. Not affiliated with Valve, SteamGridDB, Microsoft or the makers of the games shown.<br>Some of the covers in the pictures were made by people on SteamGridDB.</sub>
</div>
