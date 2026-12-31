/*
 * &sleep_now: legt beide Haelften schlafen, Aufwachen per Tastendruck.
 * Ausserdem schickt die linke Seite die rechte mit, wenn sie selbst
 * automatisch einschlaeft.
 */
#define DT_DRV_COMPAT zmk_behavior_sleep_now

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/poweroff.h>
#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/pm.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
#include <zmk/usb.h>
#endif

#define IS_CENTRAL (IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))

#if IS_CENTRAL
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

/* Rechte Seite: eigene Uhr, 5 Minuten + 15 Sekunden Reserve.
 * Normalerweise kommt vorher der Schlafbefehl von links. */
#define RIGHT_IDLE_SECONDS 315
#define MSG_SLEEP 0 /* schlafen */
#define MSG_AWAKE 1 /* links wurde getippt */

#if !IS_CENTRAL
static void idle_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(idle_work, idle_work_handler);

static void restart_idle_timer(void) {
    k_work_reschedule(&idle_work, K_SECONDS(RIGHT_IDLE_SECONDS));
}

static void idle_work_handler(struct k_work *work) {
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    if (zmk_usb_is_powered()) { /* am Kabel nicht schlafen */
        restart_idle_timer();
        return;
    }
#endif
    sleep_work_handler(work);
}

static int idle_init(void) {
    restart_idle_timer();
    return 0;
}
SYS_INIT(idle_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
#endif

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
#if !IS_CENTRAL
    if (binding->param1 == MSG_AWAKE) {
        restart_idle_timer();
        return ZMK_BEHAVIOR_OPAQUE;
    }
#endif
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
static void send_right(uint32_t msg) {
    struct zmk_behavior_binding binding = {.behavior_dev = DEVICE_DT_NAME(DT_DRV_INST(0)),
                                           .param1 = msg};
    struct zmk_behavior_binding_event event = {.position = 0, .timestamp = k_uptime_get()};
    zmk_split_central_invoke_behavior(0, &binding, event, true);
}
#endif

static int sleep_listener(const zmk_event_t *eh) {
#if IS_CENTRAL
    /* links schlaeft automatisch ein: rechts mitschicken */
    const struct zmk_activity_state_changed *act = as_zmk_activity_state_changed(eh);
    if (act != NULL) {
        if (act->state == ZMK_ACTIVITY_SLEEP) {
            send_right(MSG_SLEEP);
            k_msleep(300); /* Zeit zum Senden */
        }
        return ZMK_EV_EVENT_BUBBLE;
    }
#endif
    const struct zmk_position_state_changed *pos = as_zmk_position_state_changed(eh);
    if (pos != NULL) {
#if IS_CENTRAL
        /* Taste links: rechts Bescheid geben, hoechstens alle 5 Sekunden */
        static int64_t last_sent;
        if (pos->source == ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL &&
            k_uptime_get() - last_sent > 5000) {
            last_sent = k_uptime_get();
            send_right(MSG_AWAKE);
        }
#else
        restart_idle_timer();
#endif
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(sleep_sync, sleep_listener);
ZMK_SUBSCRIPTION(sleep_sync, zmk_position_state_changed);
#if IS_CENTRAL
ZMK_SUBSCRIPTION(sleep_sync, zmk_activity_state_changed);
#endif
