/*
 * The screen of a Wayland session, for wmagnify.
 */
#include <config.h>

#include <WINGs/WUtil.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "ext-input-observation-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"
#include "wmagnify-wayland.h"

/* An output that is off refuses captures: try again after a while */
#define RETRY_DELAY 500

typedef struct Output {
	struct Output *next;
	uint32_t name;
	struct wl_output *output;
	struct zxdg_output_v1 *xdg;
	int x, y, width, height;	/* in the layout */
	int transform;
} Output;

typedef struct {
	struct wl_buffer *buffer;
	void *data;
	size_t size;
	uint32_t format;
	int width, height, stride;
} ShmBuffer;

struct WaylandView {
	WaylandImageProc *ready;
	void *data;

	struct zwlr_screencopy_frame_v1 *frame;
	Bool waiting;		/* for a change of the area, not for a picture */
	Bool again;		/* asked for another area meanwhile */
	Bool inverted;
	WMHandlerID retry;
	ShmBuffer shm;
	uint32_t *pixels;
	size_t pixelsSize;

	int x, y, width, height;	/* the request */
	int gx, gy, gw, gh;		/* the area in the layout */
	int transform;
	int askedX, askedY;		/* what the frame was made for */
};

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct zxdg_output_manager_v1 *xdgOutputs;
static struct zwlr_screencopy_manager_v1 *screencopy;
static struct zwlr_layer_shell_v1 *layerShell;
static struct ext_input_observation_manager_v1 *observation;

static Output *outputs;

/* The pointer is told relative to a surface: one transparent pixel in the
 * corner of an output, that takes no input. */
static struct {
	Output *output;
	struct wl_surface *surface;
	struct zwlr_layer_surface_v1 *layer;
	struct wl_pointer *pointer;
	struct ext_input_position_observer_v1 *observer;
	ShmBuffer shm;
} probe;

static WaylandMovedProc *movedProc;
static Bool pointerKnown;
static int pointerX, pointerY;

static void placeProbe(void);

/* ---- shared memory ------------------------------------------------------ */

static void freeShmBuffer(ShmBuffer *b)
{
	if (b->buffer)
		wl_buffer_destroy(b->buffer);
	if (b->data)
		munmap(b->data, b->size);
	memset(b, 0, sizeof(*b));
}

static Bool allocShmBuffer(ShmBuffer *b, uint32_t format, int width, int height, int stride)
{
	struct wl_shm_pool *pool;
	size_t size = (size_t)stride * height;
	void *data;
	int fd;

	if (b->buffer && b->format == format && b->width == width && b->height == height && b->stride == stride)
		return True;
	freeShmBuffer(b);

	fd = memfd_create("wmagnify", MFD_CLOEXEC);
	if (fd < 0)
		return False;
	if (ftruncate(fd, size) < 0 ||
	    (data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
		close(fd);
		return False;
	}
	pool = wl_shm_create_pool(shm, fd, size);
	close(fd);
	b->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, format);
	wl_shm_pool_destroy(pool);
	b->data = data;
	b->size = size;
	b->format = format;
	b->width = width;
	b->height = height;
	b->stride = stride;
	return True;
}

/* ---- captures ----------------------------------------------------------- */

static Output *outputAt(int x, int y)
{
	Output *o;

	for (o = outputs; o; o = o->next)
		if (x >= o->x && x < o->x + o->width && y >= o->y && y < o->y + o->height)
			return o;
	return outputs;
}

static int clamp(int value, int min, int max)
{
	return value > max ? max : value < min ? min : value;
}

static void startFrame(WaylandView *view, Bool wait);

static void retryFrame(void *data)
{
	WaylandView *view = data;

	view->retry = NULL;
	startFrame(view, False);
	wl_display_flush(display);
}

static void endFrame(WaylandView *view)
{
	if (view->frame)
		zwlr_screencopy_frame_v1_destroy(view->frame);
	view->frame = NULL;
}

static void failFrame(WaylandView *view)
{
	endFrame(view);
	if (!view->retry)
		view->retry = WMAddTimerHandler(RETRY_DELAY, retryFrame, view);
}

