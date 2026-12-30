/*
 * &sleep_now: legt beide Haelften schlafen, Aufwachen per Tastendruck.
 * Ausserdem schickt die linke Seite die rechte mit, wenn sie selbst
 * automatisch einschlaeft.
 */
#define DT_DRV_COMPAT zmk_behavior_sleep_now

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/poweroff.h>
#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/pm.h>

#define IS_CENTRAL (IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))

#if IS_CENTRAL
#include <zmk/event_manager.h>
#include <zmk/events/activity_state_changed.h>
#include <zmk/split/central.h>
#endif

static void sleep_work_handler(struct k_work *work) {
    if (zmk_pm_suspend_devices() < 0) {
        zmk_pm_resume_devices();
        return;
    }
    sys_poweroff();
}

static K_WORK_DELAYABLE_DEFINE(sleep_work, sleep_work_handler);

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    /* 2 Sekunden warten, damit alle Tasten wieder losgelassen sind */
    k_work_schedule(&sleep_work, K_SECONDS(2));
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &api);

#if IS_CENTRAL
/* Automatischer Schlaf links: die rechte Seite mitschicken */
static int sleep_listener(const zmk_event_t *eh) {
    const struct zmk_activity_state_changed *ev = as_zmk_activity_state_changed(eh);
    if (ev != NULL && ev->state == ZMK_ACTIVITY_SLEEP) {
        struct zmk_behavior_binding binding = {.behavior_dev = DEVICE_DT_NAME(DT_DRV_INST(0))};
        struct zmk_behavior_binding_event event = {.position = 0, .timestamp = k_uptime_get()};
        zmk_split_central_invoke_behavior(0, &binding, event, true);
        k_msleep(300); /* Zeit zum Senden */
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(sleep_sync, sleep_listener);
ZMK_SUBSCRIPTION(sleep_sync, zmk_activity_state_changed);
#endif
