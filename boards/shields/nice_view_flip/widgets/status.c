/*
 *
 * Copyright (c) 2025 The ZMK Contributors
 * SPDX-License-Identifier: MIT
 *
 */

#include <zephyr/kernel.h>

#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <zmk/battery.h>
#include <zmk/display.h>
#include "status.h"
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/wpm_state_changed.h>
#include <zmk/wpm.h>
#include <zmk/events/hid_indicators_changed.h>
#include <zmk/hid_indicators.h>

static bool caps_on; /* ist Caps Lock aktiv? */
#include <zmk/usb.h>
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/keymap.h>

static sys_slist_t widgets = SYS_SLIST_STATIC_INIT(&widgets);

struct output_status_state {
    struct zmk_endpoint_instance selected_endpoint;
    int active_profile_index;
    bool active_profile_connected;
    bool active_profile_bonded;
    bool profiles_connected[NICEVIEW_PROFILE_COUNT];
    bool profiles_bonded[NICEVIEW_PROFILE_COUNT];
};

struct layer_status_state {
    zmk_keymap_layer_index_t index;
    const char *label;
};

/* ---------- Oben: Verbindung und Akku ---------- */
static void draw_top(lv_obj_t *widget, lv_color_t cbuf[], const struct status_state *state) {
    lv_obj_t *canvas = lv_obj_get_child(widget, 0);

    lv_draw_label_dsc_t small;
    init_label_dsc(&small, LVGL_FOREGROUND, &lv_font_montserrat_16, LV_TEXT_ALIGN_CENTER);
    lv_draw_label_dsc_t percent;
    init_label_dsc(&percent, LVGL_FOREGROUND, &lv_font_montserrat_14, LV_TEXT_ALIGN_RIGHT);
    lv_draw_label_dsc_t big;
    init_label_dsc(&big, LVGL_FOREGROUND, &lv_font_montserrat_18, LV_TEXT_ALIGN_CENTER);
    lv_draw_rect_dsc_t black;
    init_rect_dsc(&black, LVGL_BACKGROUND);
    lv_draw_rect_dsc_t white;
    init_rect_dsc(&white, LVGL_FOREGROUND);

    lv_canvas_draw_rect(canvas, 0, 0, CANVAS_SIZE, CANVAS_SIZE, &black);

    /* Verbindung: USB, verbunden, nicht verbunden oder Kopplungsmodus (Zahnrad) */
    const char *symbol = LV_SYMBOL_USB;
    if (state->selected_endpoint.transport == ZMK_TRANSPORT_BLE) {
        if (!state->active_profile_bonded) {
            symbol = LV_SYMBOL_SETTINGS;
        } else if (state->active_profile_connected) {
            symbol = LV_SYMBOL_BLUETOOTH;
        } else {
            symbol = LV_SYMBOL_CLOSE;
        }
    }
    /* Leiste oben: links Verbindung, rechts Akku */
    lv_canvas_draw_text(canvas, 0, 1, 16, &small, symbol);

    if (state->charging) {
        lv_canvas_draw_text(canvas, 16, 1, 16, &small, LV_SYMBOL_CHARGE);
    } else {
        /* kleines Akku-Symbol: 12 x 9 Pixel */
        lv_canvas_draw_rect(canvas, 17, 5, 12, 9, &white);
        lv_canvas_draw_rect(canvas, 18, 6, 10, 7, &black);
        lv_canvas_draw_rect(canvas, 29, 7, 2, 5, &white);
        lv_canvas_draw_rect(canvas, 19, 7, state->battery * 8 / 100, 5, &white);
    }

    char text[8] = {};
    /* am Kabel kann der Akku nicht gemessen werden */
    if (state->charging) {
        snprintf(text, sizeof(text), "USB");
    } else {
        snprintf(text, sizeof(text), "%d%%", state->battery);
    }
    lv_canvas_draw_text(canvas, 31, 2, 37, &percent, text);

    /* Schriftzug */
    lv_canvas_draw_text(canvas, 0, 25, CANVAS_SIZE, &big, "V360");

    /* Tippgeschwindigkeit (Woerter pro Minute) */
    char wpm_text[10] = {};
    snprintf(wpm_text, sizeof(wpm_text), "W: %d", state->wpm[9]);
    lv_draw_label_dsc_t wpm_dsc;
    init_label_dsc(&wpm_dsc, LVGL_FOREGROUND, &lv_font_montserrat_14, LV_TEXT_ALIGN_CENTER);
    lv_canvas_draw_text(canvas, 0, 48, CANVAS_SIZE, &wpm_dsc, wpm_text);

    rotate_canvas(canvas, cbuf);
}

