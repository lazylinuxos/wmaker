/*
 *  Window Maker window manager
 *
 *  Copyright (c) 2026 Big WindowMaker contributors
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#include "wconfig.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xlib.h>

#include "WindowMaker.h"
#include "appicon.h"
#include "dock.h"
#include "dockcontrol.h"
#include "icon.h"
#include "screen.h"
#include "window.h"
#include "workspace.h"
#include "xinerama.h"

/* The longest request, in 32 bit units: the names and a command line. */
#define REQUEST_MAX	4096
#define MAX_FIELDS	12
/* Far beyond any tile, workspace or flag. */
#define MAX_NUMBER	9999

static Atom stateAtom, requestAtom, replyAtom, utf8Atom;

static void makeAtoms(void)
{
	if (stateAtom)
		return;
	stateAtom = XInternAtom(dpy, "_WINDOWMAKER_DOCK_STATE", False);
	requestAtom = XInternAtom(dpy, "_WINDOWMAKER_DOCK_REQUEST", False);
	replyAtom = XInternAtom(dpy, "_WINDOWMAKER_DOCK_REPLY", False);
	utf8Atom = XInternAtom(dpy, "UTF8_STRING", False);
}

/* State */

typedef struct {
	char *data;
	size_t length, size;
} Text;

static void append(Text *text, const char *string, char end)
{
	size_t length = strlen(string);
	char *c;

	if (text->length + length + 2 > text->size) {
		text->size = (text->length + length + 2) * 2;
		text->data = wrealloc(text->data, text->size);
	}
	c = memcpy(text->data + text->length, string, length + 1);
	for (; *c; c++)
		if (*c == '\t' || *c == '\n')
			*c = ' ';
	text->length += length;
	text->data[text->length++] = end;
	text->data[text->length] = '\0';
}

static void appendNumber(Text *text, int number, char end)
{
	char buffer[16];

	snprintf(buffer, sizeof(buffer), "%d", number);
	append(text, buffer, end);
}

/* The tiles that fit on each side of the first one, on its monitor. */
static void appendPlace(WScreen *scr, Text *text, const char *name, WDock *dock)
{
	int size = wPreferences.icon_size;
	int head = wGetHeadForPoint(scr, wmkpoint(dock->x_pos + size / 2, dock->y_pos + size / 2));
	WMRect rect = wGetRectForHead(scr, head);

	append(text, "place", '\t');
	append(text, name, '\t');
	appendNumber(text, WMAX(0, dock->x_pos - rect.pos.x) / size, '\t');
	appendNumber(text, WMAX(0, rect.pos.x + (int)rect.size.width - dock->x_pos - size) / size, '\t');
	appendNumber(text, WMAX(0, dock->y_pos - rect.pos.y) / size, '\t');
	appendNumber(text, WMAX(0, rect.pos.y + (int)rect.size.height - dock->y_pos - size) / size, '\n');
}

static const char *placeName(WDock *dock)
{
	return dock->type == WM_DOCK ? "dock" : dock->type == WM_CLIP ? "clip" : "drawer";
}

static int iconWorkspace(WScreen *scr, WDock *dock, WAppIcon *icon)
{
	int i;

	if (dock->type != WM_CLIP || icon->omnipresent)
		return -1;
	for (i = 0; i < scr->workspace_count; i++)
		if (scr->workspaces[i]->clip == dock)
			return i;
	return -1;
}

typedef Bool IconFunction(WScreen *scr, WDock *dock, WAppIcon *icon, void *data);

static WAppIcon *eachIconOf(WScreen *scr, WDock *dock, IconFunction *function, void *data)
{
	int i;

	for (i = 1; dock && i < dock->max_icons; i++)
		if (dock->icon_array[i] && (*function)(scr, dock, dock->icon_array[i], data))
			return dock->icon_array[i];
	return NULL;
}

/* Calls function for each docked icon but the main ones, until it returns
 * True: then that is the icon returned. */
static WAppIcon *eachIcon(WScreen *scr, IconFunction *function, void *data)
{
	WDrawerChain *dc;
	WAppIcon *found = eachIconOf(scr, scr->dock, function, data);
	int i;

	for (i = 0; i < scr->workspace_count && !found; i++)
		found = eachIconOf(scr, scr->workspaces[i]->clip, function, data);
	for (dc = scr->drawers; dc && !found; dc = dc->next)
		found = eachIconOf(scr, dc->adrawer, function, data);
	return found;
}

static Bool appendIcon(WScreen *scr, WDock *dock, WAppIcon *icon, void *data)
{
	Text *text = data;

	append(text, "icon", '\t');
	append(text, placeName(dock), '\t');
	appendNumber(text, iconWorkspace(scr, dock, icon), '\t');
	appendNumber(text, icon->xindex, '\t');
	appendNumber(text, icon->yindex, '\t');
	append(text, icon->wm_instance ? icon->wm_instance : "", '\t');
	append(text, icon->wm_class ? icon->wm_class : "", '\t');
	appendNumber(text, icon->auto_launch, '\t');
	appendNumber(text, icon->running && !icon->launching, '\t');
	appendNumber(text, icon->lock, '\t');
	append(text, icon->command ? icon->command : "", '\n');
	return False;
}

