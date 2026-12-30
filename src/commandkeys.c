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

#include "wconfig.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/XKBlib.h>

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "WindowMaker.h"
#include "window.h"
#include "framewin.h"
#include "stacking.h"
#include "main.h"
#include "misc.h"
#include "keybind.h"
#include "startup.h"
#include "xmodifier.h"
#include "keytree.h"
#include "screen.h"
#include "commandkeys.h"

/* Least time between two runs while the key is held */
#define REPEAT_MSEC 100
/* How late an auto-repeat may come; later, the key was released in the meantime */
#define REPEAT_MARGIN_MSEC 250
/* Auto-repeat delay and interval of the X server, where XKB does not tell them */
#define DEFAULT_REPEAT_DELAY 660
#define DEFAULT_REPEAT_INTERVAL 40
/* Keymap changes come in bursts (xmodmap makes one per line): wait for the last */
#define KEYMAP_SETTLE_MSEC 200
/* Keycodes of one keysym (XF86AudioPlay is on 172, 208 and 215 with evdev) */
#define MAX_KEYCODES 4

typedef enum {
	RUN_ON_PRESS,
	RUN_REPEATED,
	RUN_ON_RELEASE
} RunMode;

typedef struct CommandKey {
	struct CommandKey *next;
	unsigned int modifier;
	KeySym keysym;
	int nkeycodes;
	KeyCode keycodes[MAX_KEYCODES];
	RunMode mode;
	char *command;
	/* The keycode that is down (0: none), when it was last seen and its command last run */
	KeyCode down;
	Time seen;
	Time run;
	/* It was seen again since it went down: the next auto-repeat is an interval away */
	Bool repeated;
} CommandKey;

static CommandKey *commandKeys = NULL;

/* False if the server reports auto-repeat as KeyRelease + KeyPress pairs */
static Bool detectableAutoRepeat = False;

/* Auto-repeat of the keyboard, read again on every new press (xset r rate) */
static unsigned int repeatDelay = DEFAULT_REPEAT_DELAY;
static unsigned int repeatInterval = DEFAULT_REPEAT_INTERVAL;

/* Keymap changes are waited on to settle */
static WMHandlerID keymapTimer = NULL;

/* The keys were compared to the shortcuts since they were set */
static Bool conflictsChecked = False;

/* _WMAKER_COMMAND_KEYS as last read, and whether CommandKeys were set since */
static char *foreignKeys = NULL;
static Bool labelsChanged = True;

static void runCommand(WScreen *scr, const char *command)
{
	WWindow *wwin = scr->focused_window;

	if (*command != ':') {
		ExecuteShellCommand(scr, command);
	} else if (strcasecmp(command, ":RaiseLower") == 0) {
		if (wwin && wwin->flags.mapped && wwin->flags.focused)
			wRaiseLowerFrame(wwin->frame->core);
	} else {
		wwarning(_("invalid item \"%s\" in option \"%s\""), command, "CommandKeys");
	}
}

static Bool parseKey(const char *text, unsigned int *modifier, KeySym *keysym)
{
	char buf[MAX_SHORTCUT_LENGTH];
	char *b = buf, *k;
	KeySym ksym;

	if (wstrlcpy(buf, text, sizeof(buf)) >= sizeof(buf))
		return False;
	*modifier = 0;
	while ((k = strchr(b, '+')) != NULL) {
		int m;

		*k = 0;
		m = wXModifierFromKey(b);
		if (m < 0)
			return False;
		*modifier |= m;
		b = k + 1;
	}
	ksym = XStringToKeysym(b);
	if (ksym == NoSymbol)
		return False;
	*keysym = ksym;
	return True;
}

/*
 * The keycodes that have the keysym unshifted in the first group (up to
 * MAX_KEYCODES), or else the one XKeysymToKeycode() gives: a keysym only on
 * a shifted level is then grabbed on its key with the modifiers given, so
 * "exclam" is a plain "1" on a US keyboard. Not on this keyboard: fine, the
 * list is for several of them, and it is looked up again when the keymap
 * changes. True if the keycodes are not the ones the key had.
 */
