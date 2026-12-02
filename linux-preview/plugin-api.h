#pragma once

// Experimental native plugin interface for the Linux preview, shaped after the
// Notepad++ plugin ABI but reduced to what a native in-process module needs.
// Everything is plain C so plugins do not depend on Qt or the editor internals.
// The interface version must match exactly; all callbacks run on the GUI thread.

#include <stdint.h>

#define NPP_PLUGIN_API_VERSION 1

struct NppPluginHostV1
{
	// Send a Scintilla message to the editor document that is current when a plugin
	// command runs. Valid during command callbacks and after init.
	intptr_t (*scintilla)(unsigned int message, uintptr_t wParam, intptr_t lParam);
	// Register one command in the plugin submenu. menuPath is the plugin menu title
	// inside the Plugins menu (for example "XML Tools"); shortcut uses Qt portable
	// notation (for example "Ctrl+Alt+Shift+B") and may be empty.
	void (*addCommand)(void *user, const char *menuPath, const char *title, const char *shortcut,
		void (*callback)(void *userData), void *callbackData);
	// Show a plain information or warning box owned by the editor window.
	void (*messageBox)(void *user, int warning, const char *title, const char *text);
	// Show a short status bar message.
	void (*statusMessage)(void *user, const char *text);
	// Copy the current document text into a plugin-owned buffer. Returns the byte length.
	intptr_t (*documentText)(void *user, char *buffer, intptr_t capacity);
	// Replace the whole document as a single undoable edit.
	void (*replaceDocument)(void *user, const char *text, intptr_t length);
};

extern "C" typedef int (*NppPluginEntry)(const NppPluginHostV1 *host, void *user);
