#include "js/runtime.h"

#include "data/requests.h"
#include "data/theme.h"

#include <quickjs.h>

#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int kDrawLimit = 2048;
constexpr int kClipLimit = 8;
constexpr int kTextLimit = 1024;
constexpr int kSubLimit = 64;
constexpr auto kHookBudget = std::chrono::milliseconds(100);
constexpr auto kCommandWindow = std::chrono::seconds(1);

const char *kSources[] = {
    "time", "battery", "cpu", "memory", "disk", "network", "volume", "i3", "theme", "weather", "zones",
    "apps", "themes", "fonts", "keys", "menu-page", "power", "lock", "screens", "bluetooth", "notifications", "clipboard", "ai",
    "bar-order", "pick",
};

enum class DrawOpKind {
    Fill,
    FillRect,
    StrokeRect,
    FillCircle,
    StrokeCircle,
    StrokeLine,
    FillText,
    MeasureText,
    DrawImage,
    Clip,
    Save,
    Restore,
};

struct DrawOp {
    DrawOpKind kind = DrawOpKind::Fill;
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;
    double x2 = 0;
    double y2 = 0;
    double size = 0;
    double line_width = 1;
    std::string color;
    std::string text;
    std::string font;
    std::string align;
    std::string baseline;
    std::string asset;
};

struct TextOpts {
    std::string font = "ui";
    double size = 0;
    bool size_set = false;
    std::string color;
    bool color_set = false;
    std::string align = "left";
    std::string baseline = "top";
};

bool known_source(const std::string &name)
{
    for (const char *source : kSources) {
        if (name == source)
            return true;
    }
    return false;
}

bool command_token(const std::string &id)
{
    if (id.empty() || id.size() > 64)
        return false;
    for (unsigned char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

bool hex_digit(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool color_ok(const std::string &color)
{
    if (color.size() != 7 && color.size() != 9)
        return false;
    if (color[0] != '#')
        return false;
    for (std::size_t i = 1; i < color.size(); ++i) {
        if (!hex_digit(static_cast<unsigned char>(color[i])))
            return false;
    }
    return true;
}

void clear_exception(JSContext *ctx)
{
    if (ctx == nullptr || !JS_HasException(ctx))
        return;
    JSValue exc = JS_GetException(ctx);
    JS_FreeValue(ctx, exc);
}

std::string exception_message(JSContext *ctx, JSValue exc)
{
    if (ctx == nullptr || JS_IsUndefined(exc) || JS_IsNull(exc) || JS_IsException(exc))
        return {};
    JSValue message = JS_UNDEFINED;
    if (JS_IsObject(exc))
        message = JS_GetPropertyStr(ctx, exc, "message");
    const JSValue shown = JS_IsUndefined(message) ? exc : message;
    const char *text = JS_ToCString(ctx, shown);
    std::string out = text == nullptr ? std::string() : std::string(text);
    if (text != nullptr)
        JS_FreeCString(ctx, text);
    if (!JS_IsUndefined(message))
        JS_FreeValue(ctx, message);
    if (out.size() > 200)
        out.resize(200);
    return out;
}

JSValue throw_named(JSContext *ctx, const char *name)
{
    JSValue error = JS_NewError(ctx);
    if (JS_IsException(error))
        return JS_EXCEPTION;
    JS_DefinePropertyValueStr(ctx, error, "name", JS_NewString(ctx, name), JS_PROP_C_W_E);
    JS_DefinePropertyValueStr(ctx, error, "message", JS_NewString(ctx, name), JS_PROP_C_W_E);
    return JS_Throw(ctx, error);
}

int string_length(JSContext *ctx, JSValueConst value, int *out)
{
    JSValue length = JS_GetPropertyStr(ctx, value, "length");
    if (JS_IsException(length))
        return -1;
    int32_t count = 0;
    const int rc = JS_ToInt32(ctx, &count, length);
    JS_FreeValue(ctx, length);
    if (rc < 0 || out == nullptr)
        return -1;
    *out = static_cast<int>(count);
    return 0;
}

bool define_value(JSContext *ctx, JSValueConst obj, const char *name, JSValue value, int flags)
{
    if (JS_DefinePropertyValueStr(ctx, obj, name, value, flags) < 0)
        return false;
    return true;
}

JSValue bare_object(JSContext *ctx)
{
    return JS_NewObject(ctx);
}

void freeze_value(JSContext *ctx, JSValueConst value, int depth)
{
    if (ctx == nullptr || depth > 16 || !JS_IsObject(value))
        return;
    if (JS_FreezeObject(ctx, value) < 0) {
        clear_exception(ctx);
        return;
    }
    JSPropertyEnum *tab = nullptr;
    uint32_t len = 0;
    if (JS_GetOwnPropertyNames(ctx, &tab, &len, value, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0) {
        clear_exception(ctx);
        return;
    }
    for (uint32_t i = 0; i < len; ++i) {
        JSValue child = JS_GetProperty(ctx, value, tab[i].atom);
        if (JS_IsException(child))
            clear_exception(ctx);
        else {
            freeze_value(ctx, child, depth + 1);
            JS_FreeValue(ctx, child);
        }
    }
    JS_FreePropertyEnum(ctx, tab, len);
}

} // namespace

struct JsRealm::State {
    struct Sub {
        bool live = false;
        int generation = 0;
        std::string source;
        JSValue fn = JS_UNDEFINED;
    };

    enum class Phase { Idle, Creating, Open, Closing };

    explicit State(JsRealm *owner_in)
        : owner(owner_in)
        , surface(JS_UNDEFINED)
    {
    }

    ~State()
    {
        release();
    }

    JsRealm *owner = nullptr;
    JSRuntime *rt = nullptr;
    JSContext *ctx = nullptr;
    bool alive = true;
    bool free_pending = false;
    bool interrupt_fired = false;
    bool deadline_armed = false;
    bool disable_notified = false;
    bool in_draw = false;
    bool close_deferred = false;
    bool closed_before_open = false;
    bool surface_up = false;
    bool hidden = false;
    bool have_grant = false;
    bool window_close_sent = false;
    bool draw_deferred = false;
    bool schedule_posted = false;
    int hook_depth = 0;
    int commands_this_hook = 0;
    std::string hook_label;
    int stack = 0;
    int grant_w = 48;
    int grant_h = 48;
    int settled_w = 0;
    int settled_h = 0;
    int next_ticket = 1;
    int inflight = 0;
    std::string disable_reason;
    std::string home;
    std::chrono::steady_clock::time_point deadline{};
    std::deque<std::chrono::steady_clock::time_point> command_stamps;
    Phase phase = Phase::Idle;
    JSValue surface = JS_UNDEFINED;
    std::vector<Sub> subs;
    std::vector<JsAsset> assets;
    std::vector<DrawOp> current;
    std::vector<DrawOp> good;
    ActionRunner *actions = nullptr;
    std::function<void(const std::string &)> internal_fn;
    std::function<void(const std::string &, const std::string &)> request_fn;
    std::function<std::string(const std::string &)> snapshot_fn;
    std::function<JsGrant(double, double, bool)> grant_fn;
    std::function<void()> close_fn;
    std::function<void()> schedule_fn;
    std::function<void(std::string *, std::string *, int *)> fonts_fn;
    std::function<void(QImage, bool, bool)> frame_fn;

    void release();
    void note_disabled();
    bool take(const char *hook);
    void perform_close();
    bool boot();
    bool seal();
    bool install_host();
    JsStart eval_plugin(const std::string &source, const std::string &filename);
    void call_surface(const char *hook, int argc, JSValueConst *argv, bool own_hook);
    void hide_card();
    void destroy_card();
    bool allow_command(const std::string &id) const;
    void note_command(bool stamp_window);
    JSValue parse_snapshot(const std::string &json);
    void measure(const TextOpts &opts, const QString &text, double *width, double *height) const;
    QFont text_font(const std::string &font_name, double size, bool size_set) const;
    QImage rasterize(int width, int height) const;
    void arm_draw();
};

JsRealm::State *state_of(JSContext *ctx)
{
    auto *realm = static_cast<JsRealm *>(JS_GetContextOpaque(ctx));
    if (realm == nullptr)
        return nullptr;
    return realm->state_;
}

namespace {

struct HookGuard {
    JsRealm::State *state = nullptr;
    bool entered = false;

    HookGuard(JsRealm::State *owner, const char *name)
        : state(owner)
    {
        if (state == nullptr || state->ctx == nullptr || !state->alive)
            return;
        if (state->hook_depth == 0) {
            state->commands_this_hook = 0;
            state->hook_label = name == nullptr ? std::string() : std::string(name);
            state->interrupt_fired = false;
            state->deadline = std::chrono::steady_clock::now() + kHookBudget;
            state->deadline_armed = true;
        }
        ++state->hook_depth;
        entered = true;
    }

    ~HookGuard()
    {
        if (!entered || state == nullptr)
            return;
        --state->hook_depth;
        if (state->hook_depth != 0)
            return;
        state->hook_label.clear();
        state->deadline_armed = false;
        const bool dead = state->owner == nullptr || !state->owner->alive();
        const bool need_close = state->close_deferred;
        if (need_close)
            state->close_deferred = false;
        if (dead)
            state->note_disabled();
        else if (need_close)
            state->perform_close();
        if (state->free_pending && state->hook_depth == 0)
            state->release();
    }
};

extern "C" int interrupt_cb(JSContext *, void *opaque)
{
    auto *state = static_cast<JsRealm::State *>(opaque);
    if (state == nullptr || !state->deadline_armed)
        return 0;
    if (std::chrono::steady_clock::now() >= state->deadline) {
        state->interrupt_fired = true;
        return 1;
    }
    return 0;
}

extern "C" JSModuleDef *module_loader(JSContext *ctx, const char *, void *)
{
    JS_ThrowTypeError(ctx, "import is not supported");
    return nullptr;
}

extern "C" JSValue js_eval_blocked(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    return JS_ThrowTypeError(ctx, "eval is not supported");
}

bool put_thrower(JSContext *ctx, JSValueConst obj, const char *name, JSValueConst thrower)
{
    if (!JS_IsObject(obj))
        return false;
    return define_value(ctx, obj, name, JS_DupValue(ctx, thrower), JS_PROP_THROW);
}

// quickjs-ng 0.18 adds Promise and AsyncDisposableStack as globals from
// JS_AddIntrinsicPromise. The plugin global does not keep them.
bool drop_global(JSContext *ctx, JSValueConst global, const char *name)
{
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL)
        return false;
    const int removed = JS_DeleteProperty(ctx, global, atom, JS_PROP_THROW);
    JS_FreeAtom(ctx, atom);
    if (removed <= 0)
        return false;
    JSValue left = JS_GetPropertyStr(ctx, global, name);
    if (JS_IsException(left))
        return false;
    const bool gone = JS_IsUndefined(left);
    JS_FreeValue(ctx, left);
    return gone;
}

bool replace_if_function(JSContext *ctx, JSValueConst obj, const char *name, JSValueConst thrower)
{
    JSValue current = JS_GetPropertyStr(ctx, obj, name);
    if (JS_IsException(current))
        return false;
    const bool is_fn = JS_IsFunction(ctx, current);
    JS_FreeValue(ctx, current);
    if (!is_fn)
        return true;
    return put_thrower(ctx, obj, name, thrower);
}

bool seal_constructor(JSContext *ctx, JSValueConst instance, JSValueConst base)
{
    JSValue ctor = JS_GetPropertyStr(ctx, instance, "constructor");
    if (JS_IsException(ctor) || !JS_IsObject(ctor)) {
        if (!JS_IsException(ctor))
            JS_FreeValue(ctx, ctor);
        return false;
    }
    JSValue proto = JS_GetPrototype(ctx, ctor);
    if (JS_IsException(proto)) {
        JS_FreeValue(ctx, ctor);
        return false;
    }
    if (JS_IsObject(proto)) {
        JSValue proto_ctor = JS_GetPropertyStr(ctx, proto, "constructor");
        if (JS_IsException(proto_ctor)) {
            JS_FreeValue(ctx, proto);
            JS_FreeValue(ctx, ctor);
            return false;
        }
        if (JS_IsObject(proto_ctor) && !JS_IsStrictEqual(ctx, proto_ctor, ctor)) {
            if (!put_thrower(ctx, proto, "constructor", base)) {
                JS_FreeValue(ctx, proto_ctor);
                JS_FreeValue(ctx, proto);
                JS_FreeValue(ctx, ctor);
                return false;
            }
        }
        JS_FreeValue(ctx, proto_ctor);
    }
    JS_FreeValue(ctx, proto);

    JSValue thrower = JS_NewCFunction(ctx, js_eval_blocked, "constructor", 1);
    if (JS_IsException(thrower)) {
        JS_FreeValue(ctx, ctor);
        return false;
    }
    bool ok = JS_SetPrototype(ctx, thrower, base) >= 0;
    JSValue inst_proto = JS_GetPropertyStr(ctx, ctor, "prototype");
    if (ok && (JS_IsException(inst_proto) || !JS_IsObject(inst_proto)))
        ok = false;
    if (ok)
        ok = put_thrower(ctx, inst_proto, "constructor", thrower);
    JSValue chain = JS_GetPrototype(ctx, instance);
    if (ok && JS_IsObject(chain) && !JS_IsStrictEqual(ctx, chain, inst_proto))
        ok = put_thrower(ctx, chain, "constructor", thrower);
    if (!JS_IsException(chain))
        JS_FreeValue(ctx, chain);
    if (ok)
        ok = JS_SetPrototype(ctx, ctor, base) >= 0;
    if (!JS_IsException(inst_proto))
        JS_FreeValue(ctx, inst_proto);
    JS_FreeValue(ctx, thrower);
    JS_FreeValue(ctx, ctor);
    return ok;
}

bool probe_constructor(JSContext *ctx, const char *source, JSValueConst base, bool required)
{
    JSValue value = JS_Eval(ctx, source, std::strlen(source), "<probe>",
                            JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT);
    if (JS_IsException(value)) {
        clear_exception(ctx);
        return !required;
    }
    if (!JS_IsObject(value)) {
        JS_FreeValue(ctx, value);
        return !required;
    }
    // quickjs-ng 0.17 evaluates `(async function*(){})` to an object whose
    // constructor is undefined. That probe is absence, not a failed seal.
    JSValue ctor = JS_GetPropertyStr(ctx, value, "constructor");
    if (!JS_IsObject(ctor)) {
        if (JS_IsException(ctor))
            clear_exception(ctx);
        else
            JS_FreeValue(ctx, ctor);
        JS_FreeValue(ctx, value);
        return !required;
    }
    JS_FreeValue(ctx, ctor);
    const bool ok = seal_constructor(ctx, value, base);
    JS_FreeValue(ctx, value);
    return ok;
}

extern "C" JSValue js_data_get(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive)
        return throw_named(ctx, "UnknownSource");
    if (argc < 1 || !JS_IsString(argv[0]))
        return throw_named(ctx, "UnknownSource");
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string name(text);
    JS_FreeCString(ctx, text);
    if (!known_source(name))
        return throw_named(ctx, "UnknownSource");
    std::string json;
    if (state->snapshot_fn)
        json = state->snapshot_fn(name);
    if (json.empty())
        return throw_named(ctx, "UnknownSource");
    return state->parse_snapshot(json);
}

extern "C" JSValue js_unsubscribe(JSContext *ctx, JSValueConst, int, JSValueConst *, int magic)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr)
        return JS_UNDEFINED;
    const int index = magic & 255;
    const int generation = magic >> 8;
    if (index < 0 || static_cast<std::size_t>(index) >= state->subs.size())
        return JS_UNDEFINED;
    JsRealm::State::Sub &sub = state->subs[static_cast<std::size_t>(index)];
    if (!sub.live || sub.generation != generation)
        return JS_UNDEFINED;
    sub.live = false;
    JS_FreeValue(ctx, sub.fn);
    sub.fn = JS_UNDEFINED;
    return JS_UNDEFINED;
}

