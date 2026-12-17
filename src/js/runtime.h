#pragma once

#include "data/actions.h"

#include <QImage>

#include <functional>
#include <string>
#include <vector>

struct JsAsset {
    std::string name;
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

// Result of a size request. closed means SurfaceClosed. range means RangeError.
struct JsGrant {
    bool range = false;
    bool closed = false;
    int width = 0;
    int height = 0;
    bool clamped = false;
    int scale = 1;
};

enum class JsStart { Ready, HookError, Disabled };

struct JSContext;

// One quickjs-ng runtime. The shell UI does not have one.
class JsRealm {
public:
    JsRealm(std::string id, std::string slot);
    ~JsRealm();
    JsRealm(const JsRealm &) = delete;
    JsRealm &operator=(const JsRealm &) = delete;

    const std::string &id() const;
    const std::string &slot() const;
    bool alive() const;
    const std::string &disable_reason() const;
    bool in_hook() const;

    void bind_actions(ActionRunner *actions, std::string home);
    void bind_internal(std::function<void(const std::string &id)> fn);
    void bind_snapshot(std::function<std::string(const std::string &name)> fn);
    // live is false while onSurface is still creating the card.
    void bind_grant(std::function<JsGrant(double width, double height, bool live)> fn);
    void bind_close(std::function<void()> fn);
    void bind_schedule(std::function<void()> fn);
    void bind_fonts(std::function<void(std::string *ui, std::string *icon, int *px)> fn);
    // replace stores the rasterized frame. urgent keeps the previous frame.
    void bind_frame(std::function<void(QImage image, bool replace, bool urgent)> fn);
    void bind_request(std::function<void(const std::string &action, const std::string &detail)> fn);

    JsStart start(const std::string &source, const std::string &filename, std::vector<JsAsset> assets);

    struct CardOpen {
        double width = 48;
        double height = 48;
        bool closed = false;
    };

    CardOpen begin_card();
    void note_opened();
    void show_card();
    void draw_card();
    void hide_card();
    void destroy_card();
    void settle_card(int width, int height);
    void pointer_card(const char *type, const char *button, double x, double y, int delta);
    void key_card(const char *key);
    // False when this realm was disabled during the callback.
    bool publish(const std::string &source, const std::string &json);
    void pump();

    std::string global_string(const char *name) const;
    bool eval_hook(const std::string &source, const char *filename);
    bool call_hook(const char *function_name);
    // True when the specifier does not become a loaded module.
    bool import_failed(const char *specifier);

public:
    struct State;

private:
    friend struct JsBridge;
    friend State *state_of(JSContext *ctx);

    std::string id_;
    std::string slot_;
    State *state_ = nullptr;
};
