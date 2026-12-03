// CSL compatibility fixture host for Electron (test harness only; tests/test_browser.c electron).
// Opens tests/fixtures/editors.html (the URL is the last argument) in an ordinary
// BrowserWindow: the same editor models as the browser suite, in Electron's
// Chromium as messaging and code clients ship it. The window title follows the
// page title, which carries the fixture's state.
const { app, BrowserWindow } = require("electron");
const url = process.argv[process.argv.length - 1];
app.whenReady().then(() => {
  const w = new BrowserWindow({ x: 40, y: 120, width: 1000, height: 560, autoHideMenuBar: true, show: true });
  w.loadURL(url);
});
app.on("window-all-closed", () => app.quit());