static void publish(void *data)
{
	WScreen *scr = data;
	Text text = { NULL, 0, 0 };

	scr->flags.dock_state_pending = 0;
	makeAtoms();
	append(&text, "workspace", '\t');
	appendNumber(&text, scr->current_workspace, '\t');
	append(&text, scr->workspaces[scr->current_workspace]->name, '\n');
	if (scr->dock)
		appendPlace(scr, &text, "dock", scr->dock);
	if (scr->workspaces[scr->current_workspace]->clip)
		appendPlace(scr, &text, "clip", scr->workspaces[scr->current_workspace]->clip);
	eachIcon(scr, appendIcon, &text);
	if (!scr->dock_state || strcmp(scr->dock_state, text.data) != 0) {
		XChangeProperty(dpy, scr->root_win, stateAtom, utf8Atom, 8, PropModeReplace,
				(unsigned char *)text.data, text.length);
		if (scr->dock_state)
			wfree(scr->dock_state);
		scr->dock_state = text.data;
	} else {
		wfree(text.data);
	}
}

void wDockControlChanged(WScreen *scr)
{
	if (scr->flags.dock_state_pending || scr->flags.startup || !scr->workspaces)
		return;
	scr->flags.dock_state_pending = 1;
	WMAddIdleHandler(publish, scr);
}

/* Requests */

/* PLACE WORKSPACE X Y */
typedef struct {
	const char *place;
	int workspace, x, y;
	Bool first_free;	/* x and y were "-" */
} Slot;

typedef struct {
	Slot slot;
	const char *instance, *class;
} IconName;

static Bool readNumber(const char *text, int *number)
{
	char *end;
	const long value = strtol(text, &end, 10);

	*number = value;
	return end != text && *end == '\0' && labs(value) <= MAX_NUMBER;
}

static Bool readSlot(char **fields, Slot *slot)
{
	slot->place = fields[0];
	slot->x = slot->y = 0;
	slot->first_free = strcmp(fields[2], "-") == 0 && strcmp(fields[3], "-") == 0;
	return readNumber(fields[1], &slot->workspace) &&
	       (slot->first_free || (readNumber(fields[2], &slot->x) && readNumber(fields[3], &slot->y)));
}

static Bool isIcon(WScreen *scr, WDock *dock, WAppIcon *icon, void *data)
{
	const IconName *name = data;

	return icon->xindex == name->slot.x && icon->yindex == name->slot.y &&
	       strcmp(placeName(dock), name->slot.place) == 0 &&
	       iconWorkspace(scr, dock, icon) == name->slot.workspace &&
	       strcmp(icon->wm_instance ? icon->wm_instance : "", name->instance) == 0 &&
	       strcmp(icon->wm_class ? icon->wm_class : "", name->class) == 0;
}

static const char *findIcon(WScreen *scr, char **fields, WAppIcon **icon)
{
	IconName name = { .instance = fields[4], .class = fields[5] };

	if (!readSlot(fields, &name.slot))
		return "bad-request";
	*icon = eachIcon(scr, isIcon, &name);
	if (!*icon)
		return "gone";
	return (*icon)->editing ? "busy" : NULL;
}

/* Whether the clip of each workspace can take one more icon. */
static Bool clipsHaveRoom(WScreen *scr)
{
	WDock *clip;
	int i, icons;

	for (i = 0; i < scr->workspace_count; i++) {
		clip = scr->workspaces[i]->clip;
		icons = clip->icon_count;
		/* Those of every workspace are in the Clip of the current one */
		if (i != scr->current_workspace)
			icons += scr->global_icon_count;
		if (icons >= clip->max_icons)
			return False;
	}
	return True;
}

/* The dock of the slot, with room made there for an icon: a new one, or
 * `moving`. Returns an error, or NULL. */
static const char *findPlace(WScreen *scr, Slot *slot, WAppIcon *moving, WDock **dock)
{
	Bool all_clips;

	if (strcmp(slot->place, "dock") == 0)
		*dock = scr->dock;
	else if (strcmp(slot->place, "clip") == 0)
		*dock = scr->workspaces[scr->current_workspace]->clip;
	else
		return "bad-request";
	if (!*dock)
		return "no-place";
	all_clips = (*dock)->type == WM_CLIP && slot->workspace < 0;
	if ((!moving || moving->dock != *dock) && (*dock)->icon_count >= (*dock)->max_icons)
		return "full";
	if (all_clips && !(moving && moving->omnipresent) && !clipsHaveRoom(scr))
		return "full";
	if (slot->first_free)
		return wDockFirstFreeSlot(*dock, moving, all_clips, &slot->x, &slot->y) ? NULL : "full";
	if ((slot->x == 0 && slot->y == 0) || ((*dock)->type == WM_DOCK && (slot->x != 0 || slot->y < 0)))
		return "bad-request";
	return wDockMakeRoom(*dock, moving, all_clips, slot->x, &slot->y) ? NULL : "full";
}

