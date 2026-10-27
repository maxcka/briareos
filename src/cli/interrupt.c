/*
 * Copyright 2026 Maximilian Kallas (maxcka)
 * SPDX-License-Identifier: Apache-2.0
 */

#include <signal.h>
#include <stddef.h>

#include "cli/internal/interrupt.h"

static volatile sig_atomic_t interrupted;
static struct sigaction previous_action;
static bool initialized;

/**
 * Record SIGINT using only a signal-safe scalar assignment.
 *
 * @param signal_number Delivered signal number; only SIGINT is installed here.
 */
static void notify_interrupt(int signal_number) {
    (void)signal_number;
    interrupted = 1;
}

/**
 * Install notification and retain the original process disposition.
 *
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE without replacing an already active installation.
 */
int cli_interrupt_init(err_t *err) {
    if (initialized) {
        err_set(err, ERR_INTERNAL, "SIGINT notification already initialized");
        return FAILURE;
    }
    struct sigaction action = {.sa_handler = notify_interrupt};
    sigemptyset(&action.sa_mask);
    /* No SA_RESTART: waiting for command input or opening a FIFO must unblock. */
    interrupted = 0;
    if (sigaction(SIGINT, &action, &previous_action) != 0) {
        errno_set(err, ERR_IO, "failed to configure SIGINT");
        return FAILURE;
    }
    initialized = true;
    return SUCCESS;
}

/**
 * Restore the original handler after normal-flow cleanup.
 *
 * @param err Optional error output.
 * @return SUCCESS, or FAILURE if restoring the disposition failed.
 */
int cli_interrupt_shutdown(err_t *err) {
    if (!initialized)
        return SUCCESS;
    if (sigaction(SIGINT, &previous_action, NULL) != 0) {
        errno_set(err, ERR_IO, "failed to restore SIGINT");
        return FAILURE;
    }
    initialized = false;
    interrupted = 0;
    return SUCCESS;
}

/** @return Whether the signal-safe notification flag is set. */
bool cli_interrupt_requested(void) {
    return interrupted != 0;
}

/** Clear coalesced notifications after handling cancellation in normal flow. */
void cli_interrupt_clear(void) {
    interrupted = 0;
}
