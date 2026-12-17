var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var cursor = 0;
var rows = [];
var shellApi = null;

function loadRows() {
  rows = [];
  try {
    var order = shellApi.data.get("bar-order");
    var list = order && order.order ? order.order : [];
    var index = 0;
    while (index < list.length) {
      rows.push(String(list[index]));
      index += 1;
    }
  } catch (error) {
    rows = [];
  }
  if (cursor >= rows.length)
    cursor = 0;
}

function move(direction) {
  if (!rows[cursor])
    return;
  try {
    shellApi.request("bar-move", rows[cursor] + "+" + direction);
  } catch (error) {
    void error;
  }
  loadRows();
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
  ctx.fillText("Bar order", 16, 18, { size: 14, color: colors.accent, align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length && index < 8) {
    var y = HEADER + index * ROW;
    if (index === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, colors.accent);
    ctx.fillText(rows[index], 16, y + ROW / 2, {
      size: 13,
      color: index === cursor ? colors.background : colors.foreground,
      align: "left",
      baseline: "middle"
    });
    index += 1;
  }
  ctx.fillText("Left and Right move the row. Escape returns.", 16, HEIGHT - 18, {
    size: 12,
    color: colors.foreground,
    align: "left",
    baseline: "middle"
  });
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
      else if (key === "Left")
        move("left");
      else if (key === "Right")
        move("right");
      else if (key === "Escape") {
        try {
          shellApi.request("open-plugin", "menu");
        } catch (error) {
          void error;
        }
      }
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
