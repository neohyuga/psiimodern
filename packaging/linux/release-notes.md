An **unofficial Linux build** of [PSIIModern](https://github.com/carbiecarbie/psiimodern) 1.1.1 by carbiecarbie. The game code is theirs. This fork adds what it needs to run on Linux.

```sh
chmod +x PSIIModern-x86_64.AppImage
./PSIIModern-x86_64.AppImage
```

You need your own unmodified, uncompressed **US/Europe ROM** (first release or Rev A). No game data from the cartridge is included.

- x86_64, glibc 2.35 or later (for example Ubuntu 22.04 or newer).
- Saves and settings are in `~/.local/share/PSIIModern/shared`.
- The file picker uses `zenity` or `kdialog`, or a built-in list without them.
- The Brazilian Portuguese translation is included.

**How far it has been tested:** one player tried town, buying, equipping, the field and battle on Bazzite. Automated checks that need no cartridge pass. The upstream cartridge comparisons have not been run on Linux, and other distributions, Steam Deck and the 3D views are largely untried.

Please report Linux problems in this fork, not to the original project. Keep a copy of your save folder if the progress matters to you.

`PSIIModern-source.tar.gz` is the source for this build, with the FM sound library.
