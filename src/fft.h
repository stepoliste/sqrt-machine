#pragma once

/* Iterative radix-2 complex FFT, any size up to 2^max_order. */
struct fft {
    int max_order;
    float *cos_table;   /* cos(2 pi k / N_max), k < N_max / 2 */
    float *sin_table;
};

int  fft_init(struct fft *f, int max_order);
void fft_free(struct fft *f);

/* In place. Inverse is unnormalised: scale by 1/N yourself. */
void fft_transform(const struct fft *f, float *re, float *im, int order, int inverse);
