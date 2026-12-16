// World clock card. Reads the shell zones and theme snapshots only.
// Three cities. Each column is a name, a round dial, then a 7-segment time.

var CARD_WIDTH = 468;
var CARD_HEIGHT = 276;
var SHOW_COUNT = 3;
var DIAL_R = 56;
var DIAL_CY = 96;
var DIGIT_Y = 168;
var DIGIT_W = 18;
var DIGIT_H = 36;
var DIGIT_T = 4;
var DIGIT_GAP = 4;
var COLON_W = 8;

var COLOR_BACKGROUND = "#1e1e2e";
var COLOR_FOREGROUND = "#cdd6f4";
var COLOR_ACCENT = "#89b4fa";
var COLOR_URGENT = "#f38ba8";
var FONT_PX = 13;
var UNAVAILABLE = "\u2014";

var DIGIT_BITS = [
  "abcdef",
  "bc",
  "abdeg",
  "abcdg",
  "bcfg",
  "acdfg",
  "acdefg",
  "abc",
  "abcdefg",
  "abcdfg"
];

function isHexColor(value) {
  if (typeof value !== "string")
    return false;
  var length = value.length;
  if (length !== 7 && length !== 9)
    return false;
  if (value.charCodeAt(0) !== 35)
    return false;
  var index = 1;
  while (index < length) {
    var code = value.charCodeAt(index);
    var hex = (code >= 48 && code <= 57) ||
      (code >= 65 && code <= 70) ||
      (code >= 97 && code <= 102);
    if (!hex)
      return false;
    index += 1;
  }
  return true;
}

function isFiniteNumber(value) {
  return typeof value === "number" && value === value && value < 1e9 && value > -1e9;
}

function colorOf(theme, key, fallback) {
  if (theme && theme.available === true && isHexColor(theme[key]))
    return theme[key];
  return fallback;
}

function shown(value) {
  if (typeof value !== "string" || value.length === 0)
    return UNAVAILABLE;
  if (value.length > 32)
    return value.slice(0, 32);
  return value;
}

function ghost(color) {
  if (typeof color === "string" && color.length === 7)
    return color + "33";
  return "#cdd6f433";
}

function boxSize(ctx) {
  var width = CARD_WIDTH;
  var height = CARD_HEIGHT;
  if (ctx && isFiniteNumber(ctx.width) && ctx.width >= 48 && ctx.width <= 480 &&
      isFiniteNumber(ctx.height) && ctx.height >= 48 && ctx.height <= 320) {
    width = ctx.width;
    height = ctx.height;
  }
  return { width: width, height: height };
}

function fitScale(width, height) {
  var sx = width / CARD_WIDTH;
  var sy = height / CARD_HEIGHT;
  var scale = sx < sy ? sx : sy;
  if (scale > 1)
    scale = 1;
  if (scale < 0.35)
    scale = 0.35;
  return scale;
}

function clockParts(entry) {
  if (!entry || typeof entry !== "object")
    return null;
  if (!isFiniteNumber(entry.hour) || !isFiniteNumber(entry.minute))
    return null;
  var hour = Math.round(entry.hour);
  var minute = Math.round(entry.minute);
  if (hour < 0 || hour > 23 || minute < 0 || minute > 59)
    return null;
  return { hour: hour, minute: minute };
}

function polar(cx, cy, radius, fraction) {
  var theta = fraction * 2 * Math.PI - Math.PI / 2;
  return {
    x: cx + Math.cos(theta) * radius,
    y: cy + Math.sin(theta) * radius
  };
}

function drawDial(ctx, cx, cy, radius, hour, minute, foreground, accent, dim) {
  ctx.strokeCircle(cx, cy, radius, foreground, Math.max(2, Math.round(radius * 0.035)));
  var tick = 0;
  while (tick < 12) {
    var outer = polar(cx, cy, radius * 0.94, tick / 12);
    var inner = polar(cx, cy, radius * (tick % 3 === 0 ? 0.74 : 0.84), tick / 12);
    var mark = tick % 3 === 0 ? accent : dim;
    var width = tick % 3 === 0 ? 3 : 2;
    ctx.strokeLine(inner.x, inner.y, outer.x, outer.y, mark, width);
    tick += 1;
  }
  var hourTurn = ((hour % 12) + minute / 60) / 12;
  var minuteTurn = minute / 60;
  var hourTip = polar(cx, cy, radius * 0.52, hourTurn);
  var minuteTip = polar(cx, cy, radius * 0.72, minuteTurn);
  ctx.strokeLine(cx, cy, hourTip.x, hourTip.y, foreground, Math.max(3, Math.round(radius * 0.07)));
  ctx.strokeLine(cx, cy, minuteTip.x, minuteTip.y, accent, Math.max(2, Math.round(radius * 0.045)));
  ctx.fillCircle(cx, cy, Math.max(3, Math.round(radius * 0.07)), accent);
}

function bitOn(bits, name) {
  return bits.indexOf(name) >= 0;
}

function drawDigit(ctx, x, y, w, h, t, bits, on, off) {
  var mid = y + h / 2;
  var span = h / 2 - t;
  if (span < 1)
    span = 1;
  var bar = w - t * 2;
  if (bar < 1)
    bar = 1;
  ctx.fillRect(x + t, y, bar, t, bitOn(bits, "a") ? on : off);
  ctx.fillRect(x + w - t, y + t, t, span, bitOn(bits, "b") ? on : off);
  ctx.fillRect(x + w - t, mid, t, span, bitOn(bits, "c") ? on : off);
  ctx.fillRect(x + t, y + h - t, bar, t, bitOn(bits, "d") ? on : off);
  ctx.fillRect(x, mid, t, span, bitOn(bits, "e") ? on : off);
  ctx.fillRect(x, y + t, t, span, bitOn(bits, "f") ? on : off);
  ctx.fillRect(x + t, mid - t / 2, bar, t, bitOn(bits, "g") ? on : off);
}

