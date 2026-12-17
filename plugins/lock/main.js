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

function paint(ctx) {
  ctx.fillRect(0, 0, WIDTH, HEIGHT, "#1e1e2e");
  ctx.fillText("Lock", 16, 18, { size: 14, color: "#89b4fa", align: "left", baseline: "middle" });
  var index = 0;
  while (index < rows.length) {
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
      else if (key === "Return" && rows[cursor]) {
        ask(rows[cursor]);
        loadRows();
      }
      surface.invalidate();
    };
    surface.onDraw = function (ctx) {
      paint(ctx);
    };
  };
}
