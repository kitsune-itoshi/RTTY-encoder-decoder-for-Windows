#include "rtty_dsp.h"
#include "wav_io.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char buf[8192];
    size_t len;
} cap_t;

static void cap_cb(char ch, void *ud) {
    cap_t *c = (cap_t *)ud;
    if (c->len + 1 < sizeof(c->buf)) {
        c->buf[c->len++] = ch;
        c->buf[c->len] = '\0';
    }
}

/* Simple deterministic Box-Muller AWGN generator */
static unsigned int g_rng = 0x12345678u;
static double rand_uniform(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return ((double)(g_rng >> 8) + 0.5) / 16777216.0;
}

static double rand_gauss(void) {
    double u1 = rand_uniform();
    double u2 = rand_uniform();
    return sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2);
}

static void normalize_crlf(const char *in, char *out, size_t cap) {
    size_t i = 0, o = 0;
    while (in[i] && o + 1 < cap) {
        if (in[i] == '\r') {
            if (in[i + 1] == '\n') i++;
            out[o++] = '\n';
        } else {
            out[o++] = in[i];
        }
        i++;
    }
    out[o] = '\0';
}

static int run_loopback_test(const char *name, const char *input_text,
                             const char *expected_text, int sample_rate,
                             int reverse_tones, int uos, double squelch,
                             double scale, double noise_sigma) {
    rtty_mod_t mod;
    rtty_demod_t demod;
    cap_t cap;
    int16_t chunk[1024];
    char norm_got[8192];
    char norm_exp[8192];

    memset(&cap, 0, sizeof(cap));
    if (!rtty_mod_init(&mod, sample_rate, reverse_tones, input_text, strlen(input_text))) {
        printf("[FAIL] %s: mod_init failed\n", name);
        return 0;
    }

    rtty_demod_init(&demod, sample_rate, reverse_tones, uos, squelch, cap_cb, &cap);

    while (!rtty_mod_is_done(&mod)) {
        size_t got = rtty_mod_generate(&mod, chunk, 1024);
        size_t i;
        if (got == 0) break;
        if (scale != 1.0 || noise_sigma > 0.0) {
            for (i = 0; i < got; ++i) {
                double v = (double)chunk[i] * scale + rand_gauss() * noise_sigma * 32767.0;
                if (v > 32767.0) v = 32767.0;
                if (v < -32768.0) v = -32768.0;
                chunk[i] = (int16_t)v;
            }
        }
        rtty_demod_process(&demod, chunk, got);
    }
    rtty_mod_free(&mod);

    normalize_crlf(cap.buf, norm_got, sizeof(norm_got));
    normalize_crlf(expected_text, norm_exp, sizeof(norm_exp));

    if (strcmp(norm_got, norm_exp) == 0) {
        printf("[PASS] %s (%u chars)\n", name, (unsigned)strlen(norm_got));
        return 1;
    } else {
        printf("[FAIL] %s\n  Expected: [%s]\n  Actual:   [%s]\n",
               name, norm_exp, norm_got);
        return 0;
    }
}

static int run_wav_roundtrip_test(void) {
    const char *msg =
        "CQ CQ DE K6TEST K6TEST\n"
        "NUMBERS: 0123456789 45.45 BAUD 2125/2295 HZ\n"
        "PUNCT: - ? : $ ! & # ( ) . , / ; \" '\n"
        "UOS CHECK: 123 456 789 ABC 007 DEF 99!\n";
    const char *wav_path = "test_roundtrip.wav";
    char err[256] = {0};
    int16_t *pcm = NULL;
    size_t samples = 0;
    int sr = 0;
    rtty_demod_t demod;
    cap_t cap;
    char norm_got[8192], norm_exp[8192];

    if (!wav_export_rtty(wav_path, msg, strlen(msg), 44100, 0, err, sizeof(err))) {
        printf("[FAIL] WAV export failed: %s\n", err);
        return 0;
    }
    if (!wav_load_pcm16_mono(wav_path, &pcm, &samples, &sr, err, sizeof(err))) {
        printf("[FAIL] WAV load failed: %s\n", err);
        return 0;
    }

    memset(&cap, 0, sizeof(cap));
    rtty_demod_init(&demod, sr, 0, 1, 0.15, cap_cb, &cap);
    rtty_demod_process(&demod, pcm, samples);
    free(pcm);
    remove(wav_path);

    normalize_crlf(cap.buf, norm_got, sizeof(norm_got));
    normalize_crlf(msg, norm_exp, sizeof(norm_exp));

    if (strcmp(norm_got, norm_exp) == 0) {
        printf("[PASS] WAV export -> WAV load -> RTTY decode (%u samples @ %d Hz)\n",
               (unsigned)samples, sr);
        return 1;
    } else {
        printf("[FAIL] WAV roundtrip mismatch\n  Exp: [%s]\n  Got: [%s]\n", norm_exp, norm_got);
        return 0;
    }
}

