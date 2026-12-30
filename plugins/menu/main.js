// Go menu. The shell owns the window. This plugin paints rows and requests actions.

var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var VISIBLE = 9;

var page = "main";
var query = "";
var cursor = 0;
var scroll = 0;
var shown = [];
var appRows = [];
var themeRows = [];
var fontRows = [];
var keyRows = [];
var pickRows = [];
var pickTitle = "";
var notice = "";
var shellApi = null;

var titles = {
  main: "Go",
  apps: "Apps",
  learn: "Learn",
  capture: "Capture",
  style: "Style",
  wallpaper: "Background",
  setup: "Setup",
  install: "Install",
  session: "Session",
  system: "System",
  themes: "Theme",
  fonts: "Font",
  keys: "Keybindings",
  pick: "Choose"
};

var parents = {
  apps: "main",
  learn: "main",
  capture: "main",
  style: "main",
  setup: "main",
  install: "main",
  session: "main",
  system: "main",
  wallpaper: "style",
  themes: "style",
  fonts: "style",
  keys: "learn"
};

var tree = {
  main: [
    { label: "Apps", page: "apps" },
    { label: "Learn", page: "learn" },
    { label: "Capture", page: "capture" },
    { label: "Style", page: "style" },
    { label: "Setup", page: "setup" },
    { label: "Install", page: "install" },
    { label: "Update", action: "update" },
    { label: "Session", page: "session" },
    { label: "System", page: "system" }
  ],
  learn: [
    { label: "Keybindings", page: "keys" },
    { label: "Quick Start", action: "quick-start" },
    { label: "Help", action: "help" }
  ],
  capture: [
    { label: "Screenshot", action: "screenshot" },
    { label: "Screen Record", action: "screen-record" },
    { label: "Color Picker", action: "color-picker" }
  ],
  style: [
    { label: "Theme", page: "themes" },
    { label: "Background", page: "wallpaper" },
    { label: "Font", page: "fonts" }
  ],
  wallpaper: [
    { label: "Select", action: "choose-wallpaper" },
    { label: "Random", action: "random-wallpaper" }
  ],
  setup: [
    { label: "Audio", action: "audio" },
    { label: "WiFi", action: "wifi" },
    { label: "Bluetooth", action: "open-plugin", detail: "bluetooth" },
    { label: "Printers", action: "printers" },
    { label: "Scanner", action: "scanner" },
    { label: "Power", action: "open-plugin", detail: "power" },
    { label: "Bar order", action: "open-plugin", detail: "bar-order" },
    { label: "Night Light", action: "open-plugin", detail: "monitors" },
    { label: "Clipboard", action: "open-plugin", detail: "clipboard" },
    { label: "Monitors", action: "open-plugin", detail: "monitors" },
    { label: "Display scale", action: "open-plugin", detail: "monitors" },
    { label: "Idle Lock", action: "idle-lock" },
    { label: "Ready Sound", action: "ready-sound" },
    { label: "Login Screen", action: "login-screen" },
    { label: "Snapshots", action: "snapshots" },
    { label: "Fingerprint", action: "fingerprint" },
    { label: "Add User", action: "add-user" },
    { label: "Agent", action: "agent" },
    { label: "Crash capture", action: "crash-capture" },
    { label: "Version", action: "version" },
    { label: "Notifications", action: "open-plugin", detail: "notifications" },
    { label: "AI usage", action: "open-plugin", detail: "ai-usage" }
  ],
  install: [
    { label: "Package", action: "pkg-install" },
    { label: "AUR", action: "pkg-aur" },
    { label: "VS Code", action: "install-vscode" },
    { label: "Cline", action: "install-cline" },
    { label: "GHCup", action: "install-ghcup" },
    { label: "Haskell LS", action: "install-hls" },
    { label: "Remove package", action: "pkg-remove" }
  ],
  session: [
    { label: "Reload i3", action: "reload-i3" },
    { label: "Restart i3", action: "restart-i3" },
    { label: "Layout", action: "layout-toggle" }
  ],
  system: [
    { label: "Lock", action: "open-plugin", detail: "lock" },
    { label: "Logout", action: "logout" },
    { label: "Suspend", action: "suspend" },
    { label: "Restart", action: "reboot" },
    { label: "Shutdown", action: "poweroff" }
  ]
};