/* ---------- Mitte: Bluetooth-Plaetze 1 2 3 in einer Reihe ---------- */
static void draw_middle(lv_obj_t *widget, lv_color_t cbuf[], const struct status_state *state) {
    lv_obj_t *canvas = lv_obj_get_child(widget, 1);

    lv_draw_rect_dsc_t black;
    init_rect_dsc(&black, LVGL_BACKGROUND);
    lv_draw_arc_dsc_t ring;
    init_arc_dsc(&ring, LVGL_FOREGROUND, 2);
    lv_draw_arc_dsc_t filled;
    init_arc_dsc(&filled, LVGL_FOREGROUND, 10);
    lv_draw_label_dsc_t normal;
    init_label_dsc(&normal, LVGL_FOREGROUND, &lv_font_montserrat_14, LV_TEXT_ALIGN_CENTER);
    lv_draw_label_dsc_t inverted;
    init_label_dsc(&inverted, LVGL_BACKGROUND, &lv_font_montserrat_14, LV_TEXT_ALIGN_CENTER);

    lv_canvas_draw_rect(canvas, 0, 0, CANVAS_SIZE, CANVAS_SIZE, &black);


    for (int i = 0; i < 3; i++) {
        int x = 12 + i * 22; /* Spalte */
        int y = 30;          /* Hoehe der Kreise */
        bool selected = i == state->active_profile_index;

        if (selected) {
            lv_canvas_draw_arc(canvas, x, y, 10, 0, 359, &filled);
        } else if (state->profiles_connected[i]) {
            lv_canvas_draw_arc(canvas, x, y, 10, 0, 360, &ring);
        } else if (state->profiles_bonded[i]) {
            for (int j = 0; j < 6; j++) {
                lv_canvas_draw_arc(canvas, x, y, 10, j * 60 + 12, j * 60 + 48, &ring);
            }
        }

        char label[2];
        snprintf(label, sizeof(label), "%d", i + 1);
        lv_canvas_draw_text(canvas, x - 8, y - 8, 16, selected ? &inverted : &normal, label);
    }

    /* Caps-Lock-Anzeige: heller Kasten, nur wenn aktiv */
    if (caps_on) {
        lv_draw_rect_dsc_t box;
        init_rect_dsc(&box, LVGL_FOREGROUND);
        box.radius = 4;
        lv_canvas_draw_rect(canvas, 10, 48, 48, 18, &box);
        lv_canvas_draw_text(canvas, 0, 49, CANVAS_SIZE, &inverted, "CAPS");
    }

    rotate_canvas(canvas, cbuf);
}