static Bool findKeycodes(CommandKey *key, const KeySym *map, int min_kc, int max_kc, int per)
{
	KeyCode old[MAX_KEYCODES];
	int nold = key->nkeycodes;
	int kc;

	memcpy(old, key->keycodes, sizeof(old));
	key->nkeycodes = 0;
	if (map) {
		for (kc = min_kc; kc <= max_kc && key->nkeycodes < MAX_KEYCODES; kc++)
			if (map[(kc - min_kc) * per] == key->keysym)
				key->keycodes[key->nkeycodes++] = kc;
	}
	if (key->nkeycodes == 0) {
		kc = XKeysymToKeycode(dpy, key->keysym);
		if (kc != 0)
			key->keycodes[key->nkeycodes++] = kc;
	}
	if (key->nkeycodes == nold && memcmp(old, key->keycodes, nold * sizeof(KeyCode)) == 0)
		return False;
	key->down = 0;
	return True;
}

Bool wCommandKeysUpdateKeycodes(void)
{
	CommandKey *ptr;
	KeySym *map;
	int min_kc, max_kc, per = 0;
	Bool changed = False;

	XDisplayKeycodes(dpy, &min_kc, &max_kc);
	map = XGetKeyboardMapping(dpy, min_kc, max_kc - min_kc + 1, &per);
	for (ptr = commandKeys; ptr; ptr = ptr->next)
		if (findKeycodes(ptr, map, min_kc, max_kc, per))
			changed = True;
	if (map)
		XFree(map);
	return changed;
}

/* The grabs of every frame again, as when the keys are set */
static void regrabFrames(void)
{
	int j;

	for (j = 0; j < w_global.screen_count; j++) {
		WScreen *scr = wScreenWithNumber(j);
		WWindow *wwin;

		for (wwin = scr->focused_window; wwin != NULL; wwin = wwin->prev) {
			XUngrabKey(dpy, AnyKey, AnyModifier, wwin->frame->core->window);
			if (!WFLAGP(wwin, no_bind_keys))
				wWindowSetKeyGrabs(wwin);
		}
	}
}

static void keymapSettled(void *data)
{
	(void) data;

	keymapTimer = NULL;
	if (wCommandKeysUpdateKeycodes())
		regrabFrames();
}

void wCommandKeysKeymapChanged(void)
{
	if (!commandKeys)
		return;
	if (keymapTimer)
		WMDeleteTimerHandler(keymapTimer);
	keymapTimer = WMAddTimerHandler(KEYMAP_SETTLE_MSEC, keymapSettled, NULL);
}

static Bool hasKeycode(const CommandKey *key, KeyCode keycode)
{
	int i;

	for (i = 0; i < key->nkeycodes; i++)
		if (key->keycodes[i] == keycode)
			return True;
	return False;
}

/* Without detectable auto-repeat, a held key is a release and a press at the same time */
static Bool isAutoRepeatRelease(XKeyEvent *event)
{
	XEvent next;

	if (detectableAutoRepeat || !XEventsQueued(dpy, QueuedAfterReading))
		return False;
	XPeekEvent(dpy, &next);
	return next.type == KeyPress && next.xkey.keycode == event->keycode
		&& next.xkey.time == event->time;
}

/* The auto-repeat that will come while a key just pressed is held */
static void readRepeatRate(void)
{
	unsigned int delay, interval;

	if (XkbGetAutoRepeatRate(dpy, XkbUseCoreKbd, &delay, &interval)) {
		repeatDelay = delay;
		repeatInterval = interval;
	}
}

