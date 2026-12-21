var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var VISIBLE = 8;
var cursor = 0;
var scroll = 0;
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

function move(direction) {
  if (!rows[cursor])
    return;
  var id = rows[cursor];
  try {
    shellApi.request("bar-move", id + "+" + direction);
  } catch (error) {
    void error;
  }
  loadRows();
  var index = 0;
  while (index < rows.length) {
    if (rows[index] === id) {
      cursor = index;
      break;
    }
    index += 1;
  }
  keepCursorVisible();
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
  while (index < VISIBLE && scroll + index < rows.length) {
    var row = scroll + index;
    var y = HEADER + index * ROW;
    if (row === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, colors.accent);
    ctx.fillText(rows[row], 16, y + ROW / 2, {
      size: 13,
      color: row === cursor ? colors.background : colors.foreground,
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
      if (key === "Up" && cursor > 0) {
        cursor -= 1;
        keepCursorVisible();
      } else if (key === "Down" && cursor + 1 < rows.length) {
        cursor += 1;
        keepCursorVisible();
      }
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
      var y = event.y;
      if (typeof y !== "number" || y !== y)
        return;
      var slot = Math.floor((y - HEADER) / ROW);
      if (slot < 0 || slot >= VISIBLE)
        return;
      var index = scroll + slot;
      if (index >= rows.length)
        return;
      cursor = index;
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
