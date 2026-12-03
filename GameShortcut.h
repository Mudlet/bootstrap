#ifndef GAMESHORTCUT_H
#define GAMESHORTCUT_H

#include <QString>

/**
 * @brief Give the game its own shortcuts, named after it, on the desktop and
 * in the Start menu (Windows only), once Mudlet's installer has run.
 *
 * Mudlet's installer names its shortcuts "Mudlet x64" and files them in a
 * "Mudlet Makers" Start menu folder, which players don't think to look for
 * when they want to play the game again. These shortcuts start Mudlet the way
 * Mudlet's own do, but open the game's profile, and carry the game's icon if
 * the launcher was built with one.
 *
 * A shortcut of the same name that doesn't start Mudlet is left alone.
 *
 * @param gameName The game's name, which is also its Mudlet profile's name
 * @param ptb Whether the Public Test Build of Mudlet was installed
 * @return true If at least one shortcut was made
 */
bool createGameShortcuts(const QString& gameName, bool ptb);

#endif // GAMESHORTCUT_H
