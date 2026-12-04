#include "grana_util.h"

float sine_table[SINE_TABLE_SIZE + 1];

static int sine_table_fill(void)
{
    for (int i = 0; i <= SINE_TABLE_SIZE; i++)
        sine_table[i] = (float)sin(6.283185307179586 * (double)i / (double)SINE_TABLE_SIZE);
    return 1;
}

void sine_table_init(void)
{
    /* function-local static: filled once, thread-safe across plugin instances */
    static const int filled = sine_table_fill();
    (void)filled;
}
