#include "data/pulse.h"

#include <pulse/pulseaudio.h>

struct PulseVolume::Impl {
    pa_mainloop *loop = nullptr;
    pa_context *context = nullptr;
    VolumeSink sink;
    std::uint32_t index = 0;
    std::uint8_t channels = 2;
    bool have_sink = false;
    bool ready = false;
    bool failed = false;
    bool answered = false;
    std::uint64_t generation = 0;
    // Stays in this object. VolumeSnapshot has no sink name.
    std::string sink_name;

    // Callbacks are members so they can name this private type.
    // A free function in this file cannot.
    static void drop_op(pa_operation *op);
    static void mark_missing(Impl *impl);
    static void sink_info(pa_context *, const pa_sink_info *info, int eol, void *userdata);
    static void server_info(pa_context *context, const pa_server_info *info, void *userdata);
    static void subscribe(pa_context *context, pa_subscription_event_type_t type, std::uint32_t index, void *userdata);
    static void context_state(pa_context *context, void *userdata);
};

void PulseVolume::Impl::drop_op(pa_operation *op)
{
    if (op != nullptr)
        pa_operation_unref(op);
}

void PulseVolume::Impl::mark_missing(Impl *impl)
{
    if (impl == nullptr)
        return;
    impl->have_sink = false;
    impl->sink.present = false;
    impl->sink_name.clear();
    impl->answered = true;
    ++impl->generation;
}

void PulseVolume::Impl::sink_info(pa_context *, const pa_sink_info *info, int eol, void *userdata)
{
    auto *impl = static_cast<Impl *>(userdata);
    if (impl == nullptr)
        return;
    if (eol != 0) {
        if (!impl->have_sink)
            mark_missing(impl);
        return;
    }
    if (info == nullptr)
        return;
    impl->index = info->index;
    const uint8_t channels = info->volume.channels == 0 ? 1 : info->volume.channels;
    impl->channels = channels > PA_CHANNELS_MAX ? PA_CHANNELS_MAX : channels;
    impl->have_sink = true;
    const pa_volume_t average = pa_cvolume_avg(&info->volume);
    impl->sink.present = true;
    impl->sink.percent = pa_to_percent(average);
    impl->sink.muted = info->mute != 0;
    impl->answered = true;
    ++impl->generation;
}

void PulseVolume::Impl::server_info(pa_context *context, const pa_server_info *info, void *userdata)
{
    auto *impl = static_cast<Impl *>(userdata);
    if (impl == nullptr)
        return;
    if (info == nullptr || info->default_sink_name == nullptr || info->default_sink_name[0] == '\0') {
        mark_missing(impl);
        return;
    }
    impl->sink_name = info->default_sink_name;
    drop_op(pa_context_get_sink_info_by_name(context, impl->sink_name.c_str(), sink_info, impl));
}

void PulseVolume::Impl::subscribe(pa_context *context, pa_subscription_event_type_t type, std::uint32_t index, void *userdata)
{
    auto *impl = static_cast<Impl *>(userdata);
    if (impl == nullptr)
        return;
    if ((type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) != PA_SUBSCRIPTION_EVENT_SINK)
        return;
    const auto event = type & PA_SUBSCRIPTION_EVENT_TYPE_MASK;
    if (event == PA_SUBSCRIPTION_EVENT_REMOVE && impl->have_sink && index == impl->index) {
        mark_missing(impl);
        return;
    }
    drop_op(pa_context_get_server_info(context, server_info, impl));
}

void PulseVolume::Impl::context_state(pa_context *context, void *userdata)
{
    auto *impl = static_cast<Impl *>(userdata);
    if (impl == nullptr)
        return;
    const pa_context_state_t state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        impl->ready = true;
        impl->failed = false;
        pa_context_set_subscribe_callback(context, subscribe, impl);
        drop_op(pa_context_subscribe(context, PA_SUBSCRIPTION_MASK_SINK, nullptr, nullptr));
        drop_op(pa_context_get_server_info(context, server_info, impl));
        return;
    }
    if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
        impl->ready = false;
        impl->failed = true;
        impl->have_sink = false;
        impl->sink.present = false;
        impl->answered = true;
        ++impl->generation;
    }
}

PulseVolume::PulseVolume()
    : impl_(new Impl)
{
}

PulseVolume::~PulseVolume()
{
    if (impl_ == nullptr)
        return;
    if (impl_->context != nullptr) {
        pa_context_disconnect(impl_->context);
        pa_context_unref(impl_->context);
        impl_->context = nullptr;
    }
    if (impl_->loop != nullptr) {
        pa_mainloop_free(impl_->loop);
        impl_->loop = nullptr;
    }
    delete impl_;
    impl_ = nullptr;
}

void PulseVolume::start()
{
    if (impl_ == nullptr || impl_->loop != nullptr)
        return;
    impl_->loop = pa_mainloop_new();
    if (impl_->loop == nullptr) {
        impl_->failed = true;
        impl_->answered = true;
        ++impl_->generation;
        return;
    }
    pa_mainloop_api *api = pa_mainloop_get_api(impl_->loop);
    impl_->context = pa_context_new(api, "upquick");
    if (impl_->context == nullptr) {
        impl_->failed = true;
        impl_->answered = true;
        ++impl_->generation;
        return;
    }
    pa_context_set_state_callback(impl_->context, Impl::context_state, impl_);
    if (pa_context_connect(impl_->context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        impl_->failed = true;
        impl_->sink.present = false;
        impl_->answered = true;
        ++impl_->generation;
    }
}

void PulseVolume::iterate()
{
    if (impl_ == nullptr || impl_->loop == nullptr)
        return;
    pa_mainloop_iterate(impl_->loop, 0, nullptr);
}

void PulseVolume::set_local(const VolumeSink &sink)
{
    if (impl_ == nullptr)
        return;
    impl_->sink = sink;
    if (sink.present)
        impl_->answered = true;
    ++impl_->generation;
}

void PulseVolume::apply(const VolumeSink &sink)
{
    if (impl_ == nullptr || impl_->context == nullptr || !impl_->ready || !impl_->have_sink || !sink.present)
        return;
    pa_cvolume volume;
    pa_cvolume_init(&volume);
    const pa_volume_t amount = static_cast<pa_volume_t>(percent_to_pa(sink.percent));
    pa_cvolume_set(&volume, impl_->channels, amount);
    Impl::drop_op(pa_context_set_sink_volume_by_index(impl_->context, impl_->index, &volume, nullptr, nullptr));
    Impl::drop_op(pa_context_set_sink_mute_by_index(impl_->context, impl_->index, sink.muted ? 1 : 0, nullptr,
                                                    nullptr));
}

const VolumeSink &PulseVolume::sink() const
{
    return impl_->sink;
}

bool PulseVolume::pending() const
{
    return impl_ != nullptr && !impl_->answered;
}

bool PulseVolume::failed() const
{
    return impl_ != nullptr && impl_->failed;
}

std::uint64_t PulseVolume::generation() const
{
    return impl_ == nullptr ? 0 : impl_->generation;
}
