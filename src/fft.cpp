#include "fft.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>

int fft_init(struct fft *f, int max_order)
{
    int half = (1 << max_order) / 2;

    f->max_order = max_order;
    f->cos_table = (float *)malloc((size_t)half * sizeof(float));
    f->sin_table = (float *)malloc((size_t)half * sizeof(float));
    if (!f->cos_table || !f->sin_table)
        goto fail;

    for (int k = 0; k < half; k++) {
        double w = 6.283185307179586 * (double)k / (double)(1 << max_order);
        f->cos_table[k] = (float)cos(w);
        f->sin_table[k] = (float)sin(w);
    }
    return 0;

fail:
    fft_free(f);
    return -1;
}

void fft_free(struct fft *f)
{
    free(f->cos_table);
    free(f->sin_table);
    f->cos_table = NULL;
    f->sin_table = NULL;
}

void fft_transform(const struct fft *f, float *re, float *im, int order, int inverse)
{
    int n = 1 << order;
    float sign = inverse ? 1.0f : -1.0f;

    assert(order >= 1 && order <= f->max_order);

    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;

        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i], ti = im[i];
            re[i] = re[j]; im[i] = im[j];
            re[j] = tr; im[j] = ti;
        }
    }

    for (int len = 2; len <= n; len <<= 1) {
        int half = len >> 1;
        int step = (1 << f->max_order) / len;

        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; k++) {
                float wr = f->cos_table[k * step];
                float wi = sign * f->sin_table[k * step];
                int a = i + k, b = a + half;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;

                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
            }
        }
    }
}
