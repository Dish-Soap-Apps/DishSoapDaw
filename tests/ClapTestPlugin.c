#include <clap/clap.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/gui.h>
#include <clap/ext/latency.h>
#include <clap/ext/note-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <clap/ext/tail.h>
#include <clap/factory/plugin-factory.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct test_plugin
{
    clap_plugin_t plugin;
    const clap_host_t* host;
    double gain;
    double tone;
    double expression_gain;
    bool alternate;
    bool pending_alternate;
    bool has_pending_alternate;
    bool alternate_ports;
    bool pending_alternate_ports;
    bool has_pending_alternate_ports;
    bool midi2_ports;
    bool pending_midi2_ports;
    bool has_pending_midi2_ports;
    bool is_active;
    bool flush_seen;
    bool gui_created;
    bool gui_visible;
    bool gui_floating;
    bool gui_parented;
    uint32_t gui_width;
    uint32_t gui_height;
} test_plugin_t;

static const char* features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_STEREO,
    NULL
};

static const clap_plugin_descriptor_t descriptor = {
    CLAP_VERSION_INIT,
    "org.dishsoap.tests.clap-gain",
    "Dish Soap Test CLAP Gain",
    "Dish Soap Tests",
    "https://example.invalid",
    "",
    "",
    "1.0.0",
    "Deterministic gain used by the CLAP host gate",
    features
};

static uint32_t CLAP_ABI audio_count (const clap_plugin_t* plugin, bool input)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    return ! input && self->alternate_ports ? 2u : 1u;
}

static bool CLAP_ABI audio_get (const clap_plugin_t* plugin, uint32_t index,
                                bool input, clap_audio_port_info_t* info)
{
    (void) plugin;
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    if (info == NULL || index >= (! input && self->alternate_ports ? 2u : 1u)) return false;
    memset (info, 0, sizeof (*info));
    info->id = input ? 0 : 1 + index;
    snprintf (info->name, sizeof (info->name), "%s",
              input ? "Input" : (index == 0 ? "Output" : "Aux Output"));
    info->flags = index == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = input ? 1 : 0;
    return true;
}

static const clap_plugin_audio_ports_t audio_ports = { audio_count, audio_get };

static uint32_t CLAP_ABI note_count (const clap_plugin_t* plugin, bool input)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    return ! input && self->alternate_ports ? 0u : 1u;
}

static bool CLAP_ABI note_get (const clap_plugin_t* plugin, uint32_t index,
                               bool input, clap_note_port_info_t* info)
{
    (void) plugin;
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    if (index != 0 || info == NULL || (! input && self->alternate_ports)) return false;
    memset (info, 0, sizeof (*info));
    info->id = 0;
    info->supported_dialects = self->midi2_ports
        ? CLAP_NOTE_DIALECT_MIDI2
        : CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = self->midi2_ports
        ? CLAP_NOTE_DIALECT_MIDI2 : CLAP_NOTE_DIALECT_CLAP;
    snprintf (info->name, sizeof (info->name), "%s", input ? "MIDI In" : "MIDI Out");
    return true;
}

static const clap_plugin_note_ports_t note_ports = { note_count, note_get };

static uint32_t CLAP_ABI params_count (const clap_plugin_t* plugin)
{
    return ((const test_plugin_t*) plugin->plugin_data)->alternate ? 2u : 1u;
}

static bool CLAP_ABI params_get_info (const clap_plugin_t* plugin, uint32_t index,
                                      clap_param_info_t* info)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    if (info == NULL || index >= (self->alternate ? 2u : 1u)) return false;
    memset (info, 0, sizeof (*info));
    info->id = index == 0 ? 1 : 2;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE;
    snprintf (info->name, sizeof (info->name), "%s", index == 0 ? "Gain" : "Tone");
    info->min_value = 0.0;
    info->max_value = 1.0;
    info->default_value = index == 0 ? 0.5 : 0.25;
    return true;
}

static bool CLAP_ABI params_get_value (const clap_plugin_t* plugin, clap_id id, double* value)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    if (value == NULL || (id != 1 && (id != 2 || ! self->alternate))) return false;
    *value = id == 1 ? self->gain : self->tone;
    return true;
}

