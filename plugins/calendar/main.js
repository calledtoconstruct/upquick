// Month readout. Reads the shell time and theme snapshots only.

var CARD_W = 280;
var CARD_H = 240;
var YEAR_MIN = 1;
var YEAR_MAX = 9999;
var COLUMNS = 7;
var ROWS = 6;
var CELLS = COLUMNS * ROWS;
var DEFAULT_BG = "#1e1e2e";
var DEFAULT_FG = "#cdd6f4";
var DEFAULT_ACCENT = "#89b4fa";
var DEFAULT_URGENT = "#f38ba8";
var MONTHS = [
  "January", "February", "March", "April", "May", "June",
  "July", "August", "September", "October", "November", "December"
];
var MONTH_DAYS = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
var WEEKDAY_SHIFT = [0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4];
var WEEKDAYS = ["Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"];
var DASH = "\u2014";

var viewYear = YEAR_MIN;
var viewMonth = 1;
var viewChosen = false;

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

function fontPx(value) {
  if (typeof value !== "number" || value !== value || value < 13 || value > 16)
    return 13;
  return value;
}

function isFiniteNumber(value) {
  return typeof value === "number" && value === value && value < 1e9 && value > -1e9;
}

function whole(value, lo, hi) {
  if (!isFiniteNumber(value) || Math.floor(value) !== value)
    return false;
  return value >= lo && value <= hi;
}

function palette(theme) {
  var colors = {
    background: DEFAULT_BG,
    foreground: DEFAULT_FG,
    accent: DEFAULT_ACCENT,
    urgent: DEFAULT_URGENT
  };
  if (theme && theme.available !== false) {
    colors.background = hexColor(theme.background, DEFAULT_BG);
    colors.foreground = hexColor(theme.foreground, DEFAULT_FG);
    colors.accent = hexColor(theme.accent, DEFAULT_ACCENT);
    colors.urgent = hexColor(theme.urgent, DEFAULT_URGENT);
    colors.fontSize = fontPx(theme.fontSize);
  } else {
    colors.fontSize = 13;
  }
  colors.dim = colors.foreground + "80";
  return colors;
}

function boxOf(ctx) {
  var w = CARD_W;
  var h = CARD_H;
  if (ctx && isFiniteNumber(ctx.width) && ctx.width >= 48 && ctx.width <= 480 &&
      isFiniteNumber(ctx.height) && ctx.height >= 48 && ctx.height <= 320) {
    w = ctx.width;
    h = ctx.height;
  }
  return { w: w, h: h };
}

function leapYear(year) {
  if (year % 400 === 0)
    return true;
  if (year % 100 === 0)
    return false;
  return year % 4 === 0;
}

function monthLength(year, month) {
  if (month === 2 && leapYear(year))
    return 29;
  return MONTH_DAYS[month - 1];
}

function sundayIndex(year, month, day) {
  var y = year;
  if (month < 3)
    y = year - 1;
  var sum = y + Math.floor(y / 4) - Math.floor(y / 100) + Math.floor(y / 400);
  sum += WEEKDAY_SHIFT[month - 1] + day;
  var index = sum % 7;
  if (index < 0)
    index += 7;
  return index;
}

function monthReady(time) {
  return whole(time.year, YEAR_MIN, YEAR_MAX) && whole(time.month, 1, 12);
}

function fitSize(chars, width, height, cap) {
  var byWidth = Math.floor(width / chars);
  var byHeight = Math.floor(height * 0.72);
  var size = byWidth;
  if (byHeight < size)
    size = byHeight;
  if (size > cap)
    size = cap;
  if (size < 1)
    size = 1;
  return size;
}

function textAt(ctx, text, x, y, size, color, align) {
  ctx.fillText(text, x, y, {
    font: "ui",
    size: size,
    color: color,
    align: align,
    baseline: "middle"
  });
}

function paintDash(ctx, box, colors) {
  var size = Math.floor(box.h / 6);
  if (size > 28)
    size = 28;
  if (size < 1)
    size = 1;
  textAt(ctx, DASH, box.w / 2, box.h / 2, size, colors.foreground, "center");
}

function paintToday(ctx, x, y, w, h, color) {
  var inset = w * 0.16;
  if (h * 0.16 < inset)
    inset = h * 0.16;
  var markW = w - inset * 2;
  var markH = h - inset * 2;
  if (markW < 1)
    markW = 1;
  if (markH < 1)
    markH = 1;
  if (markW > w)
    markW = w;
  if (markH > h)
    markH = h;
  ctx.fillRect(x + (w - markW) / 2, y + (h - markH) / 2, markW, markH, color);
}

