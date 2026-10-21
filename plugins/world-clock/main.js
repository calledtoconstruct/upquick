// World clock card. Reads the shell zones and theme snapshots only.

var ROW_COUNT = 6;
var ROW_HEIGHT = 24;
var CARD_WIDTH = 260;
var CARD_HEIGHT = ROW_COUNT * ROW_HEIGHT;

var COLOR_BACKGROUND = "#1e1e2e";
var COLOR_FOREGROUND = "#cdd6f4";
var COLOR_ACCENT = "#89b4fa";
var COLOR_URGENT = "#f38ba8";
var FONT_PX = 13;
var UNAVAILABLE = "\u2014";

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
  if (value.length > 256)
    return value.slice(0, 256);
  return value;
}

function offsetText(value) {
  if (value === 0)
    return "0";
  if (value === 1)
    return "+1";
  if (value === -1)
    return "-1";
  return UNAVAILABLE;
}

function measuredWidth(ctx, text, opts) {
  var box = ctx.measureText(text, opts);
  if (box && isFiniteNumber(box.width) && box.width > 0)
    return box.width;
  return text.length * opts.size * 0.6;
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

function textOpts(size, color, align) {
  return {
    font: "ui",
    size: size,
    color: color,
    align: align,
    baseline: "middle"
  };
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

function drawRow(ctx, width, rowHeight, index, entry, foreground, accent, urgent) {
  var label = UNAVAILABLE;
  var text = UNAVAILABLE;
  var offset = UNAVAILABLE;
  var offsetColor = foreground;
  if (entry && typeof entry === "object") {
    label = shown(entry.label);
    text = shown(entry.text);
    offset = offsetText(entry.dayOffset);
    if (entry.dayOffset === 1 || entry.dayOffset === -1)
      offsetColor = urgent;
  }

  var rowTop = rowHeight * index;
  var y = rowTop + rowHeight / 2;
  var labelOpts = textOpts(FONT_PX, foreground, "left");
  var timeOpts = textOpts(FONT_PX, accent, "right");
  var offsetOpts = textOpts(FONT_PX, offsetColor, "right");
  var offsetWidth = measuredWidth(ctx, offset, offsetOpts);
  var timeWidth = measuredWidth(ctx, text, timeOpts);
  if (offsetWidth > 48)
    offsetWidth = 48;
  if (timeWidth > 80)
    timeWidth = 80;

  var gap = 12;
  var offsetX = width;
  var timeX = width - offsetWidth - gap;
  var labelLimit = timeX - timeWidth - gap;
  if (labelLimit < 1)
    labelLimit = 1;
  if (timeX < 0)
    timeX = 0;

  ctx.save();
  ctx.clip(0, rowTop, labelLimit, rowHeight);
  ctx.fillText(label, 0, y, labelOpts);
  ctx.restore();

  ctx.save();
  ctx.clip(timeX - timeWidth, rowTop, timeWidth, rowHeight);
  ctx.fillText(text, timeX, y, timeOpts);
  ctx.restore();

  ctx.save();
  ctx.clip(offsetX - offsetWidth, rowTop, offsetWidth, rowHeight);
  ctx.fillText(offset, offsetX, y, offsetOpts);
  ctx.restore();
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
  if (!list) {
    drawUnavailable(ctx, box.width, box.height, foreground);
  } else {
    var count = list.length;
    if (typeof count !== "number" || count !== count || count < 0)
      count = 0;
    if (count > ROW_COUNT)
      count = ROW_COUNT;
    count = Math.floor(count);
    var rowHeight = box.height / ROW_COUNT;
    var index = 0;
    while (index < count) {
      drawRow(ctx, box.width, rowHeight, index, list[index], foreground, accent, urgent);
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
