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
    var screens = shellApi.data.get("screens");
    var outputs = screens && screens.outputs ? screens.outputs : [];
    var index = 0;
    while (index < outputs.length) {
      var output = outputs[index];
      var name = String(output.name || "");
      rows.push({
        label: (output.primary ? "Primary: " : "Make primary: ") + name,
        action: "monitor-primary",
        detail: name
      });
      index += 1;
    }
  } catch (error) {
    rows = [];
  }
  rows.push({ label: "Save arrangement", action: "monitor-save", detail: "" });
  rows.push({ label: "Apply saved", action: "monitor-apply", detail: "" });
  rows.push({ label: "Back", action: "open-plugin", detail: "menu" });
  if (cursor >= rows.length)
    cursor = 0;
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

function paint(ctx) {
  ctx.fillRect(0, 0, WIDTH, HEIGHT, "#1e1e2e");
  ctx.fillText("Monitors", 16, 18, { size: 14, color: "#89b4fa", align: "left", baseline: "middle" });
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
      else if (key === "Escape")
        ask({ action: "open-plugin", detail: "menu" });
      else if (key === "Return" && rows[cursor])
        ask(rows[cursor]);
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
