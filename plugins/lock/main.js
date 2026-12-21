var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var cursor = 0;
var rows = [];
var shellApi = null;

function loadRows() {
  var theme = "";
  try {
    var lock = shellApi.data.get("lock");
    theme = lock && lock.theme ? lock.theme : "";
  } catch (error) {
    theme = "";
  }
  function mark(label, name) {
    return theme === name ? label + "  (current)" : label;
  }
  rows = [
    { label: mark("Ink", "ink"), action: "set-lock-theme", detail: "ink" },
    { label: mark("Paper", "paper"), action: "set-lock-theme", detail: "paper" },
    { label: mark("Pine", "pine"), action: "set-lock-theme", detail: "pine" },
    { label: mark("Night", "night"), action: "set-lock-theme", detail: "night" },
    { label: mark("Clock", "clock"), action: "set-lock-theme", detail: "clock" },
    { label: "Lock now", action: "lock-now", detail: "" },
    { label: "Back", action: "open-plugin", detail: "menu" }
  ];
}

function ask(row) {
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
  ctx.fillText("Lock", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length) {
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
      else if (key === "Escape")
        ask({ action: "open-plugin", detail: "menu" });
      else if (key === "Return" && rows[cursor]) {
        ask(rows[cursor]);
        loadRows();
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
      if (slot < 0 || slot >= rows.length)
        return;
      cursor = slot;
      if (rows[slot]) {
        ask(rows[slot]);
        loadRows();
      }
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
