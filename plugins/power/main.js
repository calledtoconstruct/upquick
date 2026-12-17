var WIDTH = 480;
var HEIGHT = 320;
var HEADER = 36;
var ROW = 28;
var cursor = 0;
var rows = [];
var shellApi = null;

function loadRows() {
  var profile = "";
  var lid = "";
  try {
    var power = shellApi.data.get("power");
    profile = power && power.profile ? power.profile : "";
    lid = power && power.lid ? power.lid : "";
  } catch (error) {
    profile = "";
  }
  function mark(label, on) {
    return on ? label + "  (current)" : label;
  }
  rows = [
    { label: mark("Performance", profile === "performance"), action: "set-power-profile", detail: "performance" },
    { label: mark("Balanced", profile === "balanced"), action: "set-power-profile", detail: "balanced" },
    { label: mark("Power saver", profile === "power-saver"), action: "set-power-profile", detail: "power-saver" },
    { label: "Suspend", action: "suspend", detail: "" },
    { label: "Hibernate", action: "hibernate", detail: "" },
    { label: mark("Lid suspends", lid === "suspend"), action: "set-lid", detail: "suspend" },
    { label: mark("Lid locks", lid === "lock"), action: "set-lid", detail: "lock" },
    { label: mark("Lid does nothing", lid === "ignore"), action: "set-lid", detail: "ignore" },
    { label: "Back", action: "open-plugin", detail: "menu" }
  ];
  if (cursor >= rows.length)
    cursor = rows.length - 1;
  if (cursor < 0)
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
  ctx.fillText("Power", 16, 18, { size: 14, color: "#89b4fa", align: "left", baseline: "middle" });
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
