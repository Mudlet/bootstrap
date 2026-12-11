#ifndef GAMESHORTCUT_H
#define GAMESHORTCUT_H

#include <QString>

#if defined(Q_OS_WIN)
/**
 * @brief Give the game its own shortcuts, named after it, on the desktop and
 * in the Start menu, once Mudlet's installer has run.
 *
 * Mudlet's installer names its shortcuts "Mudlet x64" and files them in a
 * "Mudlet Makers" Start menu folder, which players don't think to look for
 * when they want to play the game again. These shortcuts start Mudlet the way
 * Mudlet's own do, but open the game's profile, and carry the game's icon.
 *
 * A launcher built without an icon for the game makes none, as a shortcut
 * named after the game but with Mudlet's icon would look out of place.
 *
 * A shortcut of the same name that doesn't start Mudlet is left alone.
 *
 * @param gameName The game's name, which is also its Mudlet profile's name
 * @param ptb Whether the Public Test Build of Mudlet was installed
 * @return true If at least one shortcut was made
 */
bool createGameShortcuts(const QString& gameName, bool ptb);
#endif

#if defined(Q_OS_MACOS)
/**
 * @brief Give the game an app of its own, named after it, beside Mudlet.app.
 *
 * Aliases can't pass Mudlet arguments, so the game's "shortcut" is a small
 * app that opens Mudlet with the game's profile. It carries the game's icon,
 * and like any app it can be found with Spotlight, kept in the Dock or dragged
 * to the desktop. A launcher built without an icon for the game doesn't make
 * one.
 *
 * An app of the same name that a launcher didn't make is left alone.
 *
 * @param gameName The game's name, which is also its Mudlet profile's name
 * @param mudletApp Where Mudlet.app was installed
 * @return true If the app was made
 */
bool createGameApp(const QString& gameName, const QString& mudletApp);
#endif

#endif // GAMESHORTCUT_H
