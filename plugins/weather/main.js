// Weather card. Paints the shell snapshot only.

var CARD_W = 336;
var CARD_H = 180;
var DEFAULT_BG = "#1e1e2e";
var DEFAULT_FG = "#cdd6f4";
var DEFAULT_ACCENT = "#89b4fa";
var DEFAULT_URGENT = "#f38ba8";
var CONDITIONS = ["clear", "cloudy", "rain", "snow", "storm", "fog", "unknown"];

function hexColor(value, fallback) {
  if (typeof value !== "string" || value.length !== 7 || value.charAt(0) !== "#") {
    return fallback;
  }
  var digits = "0123456789abcdefABCDEF";
  var i;
  for (i = 1; i < 7; i += 1) {
    if (digits.indexOf(value.charAt(i)) < 0) {
      return fallback;
    }
  }
  return value;
}

function fontPx(value) {
  if (typeof value !== "number" || value !== value || value < 13 || value > 16) {
    return 13;
  }
  return value;
}

function palette(theme) {
  var colors = {
    background: DEFAULT_BG,
    foreground: DEFAULT_FG,
    accent: DEFAULT_ACCENT,
    urgent: DEFAULT_URGENT,
    fontSize: 13
  };
  if (!theme || theme.available === false) {
    return colors;
  }
  colors.background = hexColor(theme.background, DEFAULT_BG);
  colors.foreground = hexColor(theme.foreground, DEFAULT_FG);
  colors.accent = hexColor(theme.accent, DEFAULT_ACCENT);
  colors.urgent = hexColor(theme.urgent, DEFAULT_URGENT);
  colors.fontSize = fontPx(theme.fontSize);
  return colors;
}

function boxOf(ctx) {
  var w = CARD_W;
  var h = CARD_H;
  if (ctx && typeof ctx.width === "number" && ctx.width >= 48 && ctx.width <= 480) {
    w = ctx.width;
  }
  if (ctx && typeof ctx.height === "number" && ctx.height >= 48 && ctx.height <= 320) {
    h = ctx.height;
  }
  return { w: w, h: h };
}

function safeCondition(value) {
  if (typeof value !== "string") {
    return "";
  }
  var i;
  for (i = 0; i < CONDITIONS.length; i += 1) {
    if (value === CONDITIONS[i]) {
      return value;
    }
  }
  return "";
}