static bool CLAP_ABI params_value_to_text (const clap_plugin_t* plugin, clap_id id,
                                           double value, char* output, uint32_t capacity)
{
    (void) plugin;
    if ((id != 1 && id != 2) || output == NULL || capacity == 0) return false;
    snprintf (output, capacity, "%.3f", value);
    return true;
}

static bool CLAP_ABI params_text_to_value (const clap_plugin_t* plugin, clap_id id,
                                           const char* input, double* value)
{
    (void) plugin;
    if ((id != 1 && id != 2) || input == NULL || value == NULL) return false;
    *value = strtod (input, NULL);
    return true;
}

static void apply_events (test_plugin_t* self, const clap_input_events_t* events)
{
    if (events == NULL) return;
    const uint32_t count = events->size (events);
    for (uint32_t i = 0; i < count; ++i)
    {
        const clap_event_header_t* header = events->get (events, i);
        if (header != NULL && header->space_id == CLAP_CORE_EVENT_SPACE_ID
            && header->type == CLAP_EVENT_PARAM_VALUE
            && header->size >= sizeof (clap_event_param_value_t))
        {
            const clap_event_param_value_t* event = (const clap_event_param_value_t*) header;
            if (event->param_id == 1) self->gain = event->value;
            if (event->param_id == 2 && self->alternate) self->tone = event->value;
        }
        else if (header != NULL && header->space_id == CLAP_CORE_EVENT_SPACE_ID
                 && header->type == CLAP_EVENT_NOTE_EXPRESSION
                 && header->size >= sizeof (clap_event_note_expression_t))
        {
            const clap_event_note_expression_t* event =
                (const clap_event_note_expression_t*) header;
            if (event->expression_id == CLAP_NOTE_EXPRESSION_BRIGHTNESS)
                self->expression_gain = event->value;
        }
        else if (header != NULL && header->space_id == CLAP_CORE_EVENT_SPACE_ID
                 && header->type == CLAP_EVENT_MIDI2
                 && header->size >= sizeof (clap_event_midi2_t))
        {
            const clap_event_midi2_t* event = (const clap_event_midi2_t*) header;
            const uint32_t first = event->data[0];
            if ((first >> 28) == 0x4u && ((first >> 20) & 0x0fu) == 0x0bu
                && ((first >> 8) & 0x7fu) == 74u)
                self->expression_gain = (double) event->data[1] / 4294967295.0;
        }
    }
}

static void CLAP_ABI params_flush (const clap_plugin_t* plugin,
                                   const clap_input_events_t* input,
                                   const clap_output_events_t* output)
{
    (void) output;
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    apply_events (self, input);
    self->flush_seen = true;
}

static const clap_plugin_params_t params = {
    params_count, params_get_info, params_get_value,
    params_value_to_text, params_text_to_value, params_flush
};

static bool CLAP_ABI state_save (const clap_plugin_t* plugin, const clap_ostream_t* stream)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    const uint8_t alternate = (self->alternate ? 1u : 0u)
        | (self->alternate_ports ? 2u : 0u)
        | (self->midi2_ports ? 4u : 0u);
    return stream != NULL
        && stream->write (stream, &self->gain, sizeof (self->gain)) == sizeof (self->gain)
        && stream->write (stream, &alternate, sizeof (alternate)) == sizeof (alternate);
}

