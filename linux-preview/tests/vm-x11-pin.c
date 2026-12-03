// External pin helper for the X11 reflect stage: sends the EWMH
// _NET_WM_STATE add/remove client message for the test window exactly like
// the window manager's own menu would — entirely outside the application,
// so what the menu reflects can only be real compositor state.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>

static xcb_atom_t intern(xcb_connection_t *c, const char *name)
{
	xcb_intern_atom_cookie_t cookie = xcb_intern_atom(c, 0, (unsigned short)strlen(name), name);
	xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(c, cookie, NULL);
	if (!reply)
		return XCB_ATOM_NONE;
	xcb_atom_t a = reply->atom;
	free(reply);
	return a;
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	int screen_number = 0;
	xcb_connection_t *c = xcb_connect(NULL, &screen_number);
	if (!c || xcb_connection_has_error(c))
		return 3;
	xcb_window_t window = (xcb_window_t)strtoul(argv[1], NULL, 0);
	xcb_atom_t state = intern(c, "_NET_WM_STATE");
	xcb_atom_t above = intern(c, "_NET_WM_STATE_ABOVE");
	const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
	xcb_client_message_event_t event;
	memset(&event, 0, sizeof(event));
	event.response_type = XCB_CLIENT_MESSAGE;
	event.format = 32;
	event.window = window;
	event.type = state;
	event.data.data32[0] = 1; // add
	event.data.data32[1] = above;
	event.data.data32[3] = 2; // external tool — a foreign client message claiming the application source is ignored by KWin
	xcb_send_event(c, 0, screen->root,
	               XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
	               (const char *)&event);
	xcb_flush(c);
	xcb_disconnect(c);
	return 0;
}
