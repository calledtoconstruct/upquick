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

function paint(ctx) {
  ctx.fillRect(0, 0, WIDTH, HEIGHT, "#1e1e2e");
  ctx.fillText("Bar order", 16, 18, { size: 14, color: "#89b4fa", align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length && index < 8) {
    var y = HEADER + index * ROW;
    if (index === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, "#313244");
    ctx.fillText(rows[index], 16, y + ROW / 2, {
      size: 13,
      color: index === cursor ? "#89b4fa" : "#cdd6f4",
      align: "left",
      baseline: "middle"
    });
    index += 1;
  }
  ctx.fillText("Left and Right move the row. Escape returns.", 16, HEIGHT - 18, {
    size: 12,
    color: "#6c7086",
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