function copyRow(row) {
  return {
    label: row.label,
    page: row.page || "",
    action: row.action || "",
    detail: row.detail || "",
    quiet: row.quiet === true
  };
}

function rowsFor(id) {
  if (id === "apps")
    return appRows;
  if (id === "themes")
    return themeRows;
  if (id === "fonts")
    return fontRows;
  if (id === "keys")
    return keyRows;
  var list = tree[id];
  if (!list)
    return [];
  var out = [];
  var index = 0;
  while (index < list.length) {
    out.push(copyRow(list[index]));
    index += 1;
  }
  return out;
}

function pushUnique(into, row) {
  var index = 0;
  while (index < into.length) {
    if (into[index].label === row.label && into[index].action === row.action && into[index].detail === row.detail)
      return;
    index += 1;
  }
  into.push(row);
}

function collect(id, prefix, into) {
  var list = rowsFor(id);
  var index = 0;
  while (index < list.length) {
    var row = list[index];
    index += 1;
    if (row.page === "apps") {
      pushUnique(into, { label: prefix + "Apps", page: "apps", action: "", detail: "", quiet: false });
      var app = 0;
      while (app < appRows.length) {
        pushUnique(into, {
          label: "Apps / " + appRows[app].label,
          page: "",
          action: "launch-app",
          detail: appRows[app].detail,
          quiet: false
        });
        app += 1;
      }
    } else if (row.page === "themes") {
      pushUnique(into, { label: prefix + row.label, page: "themes", action: "", detail: "", quiet: false });
      var theme = 0;
      while (theme < themeRows.length) {
        pushUnique(into, {
          label: themeRows[theme].label,
          page: "",
          action: "set-theme",
          detail: themeRows[theme].detail,
          quiet: false
        });
        theme += 1;
      }
    } else if (row.page) {
      pushUnique(into, { label: prefix + row.label, page: row.page, action: "", detail: "", quiet: false });
      if (row.page !== id)
        collect(row.page, prefix + row.label + " / ", into);
    } else {
      pushUnique(into, {
        label: prefix + row.label,
        page: "",
        action: row.action,
        detail: row.detail,
        quiet: row.quiet === true
      });
    }
  }
}

function matches(label, text) {
  if (!text)
    return true;
  var hay = String(label).toLowerCase();
  var needle = String(text).toLowerCase();
  return hay.indexOf(needle) >= 0;
}

function rebuild() {
  if (pickRows.length) {
    shown = [];
    var pick = 0;
    while (pick < pickRows.length) {
      if (matches(pickRows[pick].label, query))
        shown.push(pickRows[pick]);
      pick += 1;
    }
  } else if (query) {
    var all = [];
    collect("main", "", all);
    shown = [];
    var index = 0;
    while (index < all.length) {
      if (matches(all[index].label, query))
        shown.push(all[index]);
      index += 1;
    }
  } else {
    shown = rowsFor(page);
  }
  if (cursor >= shown.length)
    cursor = shown.length > 0 ? shown.length - 1 : 0;
  if (cursor < 0)
    cursor = 0;
  if (cursor < scroll)
    scroll = cursor;
  if (cursor >= scroll + VISIBLE)
    scroll = cursor - VISIBLE + 1;
  if (scroll < 0)
    scroll = 0;
}