static bool CLAP_ABI state_load (const clap_plugin_t* plugin, const clap_istream_t* stream)
{
    double gain = 0.0;
    uint8_t alternate = 0;
    if (stream == NULL
        || stream->read (stream, &gain, sizeof (gain)) != sizeof (gain)
        || stream->read (stream, &alternate, sizeof (alternate)) != sizeof (alternate))
        return false;
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    self->gain = gain;
    const bool wanted = (alternate & 1u) != 0;
    const bool wanted_ports = (alternate & 2u) != 0;
    const bool wanted_midi2_ports = (alternate & 4u) != 0;
    if ((alternate & 0x80u) != 0)
    {
        self->flush_seen = false;
        const clap_host_params_t* host_params = (const clap_host_params_t*)
            self->host->get_extension (self->host, CLAP_EXT_PARAMS);
        if (host_params != NULL) host_params->request_flush (self->host);
    }
    const clap_host_gui_t* host_gui = (const clap_host_gui_t*)
        self->host->get_extension (self->host, CLAP_EXT_GUI);
    if (host_gui != NULL)
    {
        if ((alternate & 0x40u) != 0) host_gui->request_hide (self->host);
        if ((alternate & 0x20u) != 0) host_gui->request_show (self->host);
        if ((alternate & 0x10u) != 0) host_gui->closed (self->host, false);
        if ((alternate & 0x08u) != 0)
        {
            self->gui_width = 640;
            self->gui_height = 320;
            host_gui->request_resize (self->host, self->gui_width, self->gui_height);
        }
    }
    const bool parameter_topology_changed = wanted != self->alternate;
    const bool port_topology_changed = wanted_ports != self->alternate_ports;
    const bool note_dialect_changed = wanted_midi2_ports != self->midi2_ports;
    if (parameter_topology_changed)
    {
        if (self->is_active)
        {
            self->pending_alternate = wanted;
            self->has_pending_alternate = true;
            self->host->request_restart (self->host);
        }
        else
        {
            self->alternate = wanted;
            const clap_host_params_t* host_params = (const clap_host_params_t*)
                self->host->get_extension (self->host, CLAP_EXT_PARAMS);
            if (host_params != NULL)
                host_params->rescan (self->host, CLAP_PARAM_RESCAN_ALL);
        }
    }
    if (port_topology_changed)
    {
        if (self->is_active)
        {
            self->pending_alternate_ports = wanted_ports;
            self->has_pending_alternate_ports = true;
            self->host->request_restart (self->host);
        }
        else
        {
            self->alternate_ports = wanted_ports;
            const clap_host_audio_ports_t* host_audio = (const clap_host_audio_ports_t*)
                self->host->get_extension (self->host, CLAP_EXT_AUDIO_PORTS);
            if (host_audio != NULL)
                host_audio->rescan (self->host, CLAP_AUDIO_PORTS_RESCAN_LIST
                                                 | CLAP_AUDIO_PORTS_RESCAN_CHANNEL_COUNT);
            const clap_host_note_ports_t* host_notes = (const clap_host_note_ports_t*)
                self->host->get_extension (self->host, CLAP_EXT_NOTE_PORTS);
            if (host_notes != NULL)
                host_notes->rescan (self->host, CLAP_NOTE_PORTS_RESCAN_ALL);
        }
    }
    if (note_dialect_changed)
    {
        if (self->is_active)
        {
            self->pending_midi2_ports = wanted_midi2_ports;
            self->has_pending_midi2_ports = true;
            self->host->request_restart (self->host);
        }
        else
        {
            self->midi2_ports = wanted_midi2_ports;
            const clap_host_note_ports_t* host_notes = (const clap_host_note_ports_t*)
                self->host->get_extension (self->host, CLAP_EXT_NOTE_PORTS);
            if (host_notes != NULL)
                host_notes->rescan (self->host, CLAP_NOTE_PORTS_RESCAN_ALL);
        }
    }
    if (! parameter_topology_changed && ! port_topology_changed && ! note_dialect_changed)
    {
        const clap_host_params_t* host_params = (const clap_host_params_t*)
            self->host->get_extension (self->host, CLAP_EXT_PARAMS);
        if (host_params != NULL) host_params->rescan (self->host, CLAP_PARAM_RESCAN_VALUES);
    }
    return true;
}

static const clap_plugin_state_t state = { state_save, state_load };

