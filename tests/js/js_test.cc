#include "data/actions.h"
#include "data/requests.h"
#include "js/runtime.h"
#include "menu/catalog.h"

#include <quickjs.h>

#include "menu/background.h"

#include <QApplication>
#include <QColor>
#include <QImage>
#include <QImageReader>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static_assert(JS_EVAL_TYPE_GLOBAL == 0, "JS_EVAL_TYPE_GLOBAL");
static_assert(JS_EVAL_TYPE_MODULE == (1 << 0), "JS_EVAL_TYPE_MODULE");
static_assert(JS_EVAL_FLAG_STRICT == (1 << 3), "JS_EVAL_FLAG_STRICT");

namespace {

int g_failures = 0;

void fail(int line, const char *text)
{
    std::fprintf(stderr, "fail js_test.cc:%d: %s\n", line, text);
    ++g_failures;
}

void expect(bool condition, const char *text, int line)
{
    if (!condition)
        fail(line, text);
}

void expect_str(const std::string &actual, const char *wanted, const char *text, int line)
{
    if (actual == wanted)
        return;
    std::fprintf(stderr, "fail js_test.cc:%d: %s actual=%s wanted=%s\n", line, text, actual.c_str(), wanted);
    ++g_failures;
}

void ignore_spawn(const std::vector<std::string> &, void *) {}

const char *kThrowers = R"JS(
var evalResult = "missing";
try { eval("1"); evalResult = "called"; }
catch (e) { evalResult = (e instanceof TypeError && e.message === "eval is not supported") ? "type" : "other"; }
var functionResult = "missing";
try { Function("return 1"); functionResult = "called"; }
catch (e) { functionResult = (e instanceof TypeError) ? "type" : "other"; }
var protoResult = "missing";
try { (function(){}).constructor("return 1"); protoResult = "called"; }
catch (e) { protoResult = (e instanceof TypeError) ? "type" : "other"; }
var generatorResult = "missing";
try { (function*(){}).constructor("return 1"); generatorResult = "called"; }
catch (e) { generatorResult = (e instanceof TypeError) ? "type" : "other"; }
var generatorProto = "missing";
try { Object.getPrototypeOf((function*(){}).constructor)("return 1"); generatorProto = "called"; }
catch (e) { generatorProto = (e instanceof TypeError) ? "type" : "other"; }
)JS";

void check_throwers_and_import()
{
    JsRealm realm("calendar", "date");
    const JsStart status = realm.start(kThrowers, "main.js", {});
    expect(status == JsStart::Ready && realm.alive(), "thrower script stays loaded", __LINE__);
    expect_str(realm.global_string("evalResult"), "type", "global eval throws TypeError", __LINE__);
    expect_str(realm.global_string("functionResult"), "type", "Function throws TypeError", __LINE__);
    expect_str(realm.global_string("protoResult"), "type", "Function.prototype.constructor throws", __LINE__);
    expect_str(realm.global_string("generatorResult"), "type", "generator constructor throws", __LINE__);
    expect_str(realm.global_string("generatorProto"), "type", "generator prototype constructor throws",
               __LINE__);
    expect(realm.import_failed("std"), "std import fails", __LINE__);
    expect(realm.import_failed("os"), "os import fails", __LINE__);
    expect(realm.import_failed("foo.so"), "native import fails", __LINE__);
    expect(realm.import_failed("./rel.js"), "relative import fails", __LINE__);
    expect(realm.alive() && realm.disable_reason().empty(), "failed import does not disable", __LINE__);
}

void check_memory()
{
    JsRealm realm("battery", "battery");
    // quickjs-ng 0.18 keeps s + s as a rope, so doubling does not malloc the
    // logical bytes. repeat() asks for one flat buffer past the 4 MiB limit.
    const char *source = "\"x\".repeat(5 * 1024 * 1024);";
    const JsStart status = realm.start(source, "main.js", {});
    expect(status == JsStart::Disabled && !realm.alive(), "memory limit disables the runtime", __LINE__);
    expect_str(realm.disable_reason(), "memory", "disable reason is memory", __LINE__);
}

void check_interrupt_then_another_runtime()
{
    JsRealm realm("weather", "weather");
    const JsStart status = realm.start("while (true) {}", "main.js", {});
    expect(status == JsStart::Disabled && !realm.alive(), "interrupt disables the runtime", __LINE__);
    expect_str(realm.disable_reason(), "interrupt", "disable reason is interrupt", __LINE__);

    JsRealm next("volume", "volume");
    const JsStart again = next.start("var still = \"yes\";", "main.js", {});
    expect(again == JsStart::Ready && next.alive(), "a second runtime still evaluates", __LINE__);
    expect_str(next.global_string("still"), "yes", "second runtime ran its file", __LINE__);
}