/* ---------- Unten: Name der Ebene als Balken (nur 24 Pixel sichtbar) ---------- */
static void draw_bottom(lv_obj_t *widget, lv_color_t cbuf[], const struct status_state *state) {
    lv_obj_t *canvas = lv_obj_get_child(widget, 2);

    lv_draw_rect_dsc_t black;
    init_rect_dsc(&black, LVGL_BACKGROUND);
    lv_draw_rect_dsc_t bar;
    init_rect_dsc(&bar, LVGL_FOREGROUND);
    bar.radius = 6;
    lv_draw_label_dsc_t label;
    init_label_dsc(&label, LVGL_BACKGROUND, &lv_font_montserrat_14, LV_TEXT_ALIGN_CENTER);

    lv_canvas_draw_rect(canvas, 0, 0, CANVAS_SIZE, CANVAS_SIZE, &black);
    lv_canvas_draw_rect(canvas, 4, 1, 60, 21, &bar);

    char text[12] = {};
    if (state->layer_label == NULL || strlen(state->layer_label) == 0) {
        snprintf(text, sizeof(text), "Ebene %d", state->layer_index);
        lv_canvas_draw_text(canvas, 0, 4, CANVAS_SIZE, &label, text);
    } else {
        lv_canvas_draw_text(canvas, 0, 4, CANVAS_SIZE, &label, state->layer_label);
    }

    rotate_canvas(canvas, cbuf);
}

static void set_battery_status(struct zmk_widget_status *widget,
                               struct battery_status_state state) {
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    widget->state.charging = state.usb_present;
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */

    #if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    widget->state.battery = smooth_battery(state.level, state.usb_present);
#else
    widget->state.battery = smooth_battery(state.level, false);
#endif

    draw_top(widget->obj, widget->cbuf, &widget->state);
}

static void battery_status_update_cb(struct battery_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_battery_status(widget, state); }
}

static struct battery_status_state battery_status_get_state(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *ev = as_zmk_battery_state_changed(eh);

    return (struct battery_status_state){
        .level = (ev != NULL) ? ev->state_of_charge : zmk_battery_state_of_charge(),
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
        .usb_present = zmk_usb_is_powered(),
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */
    };
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_battery_status, struct battery_status_state,
                            battery_status_update_cb, battery_status_get_state)

ZMK_SUBSCRIPTION(widget_battery_status, zmk_battery_state_changed);
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_battery_status, zmk_usb_conn_state_changed);
#endif /* IS_ENABLED(CONFIG_USB_DEVICE_STACK) */

static void set_output_status(struct zmk_widget_status *widget,
                              const struct output_status_state *state) {
    widget->state.selected_endpoint = state->selected_endpoint;
    widget->state.active_profile_index = state->active_profile_index;
    widget->state.active_profile_connected = state->active_profile_connected;
    widget->state.active_profile_bonded = state->active_profile_bonded;
    for (int i = 0; i < NICEVIEW_PROFILE_COUNT; ++i) {
        widget->state.profiles_connected[i] = state->profiles_connected[i];
        widget->state.profiles_bonded[i] = state->profiles_bonded[i];
    }

    draw_top(widget->obj, widget->cbuf, &widget->state);
    draw_middle(widget->obj, widget->cbuf2, &widget->state);
}

static void output_status_update_cb(struct output_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_output_status(widget, &state); }
}

static struct output_status_state output_status_get_state(const zmk_event_t *_eh) {
    struct output_status_state state = {
        .selected_endpoint = zmk_endpoints_selected(),
        .active_profile_index = zmk_ble_active_profile_index(),
        .active_profile_connected = zmk_ble_active_profile_is_connected(),
        .active_profile_bonded = !zmk_ble_active_profile_is_open(),
    };
    for (int i = 0; i < MIN(NICEVIEW_PROFILE_COUNT, ZMK_BLE_PROFILE_COUNT); ++i) {
        state.profiles_connected[i] = zmk_ble_profile_is_connected(i);
        state.profiles_bonded[i] = !zmk_ble_profile_is_open(i);
    }
    return state;
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_output_status, struct output_status_state,
                            output_status_update_cb, output_status_get_state)
ZMK_SUBSCRIPTION(widget_output_status, zmk_endpoint_changed);

#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(widget_output_status, zmk_usb_conn_state_changed);
#endif
#if defined(CONFIG_ZMK_BLE)
ZMK_SUBSCRIPTION(widget_output_status, zmk_ble_active_profile_changed);
#endif