static bool CLAP_ABI plugin_init (const clap_plugin_t* plugin) { (void) plugin; return true; }
static void CLAP_ABI plugin_destroy (const clap_plugin_t* plugin) { free (plugin->plugin_data); }
static bool CLAP_ABI plugin_activate (const clap_plugin_t* plugin, double rate,
                                      uint32_t minimum, uint32_t maximum)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    const clap_host_latency_t* host_latency = (const clap_host_latency_t*)
        self->host->get_extension (self->host, CLAP_EXT_LATENCY);
    if (host_latency != NULL) host_latency->changed (self->host);
    self->is_active = true;
    (void) minimum;
    return rate > 0.0 && maximum > 0;
}
static void CLAP_ABI plugin_deactivate (const clap_plugin_t* plugin)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    self->is_active = false;
    if (self->has_pending_alternate)
    {
        self->alternate = self->pending_alternate;
        self->has_pending_alternate = false;
        const clap_host_params_t* host_params = (const clap_host_params_t*)
            self->host->get_extension (self->host, CLAP_EXT_PARAMS);
        if (host_params != NULL) host_params->rescan (self->host, CLAP_PARAM_RESCAN_ALL);
    }
    if (self->has_pending_alternate_ports)
    {
        self->alternate_ports = self->pending_alternate_ports;
        self->has_pending_alternate_ports = false;
        const clap_host_audio_ports_t* host_audio = (const clap_host_audio_ports_t*)
            self->host->get_extension (self->host, CLAP_EXT_AUDIO_PORTS);
        if (host_audio != NULL)
            host_audio->rescan (self->host, CLAP_AUDIO_PORTS_RESCAN_LIST
                                             | CLAP_AUDIO_PORTS_RESCAN_CHANNEL_COUNT);
        const clap_host_note_ports_t* host_notes = (const clap_host_note_ports_t*)
            self->host->get_extension (self->host, CLAP_EXT_NOTE_PORTS);
        if (host_notes != NULL)
            host_notes->rescan (self->host, CLAP_NOTE_PORTS_RESCAN_ALL);
    }
    if (self->has_pending_midi2_ports)
    {
        self->midi2_ports = self->pending_midi2_ports;
        self->has_pending_midi2_ports = false;
        const clap_host_note_ports_t* host_notes = (const clap_host_note_ports_t*)
            self->host->get_extension (self->host, CLAP_EXT_NOTE_PORTS);
        if (host_notes != NULL)
            host_notes->rescan (self->host, CLAP_NOTE_PORTS_RESCAN_ALL);
    }
}
static bool CLAP_ABI plugin_start (const clap_plugin_t* plugin) { (void) plugin; return true; }
static void CLAP_ABI plugin_stop (const clap_plugin_t* plugin) { (void) plugin; }
static void CLAP_ABI plugin_reset (const clap_plugin_t* plugin) { (void) plugin; }

static uint32_t CLAP_ABI latency_get (const clap_plugin_t* plugin)
{
    return ((const test_plugin_t*) plugin->plugin_data)->alternate ? 128u : 0u;
}
static const clap_plugin_latency_t latency = { latency_get };

static uint32_t CLAP_ABI tail_get (const clap_plugin_t* plugin)
{
    return ((const test_plugin_t*) plugin->plugin_data)->alternate ? 48000u : 0u;
}
static const clap_plugin_tail_t tail = { tail_get };

static const char* gui_platform_api (void)
{
   #if defined (__APPLE__)
    return CLAP_WINDOW_API_COCOA;
   #elif defined (_WIN32)
    return CLAP_WINDOW_API_WIN32;
   #else
    return CLAP_WINDOW_API_X11;
   #endif
}

static bool CLAP_ABI gui_is_api_supported (const clap_plugin_t* plugin,
                                            const char* api, bool floating)
{
    (void) plugin;
    (void) floating;
    return api != NULL && strcmp (api, gui_platform_api()) == 0;
}

static bool CLAP_ABI gui_get_preferred_api (const clap_plugin_t* plugin,
                                             const char** api, bool* floating)
{
    (void) plugin;
    if (api == NULL || floating == NULL) return false;
    *api = gui_platform_api();
    *floating = false;
    return true;
}

static bool CLAP_ABI gui_create (const clap_plugin_t* plugin, const char* api, bool floating)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    if (! gui_is_api_supported (plugin, api, floating) || self->gui_created) return false;
    if (self->host->get_extension (self->host, CLAP_EXT_GUI) == NULL) return false;
    self->gui_created = true;
    self->gui_floating = floating;
    self->gui_width = 480;
    self->gui_height = 240;
    return true;
}

static void CLAP_ABI gui_destroy (const clap_plugin_t* plugin)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    self->gui_visible = false;
    self->gui_created = false;
    self->gui_parented = false;
}