extern "C" JSValue js_data_subscribe(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive)
        return throw_named(ctx, "UnknownSource");
    if (argc < 2 || !JS_IsString(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return JS_ThrowTypeError(ctx, "subscribe");
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string name(text);
    JS_FreeCString(ctx, text);
    if (!known_source(name))
        return throw_named(ctx, "UnknownSource");
    int index = -1;
    for (std::size_t i = 0; i < state->subs.size(); ++i) {
        if (!state->subs[i].live) {
            index = static_cast<int>(i);
            break;
        }
    }
    if (index < 0) {
        if (state->subs.size() >= static_cast<std::size_t>(kSubLimit))
            return JS_ThrowRangeError(ctx, "subscribe");
        index = static_cast<int>(state->subs.size());
        state->subs.emplace_back();
    }
    JsRealm::State::Sub &sub = state->subs[static_cast<std::size_t>(index)];
    if (sub.live)
        JS_FreeValue(ctx, sub.fn);
    sub.live = true;
    sub.source = name;
    sub.fn = JS_DupValue(ctx, argv[1]);
    ++sub.generation;
    if (sub.generation <= 0 || sub.generation > 0x7fffff)
        sub.generation = 1;
    const int magic = index + (sub.generation << 8);
    JSValue unsub = JS_NewCFunctionMagic(ctx, js_unsubscribe, "unsubscribe", 0, JS_CFUNC_generic_magic, magic);
    if (JS_IsException(unsub)) {
        sub.live = false;
        JS_FreeValue(ctx, sub.fn);
        sub.fn = JS_UNDEFINED;
        return JS_EXCEPTION;
    }
    return unsub;
}

bool read_opts(JSContext *ctx, int argc, JSValueConst *argv, int opts_index, TextOpts *opts)
{
    if (opts == nullptr)
        return false;
    if (argc <= opts_index || JS_IsUndefined(argv[opts_index]) || JS_IsNull(argv[opts_index]))
        return true;
    if (!JS_IsObject(argv[opts_index])) {
        JS_ThrowTypeError(ctx, "measureText");
        return false;
    }
    JSValue font = JS_GetPropertyStr(ctx, argv[opts_index], "font");
    if (JS_IsException(font))
        return false;
    if (!JS_IsUndefined(font) && !JS_IsNull(font)) {
        if (!JS_IsString(font)) {
            JS_FreeValue(ctx, font);
            JS_ThrowTypeError(ctx, "font");
            return false;
        }
        const char *text = JS_ToCString(ctx, font);
        JS_FreeValue(ctx, font);
        if (text == nullptr)
            return false;
        opts->font = text;
        JS_FreeCString(ctx, text);
        if (opts->font != "ui" && opts->font != "icon") {
            JS_ThrowTypeError(ctx, "font");
            return false;
        }
    } else {
        JS_FreeValue(ctx, font);
    }
    JSValue size = JS_GetPropertyStr(ctx, argv[opts_index], "size");
    if (JS_IsException(size))
        return false;
    if (!JS_IsUndefined(size) && !JS_IsNull(size)) {
        double number = 0;
        if (JS_ToFloat64(ctx, &number, size) < 0) {
            JS_FreeValue(ctx, size);
            return false;
        }
        JS_FreeValue(ctx, size);
        if (!std::isfinite(number) || number <= 0.0) {
            JS_ThrowRangeError(ctx, "size");
            return false;
        }
        opts->size = number;
        opts->size_set = true;
    } else {
        JS_FreeValue(ctx, size);
    }
    JSValue color = JS_GetPropertyStr(ctx, argv[opts_index], "color");
    if (JS_IsException(color))
        return false;
    if (!JS_IsUndefined(color) && !JS_IsNull(color)) {
        const char *text = JS_ToCString(ctx, color);
        JS_FreeValue(ctx, color);
        if (text == nullptr)
            return false;
        opts->color = text;
        JS_FreeCString(ctx, text);
        opts->color_set = true;
        if (!color_ok(opts->color)) {
            JS_ThrowRangeError(ctx, "color");
            return false;
        }
    } else {
        JS_FreeValue(ctx, color);
    }
    JSValue align = JS_GetPropertyStr(ctx, argv[opts_index], "align");
    if (JS_IsException(align))
        return false;
    if (!JS_IsUndefined(align) && !JS_IsNull(align)) {
        const char *text = JS_ToCString(ctx, align);
        JS_FreeValue(ctx, align);
        if (text == nullptr)
            return false;
        opts->align = text;
        JS_FreeCString(ctx, text);
        if (opts->align != "left" && opts->align != "center" && opts->align != "right") {
            JS_ThrowTypeError(ctx, "align");
            return false;
        }
    } else {
        JS_FreeValue(ctx, align);
    }
    JSValue baseline = JS_GetPropertyStr(ctx, argv[opts_index], "baseline");
    if (JS_IsException(baseline))
        return false;
    if (!JS_IsUndefined(baseline) && !JS_IsNull(baseline)) {
        const char *text = JS_ToCString(ctx, baseline);
        JS_FreeValue(ctx, baseline);
        if (text == nullptr)
            return false;
        opts->baseline = text;
        JS_FreeCString(ctx, text);
        if (opts->baseline != "top" && opts->baseline != "middle" && opts->baseline != "bottom") {
            JS_ThrowTypeError(ctx, "baseline");
            return false;
        }
    } else {
        JS_FreeValue(ctx, baseline);
    }
    return true;
}

bool read_text(JSContext *ctx, JSValueConst value, std::string *out)
{
    if (!JS_IsString(value) || out == nullptr) {
        JS_ThrowTypeError(ctx, "text");
        return false;
    }
    int length = 0;
    if (string_length(ctx, value, &length) < 0)
        return false;
    if (length > kTextLimit) {
        JS_ThrowRangeError(ctx, "text");
        return false;
    }
    const char *text = JS_ToCString(ctx, value);
    if (text == nullptr)
        return false;
    *out = text;
    JS_FreeCString(ctx, text);
    return true;
}

JSValue text_metrics(JSContext *ctx, double width, double height)
{
    JSValue obj = bare_object(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (!define_value(ctx, obj, "width", JS_NewFloat64(ctx, width), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "height", JS_NewFloat64(ctx, height), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

extern "C" JSValue js_shell_measure(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive)
        return JS_ThrowTypeError(ctx, "measureText");
    if (argc < 1) {
        JS_ThrowTypeError(ctx, "measureText");
        return JS_EXCEPTION;
    }
    std::string text;
    if (!read_text(ctx, argv[0], &text))
        return JS_EXCEPTION;
    TextOpts opts;
    if (!read_opts(ctx, argc, argv, 1, &opts))
        return JS_EXCEPTION;
    double width = 0;
    double height = 0;
    state->measure(opts, QString::fromStdString(text), &width, &height);
    return text_metrics(ctx, width, height);
}

extern "C" JSValue js_shell_invoke(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive)
        return throw_named(ctx, "UnknownCommand");
    if (argc > 1)
        return throw_named(ctx, "CommandArgs");
    if (argc < 1 || !JS_IsString(argv[0]))
        return throw_named(ctx, "UnknownCommand");
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string id(text);
    JS_FreeCString(ctx, text);
    if (!command_token(id) || state->actions == nullptr)
        return throw_named(ctx, "UnknownCommand");
    const CommandKind kind = state->actions->classify(id, state->home);
    if (kind == CommandKind::Unknown)
        return throw_named(ctx, "UnknownCommand");
    if (kind == CommandKind::Unbound)
        return throw_named(ctx, "CommandUnbound");
    if (!state->allow_command(id))
        return throw_named(ctx, "CommandRate");
    bool ok = false;
    // A pointer drag may set the level on every move. That still uses the one
    // command allowed in this hook, and it does not fill the 4-per-second window.
    const bool pointer_level = state->hook_label == "onPointer" && volume_level_id(id, nullptr);
    if (kind == CommandKind::Internal) {
        if (state->internal_fn) {
            state->note_command(!pointer_level);
            state->internal_fn(id);
            ok = true;
        }
    } else if (kind == CommandKind::Spawn) {
        state->note_command(true);
        ok = state->actions->run(id, state->home);
    }
    JSValue obj = bare_object(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (!define_value(ctx, obj, "ok", JS_NewBool(ctx, ok), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

extern "C" JSValue js_shell_request(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive)
        return throw_named(ctx, "UnknownCommand");
    if (argc > 2)
        return throw_named(ctx, "CommandArgs");
    if (argc < 1 || !JS_IsString(argv[0]))
        return throw_named(ctx, "UnknownCommand");
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string action(text);
    JS_FreeCString(ctx, text);
    if (!command_token(action) || state->actions == nullptr)
        return throw_named(ctx, "UnknownCommand");
    std::string detail;
    if (argc >= 2 && !JS_IsUndefined(argv[1]) && !JS_IsNull(argv[1])) {
        if (!JS_IsString(argv[1]))
            return throw_named(ctx, "CommandArgs");
        const char *extra = JS_ToCString(ctx, argv[1]);
        if (extra == nullptr)
            return JS_EXCEPTION;
        detail.assign(extra);
        JS_FreeCString(ctx, extra);
        if (!request_payload_ok(action, detail))
            return throw_named(ctx, "CommandArgs");
    }
    const char *root_env = std::getenv("UP_ROOT");
    const char *data_env = std::getenv("XDG_DATA_DIRS");
    const ShellRequest request = shell_request(
        action, detail, state->home, root_env == nullptr ? std::string() : std::string(root_env),
        data_env == nullptr ? std::string() : std::string(data_env));
    if (request.kind == RequestKind::Unknown)
        return throw_named(ctx, "UnknownCommand");
    if (request.kind == RequestKind::Unbound)
        return throw_named(ctx, "CommandUnbound");
    if (!state->allow_command(action))
        return throw_named(ctx, "CommandRate");
    if (!commit_shell_write(action, detail, state->home))
        return throw_named(ctx, "CommandUnbound");
    state->note_command(true);
    bool ok = state->actions->request(request);
    std::string version_text;
    // posix_spawnp fails when up-version is not installed. The version file is
    // the installed release, and reading it keeps the no-shell spawn path.
    if (!ok && action == "version") {
        version_text = installed_up_version(root_env == nullptr ? std::string() : std::string(root_env));
        if (!version_text.empty())
            ok = true;
    }
    if (ok && state->request_fn)
        state->request_fn(action, detail);
    JSValue obj = bare_object(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    if (!define_value(ctx, obj, "ok", JS_NewBool(ctx, ok), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    if (!version_text.empty()
        && !define_value(ctx, obj, "text", JS_NewStringLen(ctx, version_text.c_str(), version_text.size()),
                         JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

bool surface_closed(const JsRealm::State *state)
{
    return state == nullptr || !state->surface_up || state->hidden
        || state->phase == JsRealm::State::Phase::Closing || state->phase == JsRealm::State::Phase::Idle
        || !state->alive;
}

bool numbers(JSContext *ctx, int argc, JSValueConst *argv, int count, double *out)
{
    if (argc < count || out == nullptr) {
        JS_ThrowTypeError(ctx, "draw");
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (JS_ToFloat64(ctx, &out[i], argv[i]) < 0)
            return false;
        if (!std::isfinite(out[i])) {
            JS_ThrowRangeError(ctx, "draw");
            return false;
        }
    }
    return true;
}

bool require_draw(JSContext *ctx, const JsRealm::State *state)
{
    if (state == nullptr || !state->in_draw) {
        JS_ThrowTypeError(ctx, "draw");
        return false;
    }
    return true;
}

bool push_draw(JSContext *ctx, JsRealm::State *state, const DrawOp &op, bool pushes_stack, bool pops_stack)
{
    if (state == nullptr || !state->in_draw) {
        JS_ThrowTypeError(ctx, "draw");
        return false;
    }
    if (static_cast<int>(state->current.size()) >= kDrawLimit) {
        throw_named(ctx, "DrawLimit");
        return false;
    }
    if (pushes_stack && state->stack >= kClipLimit) {
        throw_named(ctx, "ClipOverflow");
        return false;
    }
    if (pops_stack && state->stack <= 0)
        return true;
    state->current.push_back(op);
    if (pushes_stack)
        ++state->stack;
    if (pops_stack)
        --state->stack;
    return true;
}

extern "C" JSValue js_ctx_fill(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    if (argc < 1 || !JS_IsString(argv[0])) {
        JS_ThrowTypeError(ctx, "fill");
        return JS_EXCEPTION;
    }
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string color(text);
    JS_FreeCString(ctx, text);
    if (!color_ok(color))
        return JS_ThrowRangeError(ctx, "color");
    DrawOp op;
    op.kind = DrawOpKind::Fill;
    op.color = color;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_fill_rect(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double box[4];
    if (!numbers(ctx, argc, argv, 4, box))
        return JS_EXCEPTION;
    if (argc < 5 || !JS_IsString(argv[4])) {
        JS_ThrowTypeError(ctx, "fillRect");
        return JS_EXCEPTION;
    }
    const char *text = JS_ToCString(ctx, argv[4]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string color(text);
    JS_FreeCString(ctx, text);
    if (!color_ok(color))
        return JS_ThrowRangeError(ctx, "color");
    DrawOp op;
    op.kind = DrawOpKind::FillRect;
    op.x = box[0];
    op.y = box[1];
    op.w = box[2];
    op.h = box[3];
    op.color = color;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_stroke_rect(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double box[4];
    if (!numbers(ctx, argc, argv, 4, box))
        return JS_EXCEPTION;
    if (argc < 5 || !JS_IsString(argv[4])) {
        JS_ThrowTypeError(ctx, "strokeRect");
        return JS_EXCEPTION;
    }
    const char *text = JS_ToCString(ctx, argv[4]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string color(text);
    JS_FreeCString(ctx, text);
    if (!color_ok(color))
        return JS_ThrowRangeError(ctx, "color");
    double line = 1;
    if (argc >= 6 && !JS_IsUndefined(argv[5])) {
        if (JS_ToFloat64(ctx, &line, argv[5]) < 0)
            return JS_EXCEPTION;
        if (!std::isfinite(line) || line <= 0.0)
            return JS_ThrowRangeError(ctx, "lineWidth");
    }
    DrawOp op;
    op.kind = DrawOpKind::StrokeRect;
    op.x = box[0];
    op.y = box[1];
    op.w = box[2];
    op.h = box[3];
    op.color = color;
    op.line_width = line;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

bool read_color_arg(JSContext *ctx, int argc, JSValueConst *argv, int index, const char *what, std::string *color)
{
    if (color == nullptr || argc <= index || !JS_IsString(argv[index])) {
        JS_ThrowTypeError(ctx, "%s", what);
        return false;
    }
    const char *text = JS_ToCString(ctx, argv[index]);
    if (text == nullptr)
        return false;
    *color = text;
    JS_FreeCString(ctx, text);
    if (!color_ok(*color)) {
        JS_ThrowRangeError(ctx, "color");
        return false;
    }
    return true;
}

bool read_line_width(JSContext *ctx, int argc, JSValueConst *argv, int index, double *line)
{
    if (line == nullptr)
        return false;
    *line = 1;
    if (argc <= index || JS_IsUndefined(argv[index]))
        return true;
    if (JS_ToFloat64(ctx, line, argv[index]) < 0)
        return false;
    if (!std::isfinite(*line) || *line <= 0.0) {
        JS_ThrowRangeError(ctx, "lineWidth");
        return false;
    }
    return true;
}

extern "C" JSValue js_ctx_fill_circle(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double at[3];
    if (!numbers(ctx, argc, argv, 3, at))
        return JS_EXCEPTION;
    if (!(at[2] > 0.0))
        return JS_ThrowRangeError(ctx, "radius");
    std::string color;
    if (!read_color_arg(ctx, argc, argv, 3, "fillCircle", &color))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::FillCircle;
    op.x = at[0];
    op.y = at[1];
    op.w = at[2];
    op.color = color;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_stroke_circle(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double at[3];
    if (!numbers(ctx, argc, argv, 3, at))
        return JS_EXCEPTION;
    if (!(at[2] > 0.0))
        return JS_ThrowRangeError(ctx, "radius");
    std::string color;
    if (!read_color_arg(ctx, argc, argv, 3, "strokeCircle", &color))
        return JS_EXCEPTION;
    double line = 1;
    if (!read_line_width(ctx, argc, argv, 4, &line))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::StrokeCircle;
    op.x = at[0];
    op.y = at[1];
    op.w = at[2];
    op.color = color;
    op.line_width = line;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_stroke_line(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double at[4];
    if (!numbers(ctx, argc, argv, 4, at))
        return JS_EXCEPTION;
    std::string color;
    if (!read_color_arg(ctx, argc, argv, 4, "strokeLine", &color))
        return JS_EXCEPTION;
    double line = 1;
    if (!read_line_width(ctx, argc, argv, 5, &line))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::StrokeLine;
    op.x = at[0];
    op.y = at[1];
    op.x2 = at[2];
    op.y2 = at[3];
    op.color = color;
    op.line_width = line;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_fill_text(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    std::string text;
    if (argc < 3 || !read_text(ctx, argv[0], &text))
        return JS_EXCEPTION;
    double at[2];
    if (JS_ToFloat64(ctx, &at[0], argv[1]) < 0 || JS_ToFloat64(ctx, &at[1], argv[2]) < 0)
        return JS_EXCEPTION;
    if (!std::isfinite(at[0]) || !std::isfinite(at[1]))
        return JS_ThrowRangeError(ctx, "draw");
    TextOpts opts;
    if (!read_opts(ctx, argc, argv, 3, &opts))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::FillText;
    op.text = text;
    op.x = at[0];
    op.y = at[1];
    op.font = opts.font;
    op.size = opts.size_set ? opts.size : 0;
    op.color = opts.color;
    op.align = opts.align;
    op.baseline = opts.baseline;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_measure(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    std::string text;
    if (argc < 1 || !read_text(ctx, argv[0], &text))
        return JS_EXCEPTION;
    TextOpts opts;
    if (!read_opts(ctx, argc, argv, 1, &opts))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::MeasureText;
    op.text = text;
    op.font = opts.font;
    op.size = opts.size_set ? opts.size : 0;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    double width = 0;
    double height = 0;
    if (state != nullptr)
        state->measure(opts, QString::fromStdString(text), &width, &height);
    return text_metrics(ctx, width, height);
}

extern "C" JSValue js_ctx_image(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    if (argc < 3 || !JS_IsString(argv[0])) {
        JS_ThrowTypeError(ctx, "drawImage");
        return JS_EXCEPTION;
    }
    const char *text = JS_ToCString(ctx, argv[0]);
    if (text == nullptr)
        return JS_EXCEPTION;
    const std::string name(text);
    JS_FreeCString(ctx, text);
    const JsAsset *asset = nullptr;
    for (const JsAsset &candidate : state->assets) {
        if (candidate.name == name) {
            asset = &candidate;
            break;
        }
    }
    if (asset == nullptr)
        return throw_named(ctx, "AssetUnknown");
    double at[2];
    if (JS_ToFloat64(ctx, &at[0], argv[1]) < 0 || JS_ToFloat64(ctx, &at[1], argv[2]) < 0)
        return JS_EXCEPTION;
    double w = asset->width;
    double h = asset->height;
    if (argc >= 5 && !JS_IsUndefined(argv[3]) && !JS_IsUndefined(argv[4])) {
        if (JS_ToFloat64(ctx, &w, argv[3]) < 0 || JS_ToFloat64(ctx, &h, argv[4]) < 0)
            return JS_EXCEPTION;
    } else if (argc >= 4 && !JS_IsUndefined(argv[3])) {
        JS_ThrowTypeError(ctx, "drawImage");
        return JS_EXCEPTION;
    }
    if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(w) || !std::isfinite(h))
        return JS_ThrowRangeError(ctx, "draw");
    DrawOp op;
    op.kind = DrawOpKind::DrawImage;
    op.asset = name;
    op.x = at[0];
    op.y = at[1];
    op.w = w;
    op.h = h;
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_clip(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    double box[4];
    if (!numbers(ctx, argc, argv, 4, box))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::Clip;
    op.x = box[0];
    op.y = box[1];
    op.w = box[2];
    op.h = box[3];
    // clip tightens the current region. save and restore own the stack.
    if (!push_draw(ctx, state, op, false, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_save(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    JsRealm::State *state = state_of(ctx);
    if (!require_draw(ctx, state))
        return JS_EXCEPTION;
    DrawOp op;
    op.kind = DrawOpKind::Save;
    if (!push_draw(ctx, state, op, true, false))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

extern "C" JSValue js_ctx_restore(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->in_draw) {
        JS_ThrowTypeError(ctx, "draw");
        return JS_EXCEPTION;
    }
    if (state->stack <= 0)
        return JS_UNDEFINED;
    DrawOp op;
    op.kind = DrawOpKind::Restore;
    if (!push_draw(ctx, state, op, false, true))
        return JS_EXCEPTION;
    return JS_UNDEFINED;
}

JSValue make_ctx(JSContext *ctx, int width, int height)
{
    JSValue obj = bare_object(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    struct Binding {
        const char *name;
        JSCFunction *fn;
        int length;
    };
    const Binding bindings[] = {
        {"fill", js_ctx_fill, 1},
        {"fillRect", js_ctx_fill_rect, 5},
        {"strokeRect", js_ctx_stroke_rect, 5},
        {"fillCircle", js_ctx_fill_circle, 4},
        {"strokeCircle", js_ctx_stroke_circle, 4},
        {"strokeLine", js_ctx_stroke_line, 5},
        {"fillText", js_ctx_fill_text, 3},
        {"measureText", js_ctx_measure, 1},
        {"drawImage", js_ctx_image, 3},
        {"clip", js_ctx_clip, 4},
        {"save", js_ctx_save, 0},
        {"restore", js_ctx_restore, 0},
    };
    for (const Binding &binding : bindings) {
        JSValue fn = JS_NewCFunction(ctx, binding.fn, binding.name, binding.length);
        if (JS_IsException(fn)) {
            JS_FreeValue(ctx, obj);
            return JS_EXCEPTION;
        }
        if (!define_value(ctx, obj, binding.name, fn, JS_PROP_THROW)) {
            JS_FreeValue(ctx, obj);
            return JS_EXCEPTION;
        }
    }
    if (!define_value(ctx, obj, "width", JS_NewInt32(ctx, width), JS_PROP_THROW)
        || !define_value(ctx, obj, "height", JS_NewInt32(ctx, height), JS_PROP_THROW)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    if (JS_PreventExtensions(ctx, obj) < 0) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

void emit_resize(JsRealm::State *state, const char *phase, int ticket, int width, int height)
{
    if (state == nullptr || state->ctx == nullptr || JS_IsUndefined(state->surface))
        return;
    JSValue event = bare_object(state->ctx);
    if (JS_IsException(event)) {
        clear_exception(state->ctx);
        return;
    }
    define_value(state->ctx, event, "phase", JS_NewString(state->ctx, phase), JS_PROP_C_W_E);
    define_value(state->ctx, event, "ticket", JS_NewInt32(state->ctx, ticket), JS_PROP_C_W_E);
    define_value(state->ctx, event, "width", JS_NewInt32(state->ctx, width), JS_PROP_C_W_E);
    define_value(state->ctx, event, "height", JS_NewInt32(state->ctx, height), JS_PROP_C_W_E);
    JSValue args[1] = {event};
    const bool own_hook = state->hook_depth == 0;
    state->call_surface("onResize", 1, args, own_hook);
    if (state->ctx != nullptr)
        JS_FreeValue(state->ctx, event);
}

extern "C" JSValue js_request_size(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || state->close_deferred || surface_closed(state)
        || state->phase == JsRealm::State::Phase::Idle)
        return throw_named(ctx, "SurfaceClosed");
    if (state->phase != JsRealm::State::Phase::Creating && state->phase != JsRealm::State::Phase::Open)
        return throw_named(ctx, "SurfaceClosed");
    if (argc < 1 || !JS_IsObject(argv[0])) {
        JS_ThrowTypeError(ctx, "requestSize");
        return JS_EXCEPTION;
    }
    JSValue width_v = JS_GetPropertyStr(ctx, argv[0], "width");
    JSValue height_v = JS_GetPropertyStr(ctx, argv[0], "height");
    if (JS_IsException(width_v) || JS_IsException(height_v)) {
        if (!JS_IsException(width_v))
            JS_FreeValue(ctx, width_v);
        if (!JS_IsException(height_v))
            JS_FreeValue(ctx, height_v);
        return JS_EXCEPTION;
    }
    double width = 0;
    double height = 0;
    const int width_rc = JS_ToFloat64(ctx, &width, width_v);
    const int height_rc = JS_ToFloat64(ctx, &height, height_v);
    JS_FreeValue(ctx, width_v);
    JS_FreeValue(ctx, height_v);
    if (width_rc < 0 || height_rc < 0)
        return JS_EXCEPTION;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 0.0 || height < 0.0)
        return JS_ThrowRangeError(ctx, "requestSize");
    JsGrant grant;
    const bool live = state->phase == JsRealm::State::Phase::Open;
    if (state->grant_fn)
        grant = state->grant_fn(width, height, live);
    else
        grant.closed = true;
    if (grant.range)
        return JS_ThrowRangeError(ctx, "requestSize");
    if (grant.closed)
        return throw_named(ctx, "SurfaceClosed");
    const int previous = state->inflight;
    const int previous_w = state->grant_w;
    const int previous_h = state->grant_h;
    state->inflight = state->next_ticket++;
    state->grant_w = grant.width;
    state->grant_h = grant.height;
    state->have_grant = true;
    if (previous != 0)
        emit_resize(state, "superseded", previous, previous_w, previous_h);
    if (!state->alive)
        return JS_ThrowTypeError(ctx, "disabled");
    JSValue obj = bare_object(ctx);
    if (JS_IsException(obj))
        return JS_EXCEPTION;
    const int scale = grant.scale > 0 ? grant.scale : 1;
    if (!define_value(ctx, obj, "ticket", JS_NewInt32(ctx, state->inflight), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "width", JS_NewInt32(ctx, grant.width), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "height", JS_NewInt32(ctx, grant.height), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "clamped", JS_NewBool(ctx, grant.clamped), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "scale", JS_NewInt32(ctx, scale), JS_PROP_C_W_E)
        || !define_value(ctx, obj, "phase", JS_NewString(ctx, "granted"), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, obj);
        return JS_EXCEPTION;
    }
    return obj;
}

extern "C" JSValue js_surface_close(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->surface_up || state->hidden || !state->alive)
        return JS_UNDEFINED;
    state->close_deferred = true;
    return JS_UNDEFINED;
}

extern "C" JSValue js_surface_invalidate(JSContext *ctx, JSValueConst, int, JSValueConst *)
{
    JsRealm::State *state = state_of(ctx);
    if (state == nullptr || !state->alive || state->hidden || state->phase != JsRealm::State::Phase::Open)
        return JS_UNDEFINED;
    state->arm_draw();
    return JS_UNDEFINED;
}

bool bind_fn(JSContext *ctx, JSValueConst obj, const char *name, JSCFunction *fn, int length)
{
    JSValue func = JS_NewCFunction(ctx, fn, name, length);
    if (JS_IsException(func))
        return false;
    if (!define_value(ctx, obj, name, func, JS_PROP_THROW))
        return false;
    return true;
}

} // namespace

void JsRealm::State::release()
{
    deadline_armed = false;
    JSContext *context = ctx;
    JSRuntime *runtime = rt;
    if (runtime != nullptr)
        JS_SetInterruptHandler(runtime, nullptr, nullptr);
    ctx = nullptr;
    if (context != nullptr) {
        for (Sub &sub : subs) {
            if (!JS_IsUndefined(sub.fn))
                JS_FreeValue(context, sub.fn);
            sub.fn = JS_UNDEFINED;
            sub.live = false;
        }
        if (!JS_IsUndefined(surface))
            JS_FreeValue(context, surface);
        surface = JS_UNDEFINED;
        clear_exception(context);
        JS_FreeContext(context);
    }
    rt = nullptr;
    if (runtime != nullptr)
        JS_FreeRuntime(runtime);
    surface_up = false;
}

void JsRealm::State::note_disabled()
{
    if (disable_notified)
        return;
    disable_notified = true;
    if (close_fn)
        close_fn();
}

bool JsRealm::State::take(const char *hook)
{
    JSValue exc = JS_UNDEFINED;
    if (ctx != nullptr && JS_HasException(ctx))
        exc = JS_GetException(ctx);
    const bool uncatchable = !JS_IsUndefined(exc) && !JS_IsException(exc) && JS_IsUncatchableError(exc);
    const std::string message = exception_message(ctx, exc);
    if (!JS_IsUndefined(exc) && !JS_IsException(exc))
        JS_FreeValue(ctx, exc);
    if (!in_draw || (hook != nullptr && std::strcmp(hook, "onDraw") == 0))
        current.clear();
    std::string reason;
    if (interrupt_fired)
        reason = "interrupt";
    else if (message.find("stack overflow") != std::string::npos)
        reason = "stack";
    else if (message.find("interrupted") != std::string::npos)
        reason = "interrupt";
    else if (uncatchable || message.find("out of memory") != std::string::npos)
        reason = "memory";
    if (!reason.empty()) {
        alive = false;
        disable_reason = reason;
        free_pending = true;
        std::fprintf(stderr, "upquick: %s disabled: %s\n", owner == nullptr ? "" : owner->id().c_str(),
                     reason.c_str());
        return true;
    }
    std::fprintf(stderr, "upquick: %s %s: %s\n", owner == nullptr ? "" : owner->id().c_str(),
                 hook == nullptr ? "hook" : hook, message.c_str());
    return false;
}

void JsRealm::State::perform_close()
{
    const bool creating = phase == Phase::Creating;
    if (creating)
        closed_before_open = true;
    hide_card();
    if (creating || phase == Phase::Idle)
        return;
    if (!window_close_sent && close_fn) {
        window_close_sent = true;
        close_fn();
    }
}

bool JsRealm::State::allow_command(const std::string &id) const
{
    if (commands_this_hook >= 1)
        return false;
    if (hook_label == "onPointer" && volume_level_id(id, nullptr))
        return true;
    const auto now = std::chrono::steady_clock::now();
    int fresh = 0;
    for (const auto stamp : command_stamps) {
        if (now - stamp < kCommandWindow)
            ++fresh;
    }
    return fresh < 4;
}

void JsRealm::State::note_command(bool stamp_window)
{
    ++commands_this_hook;
    if (!stamp_window)
        return;
    const auto now = std::chrono::steady_clock::now();
    command_stamps.push_back(now);
    while (!command_stamps.empty() && now - command_stamps.front() >= kCommandWindow)
        command_stamps.pop_front();
}

JSValue JsRealm::State::parse_snapshot(const std::string &json)
{
    if (ctx == nullptr)
        return JS_EXCEPTION;
    JSValue value = JS_ParseJSON(ctx, json.c_str(), json.size(), "<snapshot>");
    if (JS_IsException(value))
        return JS_EXCEPTION;
    freeze_value(ctx, value, 0);
    return value;
}

namespace {

QColor decoded_color(const std::string &color)
{
    if (!color_ok(color))
        return {};
    auto byte_at = [](const std::string &text, int offset) -> int {
        auto nibble = [](unsigned char c) -> int {
            if (c >= '0' && c <= '9')
                return c - '0';
            if (c >= 'a' && c <= 'f')
                return c - 'a' + 10;
            if (c >= 'A' && c <= 'F')
                return c - 'A' + 10;
            return -1;
        };
        const int hi = nibble(static_cast<unsigned char>(text[static_cast<std::size_t>(offset)]));
        const int lo = nibble(static_cast<unsigned char>(text[static_cast<std::size_t>(offset + 1)]));
        if (hi < 0 || lo < 0)
            return -1;
        return hi * 16 + lo;
    };
    const int red = byte_at(color, 1);
    const int green = byte_at(color, 3);
    const int blue = byte_at(color, 5);
    const int alpha = color.size() == 9 ? byte_at(color, 7) : 255;
    if (red < 0 || green < 0 || blue < 0 || alpha < 0)
        return {};
    return QColor(red, green, blue, alpha);
}

QImage image_from_asset(const JsAsset &asset)
{
    if (asset.width <= 0 || asset.height <= 0)
        return {};
    if (static_cast<std::size_t>(asset.width) > asset.rgba.size() / 4)
        return {};
    const std::size_t stride = static_cast<std::size_t>(asset.width) * 4;
    if (stride == 0 || asset.rgba.size() / stride < static_cast<std::size_t>(asset.height))
        return {};
    QImage source(asset.width, asset.height, QImage::Format_RGBA8888);
    if (source.isNull() || static_cast<std::size_t>(source.bytesPerLine()) < stride)
        return {};
    for (int row = 0; row < asset.height; ++row) {
        std::memcpy(source.scanLine(row),
                    asset.rgba.data() + static_cast<std::size_t>(row) * stride, stride);
    }
    return source;
}

} // namespace

QFont JsRealm::State::text_font(const std::string &font_name, double size, bool size_set) const
{
    std::string ui = kThemeFont;
    std::string icon = kThemeIconFont;
    int px = kThemeFontPx;
    if (fonts_fn)
        fonts_fn(&ui, &icon, &px);
    if (ui.empty())
        ui = kThemeFont;
    if (icon.empty())
        icon = kThemeIconFont;
    if (px <= 0)
        px = kThemeFontPx;
    const std::string &family = font_name == "icon" ? icon : ui;
    QFont font(QString::fromStdString(family));
    const int pixels = size_set ? static_cast<int>(std::lround(size)) : px;
    font.setPixelSize(pixels > 0 ? pixels : px);
    return font;
}

void JsRealm::State::measure(const TextOpts &opts, const QString &text, double *width, double *height) const
{
    const QFont font = text_font(opts.font, opts.size, opts.size_set);
    const QFontMetrics metrics(font);
    if (width != nullptr)
        *width = metrics.horizontalAdvance(text);
    if (height != nullptr)
        *height = static_cast<double>(metrics.height());
}

QImage JsRealm::State::rasterize(int width, int height) const
{
    if (width <= 0 || height <= 0)
        return {};
    QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull())
        return {};
    image.fill(Qt::transparent);
    QPainter painter(&image);
    if (!painter.isActive())
        return {};
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.setClipping(true);
    const QRectF bounds(0, 0, width, height);
    std::vector<QRectF> clips;
    clips.push_back(bounds);
    const auto begin = [&]() -> bool {
        if (clips.empty())
            return false;
        const QRectF clip = clips.back().intersected(bounds);
        if (clip.isEmpty())
            return false;
        painter.setClipRect(clip);
        return true;
    };
    for (const DrawOp &op : good) {
        switch (op.kind) {
        case DrawOpKind::Save: {
            if (clips.empty())
                break;
            const QRectF saved = clips.back();
            clips.push_back(saved);
            break;
        }
        case DrawOpKind::Restore:
            if (clips.size() > 1)
                clips.pop_back();
            break;
        case DrawOpKind::Clip: {
            if (clips.empty())
                break;
            const QRectF saved = clips.back();
            clips.back() = saved.intersected(QRectF(op.x, op.y, op.w, op.h).normalized()).intersected(bounds);
            break;
        }
        case DrawOpKind::MeasureText:
            break;
        case DrawOpKind::Fill: {
            const QColor color = decoded_color(op.color);
            if (!color.isValid() || !begin())
                break;
            painter.fillRect(clips.back(), color);
            break;
        }
        case DrawOpKind::FillRect: {
            const QColor color = decoded_color(op.color);
            const QRectF rect = QRectF(op.x, op.y, op.w, op.h).normalized();
            if (!color.isValid() || rect.isEmpty() || !begin())
                break;
            painter.fillRect(rect, color);
            break;
        }
        case DrawOpKind::StrokeRect: {
            const QColor color = decoded_color(op.color);
            const QRectF rect = QRectF(op.x, op.y, op.w, op.h).normalized();
            if (!color.isValid() || rect.isEmpty() || !(op.line_width > 0.0) || !begin())
                break;
            QPen pen(color);
            pen.setWidthF(op.line_width);
            pen.setCosmetic(false);
            pen.setCapStyle(Qt::FlatCap);
            pen.setJoinStyle(Qt::MiterJoin);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(rect);
            break;
        }
        case DrawOpKind::FillCircle: {
            const QColor color = decoded_color(op.color);
            if (!color.isValid() || !(op.w > 0.0) || !begin())
                break;
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawEllipse(QRectF(op.x - op.w, op.y - op.w, op.w * 2.0, op.w * 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.setRenderHint(QPainter::Antialiasing, false);
            break;
        }
        case DrawOpKind::StrokeCircle: {
            const QColor color = decoded_color(op.color);
            if (!color.isValid() || !(op.w > 0.0) || !(op.line_width > 0.0) || !begin())
                break;
            QPen pen(color);
            pen.setWidthF(op.line_width);
            pen.setCosmetic(false);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(QRectF(op.x - op.w, op.y - op.w, op.w * 2.0, op.w * 2.0));
            painter.setRenderHint(QPainter::Antialiasing, false);
            break;
        }
        case DrawOpKind::StrokeLine: {
            const QColor color = decoded_color(op.color);
            if (!color.isValid() || !(op.line_width > 0.0) || !begin())
                break;
            QPen pen(color);
            pen.setWidthF(op.line_width);
            pen.setCosmetic(false);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(pen);
            painter.setBrush(Qt::NoBrush);
            painter.drawLine(QPointF(op.x, op.y), QPointF(op.x2, op.y2));
            painter.setRenderHint(QPainter::Antialiasing, false);
            break;
        }
        case DrawOpKind::FillText: {
            const QColor color = decoded_color(op.color);
            if (!color.isValid() || !begin())
                break;
            const QString qtext = QString::fromStdString(op.text);
            const bool size_set = op.size > 0.0;
            const QFont font = text_font(op.font, op.size, size_set);
            const QFontMetrics metrics(font);
            const int advance = metrics.horizontalAdvance(qtext);
            const int box_h = metrics.height();
            double left = op.x;
            if (op.align == "center")
                left -= static_cast<double>(advance) / 2.0;
            else if (op.align == "right")
                left -= static_cast<double>(advance);
            double top = op.y;
            if (op.baseline == "middle")
                top -= static_cast<double>(box_h) / 2.0;
            else if (op.baseline == "bottom")
                top -= static_cast<double>(box_h);
            painter.setFont(font);
            painter.setPen(color);
            painter.drawText(QPointF(left, top + static_cast<double>(metrics.ascent())), qtext);
            break;
        }
        case DrawOpKind::DrawImage: {
            const JsAsset *found = nullptr;
            for (const JsAsset &candidate : assets) {
                if (candidate.name == op.asset) {
                    found = &candidate;
                    break;
                }
            }
            if (found == nullptr || !begin())
                break;
            const QImage source = image_from_asset(*found);
            const QRectF dest = QRectF(op.x, op.y, op.w, op.h).normalized();
            if (source.isNull() || dest.isEmpty())
                break;
            painter.drawImage(dest, source);
            break;
        }
        }
    }
    painter.end();
    return image;
}

void JsRealm::State::arm_draw()
{
    draw_deferred = true;
    if (schedule_posted || !schedule_fn)
        return;
    schedule_posted = true;
    schedule_fn();
}

bool JsRealm::State::boot()
{
    rt = JS_NewRuntime();
    if (rt == nullptr)
        return false;
    JS_SetMemoryLimit(rt, 4 * 1024 * 1024);
    JS_SetMaxStackSize(rt, 256 * 1024);
    JS_SetInterruptHandler(rt, interrupt_cb, this);
    JS_SetModuleLoaderFunc(rt, nullptr, module_loader, this);
    ctx = JS_NewContextRaw(rt);
    if (ctx == nullptr)
        return false;
    JS_SetContextOpaque(ctx, owner);
    // 0.18 installs the finalizers for promise and async-generator objects
    // only from JS_AddIntrinsicPromise. import() and an async generator
    // expression still allocate those objects. Freeing them without the
    // finalizer leaves a GC object, and JS_FreeRuntime aborts. seal()
    // removes the Promise and AsyncDisposableStack globals this adds.
    if (JS_AddIntrinsicBaseObjects(ctx) != 0 || JS_AddIntrinsicPromise(ctx) != 0 || JS_AddIntrinsicJSON(ctx) != 0
        || JS_AddIntrinsicEval(ctx) != 0)
        return false;
    return true;
}

bool JsRealm::State::seal()
{
    if (ctx == nullptr)
        return false;
    JSValue base = JS_NewCFunction(ctx, js_eval_blocked, "eval", 1);
    if (JS_IsException(base))
        return false;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue function = JS_GetPropertyStr(ctx, global, "Function");
    JSValue function_proto = JS_IsException(function) ? JS_EXCEPTION : JS_GetPropertyStr(ctx, function, "prototype");
    bool ok = !JS_IsException(global) && !JS_IsException(function) && !JS_IsException(function_proto);
    if (ok)
        ok = put_thrower(ctx, global, "eval", base);
    if (ok)
        ok = put_thrower(ctx, function_proto, "constructor", base);
    if (ok)
        ok = put_thrower(ctx, global, "Function", base);
    if (ok)
        ok = replace_if_function(ctx, global, "GeneratorFunction", base);
    if (ok)
        ok = replace_if_function(ctx, global, "AsyncFunction", base);
    if (ok)
        ok = replace_if_function(ctx, global, "AsyncGeneratorFunction", base);
    if (ok)
        ok = probe_constructor(ctx, "(function*(){})", base, true);
    if (ok)
        ok = probe_constructor(ctx, "(async function(){})", base, false);
    if (ok)
        ok = probe_constructor(ctx, "(async function*(){})", base, false);
    if (ok)
        ok = drop_global(ctx, global, "Promise") && drop_global(ctx, global, "AsyncDisposableStack");
    JS_FreeValue(ctx, base);
    if (!JS_IsException(function_proto))
        JS_FreeValue(ctx, function_proto);
    if (!JS_IsException(function))
        JS_FreeValue(ctx, function);
    JS_FreeValue(ctx, global);
    if (!ok)
        clear_exception(ctx);
    return ok;
}

bool JsRealm::State::install_host()
{
    if (ctx == nullptr)
        return false;
    JSValue shell = bare_object(ctx);
    JSValue data = bare_object(ctx);
    if (JS_IsException(shell) || JS_IsException(data)) {
        if (!JS_IsException(shell))
            JS_FreeValue(ctx, shell);
        if (!JS_IsException(data))
            JS_FreeValue(ctx, data);
        return false;
    }
    bool ok = bind_fn(ctx, data, "get", js_data_get, 1) && bind_fn(ctx, data, "subscribe", js_data_subscribe, 2);
    if (ok && JS_PreventExtensions(ctx, data) < 0)
        ok = false;
    if (ok)
        ok = bind_fn(ctx, shell, "measureText", js_shell_measure, 1)
            && bind_fn(ctx, shell, "invoke", js_shell_invoke, 1)
            && bind_fn(ctx, shell, "request", js_shell_request, 2);
    if (ok)
        ok = define_value(ctx, shell, "onSurface", JS_UNDEFINED, JS_PROP_WRITABLE | JS_PROP_THROW);
    if (ok)
        ok = define_value(ctx, shell, "data", data, JS_PROP_THROW);
    else
        JS_FreeValue(ctx, data);
    if (ok && JS_PreventExtensions(ctx, shell) < 0)
        ok = false;
    JSValue global = JS_GetGlobalObject(ctx);
    if (ok)
        ok = define_value(ctx, global, "shell", shell, JS_PROP_THROW);
    else
        JS_FreeValue(ctx, shell);
    JS_FreeValue(ctx, global);
    if (!ok)
        clear_exception(ctx);
    return ok;
}

void JsRealm::State::call_surface(const char *hook, int argc, JSValueConst *argv, bool own_hook)
{
    if (ctx == nullptr || JS_IsUndefined(surface) || !alive)
        return;
    HookGuard guard(own_hook ? this : nullptr, hook);
    JSValue fn = JS_GetPropertyStr(ctx, surface, hook == nullptr ? "" : hook);
    if (JS_IsException(fn)) {
        take(hook);
        return;
    }
    if (!JS_IsFunction(ctx, fn)) {
        JS_FreeValue(ctx, fn);
        return;
    }
    JSValue result = JS_Call(ctx, fn, surface, argc, argv);
    JS_FreeValue(ctx, fn);
    if (JS_IsException(result) || interrupt_fired)
        take(hook);
    else
        JS_FreeValue(ctx, result);
}

JsStart JsRealm::State::eval_plugin(const std::string &source, const std::string &filename)
{
    HookGuard guard(this, "load");
    const char *name = filename.empty() ? "main.js" : filename.c_str();
    JSValue result = JS_Eval(ctx, source.c_str(), source.size(), name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT);
    if (JS_IsException(result) || interrupt_fired) {
        const bool hard = take("load");
        return hard ? JsStart::Disabled : JsStart::HookError;
    }
    JS_FreeValue(ctx, result);
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue load = JS_GetPropertyStr(ctx, global, "load");
    JSValue shell = JS_GetPropertyStr(ctx, global, "shell");
    JsStart status = JsStart::Ready;
    if (JS_IsException(load) || JS_IsException(shell)) {
        const bool hard = take("load");
        status = hard ? JsStart::Disabled : JsStart::HookError;
    } else if (JS_IsFunction(ctx, load)) {
        JSValue args[1] = {shell};
        JSValue called = JS_Call(ctx, load, JS_UNDEFINED, 1, args);
        if (JS_IsException(called) || interrupt_fired) {
            const bool hard = take("load");
            status = hard ? JsStart::Disabled : JsStart::HookError;
        } else {
            JS_FreeValue(ctx, called);
        }
    }
    if (!JS_IsException(load))
        JS_FreeValue(ctx, load);
    if (!JS_IsException(shell))
        JS_FreeValue(ctx, shell);
    JS_FreeValue(ctx, global);
    return status;
}

bool make_surface(JsRealm::State *state)
{
    if (state == nullptr || state->ctx == nullptr)
        return false;
    JSValue obj = bare_object(state->ctx);
    if (JS_IsException(obj))
        return false;
    bool ok = bind_fn(state->ctx, obj, "requestSize", js_request_size, 1)
        && bind_fn(state->ctx, obj, "close", js_surface_close, 0)
        && bind_fn(state->ctx, obj, "invalidate", js_surface_invalidate, 0);
    const char *handlers[] = {"onShow", "onHide", "onDestroy", "onResize", "onDraw", "onPointer", "onKey"};
    for (const char *handler : handlers) {
        if (!ok)
            break;
        ok = define_value(state->ctx, obj, handler, JS_UNDEFINED, JS_PROP_WRITABLE | JS_PROP_THROW);
    }
    if (ok) {
        ok = define_value(state->ctx, obj, "width", JS_NewInt32(state->ctx, 0), JS_PROP_WRITABLE | JS_PROP_THROW)
            && define_value(state->ctx, obj, "height", JS_NewInt32(state->ctx, 0), JS_PROP_WRITABLE | JS_PROP_THROW);
    }
    if (ok && JS_PreventExtensions(state->ctx, obj) < 0)
        ok = false;
    if (!ok) {
        JS_FreeValue(state->ctx, obj);
        clear_exception(state->ctx);
        return false;
    }
    if (!JS_IsUndefined(state->surface))
        JS_FreeValue(state->ctx, state->surface);
    state->surface = obj;
    return true;
}

void JsRealm::State::hide_card()
{
    if (!surface_up || hidden)
        return;
    hidden = true;
    phase = Phase::Closing;
    if (inflight != 0 && alive && ctx != nullptr) {
        const int ticket = inflight;
        const int width = grant_w;
        const int height = grant_h;
        inflight = 0;
        emit_resize(this, "cancelled", ticket, width, height);
    }
    if (!alive || ctx == nullptr)
        return;
    call_surface("onHide", 0, nullptr, true);
}

void JsRealm::State::destroy_card()
{
    if (!surface_up && phase == Phase::Idle)
        return;
    hide_card();
    if (alive && ctx != nullptr && surface_up)
        call_surface("onDestroy", 0, nullptr, true);
    if (ctx != nullptr && !JS_IsUndefined(surface)) {
        JS_FreeValue(ctx, surface);
        surface = JS_UNDEFINED;
    }
    surface_up = false;
    hidden = false;
    phase = Phase::Idle;
    have_grant = false;
    inflight = 0;
    settled_w = 0;
    settled_h = 0;
    in_draw = false;
    current.clear();
}

JsRealm::JsRealm(std::string id, std::string slot)
    : id_(std::move(id))
    , slot_(std::move(slot))
    , state_(new State(this))
{
}

JsRealm::~JsRealm()
{
    delete state_;
    state_ = nullptr;
}

const std::string &JsRealm::id() const
{
    return id_;
}

const std::string &JsRealm::slot() const
{
    return slot_;
}

bool JsRealm::alive() const
{
    return state_ != nullptr && state_->alive && state_->ctx != nullptr;
}

const std::string &JsRealm::disable_reason() const
{
    static const std::string empty;
    return state_ == nullptr ? empty : state_->disable_reason;
}

bool JsRealm::in_hook() const
{
    return state_ != nullptr && state_->hook_depth > 0;
}

void JsRealm::bind_actions(ActionRunner *actions, std::string home)
{
    if (state_ == nullptr)
        return;
    state_->actions = actions;
    state_->home = std::move(home);
}

void JsRealm::bind_internal(std::function<void(const std::string &id)> fn)
{
    if (state_ != nullptr)
        state_->internal_fn = std::move(fn);
}

void JsRealm::bind_snapshot(std::function<std::string(const std::string &name)> fn)
{
    if (state_ != nullptr)
        state_->snapshot_fn = std::move(fn);
}

void JsRealm::bind_grant(std::function<JsGrant(double width, double height, bool live)> fn)
{
    if (state_ != nullptr)
        state_->grant_fn = std::move(fn);
}

void JsRealm::bind_close(std::function<void()> fn)
{
    if (state_ != nullptr)
        state_->close_fn = std::move(fn);
}

void JsRealm::bind_schedule(std::function<void()> fn)
{
    if (state_ != nullptr)
        state_->schedule_fn = std::move(fn);
}

void JsRealm::bind_fonts(std::function<void(std::string *ui, std::string *icon, int *px)> fn)
{
    if (state_ != nullptr)
        state_->fonts_fn = std::move(fn);
}

void JsRealm::bind_frame(std::function<void(QImage image, bool replace, bool urgent)> fn)
{
    if (state_ != nullptr)
        state_->frame_fn = std::move(fn);
}

void JsRealm::bind_request(std::function<void(const std::string &, const std::string &)> fn)
{
    if (state_ != nullptr)
        state_->request_fn = std::move(fn);
}

JsStart JsRealm::start(const std::string &source, const std::string &filename, std::vector<JsAsset> assets)
{
    if (state_ == nullptr)
        return JsStart::Disabled;
    if (state_->rt != nullptr) {
        std::fprintf(stderr, "upquick: %s load error\n", id_.c_str());
        return JsStart::Disabled;
    }
    state_->assets = std::move(assets);
    state_->alive = true;
    if (!state_->boot() || !state_->seal() || !state_->install_host()) {
        std::fprintf(stderr, "upquick: %s load error\n", id_.c_str());
        state_->alive = false;
        state_->release();
        return JsStart::Disabled;
    }
    JsStart status = JsStart::Ready;
    {
        status = state_->eval_plugin(source, filename);
    }
    if (!alive())
        return JsStart::Disabled;
    return status;
}

JsRealm::CardOpen JsRealm::begin_card()
{
    CardOpen card;
    if (state_ == nullptr || !alive()) {
        card.closed = true;
        return card;
    }
    if (state_->surface_up)
        state_->destroy_card();
    state_->phase = State::Phase::Creating;
    state_->surface_up = true;
    state_->hidden = false;
    state_->closed_before_open = false;
    state_->window_close_sent = false;
    state_->have_grant = false;
    state_->grant_w = 48;
    state_->grant_h = 48;
    state_->close_deferred = false;
    if (!make_surface(state_)) {
        state_->surface_up = false;
        state_->phase = State::Phase::Idle;
        card.closed = true;
        return card;
    }
    JSValue shell_holder = JS_GetGlobalObject(state_->ctx);
    JSValue shell = JS_IsException(shell_holder) ? JS_EXCEPTION : JS_GetPropertyStr(state_->ctx, shell_holder, "shell");
    JSValue fn = JS_IsException(shell) ? JS_EXCEPTION : JS_GetPropertyStr(state_->ctx, shell, "onSurface");
    {
        HookGuard guard(state_, "onSurface");
        if (JS_IsException(shell_holder) || JS_IsException(shell) || JS_IsException(fn)) {
            state_->take("onSurface");
        } else if (JS_IsFunction(state_->ctx, fn)) {
            JSValue args[1] = {state_->surface};
            JSValue result = JS_Call(state_->ctx, fn, shell, 1, args);
            if (JS_IsException(result) || state_->interrupt_fired)
                state_->take("onSurface");
            else
                JS_FreeValue(state_->ctx, result);
        }
        if (state_->ctx != nullptr) {
            if (!JS_IsException(fn))
                JS_FreeValue(state_->ctx, fn);
            if (!JS_IsException(shell))
                JS_FreeValue(state_->ctx, shell);
            if (!JS_IsException(shell_holder))
                JS_FreeValue(state_->ctx, shell_holder);
        }
    }
    if (!alive() || state_->closed_before_open || state_->phase != State::Phase::Creating) {
        card.closed = true;
        state_->destroy_card();
        return card;
    }
    card.width = state_->have_grant ? state_->grant_w : 48;
    card.height = state_->have_grant ? state_->grant_h : 48;
    return card;
}

void JsRealm::note_opened()
{
    if (state_ != nullptr && state_->phase == State::Phase::Creating && alive() && !state_->closed_before_open)
        state_->phase = State::Phase::Open;
}

void JsRealm::show_card()
{
    if (state_ == nullptr || state_->phase != State::Phase::Open || !alive())
        return;
    state_->call_surface("onShow", 0, nullptr, true);
}

void JsRealm::draw_card()
{
    if (state_ == nullptr || state_->phase != State::Phase::Open || !alive() || state_->ctx == nullptr)
        return;
    {
        HookGuard guard(state_, "onDraw");
        state_->in_draw = true;
        state_->current.clear();
        state_->stack = 0;
        const bool settled = state_->settled_w > 0 && state_->settled_h > 0;
        const int width = settled ? state_->settled_w : (state_->have_grant ? state_->grant_w : 48);
        const int height = settled ? state_->settled_h : (state_->have_grant ? state_->grant_h : 48);
        JSValue ctx_obj = make_ctx(state_->ctx, width, height);
        JSValue fn = JS_GetPropertyStr(state_->ctx, state_->surface, "onDraw");
        bool failed = JS_IsException(ctx_obj) || JS_IsException(fn);
        bool drew = false;
        bool invoked = false;
        if (!failed && JS_IsFunction(state_->ctx, fn)) {
            invoked = true;
            JSValue args[1] = {ctx_obj};
            JSValue result = JS_Call(state_->ctx, fn, state_->surface, 1, args);
            failed = JS_IsException(result) || state_->interrupt_fired;
            if (failed)
                state_->take("onDraw");
            else {
                JS_FreeValue(state_->ctx, result);
                drew = true;
            }
        }
        if (state_->ctx != nullptr) {
            if (!JS_IsException(fn))
                JS_FreeValue(state_->ctx, fn);
            if (!JS_IsException(ctx_obj))
                JS_FreeValue(state_->ctx, ctx_obj);
        }
        state_->in_draw = false;
        if (drew)
            state_->good.swap(state_->current);
        else
            state_->current.clear();
        if (drew) {
            QImage image = state_->rasterize(width, height);
            if (state_->frame_fn)
                state_->frame_fn(std::move(image), true, false);
        } else if (invoked && state_->frame_fn) {
            state_->frame_fn(QImage(), false, true);
        }
    }
}

void JsRealm::hide_card()
{
    if (state_ != nullptr)
        state_->hide_card();
}

void JsRealm::destroy_card()
{
    if (state_ != nullptr)
        state_->destroy_card();
}

void JsRealm::settle_card(int width, int height)
{
    if (state_ == nullptr || !alive() || state_->phase != State::Phase::Open || state_->ctx == nullptr)
        return;
    state_->settled_w = width;
    state_->settled_h = height;
    JS_SetPropertyStr(state_->ctx, state_->surface, "width", JS_NewInt32(state_->ctx, width));
    JS_SetPropertyStr(state_->ctx, state_->surface, "height", JS_NewInt32(state_->ctx, height));
    const int expected_w = state_->have_grant ? state_->grant_w : 48;
    const int expected_h = state_->have_grant ? state_->grant_h : 48;
    const int ticket = state_->inflight;
    state_->inflight = 0;
    JSValue event = bare_object(state_->ctx);
    if (!JS_IsException(event)) {
        define_value(state_->ctx, event, "phase", JS_NewString(state_->ctx, "settled"), JS_PROP_C_W_E);
        define_value(state_->ctx, event, "ticket", JS_NewInt32(state_->ctx, ticket), JS_PROP_C_W_E);
        define_value(state_->ctx, event, "width", JS_NewInt32(state_->ctx, width), JS_PROP_C_W_E);
        define_value(state_->ctx, event, "height", JS_NewInt32(state_->ctx, height), JS_PROP_C_W_E);
        JSValue args[1] = {event};
        state_->call_surface("onResize", 1, args, state_->hook_depth == 0);
        if (state_->ctx != nullptr)
            JS_FreeValue(state_->ctx, event);
    } else {
        clear_exception(state_->ctx);
    }
    if (alive() && (width != expected_w || height != expected_h))
        draw_card();
}

void JsRealm::pointer_card(const char *type, const char *button, double x, double y, int delta)
{
    if (state_ == nullptr || !alive() || state_->phase != State::Phase::Open || state_->ctx == nullptr)
        return;
    JSValue event = bare_object(state_->ctx);
    if (JS_IsException(event)) {
        clear_exception(state_->ctx);
        return;
    }
    define_value(state_->ctx, event, "type", JS_NewString(state_->ctx, type == nullptr ? "" : type), JS_PROP_C_W_E);
    if (button == nullptr)
        define_value(state_->ctx, event, "button", JS_NULL, JS_PROP_C_W_E);
    else
        define_value(state_->ctx, event, "button", JS_NewString(state_->ctx, button), JS_PROP_C_W_E);
    define_value(state_->ctx, event, "x", JS_NewFloat64(state_->ctx, x), JS_PROP_C_W_E);
    define_value(state_->ctx, event, "y", JS_NewFloat64(state_->ctx, y), JS_PROP_C_W_E);
    define_value(state_->ctx, event, "delta", JS_NewInt32(state_->ctx, delta), JS_PROP_C_W_E);
    JSValue args[1] = {event};
    state_->call_surface("onPointer", 1, args, state_->hook_depth == 0);
    if (state_->ctx != nullptr)
        JS_FreeValue(state_->ctx, event);
}

void JsRealm::key_card(const char *key)
{
    if (state_ == nullptr || !alive() || state_->phase != State::Phase::Open || state_->ctx == nullptr)
        return;
    JSValue event = bare_object(state_->ctx);
    if (JS_IsException(event)) {
        clear_exception(state_->ctx);
        return;
    }
    define_value(state_->ctx, event, "key", JS_NewString(state_->ctx, key == nullptr ? "" : key), JS_PROP_C_W_E);
    JSValue args[1] = {event};
    state_->call_surface("onKey", 1, args, state_->hook_depth == 0);
    if (state_->ctx != nullptr)
        JS_FreeValue(state_->ctx, event);
}

bool JsRealm::publish(const std::string &source, const std::string &json)
{
    if (state_ == nullptr || !alive() || state_->ctx == nullptr)
        return false;
    if (state_->hook_depth > 0)
        return true;
    bool ran = false;
    const std::size_t count = state_->subs.size();
    for (std::size_t i = 0; i < count; ++i) {
        State::Sub &sub = state_->subs[i];
        if (!sub.live || sub.source != source)
            continue;
        {
            HookGuard guard(state_, "subscribe");
            JSValue held = JS_DupValue(state_->ctx, sub.fn);
            JSValue snapshot = JS_IsException(held) ? JS_EXCEPTION : state_->parse_snapshot(json);
            if (JS_IsException(held) || JS_IsException(snapshot)) {
                if (!JS_IsException(held) && state_->ctx != nullptr)
                    JS_FreeValue(state_->ctx, held);
                if (!JS_IsException(snapshot) && state_->ctx != nullptr)
                    JS_FreeValue(state_->ctx, snapshot);
                state_->take("subscribe");
            } else {
                JSValue args[1] = {snapshot};
                JSValue result = JS_Call(state_->ctx, held, JS_UNDEFINED, 1, args);
                if (state_->ctx != nullptr) {
                    JS_FreeValue(state_->ctx, snapshot);
                    JS_FreeValue(state_->ctx, held);
                }
                if (JS_IsException(result) || state_->interrupt_fired) {
                    const bool hard = state_->take("subscribe");
                    if (!hard)
                        ran = true;
                } else {
                    if (state_->ctx != nullptr)
                        JS_FreeValue(state_->ctx, result);
                    ran = true;
                }
            }
        }
        if (!alive())
            return false;
    }
    if (ran && alive())
        state_->arm_draw();
    return alive();
}

void JsRealm::pump()
{
    if (state_ == nullptr || !alive())
        return;
    if (state_->hook_depth > 0) {
        if ((state_->draw_deferred || state_->close_deferred) && state_->schedule_fn) {
            state_->schedule_posted = false;
            state_->schedule_posted = true;
            state_->schedule_fn();
        }
        return;
    }
    state_->schedule_posted = false;
    if (state_->close_deferred) {
        state_->close_deferred = false;
        state_->perform_close();
    }
    if (state_->draw_deferred && alive() && state_->phase == State::Phase::Open && !state_->hidden) {
        state_->draw_deferred = false;
        draw_card();
    }
}

std::string JsRealm::global_string(const char *name) const
{
    if (state_ == nullptr || state_->ctx == nullptr || name == nullptr || !alive())
        return {};
    JSValue global = JS_GetGlobalObject(state_->ctx);
    JSValue value = JS_GetPropertyStr(state_->ctx, global, name);
    JS_FreeValue(state_->ctx, global);
    if (JS_IsException(value)) {
        clear_exception(state_->ctx);
        return {};
    }
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        JS_FreeValue(state_->ctx, value);
        return {};
    }
    const char *text = JS_ToCString(state_->ctx, value);
    std::string out = text == nullptr ? std::string() : std::string(text);
    if (text != nullptr)
        JS_FreeCString(state_->ctx, text);
    JS_FreeValue(state_->ctx, value);
    return out;
}

bool JsRealm::eval_hook(const std::string &source, const char *filename)
{
    if (state_ == nullptr || !alive() || state_->ctx == nullptr)
        return false;
    JsStart status = JsStart::Ready;
    {
        HookGuard guard(state_, "eval");
        const char *name = filename == nullptr ? "hook.js" : filename;
        JSValue result = JS_Eval(state_->ctx, source.c_str(), source.size(), name,
                                 JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT);
        if (JS_IsException(result) || state_->interrupt_fired) {
            const bool hard = state_->take("eval");
            status = hard ? JsStart::Disabled : JsStart::HookError;
        } else {
            JS_FreeValue(state_->ctx, result);
        }
    }
    return status == JsStart::Ready && alive();
}

bool JsRealm::call_hook(const char *function_name)
{
    if (state_ == nullptr || !alive() || state_->ctx == nullptr || function_name == nullptr)
        return false;
    bool ok = false;
    {
        HookGuard guard(state_, function_name);
        JSValue global = JS_GetGlobalObject(state_->ctx);
        JSValue fn = JS_GetPropertyStr(state_->ctx, global, function_name);
        JS_FreeValue(state_->ctx, global);
        if (JS_IsException(fn)) {
            state_->take(function_name);
        } else if (!JS_IsFunction(state_->ctx, fn)) {
            JS_FreeValue(state_->ctx, fn);
        } else {
            JSValue result = JS_Call(state_->ctx, fn, JS_UNDEFINED, 0, nullptr);
            JS_FreeValue(state_->ctx, fn);
            if (JS_IsException(result) || state_->interrupt_fired)
                state_->take(function_name);
            else {
                JS_FreeValue(state_->ctx, result);
                ok = true;
            }
        }
    }
    return ok && alive();
}

bool JsRealm::import_failed(const char *specifier)
{
    if (state_ == nullptr || !alive() || state_->ctx == nullptr || specifier == nullptr)
        return true;
    std::string source = "import(\"";
    for (const char *cursor = specifier; *cursor != '\0'; ++cursor) {
        if (*cursor == '\\' || *cursor == '"')
            source.push_back('\\');
        source.push_back(*cursor);
    }
    source += "\")";
    bool failed = true;
    {
        HookGuard guard(state_, "import");
        JSValue result = JS_Eval(state_->ctx, source.c_str(), source.size(), "import.js",
                                 JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_STRICT);
        if (JS_IsException(result) || state_->interrupt_fired) {
            clear_exception(state_->ctx);
            state_->interrupt_fired = false;
            failed = true;
        } else if (JS_IsPromise(result)) {
            const JSPromiseStateEnum promise = JS_PromiseState(state_->ctx, result);
            JS_FreeValue(state_->ctx, result);
            failed = promise != JS_PROMISE_FULFILLED;
        } else {
            JS_FreeValue(state_->ctx, result);
            failed = true;
        }
    }
    return failed;
}