static void set_layer_status(struct zmk_widget_status *widget, struct layer_status_state state) {
    widget->state.layer_index = state.index;
    widget->state.layer_label = state.label;

    draw_bottom(widget->obj, widget->cbuf3, &widget->state);
}

static void layer_status_update_cb(struct layer_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) { set_layer_status(widget, state); }
}

static struct layer_status_state layer_status_get_state(const zmk_event_t *eh) {
    zmk_keymap_layer_index_t index = zmk_keymap_highest_layer_active();
    return (struct layer_status_state){
        .index = index, .label = zmk_keymap_layer_name(zmk_keymap_layer_index_to_id(index))};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_layer_status, struct layer_status_state, layer_status_update_cb,
                            layer_status_get_state)

ZMK_SUBSCRIPTION(widget_layer_status, zmk_layer_state_changed);

/* Neue Tippgeschwindigkeit: speichern und oberes Feld neu zeichnen */
struct wpm_status_state {
    uint8_t wpm;
};

static void wpm_status_update_cb(struct wpm_status_state state) {
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        widget->state.wpm[9] = state.wpm;
        draw_top(widget->obj, widget->cbuf, &widget->state);
    }
}

static struct wpm_status_state wpm_status_get_state(const zmk_event_t *eh) {
    return (struct wpm_status_state){.wpm = zmk_wpm_get_state()};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_wpm_status, struct wpm_status_state, wpm_status_update_cb,
                            wpm_status_get_state)
ZMK_SUBSCRIPTION(widget_wpm_status, zmk_wpm_state_changed);

/* Caps Lock hat sich geaendert: mittleres Feld neu zeichnen */
struct caps_status_state {
    bool caps;
};

static void caps_status_update_cb(struct caps_status_state state) {
    caps_on = state.caps;
    struct zmk_widget_status *widget;
    SYS_SLIST_FOR_EACH_CONTAINER(&widgets, widget, node) {
        draw_middle(widget->obj, widget->cbuf2, &widget->state);
    }
}

static struct caps_status_state caps_status_get_state(const zmk_event_t *eh) {
    /* Bit 1 = Caps Lock */
    return (struct caps_status_state){
        .caps = (zmk_hid_indicators_get_current_profile() & 0x02) != 0};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_caps_status, struct caps_status_state, caps_status_update_cb,
                            caps_status_get_state)
ZMK_SUBSCRIPTION(widget_caps_status, zmk_hid_indicators_changed);

/* Display: drei Felder (top, middle, bottom). Die Zahlen unten sind ihre Positionen. */
int zmk_widget_status_init(struct zmk_widget_status *widget, lv_obj_t *parent) {
    widget->obj = lv_obj_create(parent);
    lv_obj_set_size(widget->obj, 160, 68);
    lv_obj_t *top = lv_canvas_create(widget->obj);
    lv_obj_align(top, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_canvas_set_buffer(top, widget->cbuf, CANVAS_SIZE, CANVAS_SIZE, LV_IMG_CF_TRUE_COLOR);
    lv_obj_t *middle = lv_canvas_create(widget->obj);
    lv_obj_align(middle, LV_ALIGN_TOP_LEFT, 68, 0);
    lv_canvas_set_buffer(middle, widget->cbuf2, CANVAS_SIZE, CANVAS_SIZE, LV_IMG_CF_TRUE_COLOR);
    lv_obj_t *bottom = lv_canvas_create(widget->obj);
    lv_obj_align(bottom, LV_ALIGN_TOP_LEFT, 136, 0);
    lv_canvas_set_buffer(bottom, widget->cbuf3, CANVAS_SIZE, CANVAS_SIZE, LV_IMG_CF_TRUE_COLOR);

    sys_slist_append(&widgets, &widget->node);
    widget_battery_status_init();
    widget_output_status_init();
    widget_layer_status_init();
    widget_wpm_status_init();
    widget_caps_status_init();

    return 0;
}

lv_obj_t *zmk_widget_status_obj(struct zmk_widget_status *widget) { return widget->obj; }