void check_command_rate()
{
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("volume", "volume");
    realm.bind_actions(&actions, "/tmp");
    const char *source = R"JS(
var args = "missing";
function extra() {
  try { shell.invoke("system-menu", "nope"); args = "called"; }
  catch (e) { args = e && e.name ? e.name : "other"; }
}
var unknown = "missing";
function bad() {
  try { shell.invoke("not-a-command"); unknown = "called"; }
  catch (e) { unknown = e && e.name ? e.name : "other"; }
}
var pair = "";
function two() {
  try { shell.invoke("system-menu"); pair = pair + "a"; }
  catch (e) { pair = pair + (e && e.name ? e.name : "x"); }
  try { shell.invoke("system-menu"); pair = pair + "b"; }
  catch (e) { pair = pair + (e && e.name ? e.name : "y"); }
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "command script loads", __LINE__);
    expect(realm.call_hook("extra"), "extra hook", __LINE__);
    expect_str(realm.global_string("args"), "CommandArgs", "second argument is CommandArgs", __LINE__);
    expect(actions.recorded.empty() && actions.posix_spawns == 0, "CommandArgs does not spawn", __LINE__);
    expect(realm.call_hook("bad"), "unknown hook", __LINE__);
    expect_str(realm.global_string("unknown"), "UnknownCommand", "unknown id is UnknownCommand", __LINE__);
    expect(actions.recorded.empty() && actions.posix_spawns == 0, "unknown id does not spawn", __LINE__);
    expect(realm.call_hook("two"), "pair hook", __LINE__);
    expect_str(realm.global_string("pair"), "aCommandRate", "second command in one hook is CommandRate",
               __LINE__);
    expect(actions.recorded.size() == 1 && actions.posix_spawns == 0, "one hook stores one argv and does not spawn",
           __LINE__);
    if (!actions.recorded.empty() && !actions.recorded[0].empty()) {
        expect(actions.recorded[0][0] == "/usr/local/share/up/configs/scripts/system-menu.sh",
               "recorded argv is the stored command", __LINE__);
    } else {
        fail(__LINE__, "recorded argv missing");
    }

    ActionRunner window;
    window.hook = ignore_spawn;
    JsRealm paced("world-clock", "world-clock");
    paced.bind_actions(&window, "/tmp");
    const char *one = R"JS(
var last = "";
function one() {
  try { var r = shell.invoke("system-menu"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
)JS";
    expect(paced.start(one, "main.js", {}) == JsStart::Ready, "window script loads", __LINE__);
    for (int i = 0; i < 4; ++i)
        expect(paced.call_hook("one"), "paced hook", __LINE__);
    expect_str(paced.global_string("last"), "ok", "four commands in a second are stored", __LINE__);
    expect(paced.call_hook("one"), "fifth hook", __LINE__);
    expect_str(paced.global_string("last"), "CommandRate", "fifth command in a second is CommandRate", __LINE__);
    expect(window.recorded.size() == 4 && window.posix_spawns == 0, "CommandRate does not spawn", __LINE__);
    expect(paced.alive(), "CommandRate leaves the runtime loaded", __LINE__);
}

void check_ctx_size()
{
    JsRealm realm("weather", "weather");
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    const char *source = R"JS(
var seen = "";
var face = null;
function load(shell) {
  shell.onSurface = function (surface) {
    face = surface;
    surface.onDraw = function (ctx) {
      seen = seen + (typeof ctx.width) + ":" + ctx.width + "x" + (typeof ctx.height) + ":" + ctx.height + ";";
    };
  };
}
function ask() {
  face.requestSize({ width: 220, height: 100 });
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "ctx size script loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "ctx size card opens", __LINE__);
    realm.note_opened();
    realm.draw_card();
    expect_str(realm.global_string("seen"), "number:48xnumber:48;", "first draw uses 48 before a grant", __LINE__);
    expect(realm.call_hook("ask"), "requestSize hook", __LINE__);
    realm.draw_card();
    expect_str(realm.global_string("seen"), "number:48xnumber:48;number:220xnumber:100;",
               "draw after grant uses the grant before settle", __LINE__);
    realm.settle_card(180, 96);
    expect_str(realm.global_string("seen"), "number:48xnumber:48;number:220xnumber:100;number:180xnumber:96;",
               "settle redraw paints the settled size", __LINE__);
    realm.draw_card();
    expect_str(realm.global_string("seen"),
               "number:48xnumber:48;number:220xnumber:100;number:180xnumber:96;number:180xnumber:96;",
               "later draw keeps the settled size", __LINE__);
}

std::string read_text(const char *path)
{
    std::ifstream in(path);
    if (!in)
        return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string volume_plugin()
{
    const std::string direct = read_text("plugins/volume/main.js");
    if (!direct.empty())
        return direct;
    return read_text("../../plugins/volume/main.js");
}

void expect_last(const std::vector<std::string> &ids, const char *wanted, const char *text, int line)
{
    if (ids.empty()) {
        fail(line, text);
        return;
    }
    expect_str(ids.back(), wanted, text, line);
}

void check_volume_level_rate()
{
    std::vector<std::string> levels;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("volume", "volume");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_internal([&levels](const std::string &id) { levels.push_back(id); });
    const char *source = R"JS(
var last = "";
var mode = "one";
function onPointer() {
  if (mode === "two") {
    try { shell.invoke("volume-set-40"); last = "ok"; }
    catch (e) { last = e && e.name ? e.name : "other"; }
    try { shell.invoke("volume-set-41"); last = last + "ran"; }
    catch (e) { last = last + (e && e.name ? e.name : "y"); }
    return;
  }
  try { shell.invoke("volume-set-40"); last = "ok"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function step() {
  try { shell.invoke("volume-set-7"); last = "ok"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function bad() {
  try { shell.invoke("volume-set-101"); last = "ok"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "level script loads", __LINE__);
    for (int i = 0; i < 6; ++i)
        expect(realm.call_hook("onPointer"), "pointer level hook", __LINE__);
    expect_str(realm.global_string("last"), "ok", "pointer drag is not limited to four a second", __LINE__);
    expect(levels.size() == 6, "six pointer sets run", __LINE__);
    expect(realm.eval_hook("mode = \"two\";", "mode.js"), "switch the pointer hook to two sets", __LINE__);
    expect(realm.call_hook("onPointer"), "second set in one pointer hook", __LINE__);
    expect_str(realm.global_string("last"), "okCommandRate", "one level set per pointer hook", __LINE__);
    expect(levels.size() == 7, "the second set in the hook does not run", __LINE__);
    for (int i = 0; i < 4; ++i)
        expect(realm.call_hook("step"), "non-pointer level hook", __LINE__);
    expect_str(realm.global_string("last"), "ok", "four level sets from another hook run", __LINE__);
    expect(realm.call_hook("step"), "fifth non-pointer level", __LINE__);
    expect_str(realm.global_string("last"), "CommandRate", "a level set outside the pointer hook stays capped",
               __LINE__);
    expect(realm.call_hook("bad"), "illegal level hook", __LINE__);
    expect_str(realm.global_string("last"), "UnknownCommand", "volume-set-101 is not a command", __LINE__);
    expect(realm.alive(), "level rate leaves the runtime loaded", __LINE__);
}

void check_volume_card()
{
    const std::string source = volume_plugin();
    expect(!source.empty(), "volume plugin source is readable", __LINE__);
    if (source.empty())
        return;
    std::vector<std::string> actions_run;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("volume", "volume");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_internal([&actions_run](const std::string &id) { actions_run.push_back(id); });
    realm.bind_snapshot([](const std::string &name) {
        if (name == "volume")
            return std::string(
                "{\"source\":\"volume\",\"seq\":1,\"available\":true,\"percent\":40,\"muted\":false}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "volume card loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "volume card opens", __LINE__);
    expect(card.width == 420 && card.height == 196, "volume card is larger than the old 240 by 120", __LINE__);
    realm.note_opened();

    // layout(420, 196): track x=80 width=260, hit y=54 height=52, minus (16,54), plus (352,54), mute (184,128).
    realm.pointer_card("down", "left", 145, 80, 0);
    expect_last(actions_run, "volume-set-25", "click on the left of the slider sets that level", __LINE__);
    realm.pointer_card("move", "left", 275, 80, 0);
    expect_last(actions_run, "volume-set-75", "drag moves the level", __LINE__);
    realm.pointer_card("up", "left", 340, 80, 0);
    expect_last(actions_run, "volume-set-100", "release sets the level under the pointer", __LINE__);
    const std::size_t after_drag = actions_run.size();
    realm.pointer_card("down", "left", 378, 80, 0);
    expect(actions_run.size() == after_drag, "pressing plus does not step yet", __LINE__);
    realm.pointer_card("up", "left", 378, 80, 0);
    expect_last(actions_run, "volume-up", "plus steps the volume up", __LINE__);
    realm.pointer_card("up", "left", 42, 80, 0);
    expect_last(actions_run, "volume-down", "minus steps the volume down", __LINE__);
    realm.pointer_card("up", "left", 210, 154, 0);
    expect_last(actions_run, "volume-toggle-mute", "mute still toggles", __LINE__);
    const std::size_t before_hover = actions_run.size();
    realm.pointer_card("move", "left", 275, 80, 0);
    expect(actions_run.size() == before_hover, "a move without a drag does not set the level", __LINE__);
    for (int i = 0; i < 6; ++i)
        realm.pointer_card("down", "left", 210, 80, 0);
    expect(actions_run.size() == before_hover + 6, "a drag is not stopped at four sets a second", __LINE__);
    expect_last(actions_run, "volume-set-50", "the middle of the slider is 50", __LINE__);
    expect(realm.alive(), "volume card stays loaded", __LINE__);
}

QImage straight(const QImage &image)
{
    return image.convertToFormat(QImage::Format_ARGB32);
}

void expect_near(const QImage &image, int x, int y, int rmin, int rmax, int bmin, int bmax, const char *text,
                 int line)
{
    if (image.isNull() || x < 0 || y < 0 || x >= image.width() || y >= image.height()) {
        fail(line, text);
        return;
    }
    const QRgb pixel = image.pixel(x, y);
    const int red = qRed(pixel);
    const int blue = qBlue(pixel);
    if (red >= rmin && red <= rmax && blue >= bmin && blue <= bmax)
        return;
    std::fprintf(stderr, "fail js_test.cc:%d: %s pixel %d,%d rgb %d,%d,%d\n", line, text, x, y, red,
                 qGreen(pixel), blue);
    ++g_failures;
}

bool any_near(const QImage &image, int x, int y0, int y1, int rmin, int rmax, int bmin, int bmax)
{
    for (int y = y0; y <= y1; ++y) {
        if (y < 0 || y >= image.height() || x < 0 || x >= image.width())
            continue;
        const QRgb pixel = image.pixel(x, y);
        if (qRed(pixel) >= rmin && qRed(pixel) <= rmax && qBlue(pixel) >= bmin && qBlue(pixel) <= bmax)
            return true;
    }
    return false;
}

void check_circle_stroke()
{
    JsRealm realm("calendar", "date");
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    QImage frame;
    realm.bind_frame([&frame](QImage image, bool replace, bool) {
        if (replace)
            frame = image;
    });
    const char *source = R"JS(
var bad = "missing";
function load(shell) {
  shell.onSurface = function (surface) {
    surface.onDraw = function (ctx) {
      ctx.fill("#000000");
      ctx.fillCircle(20, 20, 8, "#ff0000");
      ctx.strokeCircle(60, 20, 10, "#00ff00", 3);
      ctx.strokeLine(10, 50, 70, 50, "#0000ff", 4);
      try { ctx.strokeCircle(4, 4, 0, "#ffffff"); bad = "called"; }
      catch (e) { bad = e && e.name ? e.name : "other"; }
    };
    surface.requestSize({ width: 80, height: 64 });
  };
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "circle script loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed && card.width == 80 && card.height == 64, "circle card size", __LINE__);
    realm.note_opened();
    realm.draw_card();
    expect_str(realm.global_string("bad"), "RangeError", "a zero radius is RangeError", __LINE__);
    const QImage image = straight(frame);
    expect(image.width() == 80 && image.height() == 64, "circle frame is 80 by 64", __LINE__);
    expect_near(image, 20, 20, 200, 255, 0, 40, "fillCircle paints the center", __LINE__);
    expect_near(image, 60, 20, 0, 40, 0, 40, "strokeCircle leaves the center empty", __LINE__);
    expect(any_near(image, 60, 8, 12, 0, 80, 0, 80) && !image.isNull() && qGreen(image.pixel(60, 10)) > 180,
           "strokeCircle paints the rim", __LINE__);
    expect_near(image, 40, 50, 0, 40, 180, 255, "strokeLine paints the segment", __LINE__);
    expect(realm.alive(), "a rejected radius leaves the card loaded", __LINE__);
}

std::string clock_plugin()
{
    const std::string direct = read_text("plugins/world-clock/main.js");
    if (!direct.empty())
        return direct;
    return read_text("../../plugins/world-clock/main.js");
}

void check_world_clock_card()
{
    const std::string source = clock_plugin();
    expect(!source.empty(), "world clock plugin source is readable", __LINE__);
    if (source.empty())
        return;
    JsRealm realm("world-clock", "world-clock");
    realm.bind_snapshot([](const std::string &name) {
        if (name == "zones")
            return std::string(
                "{\"source\":\"zones\",\"seq\":1,\"available\":true,\"zones\":["
                "{\"label\":\"UTC\",\"hour\":10,\"minute\":30,\"text\":\"10:30\",\"dayOffset\":0},"
                "{\"label\":\"New York\",\"hour\":5,\"minute\":30,\"text\":\"05:30\",\"dayOffset\":-1},"
                "{\"label\":\"Tokyo\",\"hour\":19,\"minute\":30,\"text\":\"19:30\",\"dayOffset\":1},"
                "{\"label\":\"Extra\",\"hour\":1,\"minute\":0,\"text\":\"01:00\",\"dayOffset\":0}"
                "]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    QImage frame;
    realm.bind_frame([&frame](QImage image, bool replace, bool) {
        if (replace)
            frame = image;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "world clock loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "world clock opens", __LINE__);
    expect(card.width == 468 && card.height == 276, "world clock is 468 by 276", __LINE__);
    realm.note_opened();
    realm.draw_card();
    const QImage image = straight(frame);
    expect(image.width() == 468 && image.height() == 276, "world clock frame matches the card", __LINE__);
    // Columns at 78, 234, and 390. Minute hands at :30 point down through y=128.
    // The ring sits on y=40. The first digit's top segment is y=170.
    const int centers[] = {78, 234, 390};
    for (int center : centers) {
        expect_near(image, center, 128, 100, 180, 200, 255, "minute hand is the accent", __LINE__);
        expect(any_near(image, center, 38, 42, 170, 255, 180, 255), "dial ring is foreground", __LINE__);
        expect_near(image, center, 70, 0, 60, 0, 80, "the dial face stays empty", __LINE__);
    }
    expect_near(image, 41, 170, 0, 100, 0, 140, "a 1 leaves the top segment dark", __LINE__);
    expect_near(image, 197, 170, 100, 180, 200, 255, "a 0 lights the top segment", __LINE__);
    expect(realm.alive(), "world clock stays loaded", __LINE__);
}

void check_desktop_entries()
{
    std::string name;
    expect(!desktop_entry_name("[Desktop Entry]\nName=Hidden\nHidden=true\n", "i3", &name), "Hidden is skipped",
           __LINE__);
    expect(name.empty(), "Hidden leaves the name empty", __LINE__);
    expect(!desktop_entry_name("[Desktop Entry]\nName=Quiet\nNoDisplay=true\n", "i3", &name), "NoDisplay is skipped",
           __LINE__);
    expect(desktop_entry_name("[Desktop Entry]\nType=Application\nName=Shown\n", "i3", &name) && name == "Shown",
           "a visible application is kept", __LINE__);
    expect(!desktop_entry_name("[Desktop Entry]\nType=Application\nName=Gnome\nOnlyShowIn=GNOME;\n", "i3", &name),
           "OnlyShowIn skips another desktop", __LINE__);
    expect(!desktop_entry_name("[Desktop Entry]\nType=Application\nName=Away\nNotShowIn=i3;\n", "i3", &name),
           "NotShowIn skips this desktop", __LINE__);
    expect(!desktop_entry_name("[Desktop Entry]\nType=Application\nName=Missing\nTryExec=/no/such/upquick-bin\n", "i3",
                               &name),
           "a missing TryExec is skipped", __LINE__);
}

void check_shell_request()
{
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("menu", "menu");
    realm.bind_actions(&actions, "/tmp");
    const char *source = R"JS(
var name = "";
function bad() {
  try { shell.request("screenshot", "a/b"); name = "called"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
function unknown() {
  try { shell.request("not-a-command"); name = "called"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
function missing() {
  try { shell.request("launch-app", "upquick-no-such-desktop-entry"); name = "called"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
function theme() {
  try { var r = shell.request("set-theme", "everforest"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
function open() {
  try { var r = shell.request("open-plugin", "power"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
function recover() {
  var last = "";
  try { shell.request("launch-app", "upquick-no-such-desktop-entry"); last = "ran"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
  try { var r = shell.request("screenshot"); last = last + (r && r.ok ? "ok" : "fail"); }
  catch (e) { last = last + (e && e.name ? e.name : "x"); }
  name = last;
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "request script loads", __LINE__);
    expect(realm.call_hook("bad"), "bad detail hook", __LINE__);
    expect_str(realm.global_string("name"), "CommandArgs", "bad detail is CommandArgs", __LINE__);
    expect(actions.recorded.empty() && actions.posix_spawns == 0, "bad detail does not spawn", __LINE__);
    expect(realm.call_hook("unknown"), "unknown request hook", __LINE__);
    expect_str(realm.global_string("name"), "UnknownCommand", "unknown action is UnknownCommand", __LINE__);
    expect(actions.recorded.empty(), "unknown action does not spawn", __LINE__);
    expect(realm.call_hook("missing"), "missing app hook", __LINE__);
    expect_str(realm.global_string("name"), "CommandUnbound", "missing desktop file is CommandUnbound", __LINE__);
    expect(actions.recorded.empty() && actions.posix_spawns == 0, "missing app does not spawn", __LINE__);
    expect(realm.call_hook("recover"), "recover hook", __LINE__);
    expect_str(realm.global_string("name"), "CommandUnboundok", "an unbound request does not consume the rate",
               __LINE__);
    expect(actions.recorded.size() == 1 && actions.posix_spawns == 0, "recover records one argv", __LINE__);
    if (!actions.recorded.empty() && !actions.recorded[0].empty()) {
        expect(actions.recorded[0][0] == "/usr/local/share/up/configs/scripts/screenshot.sh",
               "screenshot argv is the script", __LINE__);
    } else {
        fail(__LINE__, "screenshot argv missing");
    }
    expect(realm.call_hook("theme"), "theme hook", __LINE__);
    expect(actions.recorded.size() == 2, "set-theme records an argv", __LINE__);
    if (actions.recorded.size() >= 2 && actions.recorded[1].size() >= 3) {
        expect(actions.recorded[1][1] == "--theme" && actions.recorded[1][2] == "everforest",
               "set-theme argv is the theme slug", __LINE__);
    } else {
        fail(__LINE__, "set-theme argv missing");
    }
    expect(realm.call_hook("open"), "open plugin hook", __LINE__);
    expect(actions.posix_spawns == 0, "open-plugin does not spawn", __LINE__);
    if (actions.recorded.size() >= 3 && actions.recorded[2].size() >= 3) {
        expect(actions.recorded[2][0] == "internal" && actions.recorded[2][1] == "open-plugin"
                   && actions.recorded[2][2] == "power",
               "open-plugin is an internal request", __LINE__);
    } else {
        fail(__LINE__, "open-plugin argv missing");
    }

    ActionRunner paced;
    paced.hook = ignore_spawn;
    JsRealm pair("menu", "menu");
    pair.bind_actions(&paced, "/tmp");
    const char *twice = R"JS(
var name = "";
function two() {
  try { shell.request("screenshot"); name = name + "a"; }
  catch (e) { name = name + (e && e.name ? e.name : "x"); }
  try { shell.request("screenshot"); name = name + "b"; }
  catch (e) { name = name + (e && e.name ? e.name : "y"); }
}
)JS";
    expect(pair.start(twice, "main.js", {}) == JsStart::Ready, "pair script loads", __LINE__);
    expect(pair.call_hook("two"), "pair hook", __LINE__);
    expect_str(pair.global_string("name"), "aCommandRate", "a second request in one hook is CommandRate", __LINE__);
    expect(paced.recorded.size() == 1 && paced.posix_spawns == 0, "one hook stores one request", __LINE__);

    ActionRunner version_hook;
    version_hook.hook = ignore_spawn;
    JsRealm version_realm("menu", "menu");
    version_realm.bind_actions(&version_hook, "/tmp");
    const char *version_src = R"JS(
var name = "";
function show() {
  try { var r = shell.request("version"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
)JS";
    expect(version_realm.start(version_src, "main.js", {}) == JsStart::Ready, "version request script loads",
           __LINE__);
    expect(version_realm.call_hook("show"), "version hook", __LINE__);
    expect_str(version_realm.global_string("name"), "ok", "a hooked version request succeeds", __LINE__);
    expect(version_hook.recorded.size() == 1 && version_hook.recorded[0] == std::vector<std::string>{"up-version", "--notify"},
           "hook records up-version --notify", __LINE__);
    expect(version_hook.posix_spawns == 0, "version hook does not posix_spawn", __LINE__);
}

std::string menu_plugin()
{
    const std::string direct = read_text("plugins/menu/main.js");
    if (!direct.empty())
        return direct;
    return read_text("../../plugins/menu/main.js");
}

std::string plugin_source(const char *id)
{
    const std::string direct = read_text((std::string("plugins/") + id + "/main.js").c_str());
    if (!direct.empty())
        return direct;
    return read_text((std::string("../../plugins/") + id + "/main.js").c_str());
}

bool same_argv(const std::vector<std::string> &argv, const std::vector<std::string> &wanted)
{
    return argv == wanted;
}

std::string many_screens()
{
    std::string json = "{\"outputs\":[";
    for (int i = 0; i < 10; ++i) {
        if (i != 0)
            json += ',';
        const std::string name = i == 0 ? std::string("eDP-1") : "OUT-" + std::to_string(i);
        json += "{\"name\":\"" + name + "\",\"primary\":false,\"mode\":\"1920x1080\"}";
    }
    json += "]}";
    return json;
}

void bind_theme(JsRealm &realm, const std::string &screens, const std::string &bluetooth,
                const std::string &battery = std::string(), const std::string &volume = std::string())
{
    realm.bind_snapshot([screens, bluetooth, battery, volume](const std::string &name) {
        if (name == "screens")
            return screens;
        if (name == "bluetooth")
            return bluetooth;
        if (name == "battery") {
            if (!battery.empty())
                return battery;
            return std::string("{\"source\":\"battery\",\"seq\":1,\"available\":true,\"percent\":80,"
                               "\"charging\":false,\"state\":\"discharging\",\"low\":false}");
        }
        if (name == "volume") {
            if (!volume.empty())
                return volume;
            return std::string("{\"source\":\"volume\",\"seq\":1,\"available\":true,\"percent\":40,\"muted\":false}");
        }
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        if (name == "menu-page")
            return std::string("{\"page\":\"main\"}");
        if (name == "apps")
            return std::string("{\"apps\":[]}");
        if (name == "themes")
            return std::string("{\"themes\":[]}");
        if (name == "fonts")
            return std::string("{\"fonts\":[]}");
        if (name == "keys")
            return std::string("{\"keys\":[]}");
        if (name == "pick")
            return std::string("{\"title\":\"\",\"rows\":[]}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
}

void check_bluetooth_snapshot()
{
    const char *show = "Controller 20:E1:5D:B2:0C:B7 (public)\n"
                       "\tName: quito\n"
                       "\tPowered: yes\n"
                       "\tPowerState: on\n";
    const char *paired = "Device D8:FE:E1:A0:AD:38 MX MCHNCL M\n"
                         "Device EB:D8:0D:F6:E1:87 MX Vertical\n"
                         "Device nope Bad\n"
                         "Device AA:BB:CC:DD:EE:11 Say \"hi\"\n";
    const char *connected = "Device D8:FE:E1:A0:AD:38 MX MCHNCL M\n";
    const std::string json = bluetooth_json(show, paired, connected);
    expect(json.find("\"available\":true") != std::string::npos, "adapter present", __LINE__);
    expect(json.find("\"powered\":true") != std::string::npos, "adapter powered", __LINE__);
    expect(json.find("\"address\":\"D8FEE1A0AD38\"") != std::string::npos, "keyboard address has no colons",
           __LINE__);
    expect(json.find("\"name\":\"MX MCHNCL M\"") != std::string::npos, "keyboard name", __LINE__);
    expect(json.find("\"address\":\"EBD80DF6E187\"") != std::string::npos, "mouse address", __LINE__);
    expect(json.find("\"name\":\"MX Vertical\"") != std::string::npos, "mouse name", __LINE__);
    expect(json.find("\"name\":\"Say \\\"hi\\\"\"") != std::string::npos, "a quote in a name is escaped", __LINE__);
    const auto keyboard = json.find("\"address\":\"D8FEE1A0AD38\"");
    const auto mouse = json.find("\"address\":\"EBD80DF6E187\"");
    expect(keyboard != std::string::npos && mouse != std::string::npos && keyboard < mouse,
           "paired order is kept", __LINE__);
    expect(json.find("D8FEE1A0AD38") != std::string::npos, "connected device is listed", __LINE__);
    const auto connected_at = json.find("\"connected\":true");
    const auto disconnected_at = json.find("\"connected\":false");
    expect(connected_at != std::string::npos && disconnected_at != std::string::npos && connected_at < mouse,
           "only the connected device is marked connected", __LINE__);
    expect(json.find("nope") == std::string::npos, "a bad device line is dropped", __LINE__);
    expect(json.find("D8:FE") == std::string::npos, "json addresses have no colons", __LINE__);

    const std::string off = bluetooth_json("Controller 20:E1:5D:B2:0C:B7 (public)\n\tPowered: no\n", "", "");
    expect(off.find("\"available\":true") != std::string::npos && off.find("\"powered\":false") != std::string::npos,
           "powered off", __LINE__);
    expect(off.find("\"devices\":[]") != std::string::npos, "no paired devices", __LINE__);

    const std::string missing = bluetooth_json("No default controller available\n", paired, connected);
    expect(missing.find("\"available\":false") != std::string::npos, "no adapter", __LINE__);
    expect(missing.find("MX") == std::string::npos, "devices are ignored without a controller", __LINE__);
}

void check_hardware_requests()
{
    const ShellRequest on = shell_request("bluetooth-power", "on", "/tmp", "/up", "");
    expect(on.kind == RequestKind::Spawn, "power on spawns bluetoothctl", __LINE__);
    expect(same_argv(on.argv, {"bluetoothctl", "power", "on"}), "power on argv", __LINE__);
    const ShellRequest off = shell_request("bluetooth-power", "off", "/tmp", "/up", "");
    expect(same_argv(off.argv, {"bluetoothctl", "power", "off"}), "power off argv", __LINE__);
    const ShellRequest yes = shell_request("bluetooth-power", "yes", "/tmp", "/up", "");
    expect(yes.kind == RequestKind::Unbound, "power accepts only on or off", __LINE__);
    const ShellRequest connect = shell_request("bluetooth-connect", "aabbccddee11", "/tmp", "/up", "");
    expect(connect.kind == RequestKind::Spawn, "connect spawns bluetoothctl", __LINE__);
    expect(same_argv(connect.argv, {"bluetoothctl", "connect", "AA:BB:CC:DD:EE:11"}),
           "connect formats the address", __LINE__);
    const ShellRequest disconnect = shell_request("bluetooth-disconnect", "112233445566", "/tmp", "/up", "");
    expect(same_argv(disconnect.argv, {"bluetoothctl", "disconnect", "11:22:33:44:55:66"}),
           "disconnect formats the address", __LINE__);
    const ShellRequest colon = shell_request("bluetooth-connect", "AA:BB:CC:DD:EE:11", "/tmp", "/up", "");
    expect(colon.kind == RequestKind::Unknown, "a colon address is rejected", __LINE__);
    const ShellRequest short_mac = shell_request("bluetooth-connect", "aabb", "/tmp", "/up", "");
    expect(short_mac.kind == RequestKind::Unbound, "a short address does not connect", __LINE__);
    const ShellRequest nonhex = shell_request("bluetooth-connect", "gggggggggggg", "/tmp", "/up", "");
    expect(nonhex.kind == RequestKind::Unbound, "a non-hex address does not connect", __LINE__);
    const ShellRequest scale = shell_request("display-scale", "HDMI-1 1.25", "/tmp", "/up", "");
    expect(scale.kind == RequestKind::Spawn, "display scale spawns xrandr", __LINE__);
    expect(same_argv(scale.argv, {"xrandr", "--output", "HDMI-1", "--scale", "0.8x0.8"}),
           "125% makes the interface larger", __LINE__);
    const ShellRequest full = shell_request("display-scale", "eDP-1 1", "/tmp", "/up", "");
    expect(same_argv(full.argv, {"xrandr", "--output", "eDP-1", "--scale", "1x1"}), "100% scale argv", __LINE__);
    const ShellRequest retina = shell_request("display-scale", "eDP-1 1.6", "/tmp", "/up", "");
    expect(same_argv(retina.argv, {"xrandr", "--output", "eDP-1", "--scale", "0.625x0.625"}), "1.6 scale argv",
           __LINE__);
    const ShellRequest twice = shell_request("display-scale", "eDP-1 2", "/tmp", "/up", "");
    expect(same_argv(twice.argv, {"xrandr", "--output", "eDP-1", "--scale", "0.5x0.5"}), "2 scale argv", __LINE__);
    const ShellRequest triple = shell_request("display-scale", "eDP-1 3", "/tmp", "/up", "");
    expect(same_argv(triple.argv, {"xrandr", "--output", "eDP-1", "--scale", "0.333333x0.333333"}), "3 scale argv",
           __LINE__);
    const ShellRequest quad = shell_request("display-scale", "eDP-1 4", "/tmp", "/up", "");
    expect(same_argv(quad.argv, {"xrandr", "--output", "eDP-1", "--scale", "0.25x0.25"}), "4 scale argv", __LINE__);
    const ShellRequest bad_factor = shell_request("display-scale", "eDP-1 1.5", "/tmp", "/up", "");
    expect(bad_factor.kind == RequestKind::Unbound, "an unknown factor does not scale", __LINE__);
    const ShellRequest place = shell_request("monitor-place", "HDMI-1 left", "/tmp", "/up", "");
    expect(same_argv(place.argv, {"/usr/local/bin/up-desk", "place", "HDMI-1", "left"}), "place spawns the desk tool", __LINE__);
    const ShellRequest place_cell = shell_request("monitor-place", "HDMI-1 nw", "/tmp", "/up", "");
    expect(same_argv(place_cell.argv, {"/usr/local/bin/up-desk", "place", "HDMI-1", "nw"}),
           "a cell place spawns the desk tool", __LINE__);
    const ShellRequest enable_off = shell_request("monitor-enable", "HDMI-1 off", "/tmp", "/up", "");
    expect(same_argv(enable_off.argv, {"/usr/local/bin/up-desk", "disable", "HDMI-1"}),
           "turning a screen off disables it", __LINE__);
    const ShellRequest enable_on = shell_request("monitor-enable", "HDMI-1 on", "/tmp", "/up", "");
    expect(same_argv(enable_on.argv, {"/usr/local/bin/up-desk", "enable", "HDMI-1"}),
           "turning a screen on enables it", __LINE__);
    const ShellRequest mode = shell_request("workspace-mode", "separate", "/tmp", "/up", "");
    expect(same_argv(mode.argv, {"/usr/local/bin/up-desk", "mode", "separate"}), "separate is a desk mode", __LINE__);
    const ShellRequest old_mode = shell_request("workspace-mode", "each", "/tmp", "/up", "");
    expect(old_mode.kind == RequestKind::Unbound, "each screen is no longer a mode", __LINE__);
    const ShellRequest single = shell_request("workspace-mode", "single", "/tmp", "/up", "");
    expect(same_argv(single.argv, {"/usr/local/bin/up-desk", "mode", "single"}), "single is a desk mode", __LINE__);
    const ShellRequest together = shell_request("workspace-mode", "together", "/tmp", "/up", "");
    expect(together.kind == RequestKind::Unbound, "together is no longer a mode", __LINE__);
    const ShellRequest listed = shell_request("workspace-mode", "list", "/tmp", "/up", "");
    expect(listed.kind == RequestKind::Unbound, "one list is no longer a mode", __LINE__);
    const ShellRequest version = shell_request("version", "", "/tmp", "/up", "");
    expect(version.kind == RequestKind::Spawn, "version is a spawn", __LINE__);
    expect(same_argv(version.argv, {"up-version", "--notify"}), "version shows the installed release", __LINE__);
    expect(!argv_uses_shell(version.argv), "version argv has no shell", __LINE__);
    const ShellRequest bad_mode = shell_request("workspace-mode", "sideways", "/tmp", "/up", "");
    expect(bad_mode.kind == RequestKind::Unbound, "an unknown desk mode is rejected", __LINE__);
    const ShellRequest mirror = shell_request("monitor-role", "mirror HDMI-1", "/tmp", "/up", "");
    expect(same_argv(mirror.argv, {"/usr/local/bin/up-desk", "role", "mirror", "HDMI-1"}), "mirror spawns the desk tool",
           __LINE__);
    const ShellRequest extend = shell_request("monitor-role", "extend", "/tmp", "/up", "");
    expect(same_argv(extend.argv, {"/usr/local/bin/up-desk", "role", "extend"}), "extend spawns the desk tool", __LINE__);
    const ShellRequest kept = shell_request("monitor-keep", "", "/tmp", "/up", "");
    expect(same_argv(kept.argv, {"/usr/local/bin/up-desk", "keep"}), "keep with no plan reloads the desktop", __LINE__);
    const ShellRequest reverted = shell_request("monitor-revert", "", "/tmp", "/up", "");
    expect(same_argv(reverted.argv, {"/usr/local/bin/up-desk", "revert"}), "revert spawns the desk tool", __LINE__);
    const ShellRequest commit = shell_request("monitor-keep", "mode separate place HDMI-1 right", "/tmp", "/up", "");
    expect(same_argv(commit.argv, {"/usr/local/bin/up-desk", "commit", "mode separate place HDMI-1 right"}),
           "keep with a plan commits that layout", __LINE__);
    const ShellRequest cell_plan = shell_request("monitor-keep", "place HDMI-1 nw disable HDMI-1 enable eDP-1", "/tmp",
                                                "/up", "");
    expect(same_argv(cell_plan.argv,
                     {"/usr/local/bin/up-desk", "commit", "place HDMI-1 nw disable HDMI-1 enable eDP-1"}),
           "keep commits a cell place and enable changes", __LINE__);
    const ShellRequest single_plan = shell_request("monitor-keep", "mode single", "/tmp", "/up", "");
    expect(same_argv(single_plan.argv, {"/usr/local/bin/up-desk", "commit", "mode single"}), "single stays a plan", __LINE__);
    const ShellRequest old_plan = shell_request("monitor-keep", "mode each", "/tmp", "/up", "");
    expect(old_plan.kind == RequestKind::Unbound, "each screen is no longer a plan", __LINE__);
    const ShellRequest bad_plan = shell_request("monitor-keep", "mode sideways", "/tmp", "/up", "");
    expect(bad_plan.kind == RequestKind::Unbound, "keep rejects an unknown plan", __LINE__);
    const ShellRequest bad_name = shell_request("display-scale", "-eDP-1 1.25", "/tmp", "/up", "");
    expect(bad_name.kind == RequestKind::Unknown, "a dash-leading output is rejected", __LINE__);
    const ShellRequest open_scale = shell_request("display-scale", "", "/tmp", "/up", "");
    expect(open_scale.kind == RequestKind::Internal, "display scale with no factor opens the card", __LINE__);
    expect(same_argv(open_scale.argv, {"internal", "open-plugin", "monitors"}),
           "display scale opens the monitors card", __LINE__);
    expect(!tool_page_name("display-scale"), "display scale is not a separate tool page", __LINE__);
    const ShellRequest page = shell_request("bluetooth", "", "/tmp", "/up", "");
    expect(page.kind == RequestKind::Internal, "bluetooth opens the card", __LINE__);
    expect(same_argv(page.argv, {"internal", "open-plugin", "bluetooth"}), "bluetooth is the plugin page",
           __LINE__);
    expect(tool_page_name("bluetooth"), "bluetooth is a tool page", __LINE__);
    const ShellRequest open = shell_request("open-plugin", "bluetooth", "/tmp", "/up", "");
    expect(open.kind == RequestKind::Internal, "open-plugin bluetooth stays in the shell", __LINE__);
    expect(same_argv(open.argv, {"internal", "open-plugin", "bluetooth"}), "open-plugin bluetooth argv", __LINE__);
    const ShellRequest night_on = shell_request("night-light", "on", "/tmp", "/up", "");
    expect(same_argv(night_on.argv, {"up-night-light", "--on"}), "night light on argv", __LINE__);
    const ShellRequest night_off = shell_request("night-light", "off", "/tmp", "/up", "");
    expect(same_argv(night_off.argv, {"up-night-light", "--off"}), "night light off argv", __LINE__);
    const ShellRequest night_bad = shell_request("night-light", "warm", "/tmp", "/up", "");
    expect(night_bad.kind == RequestKind::Unbound, "night light accepts only on or off", __LINE__);
    const ShellRequest clip_copy = shell_request("clipboard-copy", "0", "/tmp", "/up", "");
    expect(same_argv(clip_copy.argv, {"up-clipboard", "copy", "0"}), "clipboard copy argv", __LINE__);
    const ShellRequest clip_bad = shell_request("clipboard-copy", "drop", "/tmp", "/up", "");
    expect(clip_bad.kind == RequestKind::Unbound, "clipboard copy accepts only an index", __LINE__);
}

void check_monitors_card()
{
    const std::string source = plugin_source("monitors");
    expect(!source.empty(), "monitors plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("monitors", "monitors");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":1920,\"y\":0,\"scale\":\"1\",\"cell\":\"e\"}]}",
               "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "monitors card loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "monitors card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    QImage monitors_frame;
    realm.bind_frame([&monitors_frame](QImage image, bool replace, bool) {
        if (replace)
            monitors_frame = image;
    });
    realm.draw_card();
    const QImage monitors_image = straight(monitors_frame);
    expect(monitors_image.width() == 480 && monitors_image.height() == 320, "monitors frame is 480 by 320",
           __LINE__);
    const QRgb empty_cell = monitors_image.pixel(16, 97);
    expect(qRed(empty_cell) != 0x1e || qGreen(empty_cell) != 0x1e || qBlue(empty_cell) != 0x2e,
           "an empty grid cell is painted", __LINE__);
    realm.pointer_card("up", "left", 50, 235, 0);
    expect(actions.recorded.size() == 1, "a click on 1 runs one command", __LINE__);
    if (!actions.recorded.empty()) {
        expect(same_argv(actions.recorded[0], {"xrandr", "--output", "eDP-1", "--scale", "1x1"}),
               "1 sets the first output to normal scale", __LINE__);
    }
    realm.pointer_card("up", "left", 88, 123, 0);
    expect(actions.recorded.size() == 1, "a cell place waits for keep", __LINE__);
    expect_str(realm.global_string("shown"), "eDP-1 separate 1 w extend",
               "a staged place moves the selected name", __LINE__);
    realm.pointer_card("up", "left", 50, 305, 0);
    expect(actions.recorded.size() == 2
               && same_argv(actions.recorded[1], {"/usr/local/bin/up-desk", "commit", "place eDP-1 w"}),
           "keep places the selected output", __LINE__);
    expect_str(realm.global_string("shown"), "eDP-1 separate 1 w extend",
               "keep leaves the staged place until the desk finishes", __LINE__);
    const std::size_t before = actions.recorded.size();
    realm.pointer_card("up", "left", 40, 8, 0);
    expect(actions.recorded.size() == before, "a click on the title does nothing", __LINE__);
    realm.pointer_card("up", "left", 420, 18, 0);
    expect(actions.recorded.size() == before + 1
               && same_argv(actions.recorded[before], {"up-night-light", "--on"}),
           "the display panel turns night light on", __LINE__);
    realm.pointer_card("up", "left", 330, 18, 0);
    expect(actions.recorded.size() == before + 2
               && same_argv(actions.recorded[before + 1], {"up-night-light", "--off"}),
           "the display panel turns night light off", __LINE__);
    const QRgb night_off = monitors_image.pixel(296, 12);
    const QRgb night_on = monitors_image.pixel(384, 12);
    expect(qRed(night_off) == 0x89 && qGreen(night_off) == 0xb4 && qBlue(night_off) == 0xfa,
           "night light off is the selected display setting", __LINE__);
    expect(qRed(night_on) != 0x89 || qGreen(night_on) != 0xb4 || qBlue(night_on) != 0xfa,
           "night light on stays unselected while the setting is off", __LINE__);

    ActionRunner lit_actions;
    lit_actions.hook = ignore_spawn;
    JsRealm lit("monitors", "monitors");
    lit.bind_actions(&lit_actions, "/tmp");
    bind_theme(lit,
               "{\"nightLight\":true,\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"}]}",
               "");
    expect(lit.start(source, "main.js", {}) == JsStart::Ready, "lit monitors card loads", __LINE__);
    expect(!lit.begin_card().closed, "lit monitors card opens", __LINE__);
    lit.note_opened();
    lit.show_card();
    QImage lit_frame;
    lit.bind_frame([&lit_frame](QImage image, bool replace, bool) {
        if (replace)
            lit_frame = image;
    });
    lit.draw_card();
    const QImage lit_image = straight(lit_frame);
    const QRgb lit_off = lit_image.pixel(296, 12);
    const QRgb lit_on_px = lit_image.pixel(384, 12);
    expect(qRed(lit_on_px) == 0x89 && qGreen(lit_on_px) == 0xb4 && qBlue(lit_on_px) == 0xfa,
           "night light on is selected when the saved setting is on", __LINE__);
    expect(qRed(lit_off) != 0x89 || qGreen(lit_off) != 0xb4 || qBlue(lit_off) != 0xfa,
           "night light off stays unselected when the saved setting is on", __LINE__);

    ActionRunner off_actions;
    off_actions.hook = ignore_spawn;
    JsRealm off("monitors", "monitors");
    off.bind_actions(&off_actions, "/tmp");
    bind_theme(off,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":false,\"mode\":\"\",\"enabled\":false,\"cell\":\"e\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"w\"}]}",
               "");
    expect(off.start(source, "main.js", {}) == JsStart::Ready, "disabled-screen card loads", __LINE__);
    expect(!off.begin_card().closed, "disabled-screen card opens", __LINE__);
    off.note_opened();
    off.show_card();
    expect(off.global_string("shown").find("eDP-1") != std::string::npos, "the off screen stays on the card",
           __LINE__);
    off.pointer_card("up", "left", 392, 123, 0);
    off.pointer_card("up", "left", 50, 193, 0);
    expect(off_actions.recorded.empty(), "enable waits for keep", __LINE__);
    off.pointer_card("up", "left", 50, 305, 0);
    expect(off_actions.recorded.size() == 1
               && same_argv(off_actions.recorded[0], {"/usr/local/bin/up-desk", "commit", "enable eDP-1"}),
           "keep turns the selected screen back on", __LINE__);
    off.draw_card();

    JsRealm rejected("monitors", "monitors");
    ActionRunner rejected_actions;
    rejected_actions.hook = ignore_spawn;
    rejected.bind_actions(&rejected_actions, "/tmp");
    bind_theme(rejected,
               "{\"placeError\":\"eDP-1 cannot fit in c\",\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"w\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":1920,\"y\":0,\"scale\":\"1\",\"cell\":\"e\"}]}",
               "");
    expect(rejected.start(source, "main.js", {}) == JsStart::Ready, "rejected-place card loads", __LINE__);
    expect(!rejected.begin_card().closed, "rejected-place card opens", __LINE__);
    rejected.note_opened();
    rejected.show_card();
    expect(rejected.global_string("notice").find("eDP-1 cannot fit in c") != std::string::npos,
           "the card shows the place rejection", __LINE__);
    expect_str(rejected.global_string("shift"), "169 186 195 226 235 266 275 298",
               "rejection labels sit in clear gaps above their rows", __LINE__);
    expect_str(rejected.global_string("shown"), "eDP-1 separate 1 w extend",
               "a rejected snapshot keeps the saved cell", __LINE__);
    rejected.pointer_card("up", "left", 240, 123, 0);
    expect_str(rejected.global_string("shown"), "eDP-1 separate 1 c extend",
               "a rejected card can still stage a move", __LINE__);
    rejected.pointer_card("up", "left", 50, 309, 0);
    expect(rejected_actions.recorded.size() == 1
               && same_argv(rejected_actions.recorded[0], {"/usr/local/bin/up-desk", "commit", "place eDP-1 c"}),
           "keep on a rejected card still commits the staged place", __LINE__);
    expect_str(rejected.global_string("shown"), "eDP-1 separate 1 c extend",
               "keep after a rejection leaves the staged place", __LINE__);
    expect(rejected.global_string("notice").find("eDP-1 cannot fit in c") != std::string::npos,
           "the rejection line stays under the grid", __LINE__);
    rejected.draw_card();

    ActionRunner revert_actions;
    revert_actions.hook = ignore_spawn;
    JsRealm revert("monitors", "monitors");
    revert.bind_actions(&revert_actions, "/tmp");
    bind_theme(revert,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":1920,\"y\":0,\"scale\":\"1\",\"cell\":\"e\"}]}",
               "");
    expect(revert.start(source, "main.js", {}) == JsStart::Ready, "revert card loads", __LINE__);
    expect(!revert.begin_card().closed, "revert card opens", __LINE__);
    revert.note_opened();
    revert.show_card();
    revert.pointer_card("up", "left", 88, 123, 0);
    expect(revert_actions.recorded.empty(), "a staged place waits before revert", __LINE__);
    expect_str(revert.global_string("shown"), "eDP-1 separate 1 w extend",
               "a staged place shows Keep and Revert", __LINE__);
    revert.pointer_card("up", "left", 280, 305, 0);
    expect(revert_actions.recorded.size() == 1
               && same_argv(revert_actions.recorded[0], {"/usr/local/bin/up-desk", "revert"}),
           "revert records one spawn of the desk tool", __LINE__);
    expect_str(revert.global_string("shown"), "eDP-1 separate 1 w extend",
               "revert leaves the staged place until the desk finishes", __LINE__);
    revert.pointer_card("up", "left", 280, 305, 0);
    expect(revert_actions.recorded.size() == 2, "revert can be asked again while the desk is finishing", __LINE__);
    revert.draw_card();
}

void check_bluetooth_card()
{
    const std::string source = plugin_source("bluetooth");
    expect(!source.empty(), "bluetooth plugin source is readable", __LINE__);
    if (source.empty())
        return;
    const std::string snapshot =
        "{\"available\":true,\"powered\":true,\"devices\":["
        "{\"address\":\"AABBCCDDEE11\",\"name\":\"Keyboard\",\"connected\":false},"
        "{\"address\":\"112233445566\",\"name\":\"Headphones\",\"connected\":true}]}";
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("bluetooth", "bluetooth");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm, "{\"outputs\":[]}", snapshot);
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "bluetooth card loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "bluetooth card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.pointer_card("up", "left", 40, 50, 0);
    expect(actions.recorded.size() == 1, "power row runs one command", __LINE__);
    if (!actions.recorded.empty()) {
        expect(same_argv(actions.recorded[0], {"bluetoothctl", "power", "off"}), "a powered adapter offers turn off",
               __LINE__);
    }
    realm.pointer_card("up", "left", 40, 78, 0);
    expect(!actions.recorded.empty()
               && same_argv(actions.recorded.back(), {"bluetoothctl", "connect", "AA:BB:CC:DD:EE:11"}),
           "the keyboard row connects that address", __LINE__);
    realm.pointer_card("up", "left", 40, 106, 0);
    expect(!actions.recorded.empty()
               && same_argv(actions.recorded.back(), {"bluetoothctl", "disconnect", "11:22:33:44:55:66"}),
           "a connected device disconnects", __LINE__);
    const std::size_t before = actions.recorded.size();
    realm.pointer_card("up", "left", 40, 302, 0);
    expect(actions.recorded.size() == before, "a click below the painted bluetooth rows does nothing", __LINE__);
}

void check_bluetooth_edges()
{
    const std::string source = plugin_source("bluetooth");
    expect(!source.empty(), "bluetooth plugin source is readable", __LINE__);
    if (source.empty())
        return;

    ActionRunner dark;
    dark.hook = ignore_spawn;
    JsRealm unavailable("bluetooth", "bluetooth");
    unavailable.bind_actions(&dark, "/tmp");
    bind_theme(unavailable, "{\"outputs\":[]}", "{\"available\":false,\"powered\":false,\"devices\":[]}");
    expect(unavailable.start(source, "main.js", {}) == JsStart::Ready, "unavailable card loads", __LINE__);
    expect(!unavailable.begin_card().closed, "unavailable card opens", __LINE__);
    unavailable.note_opened();
    unavailable.show_card();
    unavailable.pointer_card("up", "left", 40, 50, 0);
    expect(dark.recorded.empty(), "an unavailable adapter has no power command", __LINE__);
    unavailable.pointer_card("up", "left", 40, 78, 0);
    expect(dark.recorded.size() == 1
               && same_argv(dark.recorded[0], {"internal", "open-plugin", "menu"}),
           "back leaves the unavailable card", __LINE__);

    ActionRunner off_actions;
    off_actions.hook = ignore_spawn;
    JsRealm off("bluetooth", "bluetooth");
    off.bind_actions(&off_actions, "/tmp");
    bind_theme(off, "{\"outputs\":[]}", "{\"available\":true,\"powered\":false,\"devices\":[]}");
    expect(off.start(source, "main.js", {}) == JsStart::Ready, "powered-off card loads", __LINE__);
    expect(!off.begin_card().closed, "powered-off card opens", __LINE__);
    off.note_opened();
    off.show_card();
    off.pointer_card("up", "right", 40, 50, 0);
    off.pointer_card("down", "left", 40, 50, 0);
    expect(off_actions.recorded.empty(), "only a left click release runs a row", __LINE__);
    off.pointer_card("up", "left", 40, 50, 0);
    expect(off_actions.recorded.size() == 1
               && same_argv(off_actions.recorded[0], {"bluetoothctl", "power", "on"}),
           "a dark adapter offers turn on", __LINE__);

    ActionRunner skipped;
    skipped.hook = ignore_spawn;
    JsRealm lower("bluetooth", "bluetooth");
    lower.bind_actions(&skipped, "/tmp");
    bind_theme(lower, "{\"outputs\":[]}",
                "{\"available\":true,\"powered\":true,\"devices\":["
                "{\"address\":\"aabbccddee11\",\"name\":\"Lower\",\"connected\":false}]}");
    expect(lower.start(source, "main.js", {}) == JsStart::Ready, "lowercase address card loads", __LINE__);
    expect(!lower.begin_card().closed, "lowercase address card opens", __LINE__);
    lower.note_opened();
    lower.show_card();
    lower.pointer_card("up", "left", 40, 78, 0);
    expect(skipped.recorded.size() == 1 && same_argv(skipped.recorded[0], {"internal", "open-plugin", "menu"}),
           "a lowercase address is not a device row", __LINE__);

    std::string many = "{\"available\":true,\"powered\":true,\"devices\":[";
    for (int i = 0; i < 10; ++i) {
        if (i != 0)
            many += ',';
        char address[13];
        std::snprintf(address, sizeof address, "AA%010d", i);
        many += std::string("{\"address\":\"") + address + "\",\"name\":\"Device\",\"connected\":false}";
    }
    many += "]}";
    ActionRunner capped;
    capped.hook = ignore_spawn;
    JsRealm cap("bluetooth", "bluetooth");
    cap.bind_actions(&capped, "/tmp");
    bind_theme(cap, "{\"outputs\":[]}", many);
    expect(cap.start(source, "main.js", {}) == JsStart::Ready, "long device list loads", __LINE__);
    expect(!cap.begin_card().closed, "long device list opens", __LINE__);
    cap.note_opened();
    cap.show_card();
    cap.pointer_card("up", "left", 40, 274, 0);
    expect(capped.recorded.size() == 1
               && same_argv(capped.recorded[0], {"bluetoothctl", "connect", "AA:00:00:00:00:07"}),
           "the last painted device row connects", __LINE__);
    const std::size_t painted = capped.recorded.size();
    cap.pointer_card("up", "left", 40, 302, 0);
    expect(capped.recorded.size() == painted, "the tenth device row is not painted", __LINE__);
    cap.key_card("Down");
    cap.key_card("Down");
    cap.key_card("Down");
    cap.key_card("Return");
    expect(capped.recorded.size() == painted + 1
               && same_argv(capped.recorded.back(), {"internal", "open-plugin", "menu"}),
           "down past the painted rows reaches Back", __LINE__);

    ActionRunner keys;
    keys.hook = ignore_spawn;
    JsRealm board("bluetooth", "bluetooth");
    board.bind_actions(&keys, "/tmp");
    bind_theme(board, "{\"outputs\":[]}",
                "{\"available\":true,\"powered\":true,\"devices\":["
                "{\"address\":\"AABBCCDDEE11\",\"name\":\"Keyboard\",\"connected\":false}]}");
    expect(board.start(source, "main.js", {}) == JsStart::Ready, "keyboard card loads", __LINE__);
    expect(!board.begin_card().closed, "keyboard card opens", __LINE__);
    board.note_opened();
    board.show_card();
    board.key_card("Return");
    expect(keys.recorded.size() == 1 && same_argv(keys.recorded[0], {"bluetoothctl", "power", "off"}),
           "return on the first row toggles power", __LINE__);
    board.key_card("Down");
    board.key_card("Return");
    expect(keys.recorded.size() == 2
               && same_argv(keys.recorded[1], {"bluetoothctl", "connect", "AA:BB:CC:DD:EE:11"}),
           "down then return connects the device", __LINE__);
    board.key_card("Escape");
    expect(keys.recorded.size() == 3 && same_argv(keys.recorded[2], {"internal", "open-plugin", "menu"}),
           "escape leaves the bluetooth card", __LINE__);
}

void check_monitors_keys()
{
    const std::string source = plugin_source("monitors");
    expect(!source.empty(), "monitors plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("monitors", "monitors");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm, many_screens(), "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "monitors keyboard card loads", __LINE__);
    expect(!realm.begin_card().closed, "monitors keyboard card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.pointer_card("down", "left", 40, 8, 0);
    realm.pointer_card("up", "right", 40, 8, 0);
    expect(actions.recorded.empty(), "only a left click release changes the primary output", __LINE__);
    realm.pointer_card("up", "left", 126, 235, 0);
    expect(actions.recorded.size() == 1
               && same_argv(actions.recorded[0], {"xrandr", "--output", "eDP-1", "--scale", "0.8x0.8"}),
           "the 125% chip sets the selected output", __LINE__);
    realm.key_card("Return");
    expect(actions.recorded.size() == 2
               && same_argv(actions.recorded[1], {"xrandr", "--output", "eDP-1", "--scale", "0.8x0.8"}),
           "return sets 125% on the selected output", __LINE__);
    realm.key_card("Escape");
    expect(actions.recorded.size() == 3 && same_argv(actions.recorded[2], {"internal", "open-plugin", "menu"}),
           "escape leaves the monitors card", __LINE__);
}

void check_menu_bluetooth()
{
    const std::string source = menu_plugin();
    expect(!source.empty(), "menu plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("menu", "menu");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm, "{\"outputs\":[]}", "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "menu loads for bluetooth", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "menu card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    const char *word = "bluetooth";
    for (const char *letter = word; *letter != '\0'; ++letter)
        realm.key_card(std::string(1, *letter).c_str());
    realm.key_card("Return");
    expect(actions.recorded.size() == 1, "searching bluetooth runs one request", __LINE__);
    if (!actions.recorded.empty()) {
        expect(same_argv(actions.recorded[0], {"internal", "open-plugin", "bluetooth"}),
               "the menu opens the bluetooth card", __LINE__);
    }
}

void check_menu_display_scale()
{
    const std::string source = menu_plugin();
    expect(!source.empty(), "menu plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("menu", "menu");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm, "{\"outputs\":[]}", "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "menu loads for display scale", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "menu card opens for display scale", __LINE__);
    realm.note_opened();
    realm.show_card();
    const char *word = "scale";
    for (const char *letter = word; *letter != '\0'; ++letter)
        realm.key_card(std::string(1, *letter).c_str());
    realm.key_card("Return");
    expect(actions.recorded.size() == 1, "searching scale runs one request", __LINE__);
    if (!actions.recorded.empty()) {
        expect(same_argv(actions.recorded[0], {"internal", "open-plugin", "monitors"}),
               "the menu opens the monitors card", __LINE__);
    }
}

void check_screen_scale_and_counts()
{
    const char *saved = std::getenv("XDG_CONFIG_HOME");
    const std::string previous = saved == nullptr ? std::string() : saved;
    const bool had = saved != nullptr;
    const std::string dir = "/tmp/upquick-desk-current";
    expect(system(("rm -rf " + dir + " && mkdir -p " + dir + "/up").c_str()) == 0, "desk config directory",
           __LINE__);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    {
        std::ofstream mode(dir + "/up/desk-mode");
        mode << "each\n";
        std::ofstream names(dir + "/up/desk-names");
        names << "3 Mail\n12 Code\n";
    }
    const std::string screens =
        "{\"outputs\":["
        "{\"name\":\"eDP-1\",\"primary\":false,\"mode\":\"1920x1080\"},"
        "{\"name\":\"HDMI-1\",\"primary\":true,\"mode\":\"1920x1080\"}"
        "]}";
    const std::string attached = attach_desk(screens, "/unused");
    expect(attached.find("\"mode\":\"separate\"") != std::string::npos, "a stored each is separate", __LINE__);
    expect(attached.find("\"split\":[10,10]") != std::string::npos, "two outputs split ten then ten", __LINE__);
    expect(attached.find("\"3\":\"Mail\"") != std::string::npos, "a saved workspace name is attached", __LINE__);
    expect(attached.find("\"12\":\"Code\"") != std::string::npos, "workspace 12 keeps its own name", __LINE__);
    expect(attached.find("\"counts\"") == std::string::npos, "workspace counts are not attached", __LINE__);
    {
        std::ofstream editing(dir + "/up/desk-editing");
        editing << "1";
    }
    const std::string editing_on = attach_desk(screens, "/unused");
    expect(editing_on.find("\"editing\":true") != std::string::npos, "desk editing is attached", __LINE__);
    {
        std::ofstream mode(dir + "/up/desk-mode");
        mode << "list\n";
    }
    expect(attach_desk("{\"outputs\":[]}", "/unused").find("\"mode\":\"single\"") != std::string::npos,
           "a stored list is single", __LINE__);
    {
        std::ofstream mode(dir + "/up/desk-mode");
        mode << "nope\n";
    }
    expect(attach_desk("{\"outputs\":[]}", "/unused").find("\"mode\":\"separate\"") != std::string::npos,
           "an unknown mode is separate", __LINE__);
    const std::string query =
        "eDP-1 connected primary 960x540+0+0 (normal left inverted right x axis y axis) 309mm x 174mm\n"
        "   1920x1080     60.01*+\n"
        "HDMI-1 connected 1920x1080+960+0 (normal left inverted right x axis y axis) 510mm x 290mm\n"
        "   1920x1080     60.00*+\n"
        "DP-1 disconnected (normal left inverted right x axis y axis)\n"
        "   1920x1080     60.00\n";
    const std::string json = screens_json(parse_screens(query));
    expect(json.find("\"name\":\"eDP-1\"") != std::string::npos && json.find("\"scale\":\"2\"") != std::string::npos,
           "a doubled interface is scale 2", __LINE__);
    expect(json.find("\"name\":\"HDMI-1\"") != std::string::npos && json.find("\"scale\":\"1\"") != std::string::npos,
           "an unscaled screen is scale 1", __LINE__);
    const std::string off_query =
        "HDMI-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 510mm x 290mm\n"
        "eDP-1 connected (normal left inverted right x axis y axis)\n";
    const std::string off_json = screens_json(parse_screens(off_query));
    expect(off_json.find("\"name\":\"eDP-1\"") != std::string::npos
               && off_json.find("\"enabled\":false") != std::string::npos,
           "a connected screen with no mode stays listed and off", __LINE__);
    const std::string west_query =
        "HDMI-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 510mm x 290mm\n"
        "eDP-1 connected 1920x1080-1920+0 (normal left inverted right x axis y axis) 300mm x 170mm\n";
    const std::string west_json = screens_json(parse_screens(west_query));
    expect(west_json.find("\"name\":\"eDP-1\"") != std::string::npos, "a west screen stays listed", __LINE__);
    expect(west_json.find("\"x\":-1920") != std::string::npos, "a west screen keeps a negative x", __LINE__);
    expect(west_json.find("\"x\":1920") == std::string::npos, "a west screen does not store the unsigned x digits",
           __LINE__);
    const std::string north_query =
        "HDMI-1 connected primary 1920x1080+0+0 (normal left inverted right x axis y axis) 510mm x 290mm\n"
        "eDP-1 connected 1920x1080+0-1080 (normal left inverted right x axis y axis) 300mm x 170mm\n";
    const std::string north_json = screens_json(parse_screens(north_query));
    expect(north_json.find("\"name\":\"eDP-1\"") != std::string::npos, "a north screen stays listed", __LINE__);
    expect(north_json.find("\"y\":-1080") != std::string::npos, "a north screen keeps a negative y", __LINE__);
    expect(north_json.find("\"y\":1080") == std::string::npos, "a north screen does not store the unsigned y digits",
           __LINE__);
    const std::string off_attached = attach_desk(off_json, "/unused");
    expect(off_attached.find("\"split\":[10]") != std::string::npos
               && off_attached.find("\"split\":[10,") == std::string::npos,
           "one screen on keeps a pool of 10", __LINE__);
    {
        std::ofstream cells(dir + "/up/desk-cells");
        cells << "eDP-1 e off\n";
    }
    expect(attach_desk(off_json, "/unused").find("\"cell\":\"e\"") != std::string::npos,
           "a saved cell is attached to the screen", __LINE__);
    {
        std::ofstream place_error(dir + "/up/desk-place-error");
        place_error << "eDP-1 cannot fit in c\n";
    }
    expect(attach_desk(off_json, "/unused").find("eDP-1 cannot fit in c") != std::string::npos,
           "a place rejection is attached to the screens snapshot", __LINE__);
    const std::string mirror_json =
        "{\"outputs\":["
        "{\"name\":\"Virtual-1\",\"primary\":true,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0},"
        "{\"name\":\"Virtual-2\",\"primary\":false,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0},"
        "{\"name\":\"Virtual-3\",\"primary\":false,\"enabled\":true,\"width\":1280,\"height\":800,\"x\":0,\"y\":0}"
        "]}";
    const std::string mirror_attached = attach_desk(mirror_json, "/unused");
    expect(mirror_attached.find("\"split\":[10]") != std::string::npos
               && mirror_attached.find("\"split\":[10,") == std::string::npos,
           "mirrored screens share one pool of 10", __LINE__);
    if (had)
        setenv("XDG_CONFIG_HOME", previous.c_str(), 1);
    else
        unsetenv("XDG_CONFIG_HOME");
}

void check_monitor_current_settings()
{
    const std::string source = plugin_source("monitors");
    expect(!source.empty(), "monitors plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("monitors", "monitors");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm,
               "{\"mode\":\"each\",\"counts\":{\"eDP-1\":7,\"HDMI-1\":4},"
               "\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":960,\"height\":540,"
               "\"x\":1920,\"y\":0,\"scale\":\"2\"}]}",
               "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "current monitor card loads", __LINE__);
    expect(!realm.begin_card().closed, "current monitor card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    expect_str(realm.global_string("shown"), "eDP-1 separate 1 c extend",
               "the primary screen shows its current layout", __LINE__);
    realm.pointer_card("up", "left", 392, 97, 0);
    expect_str(realm.global_string("shown"), "HDMI-1 separate 2 ne extend",
               "the other screen shows its own scale, side, and role", __LINE__);
    realm.pointer_card("up", "left", 278, 235, 0);
    expect(!actions.recorded.empty()
               && same_argv(actions.recorded.back(), {"xrandr", "--output", "HDMI-1", "--scale", "0.5x0.5"}),
           "the highlighted scale belongs to the selected screen", __LINE__);
}

void check_display_scale_card()
{
    const std::string source = plugin_source("monitors");
    expect(!source.empty(), "monitors plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("monitors", "monitors");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm,
               "{\"outputs\":[{\"name\":\"eDP-1\",\"primary\":false,\"mode\":\"1920x1080\"},"
               "{\"name\":\"HDMI-1\",\"primary\":true,\"mode\":\"1920x1080\"}]}",
               "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "monitors card loads with a primary output",
           __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "monitors card opens with a primary output", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.pointer_card("up", "left", 126, 235, 0);
    expect(actions.recorded.size() == 1, "125% runs one command", __LINE__);
    if (!actions.recorded.empty()) {
        expect(same_argv(actions.recorded[0], {"xrandr", "--output", "HDMI-1", "--scale", "0.8x0.8"}),
               "125% enlarges the primary output", __LINE__);
    }
    realm.pointer_card("up", "left", 126, 277, 0);
    expect(actions.recorded.size() == 2 && same_argv(actions.recorded[1], {"/usr/local/bin/up-desk", "mode", "separate"}),
           "separate is sent when the chip is chosen", __LINE__);
    realm.pointer_card("up", "left", 354, 277, 0);
    expect(actions.recorded.size() == 3 && same_argv(actions.recorded[2], {"/usr/local/bin/up-desk", "mode", "single"}),
           "single is sent when the chip is chosen", __LINE__);
    realm.pointer_card("up", "left", 354, 53, 0);
    expect(actions.recorded.size() == 3, "mirror waits for keep", __LINE__);
    realm.pointer_card("up", "left", 50, 305, 0);
    expect(actions.recorded.size() == 4
               && same_argv(actions.recorded[3], {"/usr/local/bin/up-desk", "commit", "role mirror HDMI-1"}),
           "keep applies mirror without a workspace count", __LINE__);
    JsRealm empty("monitors", "monitors");
    ActionRunner quiet;
    quiet.hook = ignore_spawn;
    empty.bind_actions(&quiet, "/tmp");
    bind_theme(empty, "{\"outputs\":[]}", "");
    expect(empty.start(source, "main.js", {}) == JsStart::Ready, "monitors card loads with no outputs", __LINE__);
    expect(!empty.begin_card().closed, "monitors card opens with no outputs", __LINE__);
    empty.note_opened();
    empty.show_card();
    empty.pointer_card("up", "left", 40, 50, 0);
    expect(quiet.recorded.empty(), "a click does nothing when no display is connected", __LINE__);
    expect(empty.global_string("notice").find("No display is connected.") != std::string::npos,
           "the card says no display is connected", __LINE__);
}

void check_absent_card()
{
    const std::string source = plugin_source("more");
    expect(!source.empty(), "absent-hardware plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("more", "more");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm, "{\"outputs\":[]}", "{\"available\":false,\"powered\":false,\"devices\":[]}",
               "{\"source\":\"battery\",\"seq\":1,\"available\":false,\"reason\":\"missing\"}",
               "{\"source\":\"volume\",\"seq\":1,\"available\":false,\"reason\":\"unavailable\"}");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "absent-hardware card loads", __LINE__);
    expect(!realm.begin_card().closed, "absent-hardware card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    const std::string notice = realm.global_string("notice");
    expect(notice.find("No display is connected.") != std::string::npos, "missing display is named", __LINE__);
    expect(notice.find("No Bluetooth adapter is present.") != std::string::npos, "missing bluetooth is named",
           __LINE__);
    expect(notice.find("No audio device is present.") != std::string::npos, "missing audio is named", __LINE__);
    expect(notice.find("No battery is installed.") != std::string::npos, "missing battery is named", __LINE__);
    realm.pointer_card("up", "left", 40, 50, 0);
    expect(actions.recorded.empty(), "an absent-hardware row does not run a command", __LINE__);

    JsRealm one("more", "more");
    ActionRunner one_actions;
    one_actions.hook = ignore_spawn;
    one.bind_actions(&one_actions, "/tmp");
    bind_theme(one, "{\"outputs\":[{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\"}]}",
               "{\"available\":false,\"powered\":false,\"devices\":[]}",
               "{\"source\":\"battery\",\"seq\":1,\"available\":true,\"percent\":80,\"charging\":false,"
               "\"state\":\"discharging\",\"low\":false}",
               "{\"source\":\"volume\",\"seq\":1,\"available\":true,\"percent\":40,\"muted\":false}");
    expect(one.start(source, "main.js", {}) == JsStart::Ready, "one-absence card loads", __LINE__);
    expect(!one.begin_card().closed, "one-absence card opens", __LINE__);
    one.note_opened();
    one.show_card();
    const std::string only = one.global_string("notice");
    expect(only.find("No Bluetooth adapter is present.") != std::string::npos,
           "the flyout names the missing adapter", __LINE__);
    expect(only.find("No display is connected.") == std::string::npos, "a connected display is not called absent",
           __LINE__);
    expect(only.find("No battery is installed.") == std::string::npos, "an installed battery is not called absent",
           __LINE__);
    expect(only.find("No audio device is present.") == std::string::npos, "a present audio device is not called absent",
           __LINE__);
}

void check_wallpaper_request()
{
    const ShellRequest choose = shell_request("choose-wallpaper", "", "/tmp", "/up", "");
    expect(choose.kind == RequestKind::Internal, "choose-wallpaper stays in the shell", __LINE__);
    const ShellRequest extra = shell_request("choose-wallpaper", "001.jpg", "/tmp", "/up", "");
    expect(extra.kind == RequestKind::Unbound, "choose-wallpaper takes no name", __LINE__);
    const ShellRequest apply = shell_request("apply-wallpaper", "001.jpg", "/tmp", "/up", "");
    expect(apply.kind == RequestKind::Spawn, "apply-wallpaper runs the image command", __LINE__);
    expect(apply.argv.size() == 3 && apply.argv[1] == "--image" && apply.argv[2] == "001.jpg",
           "apply-wallpaper passes the image name", __LINE__);
    if (!apply.argv.empty())
        expect(apply.argv[0] == "up-select-desktop-image", "apply-wallpaper uses the desktop image command", __LINE__);
    const ShellRequest slash = shell_request("apply-wallpaper", "/usr/share/backgrounds/up/001.jpg", "/tmp", "/up", "");
    expect(slash.kind == RequestKind::Spawn && slash.argv.size() == 3
               && slash.argv[2] == "/usr/share/backgrounds/up/001.jpg",
           "apply-wallpaper keeps the full image path", __LINE__);
    const ShellRequest relative = shell_request("apply-wallpaper", "dark/001.jpg", "/tmp", "/up", "");
    expect(relative.kind == RequestKind::Spawn && relative.argv.size() == 3 && relative.argv[2] == "dark/001.jpg",
           "apply-wallpaper keeps a relative image path", __LINE__);
    const ShellRequest blank = shell_request("apply-wallpaper", "", "/tmp", "/up", "");
    expect(blank.kind == RequestKind::Unbound, "apply-wallpaper needs an image name", __LINE__);
}

void check_menu_plugin()
{
    const std::string source = menu_plugin();
    expect(!source.empty(), "menu plugin source is readable", __LINE__);
    if (source.empty())
        return;
    JsRealm realm("menu", "menu");
    realm.bind_actions(nullptr, "/tmp");
    realm.bind_snapshot([](const std::string &name) {
        if (name == "menu-page")
            return std::string("{\"page\":\"main\"}");
        if (name == "apps")
            return std::string("{\"apps\":[]}");
        if (name == "themes")
            return std::string("{\"themes\":[]}");
        if (name == "fonts")
            return std::string("{\"fonts\":[]}");
        if (name == "keys")
            return std::string("{\"keys\":[]}");
        if (name == "pick")
            return std::string("{\"title\":\"\",\"rows\":[]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#112233\","
                               "\"foreground\":\"#ccddee\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontFamily\":\"DejaVu Sans Mono\",\"iconFontFamily\":\"Symbols Nerd Font\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    QImage frame;
    realm.bind_frame([&frame](QImage image, bool replace, bool) {
        if (replace)
            frame = image;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "menu plugin loads", __LINE__);
    const JsRealm::CardOpen card = realm.begin_card();
    expect(!card.closed, "menu opens", __LINE__);
    expect(card.width == 480 && card.height == 320, "menu is 480 by 320", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.draw_card();
    expect(frame.width() == 480 && frame.height() == 320, "menu frame is 480 by 320", __LINE__);
    const QColor background = frame.pixelColor(0, 0);
    expect(background.red() == 0x11 && background.green() == 0x22 && background.blue() == 0x33,
           "menu background follows the theme", __LINE__);
    realm.key_card("z");
    realm.draw_card();
    expect(realm.alive(), "menu stays loaded", __LINE__);
    expect_str(realm.global_string("query"), "z", "typing builds the search", __LINE__);
    realm.show_card();
    expect_str(realm.global_string("query"), "", "opening the menu clears the search", __LINE__);
    const char *update = "update";
    for (const char *letter = update; *letter != '\0'; ++letter)
        realm.key_card(std::string(1, *letter).c_str());
    realm.key_card("Return");
    expect_str(realm.global_string("query"), "", "choosing an item clears the search", __LINE__);
    realm.key_card("Escape");
    realm.draw_card();
    expect(realm.alive(), "escape keeps the menu loaded", __LINE__);
}

void check_background_over_plugin_cap()
{
    qunsetenv("QT_IMAGEIO_MAXALLOC");
    QImageReader::setAllocationLimit(1);
    QImage made(1000, 1000, QImage::Format_ARGB32);
    made.fill(QColor(0x11, 0x22, 0x33));
    const QString path = QStringLiteral("/tmp/upquick-bg-alloc.png");
    expect(made.save(path), "wrote a picture over 1 MiB", __LINE__);
    const QImage blocked(path);
    expect(blocked.isNull(), "the 1 MiB cap still rejects the picture", __LINE__);
    const QImage loaded = load_background_file(path);
    expect(!loaded.isNull() && loaded.width() == 1000 && loaded.height() == 1000,
           "a background loads past the plugin cap", __LINE__);
    expect(QImageReader::allocationLimit() == 1, "the plugin cap is restored", __LINE__);
    QImageReader::setAllocationLimit(1);
}

// Orientation 6 turns the stored portrait sideways: the top half becomes the right half.
bool write_oriented_jpeg(const QString &path)
{
    QImage made(80, 160, QImage::Format_RGB32);
    for (int y = 0; y < made.height(); ++y) {
        const QRgb color = y < 80 ? qRgb(220, 0, 0) : qRgb(0, 0, 220);
        for (int x = 0; x < made.width(); ++x)
            made.setPixel(x, y, color);
    }
    if (!made.save(path, "JPEG", 100))
        return false;
    std::ifstream in(path.toStdString(), std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 2 || bytes[0] != 0xff || bytes[1] != 0xd8)
        return false;
    const unsigned char exif[] = {
        0xff, 0xe1, 0x00, 0x22, 'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 0x2a, 0, 8, 0, 0, 0, 1, 0,
        0x12, 0x01, 3, 0, 1, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0};
    bytes.insert(bytes.begin() + 2, exif, exif + sizeof exif);
    std::ofstream out(path.toStdString(), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

void check_background_orientation()
{
    qunsetenv("QT_IMAGEIO_MAXALLOC");
    QImageReader::setAllocationLimit(1);
    const QString path = QStringLiteral("/tmp/upquick-bg-orient.jpg");
    expect(write_oriented_jpeg(path), "wrote a sideways background", __LINE__);
    const QImage loaded = load_background_file(path);
    expect(loaded.width() == 160 && loaded.height() == 80, "a background turns with its Exif orientation", __LINE__);
    if (loaded.width() == 160 && loaded.height() == 80) {
        const QColor right = loaded.pixelColor(140, 40);
        const QColor left = loaded.pixelColor(20, 40);
        expect(right.red() > 180 && right.blue() < 40, "the top of the file is the right side", __LINE__);
        expect(left.blue() > 180 && left.red() < 40, "the bottom of the file is the left side", __LINE__);
    }
    QImageReader::setAllocationLimit(1);
}

void check_menu_pointer_and_wheel()
{
    const std::string source = menu_plugin();
    expect(!source.empty(), "menu plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("menu", "menu");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_snapshot([](const std::string &name) {
        if (name == "menu-page")
            return std::string("{\"page\":\"setup\"}");
        if (name == "apps") {
            std::string json = "{\"apps\":[";
            for (int i = 0; i < 12; ++i) {
                if (i != 0)
                    json += ',';
                json += "{\"id\":\"app-" + std::to_string(i) + "\",\"name\":\"App " + std::to_string(i) + "\"}";
            }
            json += "]}";
            return json;
        }
        if (name == "themes")
            return std::string("{\"themes\":[]}");
        if (name == "fonts")
            return std::string("{\"fonts\":[]}");
        if (name == "keys")
            return std::string("{\"keys\":[]}");
        if (name == "pick")
            return std::string("{\"title\":\"\",\"rows\":[]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "menu loads for pointer edges", __LINE__);
    expect(!realm.begin_card().closed, "menu opens for pointer edges", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.pointer_card("down", "right", 40, 78, 0);
    expect(actions.recorded.empty(), "a right press does not open a setup row", __LINE__);
    realm.pointer_card("down", "left", 40, 288, 0);
    expect(actions.recorded.empty(), "a click below the ninth painted row does nothing", __LINE__);
    expect_str(realm.global_string("scroll"), "0", "the setup list starts at the first row", __LINE__);
    realm.pointer_card("wheel", nullptr, 40, 80, -120);
    expect_str(realm.global_string("scroll"), "1", "the wheel scrolls the setup list", __LINE__);
}

void check_clipboard_card()
{
    const std::string source = plugin_source("clipboard");
    expect(!source.empty(), "clipboard plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("clipboard", "clipboard");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_snapshot([](const std::string &name) {
        if (name == "clipboard")
            return std::string("{\"items\":[{\"text\":\"older clip\"},{\"text\":\"newer clip\"}]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "clipboard card loads", __LINE__);
    expect(!realm.begin_card().closed, "clipboard card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    expect(realm.global_string("shown").find("newer clip") != std::string::npos, "clipboard shows the newest clip",
           __LINE__);
    realm.pointer_card("up", "left", 40, 50, 0);
    expect(actions.recorded.size() == 1 && same_argv(actions.recorded[0], {"up-clipboard", "copy", "0"}),
           "a click copies the newest clip", __LINE__);
}

void check_notification_lock()
{
    const std::string home = "/tmp/upquick-notes-lock";
    expect(system(("rm -rf " + home + " && mkdir -p " + home + "/.local/state/up").c_str()) == 0,
           "notification lock home", __LINE__);
    const char *saved_state = std::getenv("XDG_STATE_HOME");
    const std::string previous_state = saved_state == nullptr ? std::string() : saved_state;
    const bool had_state = saved_state != nullptr;
    unsetenv("XDG_STATE_HOME");

    const std::string lock_path = home + "/.local/state/up/notifications.lock";
    const int lock_fd = open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
    expect(lock_fd >= 0, "notification lock file opens", __LINE__);
    expect(lock_fd >= 0 && flock(lock_fd, LOCK_EX) == 0, "the test holds the notification lock", __LINE__);
    const pid_t child = fork();
    expect(child >= 0, "notification append child starts", __LINE__);
    if (child == 0) {
        const bool ok = append_notification(home, "Up", "held-note", "");
        _exit(ok ? 0 : 1);
    }
    usleep(200 * 1000);
    int status = 0;
    const pid_t waited = child > 0 ? waitpid(child, &status, WNOHANG) : -1;
    expect(waited == 0, "an append waits while another process holds the notification lock", __LINE__);
    expect(notifications_state_json(home).find("held-note") == std::string::npos,
           "a held notification lock keeps the notice unwritten", __LINE__);
    if (lock_fd >= 0) {
        flock(lock_fd, LOCK_UN);
        close(lock_fd);
    }
    if (child > 0 && waited == 0)
        waitpid(child, &status, 0);
    expect(notifications_state_json(home).find("held-note") != std::string::npos,
           "the notice is stored after the lock is released", __LINE__);
    expect(append_notification(home, "Up", "held-note", ""), "the same notice can be offered again", __LINE__);
    const std::string stored = notifications_state_json(home);
    std::size_t copies = 0;
    for (std::size_t at = 0; (at = stored.find("held-note", at)) != std::string::npos; at += 9)
        ++copies;
    expect(copies == 1, "the same notice is stored once", __LINE__);

    if (had_state)
        setenv("XDG_STATE_HOME", previous_state.c_str(), 1);
    else
        unsetenv("XDG_STATE_HOME");
}

void check_clipboard_scroll()
{
    const std::string source = plugin_source("clipboard");
    expect(!source.empty(), "clipboard plugin source is readable for scroll", __LINE__);
    if (source.empty())
        return;
    std::string items = "{\"items\":[";
    for (int i = 0; i < 12; ++i) {
        if (i != 0)
            items += ',';
        items += "{\"text\":\"clip-" + std::to_string(i) + "\"}";
    }
    items += "]}";
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("clipboard", "clipboard");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_snapshot([&items](const std::string &name) {
        if (name == "clipboard")
            return items;
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "clipboard scroll card loads", __LINE__);
    expect(!realm.begin_card().closed, "clipboard scroll card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    expect(realm.global_string("shown").find("clip-0") != std::string::npos, "clipboard opens on the newest clip",
           __LINE__);
    expect(realm.global_string("shown").find("clip-11") == std::string::npos,
           "clipboard hides the oldest clip until the list scrolls", __LINE__);
    for (int i = 0; i < 9; ++i)
        realm.pointer_card("wheel", nullptr, 40, 80, -120);
    expect(realm.global_string("shown").find("clip-11") != std::string::npos,
           "scrolling the clipboard reaches the oldest clip", __LINE__);
    realm.pointer_card("up", "left", 40, 50, 0);
    expect(actions.recorded.size() == 1 && same_argv(actions.recorded[0], {"up-clipboard", "copy", "4"}),
           "a scrolled clipboard click copies that clip's index", __LINE__);

    ActionRunner skipped;
    skipped.hook = ignore_spawn;
    JsRealm gap("clipboard", "clipboard");
    gap.bind_actions(&skipped, "/tmp");
    gap.bind_snapshot([](const std::string &name) {
        if (name == "clipboard")
            return std::string("{\"items\":[{\"text\":\"clip-a\"},{\"text\":\"\"},{\"text\":\"clip-c\"}]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    gap.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(gap.start(source, "main.js", {}) == JsStart::Ready, "clipboard card with an empty clip loads", __LINE__);
    expect(!gap.begin_card().closed, "clipboard card with an empty clip opens", __LINE__);
    gap.note_opened();
    gap.show_card();
    gap.pointer_card("up", "left", 40, 78, 0);
    expect(skipped.recorded.size() == 1 && same_argv(skipped.recorded[0], {"up-clipboard", "copy", "2"}),
           "a clip after an empty label keeps its snapshot index", __LINE__);
}

void check_bar_order_follows_move()
{
    const std::string source = plugin_source("bar-order");
    expect(!source.empty(), "bar-order plugin source is readable", __LINE__);
    if (source.empty())
        return;
    std::vector<std::string> order = {"cpu", "memory", "filesystem"};
    ActionRunner actions;
    actions.hook = [](const std::vector<std::string> &argv, void *user) {
        auto *rows = static_cast<std::vector<std::string> *>(user);
        if (rows == nullptr || argv.size() < 3 || argv[1] != "bar-move")
            return;
        const auto plus = argv[2].rfind('+');
        if (plus == std::string::npos)
            return;
        const std::string id = argv[2].substr(0, plus);
        const std::string direction = argv[2].substr(plus + 1);
        int index = -1;
        for (std::size_t i = 0; i < rows->size(); ++i) {
            if ((*rows)[i] == id)
                index = static_cast<int>(i);
        }
        if (direction == "right" && index >= 0 && index + 1 < static_cast<int>(rows->size()))
            std::swap((*rows)[static_cast<std::size_t>(index)], (*rows)[static_cast<std::size_t>(index + 1)]);
    };
    actions.hook_user = &order;
    JsRealm realm("bar-order", "bar-order");
    realm.bind_actions(&actions, "/tmp");
    realm.bind_snapshot([&order](const std::string &name) {
        if (name == "bar-order") {
            std::string json = "{\"order\":[";
            for (std::size_t i = 0; i < order.size(); ++i) {
                if (i != 0)
                    json += ',';
                json += "\"" + order[i] + "\"";
            }
            json += "]}";
            return json;
        }
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "bar-order card loads", __LINE__);
    expect(!realm.begin_card().closed, "bar-order card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    expect_str(realm.global_string("cursor"), "0", "bar-order starts on the first row", __LINE__);
    realm.key_card("Right");
    expect(order.size() == 3 && order[0] == "memory" && order[1] == "cpu", "right moves the first row", __LINE__);
    expect_str(realm.global_string("cursor"), "1", "the cursor follows the moved row", __LINE__);
}

void check_monitors_refresh_and_cells()
{
    const std::string source = plugin_source("monitors");
    expect(!source.empty(), "monitors plugin source is readable", __LINE__);
    if (source.empty())
        return;
    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("monitors", "monitors");
    realm.bind_actions(&actions, "/tmp");
    bind_theme(realm,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":1920,\"y\":0,\"scale\":\"1\",\"cell\":\"e\"}]}",
               "");
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "refresh monitors card loads", __LINE__);
    expect(!realm.begin_card().closed, "refresh monitors card opens", __LINE__);
    realm.note_opened();
    realm.show_card();
    realm.key_card("Down");
    const std::string moved = realm.global_string("cursor");
    expect(moved != "0" && !moved.empty(), "down leaves the scale chip", __LINE__);
    realm.show_card();
    expect_str(realm.global_string("cursor"), moved.c_str(), "a refresh keeps the keyboard cursor", __LINE__);
    realm.pointer_card("up", "left", 88, 123, 0);
    expect_str(realm.global_string("shown"), "eDP-1 separate 1 w extend", "a place is staged before close",
               __LINE__);
    realm.destroy_card();
    expect(!realm.begin_card().closed, "monitors card reopens", __LINE__);
    realm.note_opened();
    realm.show_card();
    expect_str(realm.global_string("pending"), "false", "closing the card drops a staged place", __LINE__);
    expect_str(realm.global_string("shown"), "eDP-1 separate 1 c extend",
               "reopening paints the live layout", __LINE__);

    JsRealm odd("monitors", "monitors");
    ActionRunner odd_actions;
    odd_actions.hook = ignore_spawn;
    odd.bind_actions(&odd_actions, "/tmp");
    bind_theme(odd,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"67x50\",\"width\":67,\"height\":50,"
               "\"x\":0,\"y\":0,\"scale\":\"1\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"33x50\",\"width\":33,\"height\":50,"
               "\"x\":67,\"y\":0,\"scale\":\"1\"}]}",
               "");
    expect(odd.start(source, "main.js", {}) == JsStart::Ready, "odd-size monitors card loads", __LINE__);
    expect(!odd.begin_card().closed, "odd-size monitors card opens", __LINE__);
    odd.note_opened();
    odd.show_card();
    expect_str(odd.global_string("shown"), "eDP-1 separate 1 w extend",
               "an odd west screen uses the integer center", __LINE__);

    JsRealm stacked("monitors", "monitors");
    ActionRunner stacked_actions;
    stacked_actions.hook = ignore_spawn;
    stacked.bind_actions(&stacked_actions, "/tmp");
    bind_theme(stacked,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1280x720\",\"width\":1280,\"height\":720,"
               "\"x\":0,\"y\":0,\"scale\":\"1\"}]}",
               "");
    expect(stacked.start(source, "main.js", {}) == JsStart::Ready, "same-origin monitors card loads", __LINE__);
    expect(!stacked.begin_card().closed, "same-origin monitors card opens", __LINE__);
    stacked.note_opened();
    stacked.show_card();
    expect(stacked.global_string("shown").find(" extend") != std::string::npos,
           "same origin with different sizes is extend", __LINE__);
}

void check_lock_fallback_and_rate()
{
    const char *saved = std::getenv("XDG_CONFIG_HOME");
    const std::string previous = saved == nullptr ? std::string() : saved;
    const bool had = saved != nullptr;
    const std::string dir = "/tmp/upquick-lock-rate";
    expect(system(("rm -rf " + dir + " && mkdir -p " + dir + "/up " + dir + "/home/.local/bin").c_str()) == 0,
           "lock rate directory", __LINE__);
    setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    {
        std::ofstream theme(dir + "/up/lock-theme");
        theme << "clock\n";
    }
    const ShellRequest locked = shell_request("lock-now", "", dir + "/home", "/up", "");
    expect(locked.kind == RequestKind::Spawn, "lock now still spawns without the helper", __LINE__);
    expect(locked.argv.size() == 2 && locked.argv[0] == "i3lock" && locked.argv[1] != "--color=000000",
           "clock lock fallback is not black", __LINE__);

    ActionRunner actions;
    actions.hook = ignore_spawn;
    JsRealm realm("lock", "lock");
    realm.bind_actions(&actions, dir + "/home");
    const char *source = R"JS(
var last = "";
function ink() {
  try { var r = shell.request("set-lock-theme", "ink"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function paper() {
  try { var r = shell.request("set-lock-theme", "paper"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function pine() {
  try { var r = shell.request("set-lock-theme", "pine"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function night() {
  try { var r = shell.request("set-lock-theme", "night"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
function clock() {
  try { var r = shell.request("set-lock-theme", "clock"); last = r && r.ok ? "ok" : "fail"; }
  catch (e) { last = e && e.name ? e.name : "other"; }
}
)JS";
    expect(realm.start(source, "main.js", {}) == JsStart::Ready, "lock rate script loads", __LINE__);
    expect(realm.call_hook("ink"), "ink hook", __LINE__);
    expect(realm.call_hook("paper"), "paper hook", __LINE__);
    expect(realm.call_hook("pine"), "pine hook", __LINE__);
    expect(realm.call_hook("night"), "night hook", __LINE__);
    expect_str(realm.global_string("last"), "ok", "four lock theme writes in a second succeed", __LINE__);
    expect(realm.call_hook("clock"), "clock hook", __LINE__);
    expect_str(realm.global_string("last"), "CommandRate", "a fifth lock theme write is CommandRate", __LINE__);
    std::ifstream theme(dir + "/up/lock-theme");
    std::string name;
    std::getline(theme, name);
    expect(name == "night", "CommandRate leaves the lock theme unchanged", __LINE__);
    if (had)
        setenv("XDG_CONFIG_HOME", previous.c_str(), 1);
    else
        unsetenv("XDG_CONFIG_HOME");
}

bool write_text(const std::string &path, const std::string &body)
{
    std::ofstream out(path, std::ios::trunc);
    out << body;
    return static_cast<bool>(out);
}

std::string read_text_file(const std::string &path)
{
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void check_bluetooth_sample_choice()
{
    expect(bluetooth_sample_now(true, false, true), "the primary bar samples Bluetooth", __LINE__);
    expect(!bluetooth_sample_now(false, false, true), "a bar without the lock reads a present Bluetooth file",
           __LINE__);
    expect(bluetooth_sample_now(false, false, false), "a missing Bluetooth file is sampled once", __LINE__);
    expect(bluetooth_sample_now(false, true, true), "a bar that newly takes the lock samples Bluetooth", __LINE__);
}

void check_menu_list_cache()
{
    const std::string root = "/tmp/upquick-menu-cache";
    expect(system(("rm -rf " + root + " && mkdir -p " + root + "/home/.local/share/applications " + root
                   + "/share/applications " + root + "/themes " + root + "/bin")
                      .c_str())
               == 0,
           "menu cache directories", __LINE__);
    const std::string desktop = root + "/home/.local/share/applications/cache-app.desktop";
    expect(write_text(desktop, "[Desktop Entry]\nType=Application\nName=Cache One\nExec=true\n"),
           "wrote the first desktop file", __LINE__);
    expect(write_text(root + "/themes/alpha.toml", "name = \"alpha\"\n"), "wrote the first theme", __LINE__);
    expect(write_text(root + "/keys.toml", "\"Mod4+Return\" desc = \"One\"\n"), "wrote the first keys", __LINE__);

    MenuCatalogCache cache;
    const std::string first = cached_apps_json(root + "/home", root + "/share", "i3", &cache);
    expect(first.find("Cache One") != std::string::npos, "the first app scan names the desktop file", __LINE__);
    expect(cache.app_builds == 1, "the first app scan builds the list", __LINE__);
    const std::string again = cached_apps_json(root + "/home", root + "/share", "i3", &cache);
    expect(again == first, "an unchanged app scan returns the same list", __LINE__);
    expect(cache.app_builds == 1, "an unchanged app scan does not rebuild", __LINE__);

    expect(write_text(desktop, "[Desktop Entry]\nType=Application\nName=Cache Two\nExec=true\n"),
           "rewrote the desktop file", __LINE__);
    const std::string renamed = cached_apps_json(root + "/home", root + "/share", "i3", &cache);
    expect(renamed.find("Cache Two") != std::string::npos, "a rewritten desktop file changes the app name", __LINE__);
    expect(cache.app_builds == 2, "a rewritten desktop file rebuilds the app list", __LINE__);

    const std::string later = root + "/bin/later-app";
    expect(write_text(root + "/home/.local/share/applications/later.desktop",
                      "[Desktop Entry]\nType=Application\nName=Later App\nTryExec=" + later + "\nExec=true\n"),
           "wrote a TryExec desktop file", __LINE__);
    const std::string hidden = cached_apps_json(root + "/home", root + "/share", "i3", &cache);
    expect(hidden.find("Later App") == std::string::npos, "a missing TryExec binary stays hidden", __LINE__);
    expect(write_text(later, "#!/bin/sh\n"), "wrote the TryExec binary", __LINE__);
    chmod(later.c_str(), 0755);
    const std::string shown = cached_apps_json(root + "/home", root + "/share", "i3", &cache);
    expect(shown.find("Later App") != std::string::npos, "a TryExec binary that becomes executable shows the app",
           __LINE__);

    const std::string themes = cached_themes_json(root + "/themes", "", &cache);
    expect(themes.find("alpha") != std::string::npos, "the first theme scan names the theme", __LINE__);
    expect(cache.theme_builds == 1, "the first theme scan builds the list", __LINE__);
    expect(cached_themes_json(root + "/themes", "", &cache) == themes, "an unchanged theme scan returns the same list",
           __LINE__);
    expect(cache.theme_builds == 1, "an unchanged theme scan does not rebuild", __LINE__);
    expect(write_text(root + "/themes/beta.toml", "name = \"beta\"\n"), "wrote a second theme", __LINE__);
    const std::string more_themes = cached_themes_json(root + "/themes", "", &cache);
    expect(more_themes.find("beta") != std::string::npos, "a new theme file appears in the theme list", __LINE__);
    expect(cache.theme_builds == 2, "a new theme file rebuilds the theme list", __LINE__);

    const std::string keys = cached_keys_json(root + "/keys.toml", &cache);
    expect(keys.find("Mod4+Return") != std::string::npos, "the first key scan names the binding", __LINE__);
    expect(cache.key_builds == 1, "the first key scan builds the list", __LINE__);
    expect(cached_keys_json(root + "/keys.toml", &cache) == keys, "an unchanged key file returns the same list",
           __LINE__);
    expect(cache.key_builds == 1, "an unchanged key file does not rebuild", __LINE__);
    expect(write_text(root + "/keys.toml", "\"Mod4+Shift+Return\" desc = \"Two\"\n"), "rewrote the key file", __LINE__);
    const std::string new_keys = cached_keys_json(root + "/keys.toml", &cache);
    expect(new_keys.find("Mod4+Shift+Return") != std::string::npos, "a rewritten key file changes the binding",
           __LINE__);
    expect(cache.key_builds == 2, "a rewritten key file rebuilds the key list", __LINE__);

    expect(write_text(root + "/keys.toml",
                      "\"Super+Return\" = { desc = \"Open terminal\", command = \"alacritty\" }\n"),
           "wrote the base shortcut", __LINE__);
    expect(write_text(root + "/keys-overrides.toml",
                      "\"Super+Return\" = { desc = \"Open my terminal\", command = \"foot\" }\n"
                      "\"Super+Shift+Y\" = { desc = \"Open VLC\", command = \"vlc\" }\n"),
           "wrote shortcut overrides", __LINE__);
    MenuCatalogCache overrides;
    const std::string merged = cached_keys_json(root + "/keys.toml", root + "/keys-overrides.toml", &overrides);
    expect(merged.find("Open my terminal") != std::string::npos, "an override replaces the shortcut description",
           __LINE__);
    expect(merged.find("Open terminal") == std::string::npos, "the replaced shortcut description is gone", __LINE__);
    expect(merged.find("Open VLC") != std::string::npos, "an override adds a shortcut", __LINE__);
    expect(overrides.key_builds == 1, "the first override scan builds the list", __LINE__);
    expect(cached_keys_json(root + "/keys.toml", root + "/keys-overrides.toml", &overrides) == merged,
           "an unchanged override file returns the same list", __LINE__);
    expect(overrides.key_builds == 1, "an unchanged override file does not rebuild", __LINE__);
    expect(write_text(root + "/keys-overrides.toml", "\"Super+Return\" = { desc = \"\", command = \"\" }\n"),
           "wrote a disabling override", __LINE__);
    const std::string disabled = cached_keys_json(root + "/keys.toml", root + "/keys-overrides.toml", &overrides);
    expect(disabled.find("Super+Return") == std::string::npos, "an empty override command removes the shortcut",
           __LINE__);
    expect(overrides.key_builds == 2, "a rewritten override file rebuilds the key list", __LINE__);
}

struct SavedPair {
    std::string path;
    std::string root;
    bool had_path = false;
    bool had_root = false;
};

SavedPair save_path_root()
{
    SavedPair saved;
    const char *path = std::getenv("PATH");
    const char *root = std::getenv("UP_ROOT");
    saved.had_path = path != nullptr;
    saved.had_root = root != nullptr;
    saved.path = path == nullptr ? std::string() : std::string(path);
    saved.root = root == nullptr ? std::string() : std::string(root);
    return saved;
}

void restore_path_root(const SavedPair &saved)
{
    if (saved.had_path)
        setenv("PATH", saved.path.c_str(), 1);
    else
        unsetenv("PATH");
    if (saved.had_root)
        setenv("UP_ROOT", saved.root.c_str(), 1);
    else
        unsetenv("UP_ROOT");
}

bool write_exec(const std::string &path, const std::string &body)
{
    if (!write_text(path, body))
        return false;
    return ::chmod(path.c_str(), 0755) == 0;
}

void check_version_spawn_feedback()
{
    const SavedPair saved = save_path_root();
    const std::string dir = "/tmp/upquick-version-" + std::to_string(::getpid());
    expect(system(("rm -rf " + dir + " && mkdir -p " + dir + "/bin").c_str()) == 0, "version test directories",
           __LINE__);
    const std::string notify_log = dir + "/notify.log";
    expect(write_exec(dir + "/bin/notify-send",
                      "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"" + notify_log + "\"\n"),
           "wrote a stub notify-send", __LINE__);
    setenv("PATH", (dir + "/bin").c_str(), 1);
    setenv("UP_ROOT", dir.c_str(), 1);

    ActionRunner missing;
    JsRealm missing_realm("menu", "menu");
    missing_realm.bind_actions(&missing, "/tmp");
    const char *ask = R"JS(
var name = "";
function show() {
  try {
    var r = shell.request("version");
    name = r && r.ok ? "ok" : "fail";
  } catch (e) {
    name = e && e.name ? e.name : "other";
  }
}
)JS";
    expect(missing_realm.start(ask, "main.js", {}) == JsStart::Ready, "missing version script loads", __LINE__);
    expect(missing_realm.call_hook("show"), "missing version hook", __LINE__);
    expect_str(missing_realm.global_string("name"), "fail", "a missing command spawn is not ok", __LINE__);
    expect(missing.recorded.size() == 2, "failed spawn records the command and notify-send", __LINE__);
    if (missing.recorded.size() == 2) {
        expect(same_argv(missing.recorded[0], {"up-version", "--notify"}), "failed version still records the argv",
               __LINE__);
        expect(same_argv(missing.recorded[1], {"notify-send", "Could not run up-version"}),
               "failed version notifies with notify-send", __LINE__);
    }
    missing.wait_children();
    expect(read_text_file(notify_log).find("Could not run up-version") != std::string::npos,
           "notify-send received the spawn failure text", __LINE__);

    expect(write_exec(dir + "/bin/up-version", "#!/bin/sh\nexit 0\n"), "wrote a stub up-version", __LINE__);
    ::unlink(notify_log.c_str());
    ActionRunner present;
    JsRealm present_realm("menu", "menu");
    present_realm.bind_actions(&present, "/tmp");
    expect(present_realm.start(ask, "main.js", {}) == JsStart::Ready, "present version script loads", __LINE__);
    expect(present_realm.call_hook("show"), "present version hook", __LINE__);
    expect_str(present_realm.global_string("name"), "ok", "an installed up-version request succeeds", __LINE__);
    expect(present.recorded.size() == 1 && same_argv(present.recorded[0], {"up-version", "--notify"}),
           "a successful spawn does not notify", __LINE__);
    present.wait_children();
    expect(read_text_file(notify_log).empty(), "a successful spawn leaves notify-send uncalled", __LINE__);

    restore_path_root(saved);
    expect(system(("rm -rf " + dir).c_str()) == 0, "removed the version test directory", __LINE__);
}

void bind_menu_theme(JsRealm &realm)
{
    realm.bind_snapshot([](const std::string &name) {
        if (name == "menu-page")
            return std::string("{\"page\":\"main\"}");
        if (name == "apps")
            return std::string("{\"apps\":[]}");
        if (name == "themes")
            return std::string("{\"themes\":[]}");
        if (name == "fonts")
            return std::string("{\"fonts\":[]}");
        if (name == "keys")
            return std::string("{\"keys\":[]}");
        if (name == "pick")
            return std::string("{\"title\":\"\",\"rows\":[]}");
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    realm.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
}

void choose_menu_row(JsRealm &realm, const char *word)
{
    realm.show_card();
    for (const char *letter = word; *letter != '\0'; ++letter)
        realm.key_card(std::string(1, *letter).c_str());
    realm.key_card("Return");
}

void check_menu_spawn_feedback()
{
    const std::string source = menu_plugin();
    expect(!source.empty(), "menu plugin source is readable", __LINE__);
    if (source.empty())
        return;

    const SavedPair saved = save_path_root();
    const std::string dir = "/tmp/upquick-menu-spawn-" + std::to_string(::getpid());
    expect(system(("rm -rf " + dir + " && mkdir -p " + dir + "/bin").c_str()) == 0, "menu spawn directories",
           __LINE__);
    const std::string notify_log = dir + "/notify.log";
    expect(write_exec(dir + "/bin/notify-send",
                      "#!/bin/sh\nprintf '%s\\n' \"$@\" > \"" + notify_log + "\"\n"),
           "wrote a menu stub notify-send", __LINE__);
    setenv("PATH", (dir + "/bin").c_str(), 1);
    setenv("UP_ROOT", dir.c_str(), 1);

    ActionRunner missing;
    JsRealm missing_menu("menu", "menu");
    missing_menu.bind_actions(&missing, "/tmp");
    bind_menu_theme(missing_menu);
    expect(missing_menu.start(source, "main.js", {}) == JsStart::Ready, "menu loads for a missing command",
           __LINE__);
    expect(!missing_menu.begin_card().closed, "menu opens for a missing command", __LINE__);
    missing_menu.note_opened();
    choose_menu_row(missing_menu, "version");
    missing.wait_children();
    expect(read_text_file(notify_log).find("Could not run up-version") != std::string::npos,
           "the version row notifies when up-version cannot spawn", __LINE__);

    ::unlink(notify_log.c_str());
    ActionRunner shot;
    JsRealm shot_menu("menu", "menu");
    shot_menu.bind_actions(&shot, "/tmp");
    bind_menu_theme(shot_menu);
    expect(shot_menu.start(source, "main.js", {}) == JsStart::Ready, "menu loads for a missing screenshot",
           __LINE__);
    expect(!shot_menu.begin_card().closed, "menu opens for a missing screenshot", __LINE__);
    shot_menu.note_opened();
    choose_menu_row(shot_menu, "screenshot");
    shot.wait_children();
    expect(read_text_file(notify_log).find("Could not run screenshot.sh") != std::string::npos,
           "a missing screenshot command notifies", __LINE__);

    restore_path_root(saved);
    expect(system(("rm -rf " + dir).c_str()) == 0, "removed the menu spawn directory", __LINE__);
}

void check_listed_scan_fixes()
{
    ActionRunner sleeper;
    expect(sleeper.spawn_argv({"/bin/sleep", "4"}), "a leftover child starts", __LINE__);
    FILE *listed = popen("pgrep -n -f '/bin/sleep 4'", "r");
    int sleep_pid = 0;
    if (listed != nullptr) {
        if (std::fscanf(listed, "%d", &sleep_pid) != 1)
            sleep_pid = 0;
        pclose(listed);
    }
    expect(sleep_pid > 0, "the leftover child has a pid", __LINE__);
    sleeper.wait_children(150);
    expect(sleep_pid > 0 && kill(sleep_pid, 0) == 0, "wait_children leaves a still-running child", __LINE__);
    if (sleep_pid > 0)
        kill(sleep_pid, SIGKILL);

    const std::string notes_home = "/tmp/upquick-notes-home";
    expect(system(("rm -rf " + notes_home + " && mkdir -p " + notes_home + "/.local/state/up").c_str()) == 0,
           "notification home", __LINE__);
    const char *saved_state = std::getenv("XDG_STATE_HOME");
    const std::string previous_state = saved_state == nullptr ? std::string() : saved_state;
    const bool had_state = saved_state != nullptr;
    unsetenv("XDG_STATE_HOME");
    {
        std::string body;
        for (int i = 0; i < 10; ++i)
            body += "{\"time\":" + std::to_string(i) + ",\"app\":\"Up\",\"summary\":\"n" + std::to_string(i)
                + "\",\"body\":\"\"}\n";
        expect(write_text(notes_home + "/.local/state/up/notifications.jsonl", body), "wrote ten notices",
               __LINE__);
    }
    const std::string notes_json = notifications_state_json(notes_home);
    expect(notes_json.find("\"summary\":\"n9\"") != std::string::npos, "the newest notice is kept", __LINE__);
    expect(notes_json.find("\"summary\":\"n0\"") != std::string::npos, "older notices stay in the last forty",
           __LINE__);

    {
        std::ofstream big(notes_home + "/.local/state/up/notifications.jsonl", std::ios::trunc);
        const std::string pad(80, 'x');
        for (int i = 0; i < 16000; ++i)
            big << "{\"time\":1,\"app\":\"Up\",\"summary\":\"old" << pad << "\",\"body\":\"\"}\n";
        big << "{\"time\":2,\"app\":\"Up\",\"summary\":\"tail-keep\",\"body\":\"\"}\n";
    }
    const std::string tail_json = notifications_state_json(notes_home);
    expect(tail_json.find("tail-keep") != std::string::npos, "a log past 1 MiB still shows the newest notice",
           __LINE__);
    expect(append_notification(notes_home, "Up", "after-tail", ""), "append past 1 MiB succeeds", __LINE__);
    const std::string after_append = notifications_state_json(notes_home);
    expect(after_append.find("after-tail") != std::string::npos, "append keeps the new notice", __LINE__);
    expect(after_append.find("tail-keep") != std::string::npos, "append does not drop the previous newest notice",
           __LINE__);

    const ShellRequest theme = shell_request("set-theme", "TokyoNight", "/tmp", "/up", "");
    expect(theme.kind == RequestKind::Spawn && theme.argv.size() >= 3 && theme.argv[2] == "TokyoNight",
           "a theme name with capitals is accepted", __LINE__);
    const ShellRequest dotted = shell_request("set-theme", "rose.pine_1", "/tmp", "/up", "");
    expect(dotted.kind == RequestKind::Spawn, "a theme name with a dot and underscore is accepted", __LINE__);

    std::string long_plan;
    for (int i = 0; i < 12; ++i) {
        if (i != 0)
            long_plan += ' ';
        long_plan += "place OUTPUTNAME" + std::to_string(i) + "XX nw";
    }
    expect(long_plan.size() > 256, "the keep plan is longer than 256", __LINE__);
    const ShellRequest kept = shell_request("monitor-keep", long_plan, "/tmp", "/up", "");
    expect(kept.kind == RequestKind::Spawn && kept.argv.size() == 3 && kept.argv[2] == long_plan,
           "a keep plan longer than 256 is accepted", __LINE__);

    ActionRunner pick_actions;
    pick_actions.hook = ignore_spawn;
    JsRealm pick("menu", "menu");
    pick.bind_actions(&pick_actions, "/tmp");
    const char *pick_source = R"JS(
var name = "";
function choose() {
  try { var r = shell.request("pick-choose", "Wi-Fi: Home, 5GHz / -guest"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
)JS";
    expect(pick.start(pick_source, "main.js", {}) == JsStart::Ready, "pick script loads", __LINE__);
    expect(pick.call_hook("choose"), "pick hook", __LINE__);
    expect_str(pick.global_string("name"), "ok", "a pick row with slash, colon, comma, or leading dash can be chosen",
               __LINE__);

    const std::string monitors = plugin_source("monitors");
    ActionRunner rate_actions;
    rate_actions.hook = ignore_spawn;
    JsRealm rate("monitors", "monitors");
    rate.bind_actions(&rate_actions, "/tmp");
    bind_theme(rate,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"},"
               "{\"name\":\"HDMI-1\",\"primary\":false,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":1920,\"y\":0,\"scale\":\"1\",\"cell\":\"e\"}]}",
               "");
    expect(rate.start(monitors, "main.js", {}) == JsStart::Ready, "rate monitors card loads", __LINE__);
    expect(!rate.begin_card().closed, "rate monitors card opens", __LINE__);
    rate.note_opened();
    rate.show_card();
    rate.pointer_card("up", "left", 50, 235, 0);
    rate.pointer_card("up", "left", 120, 235, 0);
    rate.pointer_card("up", "left", 190, 235, 0);
    rate.pointer_card("up", "left", 270, 235, 0);
    rate.pointer_card("up", "left", 88, 123, 0);
    expect_str(rate.global_string("pending"), "true", "a place is staged before a rate-limited keep", __LINE__);
    rate.pointer_card("up", "left", 50, 305, 0);
    expect_str(rate.global_string("pending"), "true", "a rate-limited keep keeps the staged plan", __LINE__);
    expect_str(rate.global_string("shown"), "eDP-1 separate 2 w extend",
               "a rate-limited keep leaves the staged place", __LINE__);

    ActionRunner scale_actions;
    scale_actions.hook = ignore_spawn;
    JsRealm scale("monitors", "monitors");
    scale.bind_actions(&scale_actions, "/tmp");
    bind_theme(scale,
               "{\"outputs\":["
               "{\"name\":\"eDP-1\",\"primary\":true,\"mode\":\"1920x1080\",\"width\":1920,\"height\":1080,"
               "\"x\":0,\"y\":0,\"scale\":\"1\",\"cell\":\"c\"}]}",
               "");
    expect(scale.start(monitors, "main.js", {}) == JsStart::Ready, "scale monitors card loads", __LINE__);
    expect(!scale.begin_card().closed, "scale monitors card opens", __LINE__);
    scale.note_opened();
    scale.show_card();
    scale.pointer_card("up", "left", 50, 235, 0);
    scale.pointer_card("up", "left", 120, 235, 0);
    scale.pointer_card("up", "left", 190, 235, 0);
    scale.pointer_card("up", "left", 270, 235, 0);
    expect(scale.global_string("shown").find(" 2 ") != std::string::npos, "four scale clicks can succeed",
           __LINE__);
    scale.pointer_card("up", "left", 350, 235, 0);
    expect(scale.global_string("shown").find(" 2 ") != std::string::npos,
           "a rate-limited scale leaves the previous chip", __LINE__);

    const std::string notes_plugin = plugin_source("notifications");
    std::string note_items = "{\"items\":[";
    for (int i = 0; i < 10; ++i) {
        if (i != 0)
            note_items += ',';
        note_items += "{\"app\":\"Up\",\"summary\":\"note-" + std::to_string(i) + "\",\"body\":\"\"}";
    }
    note_items += "]}";
    JsRealm notes("notifications", "notifications");
    ActionRunner note_actions;
    note_actions.hook = ignore_spawn;
    notes.bind_actions(&note_actions, "/tmp");
    notes.bind_snapshot([&note_items](const std::string &name) {
        if (name == "notifications")
            return note_items;
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    notes.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(notes.start(notes_plugin, "main.js", {}) == JsStart::Ready, "notifications card loads", __LINE__);
    expect(!notes.begin_card().closed, "notifications card opens", __LINE__);
    notes.note_opened();
    notes.show_card();
    expect(notes.global_string("shown").find("note-9") != std::string::npos, "notifications show the newest item",
           __LINE__);
    expect(notes.global_string("shown").find("note-0") == std::string::npos,
           "notifications hide the oldest item once more than eight exist", __LINE__);
    for (int i = 0; i < 9; ++i)
        notes.pointer_card("wheel", nullptr, 40, 80, 120);
    expect(notes.global_string("shown").find("note-0") != std::string::npos,
           "scrolling notifications reaches the oldest item", __LINE__);
    const std::size_t note_actions_before = note_actions.recorded.size();
    notes.pointer_card("up", "left", 40, 50, 0);
    expect(note_actions.recorded.size() == note_actions_before, "a notice row still does nothing", __LINE__);
    note_items = "{\"items\":[{\"app\":\"Up\",\"summary\":\"fresh-note\",\"body\":\"\"}]}";
    notes.draw_card();
    expect(notes.global_string("shown").find("fresh-note") != std::string::npos,
           "an open notifications card reloads", __LINE__);

    const std::string ai_plugin = plugin_source("ai-usage");
    std::string ai_rows = "{\"rows\":[";
    const char *providers[] = {"alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel", "india"};
    for (int i = 0; i < 9; ++i) {
        if (i != 0)
            ai_rows += ',';
        const int tokens = i == 8 ? 9000 : 10 + i;
        ai_rows += "{\"provider\":\"" + std::string(providers[i]) + "\",\"tokens\":" + std::to_string(tokens) + "}";
    }
    ai_rows += "]}";
    JsRealm ai("ai-usage", "ai-usage");
    ActionRunner ai_actions;
    ai_actions.hook = ignore_spawn;
    ai.bind_actions(&ai_actions, "/tmp");
    ai.bind_snapshot([&ai_rows](const std::string &name) {
        if (name == "ai")
            return ai_rows;
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    ai.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(ai.start(ai_plugin, "main.js", {}) == JsStart::Ready, "ai card loads", __LINE__);
    expect(!ai.begin_card().closed, "ai card opens", __LINE__);
    ai.note_opened();
    ai.show_card();
    expect(ai.global_string("shown").find("india") != std::string::npos, "ai usage shows the highest token provider",
           __LINE__);
    expect(ai.global_string("shown").find("alpha") == std::string::npos,
           "ai usage hides a low token provider once more than eight exist", __LINE__);
    ai_rows = "{\"rows\":[{\"provider\":\"zulu\",\"tokens\":3}]}";
    ai.draw_card();
    expect(ai.global_string("shown").find("zulu") != std::string::npos, "an open ai card reloads", __LINE__);

    const std::string bluetooth = plugin_source("bluetooth");
    std::string many = "{\"available\":true,\"powered\":true,\"devices\":[";
    for (int i = 0; i < 12; ++i) {
        if (i != 0)
            many += ',';
        many += "{\"address\":\"AABBCCDDEE" + std::string(i < 10 ? "0" : "") + std::to_string(i)
            + "\",\"name\":\"Dev" + std::to_string(i) + "\",\"connected\":false}";
    }
    many += "]}";
    JsRealm bt("bluetooth", "bluetooth");
    ActionRunner bt_actions;
    bt_actions.hook = ignore_spawn;
    bt.bind_actions(&bt_actions, "/tmp");
    bind_theme(bt, "{\"outputs\":[]}", many);
    expect(bt.start(bluetooth, "main.js", {}) == JsStart::Ready, "wheel bluetooth card loads", __LINE__);
    expect(!bt.begin_card().closed, "wheel bluetooth card opens", __LINE__);
    bt.note_opened();
    bt.show_card();
    expect_str(bt.global_string("scroll"), "0", "bluetooth starts at the first row", __LINE__);
    bt.pointer_card("wheel", nullptr, 40, 80, -120);
    expect_str(bt.global_string("scroll"), "1", "the wheel scrolls bluetooth", __LINE__);

    std::vector<std::string> order = {"cpu", "memory", "filesystem", "network", "volume",
                                      "battery", "weather", "world-clock", "date", "disk"};
    JsRealm bar("bar-order", "bar-order");
    ActionRunner bar_actions;
    bar_actions.hook = ignore_spawn;
    bar.bind_actions(&bar_actions, "/tmp");
    bar.bind_snapshot([&order](const std::string &name) {
        if (name == "bar-order") {
            std::string json = "{\"order\":[";
            for (std::size_t i = 0; i < order.size(); ++i) {
                if (i != 0)
                    json += ',';
                json += "\"" + order[i] + "\"";
            }
            json += "]}";
            return json;
        }
        if (name == "theme")
            return std::string("{\"source\":\"theme\",\"seq\":1,\"available\":true,\"background\":\"#1e1e2e\","
                               "\"foreground\":\"#cdd6f4\",\"accent\":\"#89b4fa\",\"urgent\":\"#f38ba8\","
                               "\"fontSize\":13}");
        return std::string();
    });
    bar.bind_grant([](double width, double height, bool) {
        JsGrant grant;
        grant.width = static_cast<int>(width);
        grant.height = static_cast<int>(height);
        return grant;
    });
    expect(bar.start(plugin_source("bar-order"), "main.js", {}) == JsStart::Ready, "wheel bar-order card loads",
           __LINE__);
    expect(!bar.begin_card().closed, "wheel bar-order card opens", __LINE__);
    bar.note_opened();
    bar.show_card();
    expect_str(bar.global_string("scroll"), "0", "bar-order starts at the first row", __LINE__);
    bar.pointer_card("wheel", nullptr, 40, 80, -120);
    expect_str(bar.global_string("scroll"), "1", "the wheel scrolls bar-order", __LINE__);

    std::string app;
    std::string summary;
    std::string body;
    const std::string block = "method call sender=:1.1 -> dest=:1.2 serial=1 path=/org/freedesktop/Notifications; "
                              "interface=org.freedesktop.Notifications; member=Notify\n"
                              "   string \"App\"\n"
                              "   uint32 0\n"
                              "   string \"icon\"\n"
                              "   string \"Hello\\nWorld\"\n"
                              "   string \"Tab\\tHere\"\n";
    expect(parse_notify_block(block, &app, &summary, &body), "notify block parses", __LINE__);
    expect(summary == "Hello\nWorld", "notify summary unescapes a newline", __LINE__);
    expect(body == "Tab\tHere", "notify body unescapes a tab", __LINE__);

    const std::string slow = "/tmp/upquick-slow-capture.sh";
    expect(write_text(slow, "#!/bin/sh\nprintf partial\nsleep 2\nprintf done\n"), "wrote a slow capture script",
           __LINE__);
    chmod(slow.c_str(), 0755);
    const std::string captured = capture_stdout({slow});
    expect(captured == "partialdone", "capture_stdout waits for a command slower than one second", __LINE__);
    const std::string hang = "/tmp/upquick-hang-capture.sh";
    expect(write_text(hang, "#!/bin/sh\nprintf partial\nsleep 8\n"), "wrote a hanging capture script", __LINE__);
    chmod(hang.c_str(), 0755);
    const std::string hung = capture_stdout({hang});
    expect(hung.empty(), "a capture timeout is not treated as a partial success", __LINE__);

    const std::string slow_a = "/tmp/upquick-slow-capture-a.sh";
    const std::string slow_b = "/tmp/upquick-slow-capture-b.sh";
    expect(write_text(slow_a, "#!/bin/sh\nsleep 2\nprintf alpha\n"), "wrote the first parallel capture script",
           __LINE__);
    expect(write_text(slow_b, "#!/bin/sh\nsleep 2\nprintf beta\n"), "wrote the second parallel capture script",
           __LINE__);
    chmod(slow_a.c_str(), 0755);
    chmod(slow_b.c_str(), 0755);
    const auto parallel_start = std::chrono::steady_clock::now();
    const std::vector<std::string> both = capture_stdout_all({{slow_a}, {slow_b}});
    const auto parallel_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()
                                                                                  - parallel_start)
                                 .count();
    expect(both.size() == 2 && both[0] == "alpha" && both[1] == "beta",
           "parallel capture returns each command output", __LINE__);
    expect(parallel_ms < 3500, "parallel capture waits for the slower command, not both waits added together",
           __LINE__);

    const std::string power_dir = "/tmp/upquick-power-live";
    expect(system(("rm -rf " + power_dir + " && mkdir -p " + power_dir + "/bin " + power_dir + "/up").c_str()) == 0,
           "power live directory", __LINE__);
    expect(write_text(power_dir + "/bin/powerprofilesctl",
                      "#!/bin/sh\nif [ \"$1\" = get ]; then echo performance; exit 0; fi\n"
                      "if [ \"$1\" = set ]; then exit 1; fi\nexit 1\n"),
           "wrote a fake powerprofilesctl", __LINE__);
    chmod((power_dir + "/bin/powerprofilesctl").c_str(), 0755);
    expect(write_text(power_dir + "/up/power.json", "{\"profile\":\"balanced\",\"lid\":\"suspend\"}\n"),
           "wrote a stale power file", __LINE__);
    const char *saved_path = std::getenv("PATH");
    const std::string previous_path = saved_path == nullptr ? std::string() : saved_path;
    const char *saved_config = std::getenv("XDG_CONFIG_HOME");
    const std::string previous_config = saved_config == nullptr ? std::string() : saved_config;
    const bool had_config = saved_config != nullptr;
    setenv("PATH", (power_dir + "/bin:" + previous_path).c_str(), 1);
    setenv("XDG_CONFIG_HOME", power_dir.c_str(), 1);
    const std::string live = power_state_json(power_dir);
    expect(live.find("\"profile\":\"performance\"") != std::string::npos,
           "the power card reads the live profile", __LINE__);
    ActionRunner power_actions;
    JsRealm power("power", "power");
    power.bind_actions(&power_actions, power_dir);
    const char *power_source = R"JS(
var name = "";
function setp() {
  try { var r = shell.request("set-power-profile", "power-saver"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
)JS";
    expect(power.start(power_source, "main.js", {}) == JsStart::Ready, "power set script loads", __LINE__);
    expect(power.call_hook("setp"), "power set hook", __LINE__);
    expect(read_text_file(power_dir + "/up/power.json").find("power-saver") == std::string::npos,
           "a failed power set does not write the new profile", __LINE__);

    expect(write_text(power_dir + "/bin/up-apply-lid", "#!/bin/sh\nexit 1\n"), "wrote a failing lid helper",
           __LINE__);
    chmod((power_dir + "/bin/up-apply-lid").c_str(), 0755);
    JsRealm lid("power", "power");
    ActionRunner lid_actions;
    lid.bind_actions(&lid_actions, power_dir);
    const char *lid_source = R"JS(
var name = "";
function setlid() {
  try { var r = shell.request("set-lid", "lock"); name = r && r.ok ? "ok" : "fail"; }
  catch (e) { name = e && e.name ? e.name : "other"; }
}
)JS";
    expect(lid.start(lid_source, "main.js", {}) == JsStart::Ready, "lid script loads", __LINE__);
    expect(lid.call_hook("setlid"), "lid hook", __LINE__);
    expect(read_text_file(power_dir + "/up/power.json").find("\"lid\":\"lock\"") == std::string::npos,
           "a failed lid apply does not mark lock as current", __LINE__);
    expect(write_text(power_dir + "/bin/up-apply-lid", "#!/bin/sh\nexit 0\n"), "wrote a working lid helper",
           __LINE__);
    chmod((power_dir + "/bin/up-apply-lid").c_str(), 0755);
    JsRealm lid_ok("power", "power");
    ActionRunner lid_ok_actions;
    lid_ok.bind_actions(&lid_ok_actions, power_dir);
    expect(lid_ok.start(lid_source, "main.js", {}) == JsStart::Ready, "working lid script loads", __LINE__);
    expect(lid_ok.call_hook("setlid"), "working lid hook", __LINE__);
    expect_str(lid_ok.global_string("name"), "ok", "a successful lid apply is accepted", __LINE__);
    expect(read_text_file(power_dir + "/up/power.json").find("\"lid\":\"lock\"") != std::string::npos,
           "a successful lid apply stores the choice", __LINE__);

    setenv("PATH", previous_path.c_str(), 1);
    if (had_config)
        setenv("XDG_CONFIG_HOME", previous_config.c_str(), 1);
    else
        unsetenv("XDG_CONFIG_HOME");
    if (had_state)
        setenv("XDG_STATE_HOME", previous_state.c_str(), 1);
}

} // namespace

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    check_throwers_and_import();
    check_memory();
    check_interrupt_then_another_runtime();
    check_command_rate();
    check_ctx_size();
    check_volume_level_rate();
    check_volume_card();
    check_circle_stroke();
    check_world_clock_card();
    check_desktop_entries();
    check_shell_request();
    check_wallpaper_request();
    check_bluetooth_snapshot();
    check_hardware_requests();
    check_monitors_card();
    check_bluetooth_card();
    check_bluetooth_edges();
    check_monitors_keys();
    check_menu_bluetooth();
    check_menu_display_scale();
    check_screen_scale_and_counts();
    check_monitor_current_settings();
    check_display_scale_card();
    check_absent_card();
    check_menu_plugin();
    check_menu_pointer_and_wheel();
    check_bar_order_follows_move();
    check_monitors_refresh_and_cells();
    check_lock_fallback_and_rate();
    check_clipboard_card();
    check_clipboard_scroll();
    check_notification_lock();
    check_bluetooth_sample_choice();
    check_menu_list_cache();
    check_listed_scan_fixes();
    check_version_spawn_feedback();
    check_menu_spawn_feedback();
    check_background_over_plugin_cap();
    check_background_orientation();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: js_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: js_test ok\n");
    return 0;
}