static void frameBuffer(void *data, struct zwlr_screencopy_frame_v1 *frame,
			uint32_t format, uint32_t width, uint32_t height, uint32_t stride)
{
	static Bool unknownFormat = False;
	WaylandView *view = data;

	switch (format) {
	case WL_SHM_FORMAT_XRGB8888:
	case WL_SHM_FORMAT_ARGB8888:
	case WL_SHM_FORMAT_XBGR8888:
	case WL_SHM_FORMAT_ABGR8888:
	case WL_SHM_FORMAT_XRGB2101010:
	case WL_SHM_FORMAT_ARGB2101010:
	case WL_SHM_FORMAT_XBGR2101010:
	case WL_SHM_FORMAT_ABGR2101010:
		break;
	default:
		if (!unknownFormat)
			wwarning("the compositor captures in an unknown format (0x%08x)", format);
		unknownFormat = True;
		endFrame(view);
		return;
	}
	if (!allocShmBuffer(&view->shm, format, width, height, stride)) {
		werror("could not allocate the capture");
		failFrame(view);
		return;
	}
	if (view->waiting)
		zwlr_screencopy_frame_v1_copy_with_damage(frame, view->shm.buffer);
	else
		zwlr_screencopy_frame_v1_copy(frame, view->shm.buffer);
}

static void frameFlags(void *data, struct zwlr_screencopy_frame_v1 *frame, uint32_t flags)
{
	WaylandView *view = data;

	(void)frame;
	view->inverted = (flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) != 0;
}

static inline uint32_t toRGB(uint32_t p, uint32_t format)
{
	switch (format) {
	case WL_SHM_FORMAT_XBGR8888:
	case WL_SHM_FORMAT_ABGR8888:
		return ((p & 0xff) << 16) | (p & 0xff00) | ((p >> 16) & 0xff);
	case WL_SHM_FORMAT_XRGB2101010:
	case WL_SHM_FORMAT_ARGB2101010:
		return ((p >> 6) & 0xff0000) | ((p >> 4) & 0xff00) | ((p >> 2) & 0xff);
	case WL_SHM_FORMAT_XBGR2101010:
	case WL_SHM_FORMAT_ABGR2101010:
		return ((p << 14) & 0xff0000) | ((p >> 4) & 0xff00) | ((p >> 22) & 0xff);
	default:
		return p & 0xffffff;
	}
}

/* The capture has the orientation of the output: turns it upright */
static Bool uprightPixels(WaylandView *view, WaylandImage *image)
{
	const ShmBuffer *b = &view->shm;
	Bool turned = (view->transform & 1) != 0;
	int w = turned ? b->height : b->width, h = turned ? b->width : b->height;
	size_t size = (size_t)w * h * sizeof(uint32_t);
	int x, y;

	if (view->pixelsSize != size) {
		free(view->pixels);
		view->pixels = malloc(size);
		view->pixelsSize = view->pixels ? size : 0;
		if (!view->pixels)
			return False;
	}
	for (y = 0; y < b->height; y++) {
		int row = view->inverted ? b->height - 1 - y : y;
		const uint32_t *src = (const uint32_t *)((const char *)b->data + (size_t)row * b->stride);

		for (x = 0; x < b->width; x++) {
			int dx, dy;

			switch (view->transform) {
			default:
			case WL_OUTPUT_TRANSFORM_NORMAL:      dx = x;         dy = y;         break;
			case WL_OUTPUT_TRANSFORM_90:          dx = w - 1 - y; dy = x;         break;
			case WL_OUTPUT_TRANSFORM_180:         dx = w - 1 - x; dy = h - 1 - y; break;
			case WL_OUTPUT_TRANSFORM_270:         dx = y;         dy = h - 1 - x; break;
			case WL_OUTPUT_TRANSFORM_FLIPPED:     dx = w - 1 - x; dy = y;         break;
			case WL_OUTPUT_TRANSFORM_FLIPPED_90:  dx = y;         dy = x;         break;
			case WL_OUTPUT_TRANSFORM_FLIPPED_180: dx = x;         dy = h - 1 - y; break;
			case WL_OUTPUT_TRANSFORM_FLIPPED_270: dx = w - 1 - y; dy = h - 1 - x; break;
			}
			view->pixels[(size_t)dy * w + dx] = toRGB(src[x], b->format);
		}
	}
	image->pixels = view->pixels;
	image->width = w;
	image->height = h;
	return True;
}

