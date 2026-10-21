#include "x11/outputs.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include <xcb/randr.h>

namespace {

struct FreeReply {
    void operator()(void *pointer) const
    {
        std::free(pointer);
    }
};

template <typename T>
using Reply = std::unique_ptr<T, FreeReply>;

template <typename T>
Reply<T> take(T *pointer)
{
    return Reply<T>(pointer);
}

} // namespace

int screen_number_from_display(const char *display)
{
    if (display == nullptr)
        return 0;
    const char *colon = std::strrchr(display, ':');
    if (colon == nullptr)
        return 0;
    const char *dot = std::strchr(colon, '.');
    if (dot == nullptr || dot[1] == '\0')
        return 0;
    return std::atoi(dot + 1);
}

xcb_window_t root_window(xcb_connection_t *connection, int screen_number)
{
    if (connection == nullptr || screen_number < 0)
        return XCB_NONE;
    const xcb_setup_t *setup = xcb_get_setup(connection);
    if (setup == nullptr)
        return XCB_NONE;
    xcb_screen_iterator_t iterator = xcb_setup_roots_iterator(setup);
    for (int index = 0; index < screen_number; ++index) {
        if (iterator.rem == 0)
            return XCB_NONE;
        xcb_screen_next(&iterator);
    }
    if (iterator.data == nullptr)
        return XCB_NONE;
    return iterator.data->root;
}

int randr_event_base(xcb_connection_t *connection)
{
    const xcb_query_extension_reply_t *extension = xcb_get_extension_data(connection, &xcb_randr_id);
    if (extension == nullptr || extension->present == 0)
        return -1;
    return extension->first_event;
}

void select_randr_input(xcb_connection_t *connection, xcb_window_t root)
{
    if (connection == nullptr || root == XCB_NONE)
        return;
    const uint16_t mask = XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE | XCB_RANDR_NOTIFY_MASK_CRTC_CHANGE
        | XCB_RANDR_NOTIFY_MASK_OUTPUT_CHANGE;
    xcb_randr_select_input(connection, root, mask);
    xcb_flush(connection);
}

std::vector<Output> randr_outputs(xcb_connection_t *connection, xcb_window_t root)
{
    std::vector<Output> outputs;
    if (connection == nullptr || root == XCB_NONE || xcb_connection_has_error(connection) != 0)
        return outputs;

    xcb_generic_error_t *error = nullptr;
    auto current = take(xcb_randr_get_screen_resources_current_reply(
        connection, xcb_randr_get_screen_resources_current(connection, root), &error));
    if (error != nullptr) {
        std::free(error);
        error = nullptr;
    }

    xcb_timestamp_t config_timestamp = XCB_CURRENT_TIME;
    std::vector<xcb_randr_output_t> ids;
    if (current) {
        config_timestamp = current->config_timestamp;
        const int count = xcb_randr_get_screen_resources_current_outputs_length(current.get());
        const xcb_randr_output_t *data = xcb_randr_get_screen_resources_current_outputs(current.get());
        ids.assign(data, data + count);
    } else {
        auto full = take(xcb_randr_get_screen_resources_reply(
            connection, xcb_randr_get_screen_resources(connection, root), &error));
        if (error != nullptr) {
            std::free(error);
            error = nullptr;
        }
        if (!full)
            return outputs;
        config_timestamp = full->config_timestamp;
        const int count = xcb_randr_get_screen_resources_outputs_length(full.get());
        const xcb_randr_output_t *data = xcb_randr_get_screen_resources_outputs(full.get());
        ids.assign(data, data + count);
    }

    xcb_randr_output_t primary_id = XCB_NONE;
    auto primary = take(xcb_randr_get_output_primary_reply(
        connection, xcb_randr_get_output_primary(connection, root), nullptr));
    if (primary)
        primary_id = primary->output;

    outputs.reserve(ids.size());
    for (const xcb_randr_output_t id : ids) {
        auto info = take(xcb_randr_get_output_info_reply(
            connection, xcb_randr_get_output_info(connection, id, config_timestamp), nullptr));
        if (!info || info->status != 0)
            continue;
        Output output;
        const int name_len = xcb_randr_get_output_info_name_length(info.get());
        const uint8_t *name = xcb_randr_get_output_info_name(info.get());
        output.name.assign(reinterpret_cast<const char *>(name), static_cast<std::size_t>(name_len));
        output.connected = info->connection == XCB_RANDR_CONNECTION_CONNECTED;
        output.primary = id == primary_id && primary_id != XCB_NONE;
        if (info->crtc != XCB_NONE) {
            auto crtc = take(xcb_randr_get_crtc_info_reply(
                connection, xcb_randr_get_crtc_info(connection, info->crtc, config_timestamp),
                nullptr));
            if (crtc && crtc->status == 0) {
                output.x = crtc->x;
                output.y = crtc->y;
                output.width = crtc->width;
                output.height = crtc->height;
            }
        }
        outputs.push_back(std::move(output));
    }
    return outputs;
}