static bool CLAP_ABI gui_set_scale (const clap_plugin_t* plugin, double scale)
{ (void) plugin; (void) scale; return true; }
static bool CLAP_ABI gui_get_size (const clap_plugin_t* plugin, uint32_t* width, uint32_t* height)
{
    const test_plugin_t* self = (const test_plugin_t*) plugin->plugin_data;
    if (width == NULL || height == NULL) return false;
    *width = self->gui_width; *height = self->gui_height; return true;
}
static bool CLAP_ABI gui_can_resize (const clap_plugin_t* plugin)
{ (void) plugin; return true; }
static bool CLAP_ABI gui_get_resize_hints (const clap_plugin_t* plugin,
                                           clap_gui_resize_hints_t* hints)
{
    (void) plugin;
    if (hints == NULL) return false;
    memset (hints, 0, sizeof (*hints));
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = true;
    hints->aspect_ratio_width = 2;
    hints->aspect_ratio_height = 1;
    return true;
}
static bool CLAP_ABI gui_adjust_size (const clap_plugin_t* plugin,
                                      uint32_t* width, uint32_t* height)
{
    (void) plugin;
    if (width == NULL || height == NULL) return false;
    if (*width < 64) *width = 64;
    *height = *width / 2;
    return true;
}
static bool CLAP_ABI gui_set_size (const clap_plugin_t* plugin, uint32_t width, uint32_t height)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    if (! self->gui_created || self->gui_floating || width < 64 || height < 32) return false;
    self->gui_width = width;
    self->gui_height = height;
    return true;
}
static bool CLAP_ABI gui_set_parent (const clap_plugin_t* plugin, const clap_window_t* window)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    if (! self->gui_created || self->gui_floating || window == NULL
        || window->api == NULL || strcmp (window->api, gui_platform_api()) != 0)
        return false;
   #if defined (__APPLE__)
    if (window->cocoa == NULL) return false;
   #elif defined (_WIN32)
    if (window->win32 == NULL) return false;
   #else
    if (window->x11 == 0) return false;
   #endif
    self->gui_parented = true;
    return true;
}
static bool CLAP_ABI gui_set_transient (const clap_plugin_t* plugin,
                                        const clap_window_t* window)
{ (void) plugin; return window != NULL; }
static void CLAP_ABI gui_suggest_title (const clap_plugin_t* plugin, const char* title)
{ (void) plugin; (void) title; }
static bool CLAP_ABI gui_show (const clap_plugin_t* plugin)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    if (! self->gui_created || (! self->gui_floating && ! self->gui_parented)) return false;
    self->gui_visible = true;
    return true;
}
static bool CLAP_ABI gui_hide (const clap_plugin_t* plugin)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    if (! self->gui_created) return false;
    self->gui_visible = false;
    return true;
}

static const clap_plugin_gui_t gui = {
    gui_is_api_supported, gui_get_preferred_api, gui_create, gui_destroy,
    gui_set_scale, gui_get_size, gui_can_resize, gui_get_resize_hints,
    gui_adjust_size, gui_set_size, gui_set_parent, gui_set_transient,
    gui_suggest_title, gui_show, gui_hide
};

static clap_process_status CLAP_ABI plugin_process (const clap_plugin_t* plugin,
                                                    const clap_process_t* process)
{
    test_plugin_t* self = (test_plugin_t*) plugin->plugin_data;
    apply_events (self, process->in_events);
    if (process->in_events != NULL && process->out_events != NULL)
    {
        const uint32_t event_count = process->in_events->size (process->in_events);
        for (uint32_t i = 0; i < event_count; ++i)
        {
            const clap_event_header_t* event = process->in_events->get (process->in_events, i);
            if (event != NULL && event->space_id == CLAP_CORE_EVENT_SPACE_ID
                && (event->type == CLAP_EVENT_MIDI || event->type == CLAP_EVENT_MIDI_SYSEX
                    || event->type == CLAP_EVENT_MIDI2
                    || event->type == CLAP_EVENT_NOTE_ON || event->type == CLAP_EVENT_NOTE_OFF
                    || event->type == CLAP_EVENT_NOTE_EXPRESSION))
                process->out_events->try_push (process->out_events, event);
        }
    }
    if (process->audio_inputs_count == 0 || process->audio_outputs_count == 0)
        return CLAP_PROCESS_CONTINUE;
    const clap_audio_buffer_t* input = &process->audio_inputs[0];
    clap_audio_buffer_t* output = &process->audio_outputs[0];
    const uint32_t channels = input->channel_count < output->channel_count
        ? input->channel_count : output->channel_count;
    /* A transport-aware block gets an extra deterministic attenuation. This lets
       the host test verify the complete CLAP transport mapping through real DSP. */
    const uint32_t transport_flags = CLAP_TRANSPORT_HAS_TEMPO
        | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE
        | CLAP_TRANSPORT_HAS_TIME_SIGNATURE | CLAP_TRANSPORT_IS_PLAYING
        | CLAP_TRANSPORT_IS_RECORDING | CLAP_TRANSPORT_IS_LOOP_ACTIVE;
    const bool transport_ok = process->transport != NULL
        && (process->transport->flags & transport_flags) == transport_flags
        && process->transport->tempo == 137.0
        && process->transport->song_pos_beats == 12LL * CLAP_BEATTIME_FACTOR
                                                  + CLAP_BEATTIME_FACTOR / 2
        && process->transport->song_pos_seconds == 4LL * CLAP_SECTIME_FACTOR
                                                    + CLAP_SECTIME_FACTOR / 4
        && process->transport->loop_start_beats == 8LL * CLAP_BEATTIME_FACTOR
        && process->transport->loop_end_beats == 16LL * CLAP_BEATTIME_FACTOR
        && process->transport->bar_start == 12LL * CLAP_BEATTIME_FACTOR
        && process->transport->bar_number == 3
        && process->transport->tsig_num == 7
        && process->transport->tsig_denom == 8;
    const float transport_gain = transport_ok ? 0.25f : 1.0f;
    const float flush_gain = self->flush_seen ? 0.5f : 1.0f;
    const float gui_gain = self->gui_visible ? 0.125f : 1.0f;
    const float expression_gain = (float) self->expression_gain;
    self->flush_seen = false;
    self->expression_gain = 1.0;
    for (uint32_t channel = 0; channel < channels; ++channel)
        for (uint32_t sample = 0; sample < process->frames_count; ++sample)
            output->data32[channel][sample] = input->data32[channel][sample]
                * (float) self->gain * transport_gain * flush_gain * gui_gain * expression_gain;
    return CLAP_PROCESS_CONTINUE;
}

