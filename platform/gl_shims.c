/* SPDX-License-Identifier: GPL-3.0-or-later */
/* OpenGL-only title imports. The payload SDK also ships stubs for modules a
 * title never loads. Resolve these calls inside the title at link time. */
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <ps5platform/libc.h>
#include <stdlib.h>
#include <unistd.h>

/* The GPU driver writes shader records via a temporary file and rename. */
int __wrap_mkstemp(char *path)
{
    return ps5_mkstemps(path, 0);
}

int __wrap_isatty(int fd)
{
    (void)fd;
    errno = ENOTTY;
    return 0;
}

/* Mesa parses floating point numbers in the C locale. Some console libc
 * versions return an empty decimal point. Keep the formatting data immutable
 * across the shader compiler and the game threads. */
struct lconv *__wrap_localeconv(void)
{
    static struct lconv c_locale = {
        .decimal_point = ".", .thousands_sep = "", .grouping = "",
        .int_curr_symbol = "", .currency_symbol = "", .mon_decimal_point = "",
        .mon_thousands_sep = "", .mon_grouping = "", .positive_sign = "",
        .negative_sign = "",
        .int_frac_digits = CHAR_MAX, .frac_digits = CHAR_MAX,
        .p_cs_precedes = CHAR_MAX, .p_sep_by_space = CHAR_MAX,
        .n_cs_precedes = CHAR_MAX, .n_sep_by_space = CHAR_MAX,
        .p_sign_posn = CHAR_MAX, .n_sign_posn = CHAR_MAX,
        .int_p_cs_precedes = CHAR_MAX, .int_p_sep_by_space = CHAR_MAX,
        .int_n_cs_precedes = CHAR_MAX, .int_n_sep_by_space = CHAR_MAX,
        .int_p_sign_posn = CHAR_MAX, .int_n_sign_posn = CHAR_MAX,
    };
    return &c_locale;
}
