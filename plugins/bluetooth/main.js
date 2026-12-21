// Bluetooth card. The shell owns the window and the bluetoothctl commands.

var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var VISIBLE = 9;
var cursor = 0;
var scroll = 0;
var rows = [];
var shellApi = null;

function hexAddress(value) {
  if (typeof value !== "string" || value.length !== 12)
    return "";
  var index = 0;
  while (index < 12) {
    var code = value.charCodeAt(index);
    var hex = (code >= 48 && code <= 57) || (code >= 65 && code <= 70);
    if (!hex)
      return "";
    index += 1;
  }
  return value;
}

function loadRows() {
  rows = [];
  var available = false;
  var powered = false;
  var devices = [];
  try {
    var snap = shellApi.data.get("bluetooth");
    available = !!(snap && snap.available === true);
    powered = !!(snap && snap.powered === true);
    devices = snap && snap.devices ? snap.devices : [];
  } catch (error) {
    available = false;
  }
  if (!available) {
    rows.push({ label: "Bluetooth unavailable", action: "", detail: "" });
  } else {
    rows.push({
      label: powered ? "Turn off" : "Turn on",
      action: "bluetooth-power",
      detail: powered ? "off" : "on"
    });
    var index = 0;
    while (index < devices.length && rows.length < 64) {
      var device = devices[index];
      index += 1;
      var address = hexAddress(device && device.address);
      var name = device && typeof device.name === "string" && device.name ? device.name : address;
      if (!address || !name)
        continue;
      var connected = !!(device && device.connected === true);
      rows.push({
        label: (connected ? "Disconnect: " : "Connect: ") + name,
        action: connected ? "bluetooth-disconnect" : "bluetooth-connect",
        detail: address
      });
    }
  }
  rows.push({ label: "Back", action: "open-plugin", detail: "menu" });
  if (cursor >= rows.length)
    cursor = 0;
  keepCursorVisible();
}

function keepCursorVisible() {
  if (cursor < scroll)
    scroll = cursor;
  if (cursor >= scroll + VISIBLE)
    scroll = cursor - VISIBLE + 1;
  if (scroll < 0)
    scroll = 0;
  var maxScroll = rows.length > VISIBLE ? rows.length - VISIBLE : 0;
  if (scroll > maxScroll)
    scroll = maxScroll;
}

function ask(row) {
  if (!row || !row.action)
    return;
  try {
    if (row.detail)
      shellApi.request(row.action, row.detail);
    else
      shellApi.request(row.action);
  } catch (error) {
    void error;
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
  var colors = { background: "#1e1e2e", foreground: "#cdd6f4", accent: "#89b4fa" };
  try {
    var theme = shellApi && shellApi.data ? shellApi.data.get("theme") : null;
    if (theme && theme.available !== false) {
      colors.background = hexColor(theme.background, colors.background);
      colors.foreground = hexColor(theme.foreground, colors.foreground);
      colors.accent = hexColor(theme.accent, colors.accent);
    }
  } catch (error) {
    void error;
  }
  return colors;
}

function paint(ctx) {
  var colors = palette();
  ctx.fillRect(0, 0, WIDTH, HEIGHT, colors.background);
  ctx.fillText("Bluetooth", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < VISIBLE && scroll + index < rows.length) {
    var row = scroll + index;
    var y = HEADER + index * ROW;
    if (row === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, colors.accent);
    ctx.fillText(rows[row].label, 16, y + ROW / 2, {
      size: 13,
      color: row === cursor ? colors.background : colors.foreground,
      align: "left",
      baseline: "middle"
    });
    index += 1;
  }
}

function rowAt(y) {
  if (typeof y !== "number" || y !== y)
    return -1;
  var slot = Math.floor((y - HEADER) / ROW);
  if (slot < 0 || slot >= VISIBLE)
    return -1;
  var index = scroll + slot;
  if (index >= rows.length)
    return -1;
  return index;
}

function load(shell) {
  shellApi = shell;
  shell.onSurface = function (surface) {
    surface.requestSize({ width: WIDTH, height: HEIGHT });
    surface.onShow = function () {
      loadRows();
    };
    surface.onKey = function (event) {
      var key = event && event.key ? event.key : "";
      if (key === "Up" && cursor > 0) {
        cursor -= 1;
        keepCursorVisible();
      } else if (key === "Down" && cursor + 1 < rows.length) {
        cursor += 1;
        keepCursorVisible();
      }
      else if (key === "Escape")
        ask({ action: "open-plugin", detail: "menu" });
      else if (key === "Return" && rows[cursor])
        ask(rows[cursor]);
      surface.invalidate();
    };
    surface.onPointer = function (event) {
      if (!event)
        return;
      if (event.type === "wheel") {
        var delta = event.delta;
        if (delta < 0 && scroll + VISIBLE < rows.length)
          scroll += 1;
        else if (delta > 0 && scroll > 0)
          scroll -= 1;
        if (cursor < scroll)
          cursor = scroll;
        if (cursor >= scroll + VISIBLE)
          cursor = scroll + VISIBLE - 1;
        if (cursor >= rows.length)
          cursor = rows.length > 0 ? rows.length - 1 : 0;
        surface.invalidate();
        return;
      }
      if (event.type !== "up" || event.button !== "left")
        return;
      var slot = rowAt(event.y);
      if (slot < 0)
        return;
      cursor = slot;
      ask(rows[slot]);
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
