// Volume card. Reads the shell volume and theme snapshots only.

var CARD_WIDTH = 240;
var CARD_HEIGHT = 120;

var COLOR_BACKGROUND = "#1e1e2e";
var COLOR_FOREGROUND = "#cdd6f4";
var COLOR_ACCENT = "#89b4fa";
var COLOR_URGENT = "#f38ba8";
var FONT_PX = 13;
var UNAVAILABLE = "\u2014";
var MUTE_MARK = "\uF028";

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

function muteBox(width, height) {
  var side = 36;
  var bottom = 8;
  if (height < 88) {
    side = 24;
    bottom = 4;
  }
  if (side > width - 8)
    side = width - 8;
  var limit = height - bottom - 12;
  if (side > limit)
    side = limit;
  if (side < 12)
    side = 12;
  if (side > width)
    side = width;
  if (side > height)
    side = height;
  if (side < 1)
    side = 1;
  side = Math.floor(side);
  var x = Math.floor((width - side) / 2);
  var y = Math.floor(height - bottom - side);
  if (x < 0)
    x = 0;
  if (y < 0)
    y = 0;
  return { x: x, y: y, width: side, height: side };
}

function contains(box, x, y) {
  return isFiniteNumber(x) && isFiniteNumber(y) &&
    x >= box.x && x <= box.x + box.width &&
    y >= box.y && y <= box.y + box.height;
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

function drawAvailable(ctx, width, height, volume, foreground, accent, urgent) {
  var muted = volume.muted === true;
  var percentColor = muted ? urgent : foreground;
  var markColor = muted ? urgent : accent;
  var mute = muteBox(width, height);
  var percentSize = 32;
  if (percentSize > mute.y - 8)
    percentSize = mute.y - 8;
  if (percentSize < 8)
    percentSize = 8;
  var percentY = Math.floor(mute.y / 2);
  ctx.fillText(String(clampPercent(volume.percent)) + "%", width / 2, percentY, {
    font: "ui",
    size: percentSize,
    color: percentColor,
    align: "center",
    baseline: "middle"
  });
  ctx.strokeRect(mute.x, mute.y, mute.width, mute.height, markColor, 1);
  var markSize = mute.width - 12;
  if (markSize < 8)
    markSize = 8;
  if (markSize > mute.height - 8)
    markSize = mute.height - 8;
  ctx.fillText(MUTE_MARK, mute.x + mute.width / 2, mute.y + mute.height / 2, {
    font: "icon",
    size: markSize,
    color: markColor,
    align: "center",
    baseline: "middle"
  });
}

function drawVolume(volume, theme, ctx) {
  var background = colorOf(theme, "background", COLOR_BACKGROUND);
  var foreground = colorOf(theme, "foreground", COLOR_FOREGROUND);
  var accent = colorOf(theme, "accent", COLOR_ACCENT);
  var urgent = colorOf(theme, "urgent", COLOR_URGENT);
  var box = boxSize(ctx);

  ctx.fill(background);
  ctx.save();
  ctx.clip(0, 0, box.width, box.height);
  if (volume && volume.available === true)
    drawAvailable(ctx, box.width, box.height, volume, foreground, accent, urgent);
  else
    drawUnavailable(ctx, box.width, box.height, foreground, fontPx(theme));
  ctx.restore();
}

function pointerAction(event, volume, width, height) {
  if (!event)
    return "";
  if (event.type === "wheel") {
    if (event.delta === 1)
      return "volume-up";
    if (event.delta === -1)
      return "volume-down";
    return "";
  }
  if (event.type !== "up" || event.button !== "left")
    return "";
  if (!volume || volume.available !== true)
    return "";
  if (!contains(muteBox(width, height), event.x, event.y))
    return "";
  return "volume-toggle-mute";
}

function load(shell) {
  shell.data.subscribe("volume", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    var drawn = { width: CARD_WIDTH, height: CARD_HEIGHT };
    surface.onDraw = function (ctx) {
      var volume = shell.data.get("volume");
      var theme = shell.data.get("theme");
      drawn = boxSize(ctx);
      drawVolume(volume, theme, ctx);
    };
    surface.onPointer = function (event) {
      var volume = shell.data.get("volume");
      var action = pointerAction(event, volume, drawn.width, drawn.height);
      if (action)
        shell.invoke(action);
    };
    surface.requestSize({ width: CARD_WIDTH, height: CARD_HEIGHT });
  };
}