static void frameReady(void *data, struct zwlr_screencopy_frame_v1 *frame,
		       uint32_t secHi, uint32_t secLo, uint32_t nsec)
{
	WaylandView *view = data;
	WaylandImage image;
	Bool again = view->again;

	(void)frame;
	(void)secHi;
	(void)secLo;
	(void)nsec;
	endFrame(view);
	if (uprightPixels(view, &image)) {
		image.scale = (double)image.width / view->gw;
		image.x = view->gx;
		image.y = view->gy;
		image.pointerX = view->askedX;
		image.pointerY = view->askedY;
		view->ready(view->data, &image);
	}
	startFrame(view, !again);
}

static void frameFailed(void *data, struct zwlr_screencopy_frame_v1 *frame)
{
	(void)frame;
	failFrame(data);
}

static void frameDamage(void *data, struct zwlr_screencopy_frame_v1 *frame,
			uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	(void)data;
	(void)frame;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static const struct zwlr_screencopy_frame_v1_listener frameListener = {
	.buffer = frameBuffer,
	.flags = frameFlags,
	.ready = frameReady,
	.failed = frameFailed,
	.damage = frameDamage
};

static void startFrame(WaylandView *view, Bool wait)
{
	Output *o = outputAt(view->x, view->y);

	view->again = False;
	if (!o || o->width <= 0 || o->height <= 0) {
		failFrame(view);
		return;
	}
	view->gw = view->width < o->width ? view->width : o->width;
	view->gh = view->height < o->height ? view->height : o->height;
	view->gx = clamp(view->x - view->gw / 2, o->x, o->x + o->width - view->gw);
	view->gy = clamp(view->y - view->gh / 2, o->y, o->y + o->height - view->gh);
	view->transform = o->transform;
	view->askedX = view->x;
	view->askedY = view->y;
	view->waiting = wait;
	view->inverted = False;
	view->frame = zwlr_screencopy_manager_v1_capture_output_region(screencopy, 0, o->output,
								       view->gx - o->x, view->gy - o->y,
								       view->gw, view->gh);
	zwlr_screencopy_frame_v1_add_listener(view->frame, &frameListener, view);
}

WaylandView *waylandCreateView(WaylandImageProc *ready, void *data)
{
	WaylandView *view = wmalloc(sizeof(WaylandView));

	view->ready = ready;
	view->data = data;
	return view;
}

void waylandDestroyView(WaylandView *view)
{
	endFrame(view);
	if (view->retry)
		WMDeleteTimerHandler(view->retry);
	freeShmBuffer(&view->shm);
	free(view->pixels);
	wfree(view);
	wl_display_flush(display);
}

void waylandCapture(WaylandView *view, int x, int y, int width, int height)
{
	view->x = x;
	view->y = y;
	view->width = width;
	view->height = height;

	if (view->frame && !view->waiting) {
		/* one at a time: the pointer moves more often than the screen is drawn */
		view->again = True;
		return;
	}
	endFrame(view);
	if (view->retry)
		return;
	startFrame(view, False);
	wl_display_flush(display);
}

/* ---- outputs ------------------------------------------------------------ */

static void outputGeometry(void *data, struct wl_output *output, int32_t x, int32_t y,
			   int32_t physicalWidth, int32_t physicalHeight, int32_t subpixel,
			   const char *make, const char *model, int32_t transform)
{
	Output *o = data;

	(void)output;
	(void)x;
	(void)y;
	(void)physicalWidth;
	(void)physicalHeight;
	(void)subpixel;
	(void)make;
	(void)model;
	o->transform = transform;
}

static void outputMode(void *data, struct wl_output *output, uint32_t flags,
		       int32_t width, int32_t height, int32_t refresh)
{
	(void)data;
	(void)output;
	(void)flags;
	(void)width;
	(void)height;
	(void)refresh;
}

static void outputDone(void *data, struct wl_output *output)
{
	(void)data;
	(void)output;
}

static void outputScale(void *data, struct wl_output *output, int32_t scale)
{
	(void)data;
	(void)output;
	(void)scale;
}

static const struct wl_output_listener outputListener = {
	.geometry = outputGeometry,
	.mode = outputMode,
	.done = outputDone,
	.scale = outputScale
};

static void xdgOutputPosition(void *data, struct zxdg_output_v1 *xdg, int32_t x, int32_t y)
{
	Output *o = data;

	(void)xdg;
	o->x = x;
	o->y = y;
}

static void xdgOutputSize(void *data, struct zxdg_output_v1 *xdg, int32_t width, int32_t height)
{
	Output *o = data;

	(void)xdg;
	o->width = width;
	o->height = height;
}

static void xdgOutputDone(void *data, struct zxdg_output_v1 *xdg)
{
	(void)data;
	(void)xdg;
}

static void xdgOutputText(void *data, struct zxdg_output_v1 *xdg, const char *text)
{
	(void)data;
	(void)xdg;
	(void)text;
}

static const struct zxdg_output_v1_listener xdgOutputListener = {
	.logical_position = xdgOutputPosition,
	.logical_size = xdgOutputSize,
	.done = xdgOutputDone,
	.name = xdgOutputText,
	.description = xdgOutputText
};

static void watchOutput(Output *o)
{
	if (!xdgOutputs || o->xdg)
		return;
	o->xdg = zxdg_output_manager_v1_get_xdg_output(xdgOutputs, o->output);
	zxdg_output_v1_add_listener(o->xdg, &xdgOutputListener, o);
}

/* ---- pointer ------------------------------------------------------------ */

static void removeProbe(void)
{
	if (probe.observer)
		ext_input_position_observer_v1_destroy(probe.observer);
	if (probe.layer)
		zwlr_layer_surface_v1_destroy(probe.layer);
	if (probe.surface)
		wl_surface_destroy(probe.surface);
	probe.observer = NULL;
	probe.layer = NULL;
	probe.surface = NULL;
	probe.output = NULL;
}

static void observerPosition(void *data, struct ext_input_position_observer_v1 *observer,
			     struct wl_surface *surface, uint32_t instance, int32_t x, int32_t y)
{
	int px, py;

	(void)data;
	(void)observer;
	(void)surface;
	(void)instance;
	/* wlmaker sends 24.8 fixed point, whatever the protocol says */
	px = probe.output->x + (x >> 8);
	py = probe.output->y + (y >> 8);
	if (pointerKnown && px == pointerX && py == pointerY)
		return;
	pointerKnown = True;
	pointerX = px;
	pointerY = py;
	movedProc();
}

static const struct ext_input_position_observer_v1_listener observerListener = {
	.position = observerPosition
};

static void layerConfigure(void *data, struct zwlr_layer_surface_v1 *layer, uint32_t serial,
			   uint32_t width, uint32_t height)
{
	(void)data;
	(void)width;
	(void)height;
	zwlr_layer_surface_v1_ack_configure(layer, serial);
	wl_surface_attach(probe.surface, probe.shm.buffer, 0, 0);
	wl_surface_commit(probe.surface);
	if (probe.observer)
		return;
	/* created on a mapped surface, so the compositor can answer with the current position */
	probe.observer = ext_input_observation_manager_v1_create_pointer_observer(observation, probe.pointer,
										  probe.surface);
	ext_input_position_observer_v1_add_listener(probe.observer, &observerListener, NULL);
}

static void layerClosed(void *data, struct zwlr_layer_surface_v1 *layer)
{
	(void)data;
	(void)layer;
	removeProbe();
	placeProbe();
}

static const struct zwlr_layer_surface_v1_listener layerListener = {
	.configure = layerConfigure,
	.closed = layerClosed
};

static void placeProbe(void)
{
	struct wl_region *none;

	if (probe.surface || !outputs || !probe.pointer)
		return;
	probe.output = outputs;
	probe.surface = wl_compositor_create_surface(compositor);
	none = wl_compositor_create_region(compositor);
	wl_surface_set_input_region(probe.surface, none);
	wl_region_destroy(none);
	probe.layer = zwlr_layer_shell_v1_get_layer_surface(layerShell, probe.surface, probe.output->output,
							    ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "wmagnify");
	zwlr_layer_surface_v1_add_listener(probe.layer, &layerListener, NULL);
	zwlr_layer_surface_v1_set_size(probe.layer, 1, 1);
	zwlr_layer_surface_v1_set_anchor(probe.layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
					 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
	zwlr_layer_surface_v1_set_exclusive_zone(probe.layer, -1);
	wl_surface_commit(probe.surface);
}

static void seatCapabilities(void *data, struct wl_seat *wl_seat, uint32_t capabilities)
{
	(void)data;
	if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !probe.pointer) {
		probe.pointer = wl_seat_get_pointer(wl_seat);
		placeProbe();
	}
}

static const struct wl_seat_listener seatListener = {
	.capabilities = seatCapabilities
};

/* ---- connection --------------------------------------------------------- */

static void registryGlobal(void *data, struct wl_registry *registry, uint32_t name,
			   const char *interface, uint32_t version)
{
	(void)data;
	if (strcmp(interface, wl_compositor_interface.name) == 0) {
		compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 1);
	} else if (strcmp(interface, wl_shm_interface.name) == 0) {
		shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	} else if (strcmp(interface, wl_seat_interface.name) == 0 && !seat) {
		seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
	} else if (strcmp(interface, zxdg_output_manager_v1_interface.name) == 0) {
		xdgOutputs = wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface, 1);
	} else if (strcmp(interface, zwlr_screencopy_manager_v1_interface.name) == 0 && version >= 2) {
		screencopy = wl_registry_bind(registry, name, &zwlr_screencopy_manager_v1_interface, 2);
	} else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
		layerShell = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, 1);
	} else if (strcmp(interface, ext_input_observation_manager_v1_interface.name) == 0) {
		observation = wl_registry_bind(registry, name, &ext_input_observation_manager_v1_interface, 1);
	} else if (strcmp(interface, wl_output_interface.name) == 0 && version >= 2) {
		Output *o = wmalloc(sizeof(Output)), **end = &outputs;

		o->name = name;
		o->output = wl_registry_bind(registry, name, &wl_output_interface, 2);
		wl_output_add_listener(o->output, &outputListener, o);
		while (*end)
			end = &(*end)->next;
		*end = o;
		watchOutput(o);
		placeProbe();
	}
}

