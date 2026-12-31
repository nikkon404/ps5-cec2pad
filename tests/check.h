/*
 * ps5-cec2pad - the few lines of test support the host tests need.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef C2P_CHECK_H
#define C2P_CHECK_H

#include <stdio.h>

static int checks;
static int failed;

#define CHECK(condition)                                                                  \
    do                                                                                    \
    {                                                                                     \
        checks++;                                                                         \
        if (!(condition))                                                                 \
        {                                                                                 \
            failed++;                                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
        }                                                                                 \
    } while (0)

static int check_report(const char *name)
{
    printf("%s: %d checks, %d failed\n", name, checks, failed);
    return failed != 0;
}

#endif
