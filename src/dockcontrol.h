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

#ifndef WMDOCKCONTROL_H_
#define WMDOCKCONTROL_H_

/*
 * What is docked, for programs that manage dockapps (the DockApp Center).
 *
 * The root window's _WINDOWMAKER_DOCK_STATE (UTF8_STRING) has one line per
 * fact, with tabs between the fields:
 *
 *   workspace  NUMBER  NAME          the one shown now
 *   place  dock|clip  LEFT  RIGHT  UP  DOWN
 *                                    a place that exists, and how many tiles
 *                                    fit on each side of its first one
 *   icon  PLACE  WORKSPACE  X  Y  INSTANCE  CLASS  AUTOLAUNCH  RUNNING  LOCKED  COMMAND
 *
 * PLACE is dock, clip or drawer. WORKSPACE is -1 for the Dock, a drawer and
 * a Clip icon present in all of them. X and Y count tiles from the first one.
 *
 * To change it, a client writes a line in _WINDOWMAKER_DOCK_REQUEST of a
 * window of its own and sends the root window a _WINDOWMAKER_DOCK_REQUEST
 * client message with that window. ICON is the first six fields of the icon
 * (PLACE to CLASS); X and Y are "-" for the first free place; WORKSPACE is
 * -1 for all of them, else the Clip is the one shown now:
 *
 *   add  PLACE  WORKSPACE  X  Y  INSTANCE  CLASS  AUTOLAUNCH  LOCKED  COMMAND
 *   move  ICON  PLACE  WORKSPACE  X  Y
 *   remove  ICON
 *   autolaunch  ICON  0|1
 *
 * An icon in the way moves on, with the ones right after it. "remove" ends a
 * dockapp; any other program goes on without its icon in the Dock. An icon
 * without a command does not move to the Dock. The answer is
 * in _WINDOWMAKER_DOCK_REPLY of the same window: "ok", or "error" and one of
 * bad-request, no-place, full, gone or busy. A locked icon is removed too: it
 * is for the client to ask first.
 */

/* True if the client message was a request. */
Bool wDockControlHandle(XEvent *event);

/* Something docked changed: the state is published once for all of a turn. */
void wDockControlChanged(WScreen *scr);

#endif
