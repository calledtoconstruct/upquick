#include "data/actions.h"
#include "js/runtime.h"

#include <quickjs.h>

#include <cstdio>
#include <string>
#include <vector>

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

} // namespace

int main()
{
    check_throwers_and_import();
    check_memory();
    check_interrupt_then_another_runtime();
    check_command_rate();
    check_ctx_size();
    if (g_failures != 0) {
        std::fprintf(stderr, "upquick: js_test %d failed\n", g_failures);
        return 1;
    }
    std::printf("upquick: js_test ok\n");
    return 0;
}
