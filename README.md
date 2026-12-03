# Mudlet Installer

A cross-platform installer application for [Mudlet](https://www.mudlet.org/), the MUD client. Downloads and installs Mudlet pre-configured for specific game communities.

## Download

Mudlet can be downloaded from [mudlet.org/download](https://www.mudlet.org/download). If you want a version pre-configured for a particular game, installers are available at [github.com/Mudlet/bootstrap/releases](https://github.com/Mudlet/bootstrap/releases).

## Supported Platforms

- Windows
- macOS
- Linux (AppImage)

## Game shortcuts and icons (Windows)

Once Mudlet is installed, the Windows launcher adds a shortcut named after the game, on the desktop and in the Start menu, that opens Mudlet straight into the game's profile. Mudlet's own "Mudlet x64" shortcuts are left as they are.

A game can have its own icon for its launcher and that shortcut: add it as `icons/<Game>.ico`. `<Game>` is the game's name in [GameList.txt](GameList.txt) with only letters, digits, `_` and `-` kept, so `Dragonfire MUD` becomes `icons/DragonfireMUD.ico`. Use a square image holding several sizes (16, 32, 48 and 256 pixels). Games without one get Mudlet's icon.

## Building

Requires Qt 6.9+ with Core, Widgets, Network, and StateMachine modules.

```bash
cmake -B build
cmake --build build
```

## Acknowledgements

Windows code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

## License

MudletInstaller is licensed under the GNU General Public License, version 2 or (at your option) any later version, the same as [Mudlet](https://github.com/Mudlet/Mudlet). See [COPYING](COPYING).
