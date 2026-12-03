// External pin helper for the reflect stage: pins the probe window exactly
// like the user would through the KWin system menu — entirely outside the
// application, so the menu checkbox can only reflect real compositor state.
(function () {
	var clients = workspace.clientList ? workspace.clientList() : workspace.windowList();
	for (var i = 0; i < clients.length; i++) {
		var c = clients[i];
		if (c.caption.indexOf("[vm-reflect]") >= 0) {
			c.keepAbove = true;
			print("VMPIN pinned " + c.caption);
		}
	}
})();
