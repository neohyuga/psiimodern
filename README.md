# ![PSIIModern · Phantasy Star II](docs/images/PSIIModern.png)

> **Linux fork (unofficial).** This fork of [carbiecarbie/psiimodern](https://github.com/carbiecarbie/psiimodern) adds an AppImage for x86_64 Linux. **[Download for Linux](https://github.com/neohyuga/psiimodern/releases/latest)** · [Linux notes](docs/linux.md) · [Report a Linux problem](https://github.com/neohyuga/psiimodern/issues)

<h3 align="center">🌐 <a href="README.pt-BR.md">Ler em português do Brasil</a></h3>

**[Download for Windows x64](https://github.com/carbiecarbie/psiimodern/releases/download/v1.1.1/PSIIModern-1.1.1-Windows-x64.zip)** · [Player guide](docs/play.md) · [What's new in 1.1](docs/release.md)

**[Download for Android (beta)](https://github.com/carbiecarbie/psiimodern/releases/download/v1.2.0-beta.1/PSIIModern-1.2.0-beta.1-Android-arm64.apk)** · [Android guide](docs/android.md)

Play **Phantasy Star II** on Windows, from Rolf’s dream to the end of the adventure. In version 1.1, you can **battle and explore in 3D** with the original Mega Drive and Genesis artwork.

In battle, the camera follows the action as you attack. As you explore, buildings in Paseo and dungeon walls rise from the map and cast shadows. The rules, pace and music stay the same.

The download includes a **new Brazilian Portuguese translation from Japanese**. [See how to turn it on (20-second video)](https://github.com/carbiecarbie/psiimodern/releases/download/v1.0.0/PSIIModern-Portuguese.mp4).

You’ll need your own **US/Europe ROM** (first release or Rev A), unmodified and uncompressed. The translation works with either release.

The **Android beta** has touch buttons and the original picture. The 3D views and the CRT effect are only on Windows for now.

[Battles in 3D](docs/play.md#battles-in-3d) · [Exploration in 3D](docs/play.md#exploration-in-3d)

The game starts in the original view. Press **B on the keyboard** or click the **left stick** during a fight or while exploring to switch to 3D and back. The game remembers each choice separately.

For the look of a **CRT** in either view, open **Options → Picture and sound**. Choose **Monitor** for crisp scanlines or **TV** for softer colors.

| Exploring town | Battle | Finding the way back |
| :---: | :---: | :---: |
| ![Rolf and Nei walking through town](https://github.com/carbiecarbie/psiimodern/releases/download/v1.0.0/PSIIModern-Town.png) | ![The party facing three enemies](https://github.com/carbiecarbie/psiimodern/releases/download/v1.0.0/PSIIModern-Battle.png) | ![Dungeon map with arrows back to the entrance](https://github.com/carbiecarbie/psiimodern/releases/download/v1.0.0/PSIIModern-Map-EN.png) |

## Play

1. Extract the whole ZIP to a folder and open `psiimodern.exe`.
2. Press **Enter** on **Select ROM** and choose your file.
3. Choose **Play**. At the title screen, press **Enter** for Start. Use the **arrow keys** to move and **D** to confirm in the game.

Using a controller? Press **A** in the launcher. Once the game starts, **B** is the Mega Drive’s C button. [Options → Controls](docs/play.md#controls) lets you reassign buttons.

**New in 1.1.** An optional [interface for dialogue, menus and combat](docs/play.md#in-game-windows). Press **V** on the keyboard or **Y** on a controller to switch while playing.

## Optional settings

The game starts with the original settings. Open **Options** before playing or press **F1** while walking around.

- **Dungeon map.** Turn it on before you enter and the game draws the map as you walk. Press **M** to mark a fork in the path or find your way back to the entrance.
- **Game speed.** Tap **Tab** to cycle through 1×, 2× and 4×. The music keeps its usual tempo.
- **Battles.** Adjust random encounters, experience and mesetas separately. Story battles still happen.
- **Picture and sound.** Choose the picture size, the CRT effect and the volume.
- **Read in Portuguese.** Under **Options → Language** (**Text** up to version 1.1.1), choose **PT-BR · From Japanese** as the game text and open the file in `translations`. The [TecToy edition](docs/play.md#languages) is also supported.

[See the controls, save location and all settings](docs/play.md) · [Download the 1.0.0 trailer (MP4)](https://github.com/carbiecarbie/psiimodern/releases/download/v1.0.0/PSIIModern-Trailer-EN.mp4)

## Inside the game

PSIIModern is a fan-made, open-source rewrite of the game in C++. Your ROM supplies the graphics, maps, music and original text. You don’t need to install an emulator.

Curious about [when a battle starts](docs/how-it-works/encounters.md) or [how the game decides what you earn](docs/how-it-works/rewards.md)? [Explore the guides](docs/how-it-works/README.md) or [build the player yourself](docs/build.md).

[Contribute](CONTRIBUTING.md) · [Report a problem](https://github.com/carbiecarbie/psiimodern/issues/new/choose) · [PSModern for the first game](https://github.com/carbiecarbie/psmodern)

Code licensed under [GPL-3.0-or-later](LICENSE). [Credits and notices](docs/credits.md). Phantasy Star is a trademark of SEGA. This project is unaffiliated with SEGA.
