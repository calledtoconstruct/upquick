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
    var notes = shellApi.data.get("notifications");
    var items = notes && notes.items ? notes.items : [];
    var index = 0;
    while (index < items.length && rows.length < 8) {
      var item = items[index];
      var label = item.summary ? String(item.summary) : String(item.app || "Notice");
      rows.push({ label: label, action: "", detail: "" });
      index += 1;
    }
  } catch (error) {
    rows = [];
  }
  if (!rows.length)
    rows.push({ label: "No notifications yet", action: "", detail: "" });
  rows.push({ label: "Back", action: "open-plugin", detail: "menu" });
}

function paint(ctx) {
  ctx.fillRect(0, 0, WIDTH, HEIGHT, "#1e1e2e");
  ctx.fillText("Notifications", 16, 18, { size: 14, color: "#89b4fa", align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length && index < 9) {
    var y = HEADER + index * ROW;
    if (index === cursor)
      ctx.fillRect(8, y + 2, WIDTH - 16, ROW - 4, "#313244");
    ctx.fillText(rows[index].label, 16, y + ROW / 2, {
      size: 13,
      color: index === cursor ? "#89b4fa" : "#cdd6f4",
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
      else if (key === "Escape" || (key === "Return" && rows[cursor] && rows[cursor].action === "open-plugin")) {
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
