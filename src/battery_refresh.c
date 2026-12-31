/* Nach dem Abstecken des Kabels den Akku neu messen (nach 3 und 20 Sekunden),
 * auch wenn gerade niemand tippt. */
#include <zephyr/kernel.h>
#include <zmk/event_manager.h>
#include <zmk/events/usb_conn_state_changed.h>
#include <zmk/usb.h>

extern struct k_work battery_work; /* Messauftrag aus ZMK (src/battery.c) */

static void refresh_handler(struct k_work *work) {
    if (!zmk_usb_is_powered()) {
        k_work_submit(&battery_work);
    }
}

static K_WORK_DELAYABLE_DEFINE(refresh_soon, refresh_handler);
static K_WORK_DELAYABLE_DEFINE(refresh_later, refresh_handler);

static int usb_listener(const zmk_event_t *eh) {
    if (!zmk_usb_is_powered()) {
        k_work_reschedule(&refresh_soon, K_SECONDS(3));
        k_work_reschedule(&refresh_later, K_SECONDS(20));
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_refresh, usb_listener);
ZMK_SUBSCRIPTION(battery_refresh, zmk_usb_conn_state_changed);
