# Mudlet Installer

A cross-platform installer application for [Mudlet](https://www.mudlet.org/), the MUD client. Downloads and installs Mudlet pre-configured for specific game communities.

## Download

Mudlet can be downloaded from [mudlet.org/download](https://www.mudlet.org/download). If you want a version pre-configured for a particular game, installers are available at [github.com/Mudlet/bootstrap/releases](https://github.com/Mudlet/bootstrap/releases).

## Supported Platforms

- Windows
- macOS
- Linux (AppImage)

## Game shortcuts and icons

Once Mudlet is installed, the launcher of a game with its own icon gives it a way back in, named after it, that opens Mudlet straight into the game's profile:

- **Windows:** a shortcut on the desktop and in the Start menu. Mudlet's own "Mudlet x64" shortcuts are left as they are.
- **macOS:** a small app beside Mudlet in `~/Applications`, which Spotlight finds and which can be kept in the Dock or dragged to the desktop.
- **Linux:** no shortcut, as desktops differ and Linux players can set Mudlet up as they like. Every game's launcher keeps Mudlet's AppImage in `~/.local/share/MudletInstaller` and says where it is.

A game's icons, for its launcher and for that shortcut or app, go in `icons/`. `<Game>` is the game's name in [GameList.txt](GameList.txt) with only letters, digits, `_` and `-` kept, so `Dragonfire MUD` becomes `DragonfireMUD`. A game without an icon for a platform gets Mudlet's icon on its launcher there, and no shortcut or app.

| Platform | File | What it should hold |
|---|---|---|
| Windows | `icons/<Game>.ico` | Several sizes: 16, 32, 48 and 256 pixels |
| macOS | `icons/<Game>.icns` | Sizes up to 1024 pixels, with the margin macOS icons have (the artwork about 824 of 1024 pixels) |
| Linux | `icons/<Game>.png` | One 256-pixel image |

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