/*
 * A press of a key that is down is an auto-repeat if it is not much later
 * than one is due: the delay after the press, the interval after an
 * auto-repeat. Later, the release was lost (the grab window was unmapped, or
 * a menu took it) and the key was pressed again. Earlier is not told apart:
 * auto-repeat may come from the client of a VNC or nested server, at its
 * own rate.
 */
static Bool isAutoRepeat(const CommandKey *key, Time time)
{
	unsigned int due = key->repeated ? repeatInterval : repeatDelay;

	/* server time is 32 bits: it wraps around after 49 days */
	return (unsigned int) (time - key->seen) <= due + REPEAT_MARGIN_MSEC;
}

void wCommandKeysSet(WMPropList *dict)
{
	WMPropList *keys;
	CommandKey *ptr;
	int i;

	labelsChanged = True;
	while (commandKeys) {
		ptr = commandKeys;
		commandKeys = ptr->next;
		wfree(ptr->command);
		wfree(ptr);
	}

	if (!dict || !WMIsPLDictionary(dict))
		return;

	/* Pressing a held key is then told from pressing it again */
	detectableAutoRepeat = XkbSetDetectableAutoRepeat(dpy, True, NULL);

	keys = WMGetPLDictionaryKeys(dict);
	for (i = 0; i < WMGetPropListItemCount(keys); i++) {
		WMPropList *plkey = WMGetFromPLArray(keys, i);
		WMPropList *value = WMGetFromPLDictionary(dict, plkey);
		const char *name = WMGetFromPLString(plkey);
		const char *command = NULL, *mode = NULL;
		unsigned int modifier;
		KeySym keysym;

		if (value && WMIsPLArray(value)) {
			WMPropList *item = WMGetFromPLArray(value, 0);

			if (item && WMIsPLString(item))
				command = WMGetFromPLString(item);
			if (WMGetPropListItemCount(value) > 1) {
				item = WMGetFromPLArray(value, 1);
				if (item && WMIsPLString(item))
					mode = WMGetFromPLString(item);
			}
		} else if (value && WMIsPLString(value)) {
			command = WMGetFromPLString(value);
		}

		if (!command || !*command || !parseKey(name, &modifier, &keysym)) {
			wwarning(_("invalid item \"%s\" in option \"%s\""), name, "CommandKeys");
			continue;
		}
		if (strcasecmp(command, "None") == 0)
			continue;

		ptr = wmalloc(sizeof(*ptr));
		ptr->modifier = modifier;
		ptr->keysym = keysym;
		ptr->command = wstrdup(command);
		ptr->mode = RUN_ON_PRESS;
		if (mode && strcasecmp(mode, "Repeat") == 0)
			ptr->mode = RUN_REPEATED;
		else if (mode && strcasecmp(mode, "Release") == 0)
			ptr->mode = RUN_ON_RELEASE;
		else if (mode)
			wwarning(_("invalid item \"%s\" in option \"%s\""), mode, "CommandKeys");
		ptr->next = commandKeys;
		commandKeys = ptr;
	}
	WMReleasePropList(keys);
	wCommandKeysUpdateKeycodes();
	conflictsChecked = False;
}

/* CommandKeys come before the other shortcuts: say which ones they hide */
static void warnConflicts(void)
{
	CommandKey *ptr;
	int i;

	for (ptr = commandKeys; ptr; ptr = ptr->next)
		for (i = 0; i < ptr->nkeycodes; i++)
			if (wKeyTreeFind(wKeyTreeRoot, ptr->modifier, ptr->keycodes[i])) {
				wwarning(_("key \"%s\" in option \"%s\" hides another shortcut"),
					 XKeysymToString(ptr->keysym), "CommandKeys");
				break;
			}
}

