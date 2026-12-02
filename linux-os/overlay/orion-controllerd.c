/* ORION Phase 8C — Native evdev Gamepad Chord Daemon (orion-controllerd)
 *
 * Monitors /dev/input/event* gamepads for live ORION Quick-Menu chords:
 *   - BTN_MODE + BTN_TR     -> Toggle ORION Vulkan Overlay HUD
 *   - BTN_MODE + BTN_TL     -> Toggle Performance Governor / FSR
 *   - BTN_MODE + BTN_SELECT -> Toggle Quick-Menu / Sandbox Network Badge
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef enum {
    CHORD_NONE = 0,
    CHORD_TOGGLE_OVERLAY,
    CHORD_TOGGLE_PERFORMANCE,
    CHORD_TOGGLE_QUICKMENU
} chord_action_t;

struct chord_state {
    bool mode_held;
    bool overlay_enabled;
    bool perf_mode;
    bool quickmenu_open;
};

static volatile sig_atomic_t running = 1;

static void handle_sig(int sig) {
    (void)sig;
    running = 0;
}

static chord_action_t process_event(struct chord_state *st, const struct input_event *ev) {
    if (ev->type != EV_KEY) {
        return CHORD_NONE;
    }
    if (ev->code == BTN_MODE) {
        st->mode_held = (ev->value != 0);
        return CHORD_NONE;
    }
    if (!st->mode_held || ev->value != 1) {
        return CHORD_NONE;
    }

    switch (ev->code) {
        case BTN_TR:
            st->overlay_enabled = !st->overlay_enabled;
            return CHORD_TOGGLE_OVERLAY;
        case BTN_TL:
            st->perf_mode = !st->perf_mode;
            return CHORD_TOGGLE_PERFORMANCE;
        case BTN_SELECT:
            st->quickmenu_open = !st->quickmenu_open;
            return CHORD_TOGGLE_QUICKMENU;
        default:
            return CHORD_NONE;
    }
}

static int run_self_test(void) {
    struct chord_state st = {0};
    struct input_event ev = {0};

    /* Press BTN_MODE */
    ev.type = EV_KEY; ev.code = BTN_MODE; ev.value = 1;
    if (process_event(&st, &ev) != CHORD_NONE || !st.mode_held) return 1;

    /* Guide + RB -> Overlay toggle */
    ev.code = BTN_TR; ev.value = 1;
    if (process_event(&st, &ev) != CHORD_TOGGLE_OVERLAY || !st.overlay_enabled) return 2;

    /* Guide + LB -> Performance governor toggle */
    ev.code = BTN_TL; ev.value = 1;
    if (process_event(&st, &ev) != CHORD_TOGGLE_PERFORMANCE || !st.perf_mode) return 3;

    /* Guide + Select -> Quick-Menu toggle */
    ev.code = BTN_SELECT; ev.value = 1;
    if (process_event(&st, &ev) != CHORD_TOGGLE_QUICKMENU || !st.quickmenu_open) return 4;

    /* Release BTN_MODE -> BTN_TR alone must NOT trigger */
    ev.code = BTN_MODE; ev.value = 0;
    process_event(&st, &ev);
    ev.code = BTN_TR; ev.value = 1;
    if (process_event(&st, &ev) != CHORD_NONE) return 5;

    printf("ORION_CONTROLLERD_SELF_TEST_PASS\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--self-test") == 0) {
        return run_self_test();
    }

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    const char *dev_path = (argc > 1) ? argv[1] : "/dev/input/event0";
    int fd = open(dev_path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "orion-controllerd: cannot open %s: %s\n", dev_path, strerror(errno));
        return 1;
    }

    struct chord_state st = {0};
    struct pollfd pfd = { .fd = fd, .events = POLLIN };

    while (running) {
        int rc = poll(&pfd, 1, 250);
        if (rc > 0 && (pfd.revents & POLLIN)) {
            struct input_event ev;
            while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                chord_action_t act = process_event(&st, &ev);
                if (act == CHORD_TOGGLE_OVERLAY) {
                    printf("orion-controllerd: overlay=%s\n", st.overlay_enabled ? "on" : "off");
                } else if (act == CHORD_TOGGLE_PERFORMANCE) {
                    printf("orion-controllerd: perf_mode=%s\n", st.perf_mode ? "on" : "off");
                } else if (act == CHORD_TOGGLE_QUICKMENU) {
                    printf("orion-controllerd: quickmenu=%s\n", st.quickmenu_open ? "open" : "closed");
                }
                fflush(stdout);
            }
        }
    }

    close(fd);
    return 0;
}