function stepView(delta) {
  var month = viewMonth + delta;
  var year = viewYear;
  if (month > 12) {
    month = 1;
    year += 1;
  } else if (month < 1) {
    month = 12;
    year -= 1;
  }
  if (year > YEAR_MAX)
    year = YEAR_MIN;
  if (year < YEAR_MIN)
    year = YEAR_MAX;
  viewYear = year;
  viewMonth = month;
}

function paintMonth(ctx, box, colors, time) {
  var year = viewChosen ? viewYear : time.year;
  var month = viewChosen ? viewMonth : time.month;
  var length = monthLength(year, month);
  var lead = sundayIndex(year, month, 1);
  var previous = month === 1 ? 31 : monthLength(year, month - 1);
  var markDay = year === time.year && month === time.month && whole(time.day, 1, length);
  var titleH = Math.floor(box.h * 0.16);
  var headH = Math.floor(box.h * 0.12);
  if (titleH < 8)
    titleH = 8;
  if (headH < 8)
    headH = 8;
  if (titleH + headH > box.h - 24) {
    titleH = Math.floor(box.h / 8);
    headH = Math.floor(box.h / 8);
    if (titleH < 1)
      titleH = 1;
    if (headH < 1)
      headH = 1;
  }
  var gridTop = titleH + headH;
  var gridH = box.h - gridTop;
  if (gridH < ROWS)
    gridH = ROWS;
  var rowH = gridH / ROWS;
  var colW = box.w / COLUMNS;
  var titleSize = fitSize(14, box.w - 4, titleH, colors.fontSize + 6);
  var headSize = fitSize(2, colW, headH, colors.fontSize);
  var daySize = fitSize(2, colW, rowH, colors.fontSize + 2);
  var title = MONTHS[month - 1] + " " + String(year);

  textAt(ctx, title, box.w / 2, titleH / 2, titleSize, colors.accent, "center");

  var col;
  for (col = 0; col < COLUMNS; col += 1) {
    textAt(ctx, WEEKDAYS[col], col * colW + colW / 2, titleH + headH / 2, headSize, colors.foreground, "center");
  }

  var index;
  for (index = 0; index < CELLS; index += 1) {
    var column = index % COLUMNS;
    var row = Math.floor(index / COLUMNS);
    var offset = index - lead;
    var dayNum;
    var inMonth;
    if (offset >= 0 && offset < length) {
      dayNum = offset + 1;
      inMonth = true;
    } else if (offset < 0) {
      dayNum = previous + offset + 1;
      inMonth = false;
    } else {
      dayNum = offset - length + 1;
      inMonth = false;
    }
    var x = column * colW;
    var y = gridTop + row * rowH;
    var today = inMonth && markDay && dayNum === time.day;
    var color = colors.foreground;
    if (!inMonth)
      color = colors.dim;
    else if (today)
      color = colors.accent;
    if (today)
      paintToday(ctx, x, y, colW, rowH, colors.urgent);
    textAt(ctx, String(dayNum), x + colW / 2, y + rowH / 2, daySize, color, "center");
  }
}

function paint(ctx, time, theme) {
  if (!ctx)
    return;
  var colors = palette(theme);
  var box = boxOf(ctx);
  ctx.fill(colors.background);
  if (!time || time.available !== true || !monthReady(time)) {
    paintDash(ctx, box, colors);
    return;
  }
  paintMonth(ctx, box, colors, time);
}

function onPointer(surface, shell, event) {
  if (!event || event.type !== "wheel")
    return;
  if (event.delta !== 1 && event.delta !== -1)
    return;
  var time = shell.data.get("time");
  if (!time || time.available !== true || !monthReady(time))
    return;
  if (!viewChosen) {
    viewYear = time.year;
    viewMonth = time.month;
  }
  stepView(event.delta);
  viewChosen = true;
  surface.invalidate();
}

function load(shell) {
  shell.data.subscribe("time", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    viewChosen = false;
    surface.onDraw = function (ctx) {
      paint(ctx, shell.data.get("time"), shell.data.get("theme"));
    };
    surface.onPointer = function (event) {
      onPointer(surface, shell, event);
    };
    surface.requestSize({ width: CARD_W, height: CARD_H });
  };
}