function loadLists() {
  appRows = [];
  themeRows = [];
  fontRows = [];
  keyRows = [];
  pickRows = [];
  pickTitle = "";
  try {
    var snap = shellApi.data.get("menu-page");
    if (snap && snap.page)
      page = String(snap.page);
  } catch (error) {
    page = "main";
  }
  try {
    var apps = shellApi.data.get("apps");
    var index = 0;
    var list = apps && apps.apps ? apps.apps : [];
    while (index < list.length) {
      appRows.push({ label: String(list[index].name || list[index].id), action: "launch-app", detail: String(list[index].id), quiet: false });
      index += 1;
    }
  } catch (error) {
    appRows = [];
  }
  try {
    var themes = shellApi.data.get("themes");
    var themeIndex = 0;
    var themeList = themes && themes.themes ? themes.themes : [];
    while (themeIndex < themeList.length) {
      themeRows.push({ label: String(themeList[themeIndex]), action: "set-theme", detail: String(themeList[themeIndex]), quiet: false });
      themeIndex += 1;
    }
  } catch (error) {
    themeRows = [];
  }
  try {
    var fonts = shellApi.data.get("fonts");
    var fontIndex = 0;
    var fontList = fonts && fonts.fonts ? fonts.fonts : [];
    while (fontIndex < fontList.length) {
      fontRows.push({ label: String(fontList[fontIndex]), action: "set-font", detail: String(fontList[fontIndex]), quiet: true });
      fontIndex += 1;
    }
  } catch (error) {
    fontRows = [];
  }
  try {
    var keys = shellApi.data.get("keys");
    var keyIndex = 0;
    var keyList = keys && keys.keys ? keys.keys : [];
    while (keyIndex < keyList.length) {
      var item = keyList[keyIndex];
      keyRows.push({ label: String(item.keys) + "  " + String(item.desc), action: "", detail: "", quiet: true });
      keyIndex += 1;
    }
  } catch (error) {
    keyRows = [];
  }
  try {
    var pick = shellApi.data.get("pick");
    var pickIndex = 0;
    var picked = pick && pick.rows ? pick.rows : [];
    while (pickIndex < picked.length) {
      pickRows.push({ label: String(picked[pickIndex]), action: "pick-choose", detail: String(picked[pickIndex]), quiet: false });
      pickIndex += 1;
    }
    if (pick && pick.title)
      pickTitle = String(pick.title);
  } catch (error) {
    pickRows = [];
  }
  if (!titles[page])
    page = "main";
  rebuild();
}

function commandName(row) {
  if (row && row.action === "version")
    return "up-version";
  if (row && row.action)
    return String(row.action);
  return "command";
}

function ask(row) {
  if (!row)
    return;
  notice = "";
  try {
    var result;
    if (row.detail)
      result = shellApi.request(row.action, row.detail);
    else if (row.action)
      result = shellApi.request(row.action);
    if (result && result.text)
      notice = String(result.text);
    else if (!result || result.ok !== true)
      notice = "Could not run " + commandName(row);
  } catch (error) {
    notice = "Could not run " + commandName(row);
  }
}

function activate() {
  if (cursor < 0 || cursor >= shown.length)
    return;
  var row = shown[cursor];
  if (row.page) {
    page = row.page;
    query = "";
    cursor = 0;
    scroll = 0;
    rebuild();
    return;
  }
  if (row.action) {
    query = "";
    cursor = 0;
    scroll = 0;
    rebuild();
    ask(row);
  }
}

function onKey(event) {
  var key = event && event.key ? event.key : "";
  if (key === "Escape") {
    if (query) {
      query = "";
      cursor = 0;
      rebuild();
      return;
    }
    if (pickRows.length) {
      ask({ action: "menu-close", detail: "" });
      return;
    }
    if (parents[page]) {
      page = parents[page];
      cursor = 0;
      scroll = 0;
      rebuild();
      return;
    }
    ask({ action: "menu-close", detail: "" });
    return;
  }
  if (key === "Return") {
    activate();
    return;
  }
  if (key === "Up") {
    if (cursor > 0)
      cursor -= 1;
    rebuild();
    return;
  }
  if (key === "Down") {
    if (cursor + 1 < shown.length)
      cursor += 1;
    rebuild();
    return;
  }
  if (key === "Backspace") {
    query = query.slice(0, -1);
    cursor = 0;
    rebuild();
    return;
  }
  if (key.length === 1) {
    query += key;
    cursor = 0;
    rebuild();
  }
}

