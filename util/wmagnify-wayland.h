/*
 * The screen of a Wayland session, for wmagnify.
 *
 * The X server of a Wayland session only has the X programs: the picture and
 * the pointer of the whole screen come from the compositor, with
 * wlr-screencopy and ext-input-observation.
 */
#ifndef WMAGNIFY_WAYLAND_H
#define WMAGNIFY_WAYLAND_H

#include <X11/Xlib.h>
#include <stdint.h>

/* A captured area: `scale` pixels, upright, for each unit of the layout. */
typedef struct {
	const uint32_t *pixels;		/* 0x00RRGGBB */
	int width, height;
	double scale;
	int x, y;			/* where it is in the layout */
	int pointerX, pointerY;		/* what it was asked for */
} WaylandImage;

typedef struct WaylandView WaylandView;
typedef void WaylandImageProc(void *data, const WaylandImage *image);
typedef void WaylandMovedProc(void);

/* False if there is no Wayland session, or its compositor lacks a protocol */
Bool waylandOpen(WaylandMovedProc *moved);

/* Handles what the compositor sent. False when the connection was lost. */
Bool waylandDispatch(void);
int waylandFd(void);

/* The pointer, in the layout of the screens. False before it is known. */
Bool waylandPointer(int *x, int *y);

WaylandView *waylandCreateView(WaylandImageProc *ready, void *data);
void waylandDestroyView(WaylandView *view);

/*
 * Captures width x height around x, y, inside the screen that has them. The
 * view then follows the changes of that area until the next request.
 */
void waylandCapture(WaylandView *view, int x, int y, int width, int height);

#endif
