// Battery card. Reads the shell battery and theme snapshots only.

var CARD_WIDTH = 220;
var CARD_HEIGHT = 120;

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

function fontPx(theme) {
  if (theme && theme.available === true && isFiniteNumber(theme.fontSize)) {
    var size = Math.round(theme.fontSize);
    if (size >= 8 && size <= 32)
      return size;
  }
  return FONT_PX;
}

function clampPercent(value) {
  if (!isFiniteNumber(value))
    return 0;
  var percent = Math.round(value);
  if (percent < 0)
    return 0;
  if (percent > 100)
    return 100;
  return percent;
}

function stateLabel(value) {
  if (value === "charging" || value === "discharging" || value === "full" || value === "unknown")
    return value;
  return "unknown";
}

function measuredWidth(ctx, text, opts) {
  var box = ctx.measureText(text, opts);
  if (box && isFiniteNumber(box.width) && box.width >= 0)
    return box.width;
  return 0;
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

function drawMeter(ctx, x, y, width, height, percent, color) {
  var nub = 4;
  var body = width - nub - 2;
  if (body < 8) {
    body = width;
    nub = 0;
  }
  ctx.strokeRect(x, y, body, height, color, 1);
  var inner = body - 4;
  if (inner < 1)
    inner = 1;
  var level = Math.round(inner * (percent / 100));
  if (level > inner)
    level = inner;
  if (level > 0)
    ctx.fillRect(x + 2, y + 2, level, Math.max(1, height - 4), color);
  if (nub > 0) {
    var nubHeight = Math.max(4, Math.floor(height / 2));
    if (nubHeight > height)
      nubHeight = height;
    var nubY = y + Math.floor((height - nubHeight) / 2);
    ctx.fillRect(x + body + 2, nubY, nub, nubHeight, color);
  }
}

function drawUnavailable(ctx, width, height, color, size) {
  ctx.fillText(UNAVAILABLE, width / 2, height / 2, {
    font: "ui",
    size: size,
    color: color,
    align: "center",
    baseline: "middle"
  });
}

function drawAvailable(ctx, width, height, battery, foreground, accent, urgent, size) {
  var percent = clampPercent(battery.percent);
  var low = battery.low === true;
  var pad = 16;
  var iconSize = 16;
  var meterHeight = 20;
  var percentSize = 28;
  var gap = 8;
  var block = iconSize + gap + meterHeight + gap + percentSize + gap + size;
  var top = Math.floor((height - block) / 2);
  if (top < 8)
    top = 8;

  ctx.fillText("\uF240", width / 2, top, {
    font: "icon",
    size: iconSize,
    color: accent,
    align: "center",
    baseline: "top"
  });

  var meterWidth = width - pad * 2;
  if (meterWidth < 8)
    meterWidth = Math.max(8, width);
  var meterX = Math.floor((width - meterWidth) / 2);
  if (meterX < 0)
    meterX = 0;
  drawMeter(ctx, meterX, top + iconSize + gap, meterWidth, meterHeight, percent, accent);

  var percentText = String(percent) + "%";
  var percentOpts = {
    font: "ui",
    size: percentSize,
    color: foreground,
    align: "left",
    baseline: "top"
  };
  var percentY = top + iconSize + gap + meterHeight + gap;
  var percentWidth = measuredWidth(ctx, percentText, percentOpts);
  var mark = "!";
  var markWidth = 0;
  var markGap = 0;
  var markOpts = null;
  if (low) {
    markOpts = {
      font: "ui",
      size: percentSize,
      color: urgent,
      align: "left",
      baseline: "top"
    };
    markWidth = measuredWidth(ctx, mark, markOpts);
    markGap = 8;
  }
  var rowWidth = percentWidth + markGap + markWidth;
  var rowX = Math.floor((width - rowWidth) / 2);
  if (rowX < 4)
    rowX = 4;
  ctx.fillText(percentText, rowX, percentY, percentOpts);
  if (low)
    ctx.fillText(mark, rowX + percentWidth + markGap, percentY, markOpts);

  ctx.fillText(stateLabel(battery.state), width / 2, percentY + percentSize + gap, {
    font: "ui",
    size: size,
    color: foreground,
    align: "center",
    baseline: "top"
  });
}

function drawBattery(battery, theme, ctx) {
  var background = colorOf(theme, "background", COLOR_BACKGROUND);
  var foreground = colorOf(theme, "foreground", COLOR_FOREGROUND);
  var accent = colorOf(theme, "accent", COLOR_ACCENT);
  var urgent = colorOf(theme, "urgent", COLOR_URGENT);
  var box = boxSize(ctx);

  ctx.fill(background);
  ctx.save();
  ctx.clip(0, 0, box.width, box.height);
  if (battery && battery.available === true)
    drawAvailable(ctx, box.width, box.height, battery, foreground, accent, urgent, fontPx(theme));
  else
    drawUnavailable(ctx, box.width, box.height, foreground, fontPx(theme));
  ctx.restore();
}

function load(shell) {
  shell.data.subscribe("battery", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    surface.onDraw = function (ctx) {
      var battery = shell.data.get("battery");
      var theme = shell.data.get("theme");
      drawBattery(battery, theme, ctx);
    };
    surface.requestSize({ width: CARD_WIDTH, height: CARD_HEIGHT });
  };
}