static void registryGlobalRemove(void *data, struct wl_registry *registry, uint32_t name)
{
	Output **p;

	(void)data;
	(void)registry;
	for (p = &outputs; *p; p = &(*p)->next) {
		Output *o = *p;

		if (o->name != name)
			continue;
		*p = o->next;
		if (probe.output == o) {
			removeProbe();
			placeProbe();
		}
		if (o->xdg)
			zxdg_output_v1_destroy(o->xdg);
		wl_output_destroy(o->output);
		wfree(o);
		return;
	}
}

static const struct wl_registry_listener registryListener = {
	.global = registryGlobal,
	.global_remove = registryGlobalRemove
};

Bool waylandOpen(WaylandMovedProc *moved)
{
	struct wl_registry *registry;
	Output *o;

	display = wl_display_connect(NULL);
	if (!display)
		return False;
	movedProc = moved;
	registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registryListener, NULL);
	if (wl_display_roundtrip(display) < 0 || !compositor || !shm || !seat || !xdgOutputs ||
	    !screencopy || !layerShell || !observation ||
	    !allocShmBuffer(&probe.shm, WL_SHM_FORMAT_ARGB8888, 1, 1, 4)) {
		wl_display_disconnect(display);
		display = NULL;
		return False;
	}
	for (o = outputs; o; o = o->next)
		watchOutput(o);
	wl_seat_add_listener(seat, &seatListener, NULL);
	return wl_display_roundtrip(display) >= 0;
}

int waylandFd(void)
{
	return wl_display_get_fd(display);
}

Bool waylandDispatch(void)
{
	if (wl_display_dispatch(display) < 0)
		return False;
	return wl_display_flush(display) >= 0 || errno == EAGAIN;
}

Bool waylandPointer(int *x, int *y)
{
	*x = pointerX;
	*y = pointerY;
	return pointerKnown;
}