function drawColon(ctx, x, y, h, t, color) {
  var size = t;
  if (size < 2)
    size = 2;
  var gap = h / 4;
  ctx.fillRect(x, y + gap, size, size, color);
  ctx.fillRect(x, y + h - gap - size, size, size, color);
}

function twoDigits(value) {
  if (value < 10)
    return "0" + String(value);
  return String(value);
}

function drawReadout(ctx, cx, y, hour, minute, scale, on, off) {
  var w = Math.max(8, Math.round(DIGIT_W * scale));
  var h = Math.max(14, Math.round(DIGIT_H * scale));
  var t = Math.max(2, Math.round(DIGIT_T * scale));
  if (t * 3 > h)
    t = Math.max(1, Math.floor(h / 5));
  if (t * 2 >= w)
    t = Math.max(1, Math.floor(w / 3));
  var gap = Math.max(2, Math.round(DIGIT_GAP * scale));
  var colon = Math.max(4, Math.round(COLON_W * scale));
  var total = w * 4 + gap * 3 + colon;
  var left = Math.round(cx - total / 2);
  var text = twoDigits(hour) + twoDigits(minute);
  drawDigit(ctx, left, y, w, h, t, DIGIT_BITS[text.charCodeAt(0) - 48], on, off);
  drawDigit(ctx, left + w + gap, y, w, h, t, DIGIT_BITS[text.charCodeAt(1) - 48], on, off);
  drawColon(ctx, left + (w + gap) * 2, y, h, t, on);
  var after = left + (w + gap) * 2 + colon + gap;
  drawDigit(ctx, after, y, w, h, t, DIGIT_BITS[text.charCodeAt(2) - 48], on, off);
  drawDigit(ctx, after + w + gap, y, w, h, t, DIGIT_BITS[text.charCodeAt(3) - 48], on, off);
  return y + h;
}

function drawColumn(ctx, entry, index, count, width, height, scale, foreground, accent, urgent) {
  var colW = width / count;
  var cx = colW * index + colW / 2;
  var radius = Math.max(12, Math.round(DIAL_R * scale));
  var cy = Math.round(DIAL_CY * scale);
  var digitY = Math.round(DIGIT_Y * scale);
  var label = UNAVAILABLE;
  var parts = null;
  var offset = 0;
  if (entry && typeof entry === "object") {
    label = shown(entry.label);
    parts = clockParts(entry);
    if (entry.dayOffset === 1 || entry.dayOffset === -1)
      offset = entry.dayOffset;
  }
  var labelSize = Math.max(11, Math.round(15 * scale));
  ctx.save();
  ctx.clip(colW * index, 0, colW, cy - radius);
  ctx.fillText(label, cx, Math.max(labelSize, Math.round(22 * scale)), {
    font: "ui",
    size: labelSize,
    color: foreground,
    align: "center",
    baseline: "middle"
  });
  ctx.restore();
  if (!parts) {
    ctx.fillText(UNAVAILABLE, cx, digitY + Math.round(18 * scale), {
      font: "ui",
      size: labelSize,
      color: foreground,
      align: "center",
      baseline: "middle"
    });
    return;
  }
  drawDial(ctx, cx, cy, radius, parts.hour, parts.minute, foreground, accent, ghost(foreground));
  var below = drawReadout(ctx, cx, digitY, parts.hour, parts.minute, scale, accent, ghost(accent));
  if (offset !== 0) {
    ctx.fillText(offset === 1 ? "+1" : "-1", cx, below + Math.round(14 * scale), {
      font: "ui",
      size: Math.max(11, Math.round(FONT_PX * scale)),
      color: urgent,
      align: "center",
      baseline: "middle"
    });
  }
}

function drawUnavailable(ctx, width, height, color) {
  ctx.fillText(UNAVAILABLE, width / 2, height / 2, {
    font: "ui",
    size: FONT_PX,
    color: color,
    align: "center",
    baseline: "middle"
  });
}

function drawZones(ctx, zones, theme) {
  var background = colorOf(theme, "background", COLOR_BACKGROUND);
  var foreground = colorOf(theme, "foreground", COLOR_FOREGROUND);
  var accent = colorOf(theme, "accent", COLOR_ACCENT);
  var urgent = colorOf(theme, "urgent", COLOR_URGENT);
  var box = boxSize(ctx);
  var list = zones && zones.available === true && Array.isArray(zones.zones) ? zones.zones : null;

  ctx.fill(background);
  ctx.save();
  ctx.clip(0, 0, box.width, box.height);
  var count = 0;
  if (list) {
    count = list.length;
    if (typeof count !== "number" || count !== count || count < 0)
      count = 0;
    if (count > SHOW_COUNT)
      count = SHOW_COUNT;
    count = Math.floor(count);
  }
  if (!list || count === 0) {
    drawUnavailable(ctx, box.width, box.height, foreground);
  } else {
    var scale = fitScale(box.width, box.height);
    var index = 0;
    while (index < count) {
      drawColumn(ctx, list[index], index, count, box.width, box.height, scale, foreground, accent, urgent);
      index += 1;
    }
  }
  ctx.restore();
}

function load(shell) {
  shell.data.subscribe("zones", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    surface.onDraw = function (ctx) {
      var zones = shell.data.get("zones");
      var theme = shell.data.get("theme");
      drawZones(ctx, zones, theme);
    };
    surface.requestSize({ width: CARD_WIDTH, height: CARD_HEIGHT });
  };
}