static const void* CLAP_ABI plugin_extension (const clap_plugin_t* plugin, const char* id)
{
    (void) plugin;
    if (strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audio_ports;
    if (strcmp (id, CLAP_EXT_NOTE_PORTS) == 0) return &note_ports;
    if (strcmp (id, CLAP_EXT_PARAMS) == 0) return &params;
    if (strcmp (id, CLAP_EXT_STATE) == 0) return &state;
    if (strcmp (id, CLAP_EXT_LATENCY) == 0) return &latency;
    if (strcmp (id, CLAP_EXT_TAIL) == 0) return &tail;
    if (strcmp (id, CLAP_EXT_GUI) == 0) return &gui;
    return NULL;
}

static void CLAP_ABI plugin_main_thread (const clap_plugin_t* plugin) { (void) plugin; }

static uint32_t CLAP_ABI factory_count (const clap_plugin_factory_t* factory)
{
    (void) factory;
    return 1;
}
static const clap_plugin_descriptor_t* CLAP_ABI factory_descriptor (
    const clap_plugin_factory_t* factory, uint32_t index)
{
    (void) factory;
    return index == 0 ? &descriptor : NULL;
}
static const clap_plugin_t* CLAP_ABI factory_create (const clap_plugin_factory_t* factory,
                                                     const clap_host_t* host,
                                                     const char* id)
{
    (void) factory;
    if (id == NULL || strcmp (id, descriptor.id) != 0) return NULL;
    test_plugin_t* self = (test_plugin_t*) calloc (1, sizeof (*self));
    if (self == NULL) return NULL;
    self->host = host;
    self->gain = 0.5;
    self->tone = 0.25;
    self->expression_gain = 1.0;
    self->plugin.desc = &descriptor;
    self->plugin.plugin_data = self;
    self->plugin.init = plugin_init;
    self->plugin.destroy = plugin_destroy;
    self->plugin.activate = plugin_activate;
    self->plugin.deactivate = plugin_deactivate;
    self->plugin.start_processing = plugin_start;
    self->plugin.stop_processing = plugin_stop;
    self->plugin.reset = plugin_reset;
    self->plugin.process = plugin_process;
    self->plugin.get_extension = plugin_extension;
    self->plugin.on_main_thread = plugin_main_thread;
    return &self->plugin;
}

static const clap_plugin_factory_t factory = {
    factory_count, factory_descriptor, factory_create
};

static bool CLAP_ABI entry_init (const char* path) { return path != NULL; }
static void CLAP_ABI entry_deinit (void) {}
static const void* CLAP_ABI entry_factory (const char* id)
{
    return id != NULL && strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : NULL;
}

CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
    CLAP_VERSION_INIT, entry_init, entry_deinit, entry_factory
};