function safeLabel(value) {
  if (typeof value !== "string" || value.length < 1 || value.length > 16) {
    return "";
  }
  var i;
  for (i = 0; i < value.length; i += 1) {
    var c = value.charCodeAt(i);
    var letter = (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || (c >= 192 && c <= 255);
    if (!letter && c !== 32 && c !== 45 && c !== 46) {
      return "";
    }
  }
  return value;
}

function safePlace(value) {
  if (typeof value !== "string" || value.length < 1) {
    return "";
  }
  if (value.length > 64) {
    value = value.substring(0, 64);
  }
  if (value.indexOf("/") >= 0 || value.indexOf(":") >= 0 || value.indexOf("\\") >= 0) {
    return "";
  }
  var out = "";
  var i;
  for (i = 0; i < value.length; i += 1) {
    var c = value.charCodeAt(i);
    if (c < 32 || c === 127) {
      continue;
    }
    out += value.charAt(i);
  }
  return out;
}

function safeText(value) {
  if (typeof value !== "string" || value.length < 1 || value.length > 16) {
    return "";
  }
  var i;
  for (i = 0; i < value.length; i += 1) {
    var c = value.charCodeAt(i);
    var digit = c >= 48 && c <= 57;
    var ok = digit || c === 32 || c === 43 || c === 45 || c === 46 || c === 67 || c === 99 || c === 0xb0 || c === 8722;
    if (!ok) {
      return "";
    }
  }
  return value;
}

function intText(value) {
  if (typeof value !== "number" || value !== value || value === Infinity || value === -Infinity) {
    return "";
  }
  var n = Math.round(value);
  if (n < -99 || n > 99) {
    return "";
  }
  return String(n);
}

function drawText(ctx, text, x, y, opts, clipX, clipY, clipW, clipH) {
  if (typeof text !== "string" || text.length < 1 || text.length > 1024) {
    return;
  }
  if (clipX < 0 || clipY < 0 || clipW < 1 || clipH < 1) {
    return;
  }
  ctx.save();
  ctx.clip(clipX, clipY, clipW, clipH);
  ctx.fillText(text, x, y, opts);
  ctx.restore();
}

function paintMissing(ctx, theme, box) {
  var colors = palette(theme);
  ctx.fill(colors.background);
  ctx.fillRect(0, 0, box.w, 2, colors.accent);
  drawText(ctx, "\u2014", box.w / 2, box.h / 2, {
    font: "ui",
    size: 28,
    color: colors.foreground,
    align: "center",
    baseline: "middle"
  }, 0, 0, box.w, box.h);
}

function paintDay(ctx, day, y, box, body, colors) {
  if (!day || typeof day !== "object") {
    return;
  }
  var label = safeLabel(day.label);
  var condition = safeCondition(day.condition);
  var high = intText(day.highC);
  var low = intText(day.lowC);
  var range = "";
  if (high !== "" && low !== "") {
    range = high + "\u00b0 / " + low + "\u00b0";
  } else if (high !== "") {
    range = high + "\u00b0";
  } else if (low !== "") {
    range = low + "\u00b0";
  }
  var condColor = condition === "storm" ? colors.urgent : colors.foreground;
  var rangeClip = 140;
  if (rangeClip > box.w) {
    rangeClip = box.w;
  }
  var rangeX = box.w - rangeClip;
  var condClipW = rangeX - 84;
  if (condClipW < 1) {
    condClipW = 1;
  }
  drawText(ctx, label, 12, y, {
    font: "ui",
    size: body,
    color: colors.accent,
    align: "left",
    baseline: "top"
  }, 0, y, 84, body + 4);
  drawText(ctx, condition, 96, y, {
    font: "ui",
    size: body,
    color: condColor,
    align: "left",
    baseline: "top"
  }, 84, y, condClipW, body + 4);
  drawText(ctx, range, box.w - 12, y, {
    font: "ui",
    size: body,
    color: colors.foreground,
    align: "right",
    baseline: "top"
  }, rangeX, y, rangeClip, body + 4);
}

function paintReady(ctx, weather, theme, box) {
  var colors = palette(theme);
  var body = colors.fontSize;
  var title = body + 12;
  if (title > 32) {
    title = 32;
  }
  var placeY = 12;
  var titleY = placeY + body + 6;
  var metaY = titleY + title + 6;
  var ruleY = metaY + body + 8;
  var dayY = ruleY + 8;
  var rowH = body + 8;
  var place = safePlace(weather.place);
  var condition = safeCondition(weather.condition);
  var temp = intText(weather.tempC);
  var text = safeText(weather.text);
  if (temp !== "") {
    temp = temp + "\u00b0";
  }
  var condColor = condition === "storm" ? colors.urgent : colors.foreground;

  ctx.fill(colors.background);
  ctx.fillRect(0, 0, box.w, 2, colors.accent);
  drawText(ctx, place, 12, placeY, {
    font: "ui",
    size: body,
    color: colors.foreground,
    align: "left",
    baseline: "top"
  }, 0, placeY, box.w, body + 4);
  drawText(ctx, text, 12, titleY, {
    font: "ui",
    size: title,
    color: colors.accent,
    align: "left",
    baseline: "top"
  }, 0, titleY, box.w, title + 4);
  drawText(ctx, temp, 12, metaY, {
    font: "ui",
    size: body,
    color: colors.foreground,
    align: "left",
    baseline: "top"
  }, 0, metaY, 72, body + 4);
  drawText(ctx, condition, 96, metaY, {
    font: "ui",
    size: body,
    color: condColor,
    align: "left",
    baseline: "top"
  }, 72, metaY, box.w - 72, body + 4);
  if (box.w > 24) {
    ctx.fillRect(12, ruleY, box.w - 24, 1, colors.accent);
  }

  var days = weather.days;
  var n = 0;
  if (days && typeof days.length === "number" && days.length > 0) {
    n = days.length;
    if (n > 3) {
      n = 3;
    }
  }
  var i;
  for (i = 0; i < n; i += 1) {
    paintDay(ctx, days[i], dayY + i * rowH, box, body, colors);
  }
}

function load(shell) {
  shell.data.subscribe("weather", function () {});
  shell.data.subscribe("theme", function () {});
  shell.onSurface = function (surface) {
    surface.onDraw = function (ctx) {
      var weather = shell.data.get("weather");
      var theme = shell.data.get("theme");
      var box = boxOf(ctx);
      if (!weather || weather.available !== true) {
        paintMissing(ctx, theme, box);
        return;
      }
      paintReady(ctx, weather, theme, box);
    };
    surface.requestSize({ width: CARD_W, height: CARD_H });
  };
}
