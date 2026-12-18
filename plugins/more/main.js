// Absent hardware. The bar hides these chips and this flyout names each one.

var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var cursor = 0;
var rows = [];
var notice = "";
var shellApi = null;

function readSnap(name) {
  try {
    return shellApi.data.get(name);
  } catch (error) {
    return null;
  }
}

function present(snap) {
  return !!(snap && snap.available === true);
}

function loadRows() {
  var lines = [];
  var screens = readSnap("screens");
  var outputs = screens && screens.outputs ? screens.outputs : [];
  if (!outputs.length)
    lines.push("No display is connected.");
  if (!present(readSnap("bluetooth")))
    lines.push("No Bluetooth adapter is present.");
  var audio = readSnap("volume");
  if (!(audio && audio.reason === "pending") && !present(audio))
    lines.push("No audio device is present.");
  if (!present(readSnap("battery")))
    lines.push("No battery is installed.");
  notice = lines.join("\n");
  rows = [];
  var index = 0;
  while (index < lines.length) {
    rows.push({ label: lines[index], action: "", detail: "" });
    index += 1;
  }
  if (cursor >= rows.length)
    cursor = 0;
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
  ctx.fillText("Hardware", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length && index < 9) {
    var y = HEADER + index * ROW;
    ctx.fillText(rows[index].label, 16, y + ROW / 2, {
      size: 13,
      color: colors.foreground,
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
      loadRows();
    };
    surface.onKey = function (event) {
      var key = event && event.key ? event.key : "";
      if (key === "Up" && cursor > 0)
        cursor -= 1;
      else if (key === "Down" && cursor + 1 < rows.length)
        cursor += 1;
      surface.invalidate();
    };
    surface.onPointer = function (event) {
      if (!event || event.type !== "up" || event.button !== "left")
        return;
      var y = event.y;
      if (typeof y !== "number" || y !== y)
        return;
      var slot = Math.floor((y - HEADER) / ROW);
      if (slot < 0 || slot >= rows.length || slot >= 9)
        return;
      cursor = slot;
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
