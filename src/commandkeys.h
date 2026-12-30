/*
 *  Window Maker window manager
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#ifndef WMCOMMANDKEYS_H
#define WMCOMMANDKEYS_H

/*
 * Keys that run a command without an entry in the root menu: the function
 * keys of a keyboard (volume, brightness, Copy, Undo, Help...).
 *
 *	CommandKeys = {
 *		XF86AudioMute = "command";
 *		XF86AudioRaiseVolume = ("command", Repeat);
 *		XF86Copy = ("command", Release);
 *	};
 *
 * The command runs once per key press. With Repeat it also runs while the key
 * is held, with Release only once the key is up: the keyboard is free then,
 * and the command can type into the focused window.
 *
 * ":RaiseLower" is not a command: it raises the focused window, or lowers it
 * if no other window obscures it. (RaiseLowerKey is for the one under the
 * pointer.)
 */

/* Replace the keys by those of the dictionary. Grabs are left to the caller. */
void wCommandKeysSet(WMPropList *dict);

/* Look the keycodes up again after a new keyboard. Grabs are left to the caller.
 * True if they changed. */
Bool wCommandKeysUpdateKeycodes(void);

/* The keysyms of the keycodes changed (xmodmap): soon look the keycodes up
 * again, and grab them if they changed */
void wCommandKeysKeymapChanged(void);

/* Grab the keys on a window's frame */
void wCommandKeysGrab(Window window);

/* Handle a key press or release; True if it was one of the keys */
Bool wCommandKeysHandle(WScreen *scr, XKeyEvent *event, unsigned int modifiers);

/*
 * The keys that run the command, as text to show in a menu, or NULL: those of
 * CommandKeys, or the ones another client grabbed and tells about in the
 * property _WMAKER_COMMAND_KEYS (UTF8_STRING) of the root window. It has a line
 * for each command: the command, a tab and the keys, as "Mod4+Shift+z".
 */
char *wCommandKeyLabel(const char *command);

/* Reads that property. True if labels may differ since the last call. */
Bool wCommandKeyLabelsUpdate(WScreen *scr);

#endif
