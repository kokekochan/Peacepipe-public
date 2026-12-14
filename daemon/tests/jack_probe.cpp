// An exported SPA card for the private routing test. One ALSA-style profile
// device, two ports, independent mixer properties. No hardware required.
// API reference: PipeWire src/examples/export-spa-device.c, Wim Taymans (MIT).
#include <pipewire/pipewire.h>
#include <spa/monitor/utils.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>

#include <csignal>
#include <cstdlib>
#include <cstring>

namespace {
constexpr int headphones = 5, speakers = 6, endpoint = 2;

struct JackCard {
    spa_device device{};
    spa_hook_list listeners{};
    spa_param_info params[2]{SPA_PARAM_INFO(SPA_PARAM_EnumRoute, SPA_PARAM_INFO_READ),
                             SPA_PARAM_INFO(SPA_PARAM_Route, SPA_PARAM_INFO_READWRITE)};
    int selected = speakers;
    bool plugged = false;
    bool muted[2]{};
    float levels[2][2]{{1.5f, 0.75f}, {0.125f, 0.125f}};

    void notify() {
        spa_device_info info = SPA_DEVICE_INFO_INIT();
        info.change_mask = SPA_DEVICE_CHANGE_MASK_PARAMS;
        info.params = params;
        info.n_params = 2;
        spa_device_emit_info(&listeners, &info);
    }
};

int subscribe(void *data, spa_hook *hook, const spa_device_events *events, void *client) {
    auto *card = static_cast<JackCard *>(data);
    spa_hook_list_append(&card->listeners, hook, events, client);
    card->notify();
    return 0;
}

int syncDevice(void *data, int seq) {
    auto *card = static_cast<JackCard *>(data);
    spa_device_emit_result(&card->listeners, seq, 0, 0, nullptr);
    return 0;
}

int enumerate(void *data, int seq, uint32_t id, uint32_t index, uint32_t max, const spa_pod *) {
    auto *card = static_cast<JackCard *>(data);
    const bool active = id == SPA_PARAM_Route;
    if (!active && id != SPA_PARAM_EnumRoute)
        return -ENOENT;
    for (uint32_t n = 0; n < max && index < (active ? 1u : 2u); ++n, ++index) {
        char bytes[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(bytes, sizeof bytes);
        spa_pod_frame route{}, props{};
        const int port = active ? card->selected : headphones + int(index);
        const bool jack = port == headphones;
        const auto available = jack && !card->plugged ? SPA_PARAM_AVAILABILITY_no : SPA_PARAM_AVAILABILITY_yes;
        spa_pod_builder_push_object(&b, &route, SPA_TYPE_OBJECT_ParamRoute, id);
        spa_pod_builder_add(&b, SPA_PARAM_ROUTE_index, SPA_POD_Int(port),
            SPA_PARAM_ROUTE_direction, SPA_POD_Id(SPA_DIRECTION_OUTPUT),
            SPA_PARAM_ROUTE_name, SPA_POD_String(jack ? "analog-output-headphones" : "analog-output-speaker"),
            SPA_PARAM_ROUTE_description, SPA_POD_String(jack ? "Wired headphones" : "Test speakers"),
            SPA_PARAM_ROUTE_available, SPA_POD_Id(available),
            SPA_PARAM_ROUTE_devices, SPA_POD_Array(sizeof(int), SPA_TYPE_Int, 1, &endpoint), 0);
        if (active) {
            const int slot = port - headphones;
            spa_pod_builder_add(&b, SPA_PARAM_ROUTE_device, SPA_POD_Int(endpoint), 0);
            spa_pod_builder_prop(&b, SPA_PARAM_ROUTE_props, 0);
            spa_pod_builder_push_object(&b, &props, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
            spa_pod_builder_add(&b, SPA_PROP_channelVolumes,
                SPA_POD_Array(sizeof(float), SPA_TYPE_Float, 2, card->levels[slot]),
                SPA_PROP_mute, SPA_POD_Bool(card->muted[slot]), 0);
            spa_pod_builder_pop(&b, &props);
        }
        spa_result_device_params result{id, index, index + 1,
            static_cast<spa_pod *>(spa_pod_builder_pop(&b, &route))};
        spa_device_emit_result(&card->listeners, seq, 0, SPA_RESULT_TYPE_DEVICE_PARAMS, &result);
    }
    return 0;
}

int setRoute(void *data, uint32_t id, uint32_t, const spa_pod *param) {
    auto *card = static_cast<JackCard *>(data);
    int device = -1, index = -1;
    spa_pod *props = nullptr;
    if (id != SPA_PARAM_Route || !param)
        return -EINVAL;
    spa_pod_parse_object(param, SPA_TYPE_OBJECT_ParamRoute, nullptr,
        SPA_PARAM_ROUTE_index, SPA_POD_Int(&index), SPA_PARAM_ROUTE_device, SPA_POD_Int(&device),
        SPA_PARAM_ROUTE_props, SPA_POD_OPT_Pod(&props));
    if (device != endpoint || (index != speakers && !(index == headphones && card->plugged)))
        return -EINVAL;
    card->selected = index;
    if (props) {
        const int slot = index - headphones;
        spa_pod *volume = nullptr;
        spa_pod_parse_object(props, SPA_TYPE_OBJECT_Props, nullptr,
            SPA_PROP_mute, SPA_POD_OPT_Bool(&card->muted[slot]),
            SPA_PROP_channelVolumes, SPA_POD_OPT_Pod(&volume));
        if (volume)
            spa_pod_copy_array(volume, SPA_TYPE_Float, card->levels[slot], 2);
    }
    card->params[1].flags ^= SPA_PARAM_INFO_SERIAL;
    card->notify();
    return 0;
}

void toggleJack(void *data, int) {
    auto *card = static_cast<JackCard *>(data);
    card->plugged = !card->plugged;
    if (!card->plugged)
        card->selected = speakers;
    card->params[0].flags ^= SPA_PARAM_INFO_SERIAL;
    card->params[1].flags ^= SPA_PARAM_INFO_SERIAL;
    card->notify();
}
} // namespace

int main(int argc, char **argv) {
    const char *remote = std::getenv("PIPEWIRE_REMOTE");
    if (!remote || std::strncmp(remote, "peacepipe-it-", 13) != 0)
        return 2;
    pw_init(&argc, &argv);
    JackCard card;
    static const spa_device_methods api{SPA_VERSION_DEVICE_METHODS, subscribe, syncDevice, enumerate, setRoute};
    spa_hook_list_init(&card.listeners);
    card.device.iface = SPA_INTERFACE_INIT(SPA_TYPE_INTERFACE_Device, SPA_VERSION_DEVICE, &api, &card);
    auto *loop = pw_main_loop_new(nullptr);
    auto *context = pw_context_new(pw_main_loop_get_loop(loop), nullptr, 0);
    auto *core = pw_context_connect(context, nullptr, 0);
    pw_loop_add_signal(pw_main_loop_get_loop(loop), SIGUSR1, toggleJack, &card);
    const spa_dict_item names[]{{"media.class", "Audio/Device"}, {"device.api", "test"},
                                {"device.name", "jack-probe"}, {"device.description", "Shared jack"}};
    const spa_dict props = SPA_DICT_INIT_ARRAY(names);
    if (!core || !pw_core_export(core, SPA_TYPE_INTERFACE_Device, &props, &card.device, 0))
        return 1;
    return pw_main_loop_run(loop);
}
