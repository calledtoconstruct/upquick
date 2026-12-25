// Clipboard history. The watcher stores clips. A click copies one back.

var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var cursor = 0;
var rows = [];
var shown = "";
var shellApi = null;

function clipLabel(text) {
  if (typeof text !== "string")
    return "";
  var flat = "";
  var index = 0;
  while (index < text.length && flat.length < 48) {
    var ch = text.charAt(index);
    if (ch === "\n" || ch === "\r" || ch === "\t")
      ch = " ";
    flat += ch;
    index += 1;
  }
  if (text.length > 48)
    flat += "...";
  return flat;
}

function loadRows() {
  rows = [];
  shown = "";
  try {
    var snap = shellApi.data.get("clipboard");
    var items = snap && snap.items ? snap.items : [];
    var index = 0;
    while (index < items.length && rows.length < 8) {
      var item = items[index];
      var text = item && typeof item.text === "string" ? item.text : "";
      var label = clipLabel(text);
      if (label) {
        rows.push({ label: label, action: "clipboard-copy", detail: String(index) });
        shown += label + "\n";
      }
      index += 1;
    }
  } catch (error) {
    rows = [];
    shown = "";
  }
  if (!rows.length)
    rows.push({ label: "No clips yet", action: "", detail: "" });
  rows.push({ label: "Back", action: "open-plugin", detail: "menu" });
  if (cursor >= rows.length)
    cursor = rows.length - 1;
  if (cursor < 0)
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
  ctx.fillText("Clipboard", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length && index < 9) {
    var y = HEADER + index * ROW;
    if (index === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, colors.accent);
    ctx.fillText(rows[index].label, 16, y + ROW / 2, {
      size: 13,
      color: index === cursor ? colors.background : colors.foreground,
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
      else if (key === "Escape") {
        try {
          shellApi.request("open-plugin", "menu");
        } catch (error) {
          void error;
        }
      } else if (key === "Return" && rows[cursor] && rows[cursor].action) {
        try {
          shellApi.request(rows[cursor].action, rows[cursor].detail);
        } catch (error) {
          void error;
        }
      }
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
      if (rows[slot] && rows[slot].action) {
        try {
          shellApi.request(rows[slot].action, rows[slot].detail);
        } catch (error) {
          void error;
        }
      }
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      loadRows();
      paint(ctx);
    };
  };
}