void wCommandKeysGrab(Window window)
{
	CommandKey *ptr;
	int i;

	if (!conflictsChecked) {
		conflictsChecked = True;
		warnConflicts();
	}
	for (ptr = commandKeys; ptr; ptr = ptr->next) {
		for (i = 0; i < ptr->nkeycodes; i++) {
			KeyCode kc = ptr->keycodes[i];

			XGrabKey(dpy, kc, ptr->modifier, window, True, GrabModeAsync, GrabModeAsync);
			XGrabKey(dpy, kc, ptr->modifier | LockMask, window, True, GrabModeAsync, GrabModeAsync);
#ifdef NUMLOCK_HACK
			wHackedGrabKey(kc, ptr->modifier, window, True, GrabModeAsync, GrabModeAsync);
#endif
		}
	}
}

Bool wCommandKeysHandle(WScreen *scr, XKeyEvent *event, unsigned int modifiers)
{
	CommandKey *ptr, *other;

	if (event->type == KeyRelease) {
		for (ptr = commandKeys; ptr; ptr = ptr->next)
			if (ptr->down == event->keycode)
				break;
		if (!ptr)
			return False;
		if (isAutoRepeatRelease(event))
			return True;
		ptr->down = 0;
		if (ptr->mode == RUN_ON_RELEASE)
			runCommand(scr, ptr->command);
		return True;
	}

	for (ptr = commandKeys; ptr; ptr = ptr->next) {
		if (ptr->modifier == modifiers && hasKeycode(ptr, event->keycode))
			break;
	}
	if (!ptr)
		return False;

	if (ptr->down == event->keycode && isAutoRepeat(ptr, event->time)) {
		ptr->seen = event->time;
		ptr->repeated = True;
		if (ptr->mode == RUN_REPEATED && event->time - ptr->run >= REPEAT_MSEC) {
			ptr->run = event->time;
			runCommand(scr, ptr->command);
		}
		return True;
	}
	/* One key is down once: not also with the modifiers it had before */
	for (other = commandKeys; other; other = other->next)
		if (other != ptr && other->down == event->keycode)
			other->down = 0;
	ptr->down = event->keycode;
	ptr->seen = ptr->run = event->time;
	ptr->repeated = False;
	readRepeatRate();
	if (ptr->mode != RUN_ON_RELEASE)
		runCommand(scr, ptr->command);
	return True;
}

Bool wCommandKeyLabelsUpdate(WScreen *scr)
{
	Atom property = XInternAtom(dpy, "_WMAKER_COMMAND_KEYS", False);
	Atom type;
	int format;
	unsigned long count, left;
	unsigned char *data = NULL;
	Bool changed = labelsChanged;

	if (XGetWindowProperty(dpy, scr->root_win, property, 0, 4096, False,
			       XInternAtom(dpy, "UTF8_STRING", False), &type, &format,
			       &count, &left, &data) == Success && data && format != 8) {
		XFree(data);
		data = NULL;
	}
	if (strcmp(data ? (char *) data : "", foreignKeys ? foreignKeys : "") != 0) {
		wfree(foreignKeys);
		foreignKeys = data ? wstrdup((char *) data) : NULL;
		changed = True;
	}
	if (data)
		XFree(data);
	labelsChanged = False;
	return changed;
}

char *wCommandKeyLabel(const char *command)
{
	char buf[MAX_SHORTCUT_LENGTH];
	size_t length = strlen(command);
	const char *line;
	CommandKey *ptr;

	for (ptr = commandKeys; ptr; ptr = ptr->next)
		if (strcmp(ptr->command, command) == 0
		    && GetCanonicalShortcutLabel(ptr->modifier, ptr->keysym, buf, sizeof(buf)))
			return GetShortcutString(buf);

	for (line = foreignKeys; line; line = strchr(line, '\n')) {
		size_t end;

		if (*line == '\n')
			line++;
		end = strcspn(line, "\n");
		if (end > length + 1 && end - length - 1 < sizeof(buf)
		    && strncmp(line, command, length) == 0 && line[length] == '\t') {
			memcpy(buf, line + length + 1, end - length - 1);
			buf[end - length - 1] = '\0';
			return GetShortcutString(buf);
		}
	}
	return NULL;
}