static int run_squelch_rejection_test(void) {
    rtty_demod_t demod;
    cap_t cap;
    int16_t buf[1024];
    int blocks, i;

    memset(&cap, 0, sizeof(cap));
    rtty_demod_init(&demod, 44100, 0, 1, 0.15, cap_cb, &cap);

    /* 2 seconds of silence */
    memset(buf, 0, sizeof(buf));
    for (blocks = 0; blocks < 90; ++blocks) {
        rtty_demod_process(&demod, buf, 1024);
    }

    /* 2 seconds of broadband white noise (moderate level) */
    for (blocks = 0; blocks < 90; ++blocks) {
        for (i = 0; i < 1024; ++i) {
            double v = rand_gauss() * 0.15 * 32767.0;
            if (v > 32767.0) v = 32767.0;
            if (v < -32768.0) v = -32768.0;
            buf[i] = (int16_t)v;
        }
        rtty_demod_process(&demod, buf, 1024);
    }

    if (cap.len == 0) {
        printf("[PASS] Squelch rejected 2s silence + 2s broadband noise (0 false chars)\n");
        return 1;
    } else {
        printf("[FAIL] Squelch emitted %u false chars: [%s]\n", (unsigned)cap.len, cap.buf);
        return 0;
    }
}

int main(void) {
    int pass = 0, total = 0;
    const char *full_set =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789\n"
        "- ? : $ ! & # ( ) . , / ; \" '\n"
        "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 123 456 7890!";
    const char *mixed_case_in  = "Hello World! 2026-12-05 Price: $19.95 (OK)";
    const char *mixed_case_exp = "HELLO WORLD! 2026-12-05 PRICE: $19.95 (OK)";

    total++; pass += run_loopback_test("Full US-TTY charset @ 44100 Hz",
                                       full_set, full_set, 44100, 0, 1, 0.15, 1.0, 0.0);
    total++; pass += run_loopback_test("Lowercase -> Uppercase + UOS OFF compatibility",
                                       mixed_case_in, mixed_case_exp, 44100, 0, 0, 0.15, 1.0, 0.0);
    total++; pass += run_loopback_test("Reversed tones (REV ON) @ 44100 Hz",
                                       mixed_case_in, mixed_case_exp, 44100, 1, 1, 0.15, 1.0, 0.0);
    total++; pass += run_loopback_test("Low sample rate WAV @ 8000 Hz",
                                       mixed_case_in, mixed_case_exp, 8000, 0, 1, 0.15, 1.0, 0.0);
    total++; pass += run_loopback_test("Sample rate @ 48000 Hz",
                                       mixed_case_in, mixed_case_exp, 48000, 0, 1, 0.15, 1.0, 0.0);
    total++; pass += run_loopback_test("Quiet signal (-24 dB amplitude, squelch 5%)",
                                       mixed_case_in, mixed_case_exp, 44100, 0, 1, 0.05, 0.06, 0.0);
    total++; pass += run_loopback_test("Noisy channel (AWGN sigma=0.25, ~3 dB wideband SNR)",
                                       mixed_case_in, mixed_case_exp, 44100, 0, 1, 0.10, 0.7, 0.25);
    total++; pass += run_wav_roundtrip_test();
    total++; pass += run_squelch_rejection_test();

    printf("\n=== SUMMARY: %d / %d tests passed ===\n", pass, total);
    return (pass == total) ? 0 : 1;
}
