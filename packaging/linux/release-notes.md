An **unofficial Linux build** of [PSIIModern](https://github.com/carbiecarbie/psiimodern) by carbiecarbie. The game is their work. This fork adds what it needs to run on Linux, offered back in [pull request 2](https://github.com/carbiecarbie/psiimodern/pull/2).

It is built from upstream `main` at `9f5052b`, which is newer than the 1.1.1 Windows release and includes the Language page.

```sh
chmod +x PSIIModern-x86_64.AppImage
./PSIIModern-x86_64.AppImage
```

You need your own unmodified, uncompressed **US/Europe ROM** (first release or Rev A). No game data from the cartridge is included.

- x86_64, glibc 2.35 or later (for example Ubuntu 22.04 or newer).
- Saves and settings are in `~/.local/share/PSIIModern/shared`, the same folder as in 1.1.1-linux.1. Keep a copy before updating.
- The file picker uses `zenity` or `kdialog`, or a built-in list without them.
- The Brazilian Portuguese translation is included.

**How far it has been tested:** automated checks that need no cartridge pass, and the 14 recordings that start without a save end with the same save digests as on Windows. This build has had no hands-on play that is recorded here. The 3D views, the CRT effect, Steam Deck and most distributions are untried.

Please report Linux problems in this fork, not to the original project.

`PSIIModern-source.tar.gz` is the source for this build, with the FM sound library.
