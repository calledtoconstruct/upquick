// Volume card. Reads the shell volume and theme snapshots only.

var CARD_WIDTH = 420;
var CARD_HEIGHT = 196;
var PAD = 16;
var BUTTON = 52;
var TRACK_H = 36;
var GAP = 12;
var PERCENT_BAND = 44;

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

var dragging = false;
var dragLevel = 0;

function layout(width, height) {
  var pad = PAD;
  var button = BUTTON;
  var trackH = TRACK_H;
  var gap = GAP;
  var percentBand = PERCENT_BAND;
  if (width < 280 || height < 150) {
    pad = 8;
    button = 36;
    trackH = 24;
    gap = 8;
    percentBand = 28;
  }
  var muteSide = button;
  var muteY = height - pad - muteSide;
  if (muteY < percentBand + button + 8)
    muteY = percentBand + button + 8;
  if (muteY + muteSide > height)
    muteY = height - muteSide;
  if (muteY < 0)
    muteY = 0;
  var muteX = Math.floor((width - muteSide) / 2);
  if (muteX < 0)
    muteX = 0;
  var mute = { x: muteX, y: muteY, width: muteSide, height: muteSide };
  var rowBottom = mute.y - 12;
  var rowTop = percentBand;
  if (rowTop > rowBottom - button)
    rowTop = rowBottom - button;
  if (rowTop < 0)
    rowTop = 0;
  var rowY = rowTop;
  if (rowBottom - rowTop > button)
    rowY = rowTop + Math.floor((rowBottom - rowTop - button) / 2);
  var minus = { x: pad, y: rowY, width: button, height: button };
  var plusX = width - pad - button;
  if (plusX < minus.x + button + gap)
    plusX = minus.x + button + gap;
  var plus = { x: plusX, y: rowY, width: button, height: button };
  var trackX = minus.x + button + gap;
  var trackW = plus.x - gap - trackX;
  if (trackW < 1)
    trackW = 1;
  if (trackH > button)
    trackH = button;
  var trackY = rowY + Math.floor((button - trackH) / 2);
  var track = { x: trackX, y: trackY, width: trackW, height: trackH };
  var hit = { x: track.x, y: rowY, width: track.width, height: button };
  return { minus: minus, plus: plus, track: track, hit: hit, mute: mute };
}

function levelAt(track, x) {
  var span = track.width;
  if (span < 1)
    return 0;
  var t = (x - track.x) / span;
  if (t < 0)
    t = 0;
  if (t > 1)
    t = 1;
  return Math.round(t * 100);
}

function levelAction(level) {
  return "volume-set-" + String(level);
}

function shownLevel(volume) {
  if (dragging)
    return dragLevel;
  return clampPercent(volume.percent);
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

function drawControl(ctx, box, glyph, color, textSize) {
  ctx.strokeRect(box.x, box.y, box.width, box.height, color, 2);
  ctx.fillText(glyph, box.x + box.width / 2, box.y + box.height / 2, {
    font: glyph === MUTE_MARK ? "icon" : "ui",
    size: textSize,
    color: color,
    align: "center",
    baseline: "middle"
  });
}

function drawAvailable(ctx, width, height, volume, foreground, accent, urgent) {
  var muted = volume.muted === true;
  var level = shownLevel(volume);
  var levelColor = muted ? urgent : accent;
  var places = layout(width, height);
  var percentSize = height < 150 ? 22 : 32;
  if (percentSize > places.minus.y - 4)
    percentSize = places.minus.y - 4;
  if (percentSize < 12)
    percentSize = 12;
  ctx.fillText(String(level) + "%", width / 2, Math.floor(places.minus.y / 2), {
    font: "ui",
    size: percentSize,
    color: muted ? urgent : foreground,
    align: "center",
    baseline: "middle"
  });
  var track = places.track;
  ctx.strokeRect(track.x, track.y, track.width, track.height, foreground, 2);
  var fillW = Math.round(track.width * level / 100);
  if (fillW > 0)
    ctx.fillRect(track.x, track.y, fillW, track.height, levelColor);
  var thumbW = 14;
  if (thumbW > track.width)
    thumbW = track.width;
  var travel = track.width - thumbW;
  if (travel < 0)
    travel = 0;
  var thumbX = track.x + Math.round(travel * level / 100);
  ctx.fillRect(thumbX, track.y, thumbW, track.height, foreground);
  var glyph = places.minus.width >= 44 ? 28 : 20;
  drawControl(ctx, places.minus, "-", accent, glyph);
  drawControl(ctx, places.plus, "+", accent, glyph);
  var markSize = places.mute.width - 16;
  if (markSize < 12)
    markSize = 12;
  if (markSize > places.mute.height - 12)
    markSize = places.mute.height - 12;
  drawControl(ctx, places.mute, MUTE_MARK, muted ? urgent : accent, markSize);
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
  var places = layout(width, height);
  if (!volume || volume.available !== true) {
    if (event.type === "down" || event.type === "up")
      dragging = false;
    return "";
  }
  if (event.type === "down" && event.button === "left") {
    if (contains(places.hit, event.x, event.y)) {
      dragging = true;
      dragLevel = levelAt(places.track, event.x);
      return levelAction(dragLevel);
    }
    dragging = false;
    return "";
  }
  if (event.type === "move") {
    if (!dragging)
      return "";
    dragLevel = levelAt(places.track, event.x);
    return levelAction(dragLevel);
  }
  if (event.type !== "up" || event.button !== "left")
    return "";
  if (dragging) {
    dragging = false;
    dragLevel = levelAt(places.track, event.x);
    return levelAction(dragLevel);
  }
  if (contains(places.minus, event.x, event.y))
    return "volume-down";
  if (contains(places.plus, event.x, event.y))
    return "volume-up";
  if (contains(places.mute, event.x, event.y))
    return "volume-toggle-mute";
  return "";
}

function load(shell) {
  shell.data.subscribe("volume", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    var drawn = { width: CARD_WIDTH, height: CARD_HEIGHT };
    dragging = false;
    surface.onHide = function () {
      dragging = false;
    };
    surface.onDraw = function (ctx) {
      var volume = shell.data.get("volume");
      var theme = shell.data.get("theme");
      drawn = boxSize(ctx);
      drawVolume(volume, theme, ctx);
    };
    surface.onPointer = function (event) {
      var volume = shell.data.get("volume");
      var action = pointerAction(event, volume, drawn.width, drawn.height);
      if (action) {
        try {
          shell.invoke(action);
        } catch (error) {
          void error;
        }
      }
      if (action || dragging)
        surface.invalidate();
    };
    surface.requestSize({ width: CARD_WIDTH, height: CARD_HEIGHT });
  };
}