function hexColor(value, fallback) {
  if (typeof value !== "string" || value.length !== 7 || value.charAt(0) !== "#")
    return fallback;
  var digits = "0123456789abcdefABCDEF";
  var i;
  for (i = 1; i < 7; i += 1) {
    if (digits.indexOf(value.charAt(i)) < 0)
      return fallback;
  }
  return value;
}

function palette() {
  var colors = { background: "#1e1e2e", foreground: "#cdd6f4", accent: "#89b4fa", urgent: "#f38ba8" };
  try {
    var theme = shellApi && shellApi.data ? shellApi.data.get("theme") : null;
    if (theme && theme.available !== false) {
      colors.background = hexColor(theme.background, colors.background);
      colors.foreground = hexColor(theme.foreground, colors.foreground);
      colors.accent = hexColor(theme.accent, colors.accent);
      colors.urgent = hexColor(theme.urgent, colors.urgent);
    }
  } catch (error) {
    void error;
  }
  return colors;
}

function paint(ctx) {
  var colors = palette();
  ctx.fillRect(0, 0, WIDTH, HEIGHT, colors.background);
  var heading = pickTitle || titles[page] || "Go";
  if (query)
    heading = heading + "  " + query;
  if (notice)
    heading = notice;
  ctx.fillText(heading, 16, 18, { size: 14, color: notice ? colors.urgent : colors.accent, align: "left", baseline: "middle" });
  if (!shown.length) {
    ctx.fillText("Nothing matches", 16, HEADER + 18, { size: 13, color: colors.foreground, align: "left", baseline: "middle" });
    return;
  }
  var index = 0;
  while (index < VISIBLE && scroll + index < shown.length) {
    var row = shown[scroll + index];
    var y = HEADER + index * ROW;
    var selected = scroll + index === cursor;
    if (selected)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, colors.accent);
    ctx.fillText(row.label, 16, y + ROW / 2, {
      size: 13,
      color: selected ? colors.background : colors.foreground,
      align: "left",
      baseline: "middle"
    });
    index += 1;
  }
}

function load(shell) {
  shellApi = shell;
  shell.onSurface = function (surface) {
    surface.requestSize({ width: WIDTH, height: HEIGHT });
    surface.onShow = function () {
      query = "";
      notice = "";
      cursor = 0;
      scroll = 0;
      try {
        loadLists();
      } catch (error) {
        shown = [];
      }
    };
    surface.onKey = function (event) {
      try {
        onKey(event);
      } catch (error) {
        void error;
      }
      surface.invalidate();
    };
    surface.onPointer = function (event) {
      if (!event)
        return;
      if (event.type === "wheel") {
        var delta = event.delta;
        if (delta < 0 && scroll + VISIBLE < shown.length)
          scroll += 1;
        else if (delta > 0 && scroll > 0)
          scroll -= 1;
        if (cursor < scroll)
          cursor = scroll;
        if (cursor >= scroll + VISIBLE)
          cursor = scroll + VISIBLE - 1;
        if (cursor >= shown.length)
          cursor = shown.length > 0 ? shown.length - 1 : 0;
        surface.invalidate();
        return;
      }
      if (event.type !== "down" || event.button !== "left")
        return;
      var slot = Math.floor((event.y - HEADER) / ROW);
      if (slot < 0 || slot >= VISIBLE || scroll + slot >= shown.length)
        return;
      cursor = scroll + slot;
      try {
        activate();
      } catch (error) {
        void error;
      }
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