static const char *addIcon(WScreen *scr, char **fields)
{
	WDock *dock;
	WAppIcon *icon;
	Slot slot;
	int auto_launch, lock;
	const char *error;

	if (!readSlot(fields, &slot) || !*fields[4] || !*fields[5] ||
	    !readNumber(fields[6], &auto_launch) || !readNumber(fields[7], &lock) || !*fields[8])
		return "bad-request";
	error = findPlace(scr, &slot, NULL, &dock);
	if (error)
		return error;
	icon = wDockAddApplication(dock, fields[8], fields[4], fields[5], slot.x, slot.y);
	if (!icon)
		return "full";
	icon->auto_launch = auto_launch != 0;
	icon->lock = lock != 0;
	if (dock->type == WM_CLIP && slot.workspace < 0)
		wClipMakeIconOmnipresent(icon, True);
	return NULL;
}

static const char *moveIcon(WScreen *scr, char **fields)
{
	WAppIcon *icon;
	WDock *dock;
	Slot slot;
	const char *error = findIcon(scr, fields, &icon);

	if (error)
		return error;
	/* The Dock launches what it holds */
	if (!readSlot(fields + 6, &slot) || (strcmp(slot.place, "dock") == 0 && !icon->command))
		return "bad-request";
	error = findPlace(scr, &slot, icon, &dock);
	if (error)
		return error;
	if (slot.workspace >= 0)
		wClipMakeIconOmnipresent(icon, False);
	wDockPlaceIcon(dock, icon, slot.x, slot.y);
	if (dock->type == WM_CLIP && slot.workspace < 0)
		wClipMakeIconOmnipresent(icon, True);
	return NULL;
}

static const char *removeIcon(WScreen *scr, char **fields)
{
	WAppIcon *icon;
	const char *error = findIcon(scr, fields, &icon);

	if (!error)
		wDockRemoveIcon(icon->dock, icon);
	return error;
}

static const char *setAutoLaunch(WScreen *scr, char **fields)
{
	WAppIcon *icon;
	int auto_launch;
	const char *error = findIcon(scr, fields, &icon);

	if (error)
		return error;
	if (!readNumber(fields[6], &auto_launch))
		return "bad-request";
	icon->auto_launch = auto_launch != 0;
	return NULL;
}

static const struct {
	const char *name;
	int fields;
	const char *(*run)(WScreen *, char **);
} requests[] = {
	{ "add", 9, addIcon },
	{ "move", 10, moveIcon },
	{ "remove", 6, removeIcon },
	{ "autolaunch", 7, setAutoLaunch },
};

static const char *run(WScreen *scr, char *line)
{
	char *fields[MAX_FIELDS], *field;
	int i, count = 0;

	while (count < MAX_FIELDS && (field = strsep(&line, "\t")))
		fields[count++] = field;
	for (i = 0; i < wlengthof(requests); i++)
		if (count == requests[i].fields + 1 && strcmp(fields[0], requests[i].name) == 0)
			return (*requests[i].run)(scr, fields + 1);
	return "bad-request";
}

/* The requestor may be gone by now: then the X error is only logged. */
static char *takeRequest(Window requestor)
{
	unsigned char *data = NULL;
	unsigned long items, left = 0;
	Atom type = None;
	int format;

	if (XGetWindowProperty(dpy, requestor, requestAtom, 0, REQUEST_MAX, True, utf8Atom, &type, &format,
			       &items, &left, &data) == Success && type == utf8Atom && left == 0)
		return (char *)data;
	if (data)
		XFree(data);
	return NULL;
}

Bool wDockControlHandle(XEvent *event)
{
	WScreen *scr;
	Window requestor;
	char *line, reply[32];
	const char *error;
	int length;

	makeAtoms();
	if (event->xclient.message_type != requestAtom || event->xclient.format != 32)
		return False;
	scr = wScreenForRootWindow(event->xclient.window);
	requestor = (Window) event->xclient.data.l[0];
	if (!scr)
		return True;
	line = takeRequest(requestor);
	/* A dialog or a drag holds on to icons. */
	if (!line)
		error = "bad-request";
	else if (scr->flags.startup || !WCHECK_STATE(WSTATE_NORMAL))
		error = "busy";
	else
		error = run(scr, line);
	if (line)
		XFree(line);
	if (!error) {
		wDockControlChanged(scr);
		wScreenSaveState(scr);
	}
	length = snprintf(reply, sizeof(reply), "%s%s", error ? "error\t" : "ok", error ? error : "");
	XChangeProperty(dpy, requestor, replyAtom, utf8Atom, 8, PropModeReplace, (unsigned char *)reply, length);
	return True;
}
