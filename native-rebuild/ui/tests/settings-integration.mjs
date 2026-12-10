import assert from "node:assert/strict";
import { createRequire } from "node:module";
import { installStartupBrowserApis } from "./startup-dom.mjs";
const { JSDOM, VirtualConsole } = createRequire(import.meta.url)(process.argv[2]);
const failures = [], virtualConsole = new VirtualConsole();
virtualConsole.on("jsdomError", (error) => failures.push(error.message));
const dom = new JSDOM('<div id="app"><header id="titlebar"></header><main id="content"></main><div id="notice" hidden></div></div>',
  { url: "https://sillune.localhost/", pretendToBeVisual: true, virtualConsole });
globalThis.window = dom.window;
globalThis.document = dom.window.document;
globalThis.matchMedia = () => ({ matches: true });
const finishStartup = installStartupBrowserApis(dom.window);
const listeners = new Set(), commands = [];
const settings = { version: 1, type: "app-settings-state", revision: 1, language: "zh-CN",
  balancedMode: true, autostart: false, busy: false, error: "",
  update: { status: "idle", version: "", progress: 0 } };
const wallpaper = { version: 1, type: "wallpaper-state", revision: 1, status: "idle", error: "", loadStatus: "fresh",
  playerAvailable: true, catalogStatus: "ready", catalogError: "",
  catalog: Array.from({ length: 140 }, (_, i) => ({ id: `fixture-${i}`, title: `Wallpaper ${i}`, kind: "image",
    thumbnail: "", url: "", width: 1920, height: 1080, bytes: 1234, libraryId: `local-${i}` })),
  library: [], displays: [], download: { id: "", status: "idle", received: 0, total: 0, error: "" }, pauseFullscreen: false };
const receive = (message) => listeners.forEach((listener) => listener({ data: message }));
window.chrome = { webview: {
  addEventListener(_, fn) { listeners.add(fn); },
  removeEventListener(_, fn) { listeners.delete(fn); },
  postMessage(command) {
    commands.push(command);
    if (command === "v1|ready") queueMicrotask(() => {
      receive(settings); receive(wallpaper);
    });
    if (command.scope === "app-settings" && command.action === "snapshot") queueMicrotask(() => receive(settings));
  },
} };
const find = (selector) => {
  const element = document.querySelector(selector);
  assert.ok(element, `missing ${selector}`);
  return element;
};
const click = (selector) => find(selector).click();
try {
  await import("../app.js");
  await finishStartup(commands, true);
  await Promise.resolve();
  click('[data-view="wallpaperOfficial"]');
  const filter = find("#wallpaper-kind");
  filter.value = "image"; filter.dispatchEvent(new window.Event("change", { bubbles: true }));
  click('[data-wallpaper-page="2"]');
  const grid = find(".wallpaper-grid");
  grid.scrollTop = 430;
  click("[data-titlebar-settings]");
  await Promise.resolve();
  const root = find(".application-settings");
  assert.equal(find('[data-setting="balancedMode"]').checked, true);
  click("[data-settings-back]");
  assert.equal(find(".wallpaper-grid").scrollTop, 430, "return preserves list scroll");
  assert.equal(find('.wallpaper-page-button[aria-current="page"]').textContent, "2");
  click("[data-titlebar-settings]");
  const reopened = find(".application-settings");
  assert.equal(reopened, root, "settings keeps the same mounted root");
  click('[data-settings-section="general"]');
  const language = find('[data-setting="language"]');
  language.value = "en"; language.dispatchEvent(new window.Event("change", { bubbles: true }));
  receive({ ...settings, revision: 2, language: "en" });
  assert.equal(document.documentElement.lang, "en");
  assert.equal(find('[data-titlebar-settings]').getAttribute("aria-label"), "Settings");
  click("[data-settings-back]");
  assert.equal(find('[data-view="home"]').textContent, "Home");
  receive({ version: 1, type: "navigate", page: "applicationSettings", section: "general" });
  assert.equal(find(".application-settings").dataset.settingsSection, "general");
  assert.deepEqual(failures, []);
  console.log("PASS: actual app routing, retained settings root, list return, language and native navigation");
} finally {
  window.dispatchEvent(new window.Event("beforeunload"));
  dom.window.close();
}
