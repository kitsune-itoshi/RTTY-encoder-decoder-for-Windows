#include "rtty_dsp.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* =========================================================================
 * US-TTY Baudot 5-bit Lookup Tables (bits 0..4, LSB transmitted first)
 * ========================================================================= */

static const char g_ltrs_table[32] = {
    '\0', 'E',  '\n', 'A',  ' ',  'S',  'I',  'U',
    '\r', 'D',  'R',  'J',  'N',  'F',  'C',  'K',
    'T',  'Z',  'L',  'W',  'H',  'Y',  'P',  'Q',
    'O',  'B',  'G',  '\0', 'M',  'X',  'V',  '\0'
};

static const char g_figs_table[32] = {
    '\0', '3',  '\n', '-',  ' ',  '\0', '8',  '7',
    '\r', '$',  '4',  '\'', ',',  '!',  ':',  '(',
    '5',  '"',  ')',  '2',  '#',  '6',  '0',  '1',
    '9',  '?',  '&',  '\0', '.',  '/',  ';',  '\0'
};

static int find_in_table(const char table[32], char c) {
    int i;
    for (i = 0; i < 32; ++i) {
        if (i == BAUDOT_NUL || i == BAUDOT_FIGS || i == BAUDOT_LTRS) {
            continue;
        }
        if (table[i] == c && table[i] != '\0') {
            return i;
        }
    }
    return -1;
}

static void emit_code(uint8_t code, uint8_t *out_codes, size_t max_codes, size_t *count) {
    if (out_codes != NULL && *count < max_codes) {
        out_codes[*count] = (uint8_t)(code & 0x1F);
    }
    (*count)++;
}

size_t rtty_encode_text(const char *text, size_t text_len,
                        uint8_t *out_codes, size_t max_codes) {
    size_t i = 0;
    size_t count = 0;
    int shift = -1; /* Unknown initially -> force explicit LTRS or FIGS */

    if (text == NULL || text_len == 0) {
        return 0;
    }

    /* Start with LTRS shift so receiver synchronizes cleanly */
    emit_code(BAUDOT_LTRS, out_codes, max_codes, &count);
    shift = RTTY_SHIFT_LTRS;

    for (i = 0; i < text_len; ++i) {
        unsigned char uc = (unsigned char)text[i];
        char c;
        int code;

        /* Normalize CRLF / CR / LF -> CR + LF */
        if (uc == '\r') {
            if (i + 1 < text_len && text[i + 1] == '\n') {
                i++;
            }
            emit_code(BAUDOT_CR, out_codes, max_codes, &count);
            emit_code(BAUDOT_LF, out_codes, max_codes, &count);
            /* Assume UOS receivers may unshift on newline/space; force explicit shift if FIGS follows */
            shift = -1;
            continue;
        }
        if (uc == '\n') {
            emit_code(BAUDOT_CR, out_codes, max_codes, &count);
            emit_code(BAUDOT_LF, out_codes, max_codes, &count);
            shift = -1;
            continue;
        }
        if (uc == '\t') {
            uc = ' ';
        }
        if (uc == ' ') {
            emit_code(BAUDOT_SPACE, out_codes, max_codes, &count);
            /*
             * UOS-universal: after SPACE from FIGS, mark shift as unknown (-1)
             * so we explicitly emit LTRS before letters (for UOS-OFF receivers)
             * OR FIGS before numbers (for UOS-ON receivers).
             */
            if (shift == RTTY_SHIFT_FIGS) {
                shift = -1;
            }
            continue;
        }

        /* Uppercase ASCII letters */
        if (uc >= 'a' && uc <= 'z') {
            c = (char)(uc - 'a' + 'A');
        } else {
            c = (char)uc;
        }

        /* Try LTRS table first */
        code = find_in_table(g_ltrs_table, c);
        if (code >= 0) {
            if (shift != RTTY_SHIFT_LTRS) {
                emit_code(BAUDOT_LTRS, out_codes, max_codes, &count);
                shift = RTTY_SHIFT_LTRS;
            }
            emit_code((uint8_t)code, out_codes, max_codes, &count);
            continue;
        }

        /* Try FIGS table */
        code = find_in_table(g_figs_table, c);
        if (code >= 0) {
            if (shift != RTTY_SHIFT_FIGS) {
                emit_code(BAUDOT_FIGS, out_codes, max_codes, &count);
                shift = RTTY_SHIFT_FIGS;
            }
            emit_code((uint8_t)code, out_codes, max_codes, &count);
            continue;
        }

        /* Unsupported character: skip gracefully */
    }

    return count;
}

char rtty_decode_code(uint8_t code, int *shift_state, int uos_enabled) {
    uint8_t c = (uint8_t)(code & 0x1F);

    if (c == BAUDOT_LTRS) {
        if (shift_state) *shift_state = RTTY_SHIFT_LTRS;
        return 0;
    }
    if (c == BAUDOT_FIGS) {
        if (shift_state) *shift_state = RTTY_SHIFT_FIGS;
        return 0;
    }
    if (c == BAUDOT_NUL) {
        return 0;
    }
    if (c == BAUDOT_SPACE) {
        if (uos_enabled && shift_state) {
            *shift_state = RTTY_SHIFT_LTRS;
        }
        return ' ';
    }
    if (c == BAUDOT_CR) {
        return '\r';
    }
    if (c == BAUDOT_LF) {
        return '\n';
    }

    if (shift_state && *shift_state == RTTY_SHIFT_FIGS) {
        return g_figs_table[c];
    }
    return g_ltrs_table[c];
}

/* =========================================================================
 * CPFSK Modulator Implementation
 * ========================================================================= */

enum {
    MOD_IDLE   = 0,
    MOD_LEADIN = 1,
    MOD_START  = 2,
    MOD_DATA   = 3,
    MOD_STOP   = 4,
    MOD_TAIL   = 5,
    MOD_DONE   = 6
};

int rtty_mod_init(rtty_mod_t *mod, int sample_rate, int reverse_tones,
                  const char *text, size_t text_len) {
    size_t needed;
    double leadin_samples;
    double tail_samples;

    if (!mod || sample_rate < 8000) {
        return 0;
    }
    memset(mod, 0, sizeof(*mod));

    mod->sample_rate     = sample_rate;
    mod->mark_hz         = reverse_tones ? RTTY_SPACE_HZ : RTTY_MARK_HZ;
    mod->space_hz        = reverse_tones ? RTTY_MARK_HZ  : RTTY_SPACE_HZ;
    mod->samples_per_bit = (double)sample_rate * RTTY_BIT_DURATION_SEC;
    mod->stop_samples    = mod->samples_per_bit * RTTY_STOP_BITS;
    mod->amplitude       = 0.72; /* Clean headroom, avoids clipping */

    needed = rtty_encode_text(text, text_len, NULL, 0);
    if (needed == 0) {
        mod->state = MOD_DONE;
        return 1;
    }

    mod->codes = (uint8_t *)malloc(needed);
    if (!mod->codes) {
        return 0;
    }
    mod->code_count = rtty_encode_text(text, text_len, mod->codes, needed);
    mod->code_index = 0;

    /* 350 ms Mark lead-in, 250 ms Mark tail */
    leadin_samples = (double)sample_rate * 0.35;
    tail_samples   = (double)sample_rate * 0.25;

    mod->fade_in_samples    = (int)(sample_rate * 0.008);
    mod->fade_out_samples   = (int)(sample_rate * 0.008);
    mod->tail_total_samples = (int)(tail_samples + 0.5);
    mod->tail_pos           = 0;

    mod->state = MOD_LEADIN;
    mod->sample_accum = leadin_samples;
    mod->phase = 0.0;
    mod->samples_generated = 0;
    mod->total_samples_est = (size_t)(
        leadin_samples +
        tail_samples +
        (double)mod->code_count * (mod->samples_per_bit * 6.0 + mod->stop_samples) + 0.5
    );

    return 1;
}

void rtty_mod_free(rtty_mod_t *mod) {
    if (!mod) return;
    if (mod->codes) {
        free(mod->codes);
        mod->codes = NULL;
    }
    mod->code_count = 0;
    mod->state = MOD_DONE;
}

int rtty_mod_is_done(const rtty_mod_t *mod) {
    return (!mod || mod->state == MOD_DONE);
}

double rtty_mod_progress(const rtty_mod_t *mod) {
    double p;
    if (!mod || mod->total_samples_est == 0) return 1.0;
    if (mod->state == MOD_DONE) return 1.0;
    p = (double)mod->samples_generated / (double)mod->total_samples_est;
    if (p < 0.0) p = 0.0;
    if (p > 1.0) p = 1.0;
    return p;
}

static void mod_advance_state(rtty_mod_t *mod) {
    while (mod->sample_accum <= 0.0 && mod->state != MOD_DONE) {
        switch (mod->state) {
            case MOD_LEADIN:
                if (mod->code_index < mod->code_count) {
                    mod->current_code = mod->codes[mod->code_index++];
                    mod->bit_index = 0;
                    mod->state = MOD_START;
                    mod->sample_accum += mod->samples_per_bit;
                } else {
                    mod->state = MOD_TAIL;
                    mod->sample_accum += (double)mod->tail_total_samples;
                }
                break;

            case MOD_START:
                mod->state = MOD_DATA;
                mod->bit_index = 0;
                mod->sample_accum += mod->samples_per_bit;
                break;

            case MOD_DATA:
                mod->bit_index++;
                if (mod->bit_index < 5) {
                    mod->sample_accum += mod->samples_per_bit;
                } else {
                    mod->state = MOD_STOP;
                    mod->sample_accum += mod->stop_samples;
                }
                break;

            case MOD_STOP:
                if (mod->code_index < mod->code_count) {
                    mod->current_code = mod->codes[mod->code_index++];
                    mod->bit_index = 0;
                    mod->state = MOD_START;
                    mod->sample_accum += mod->samples_per_bit;
                } else {
                    mod->state = MOD_TAIL;
                    mod->tail_pos = 0;
                    mod->sample_accum += (double)mod->tail_total_samples;
                }
                break;

            case MOD_TAIL:
                mod->state = MOD_DONE;
                mod->sample_accum = 0.0;
                break;

            default:
                mod->state = MOD_DONE;
                mod->sample_accum = 0.0;
                break;
        }
    }
}

size_t rtty_mod_generate(rtty_mod_t *mod, int16_t *out_pcm, size_t max_samples) {
    size_t n = 0;
    double two_pi = 2.0 * M_PI;
    double inv_sr;

    if (!mod || !out_pcm || max_samples == 0 || mod->state == MOD_DONE) {
        return 0;
    }

    inv_sr = 1.0 / (double)mod->sample_rate;

    while (n < max_samples && mod->state != MOD_DONE) {
        double freq;
        double env = 1.0;
        double s;
        int iv;

        if (mod->sample_accum <= 0.0) {
            mod_advance_state(mod);
            if (mod->state == MOD_DONE) break;
        }

        /* Select Mark or Space tone */
        switch (mod->state) {
            case MOD_LEADIN:
            case MOD_STOP:
            case MOD_TAIL:
                freq = mod->mark_hz;
                break;
            case MOD_START:
                freq = mod->space_hz;
                break;
            case MOD_DATA:
                freq = ((mod->current_code >> mod->bit_index) & 1)
                       ? mod->mark_hz : mod->space_hz;
                break;
            default:
                freq = mod->mark_hz;
                break;
        }

        /* Smooth fade-in at start of transmission */
        if (mod->samples_generated < (size_t)mod->fade_in_samples && mod->fade_in_samples > 0) {
            double t = (double)mod->samples_generated / (double)mod->fade_in_samples;
            env = 0.5 * (1.0 - cos(M_PI * t));
        }

        /* Smooth fade-out at end of tail */
        if (mod->state == MOD_TAIL) {
            int rem = mod->tail_total_samples - mod->tail_pos;
            if (rem <= mod->fade_out_samples && mod->fade_out_samples > 0) {
                double t = (double)rem / (double)mod->fade_out_samples;
                if (t < 0.0) t = 0.0;
                env *= 0.5 * (1.0 - cos(M_PI * t));
            }
            mod->tail_pos++;
        }

        s = sin(mod->phase) * mod->amplitude * env * 32767.0;
        if (s > 32767.0) s = 32767.0;
        if (s < -32768.0) s = -32768.0;
        iv = (int)(s >= 0.0 ? s + 0.5 : s - 0.5);
        out_pcm[n++] = (int16_t)iv;

        mod->phase += two_pi * freq * inv_sr;
        if (mod->phase >= two_pi) {
            mod->phase -= two_pi;
        }

        mod->sample_accum -= 1.0;
        mod->samples_generated++;
        if (mod->sample_accum <= 0.0) {
            mod_advance_state(mod);
        }
    }

    return n;
}

/* =========================================================================
 * Dual-Tone Quadrature Matched-Filter FSK Demodulator Implementation
 * ========================================================================= */

enum {
    RX_WAIT_MARK    = 0,
    RX_IDLE         = 1,
    RX_START_VERIFY = 2,
    RX_DATA_BITS    = 3,
    RX_STOP_VERIFY  = 4
};

static void demod_compute_filters(rtty_demod_t *d) {
    double sr = (double)d->sample_rate;
    double f0 = 0.5 * (RTTY_MARK_HZ + RTTY_SPACE_HZ); /* 2210 Hz */
    double q  = 3.2; /* ~690 Hz -3dB BW: flat across 2125..2295 Hz, strong out-of-band rejection */
    double w0 = 2.0 * M_PI * f0 / sr;
    double alpha = sin(w0) / (2.0 * q);
    double cos_w0 = cos(w0);
    double a0 = 1.0 + alpha;

    /* Constant-0-dB-peak-gain bandpass biquad */
    d->bp_b0 = alpha / a0;
    d->bp_b1 = 0.0;
    d->bp_b2 = -alpha / a0;
    d->bp_a1 = (-2.0 * cos_w0) / a0;
    d->bp_a2 = (1.0 - alpha) / a0;

    d->mark_hz  = d->reverse_tones ? RTTY_SPACE_HZ : RTTY_MARK_HZ;
    d->space_hz = d->reverse_tones ? RTTY_MARK_HZ  : RTTY_SPACE_HZ;
    d->inc_m    = 2.0 * M_PI * d->mark_hz / sr;
    d->inc_s    = 2.0 * M_PI * d->space_hz / sr;
    d->samples_per_bit = sr * RTTY_BIT_DURATION_SEC;

    /*
     * Matched boxcar window = 3 / 170 Hz = 17.647 ms (80.2% of one 22.0 ms bit).
     * Exact spectral nulls at:
     *   - 170 Hz (opposite-tone crosstalk)
     *   - 4250 Hz (2 * Mark)
     *   - 4420 Hz (Mark + Space)
     *   - 4590 Hz (2 * Space)
     * while leaving a 4.35 ms flat eye opening at every bit center.
     */
    d->win_len = (int)(sr * (3.0 / 170.0) + 0.5);
    if (d->win_len < 16) d->win_len = 16;
    if (d->win_len > RTTY_MAX_BOXCAR) d->win_len = RTTY_MAX_BOXCAR;
    d->inv_win = 1.0 / (double)d->win_len;
}

void rtty_demod_reset(rtty_demod_t *d) {
    if (!d) return;

    d->bp_x1 = d->bp_x2 = d->bp_y1 = d->bp_y2 = 0.0;
    d->phase_m = d->phase_s = 0.0;
    d->win_pos = 0;
    memset(d->buf_im,  0, sizeof(d->buf_im));
    memset(d->buf_qm,  0, sizeof(d->buf_qm));
    memset(d->buf_is,  0, sizeof(d->buf_is));
    memset(d->buf_qs,  0, sizeof(d->buf_qs));
    memset(d->buf_pwr, 0, sizeof(d->buf_pwr));
    d->sum_im = d->sum_qm = 0.0;
    d->sum_is = d->sum_qs = 0.0;
    d->sum_pwr = 0.0;
    d->drift_counter = 0;

    d->mark_peak  = 0.0;
    d->space_peak = 0.0;
    d->mark_env   = 0.0;
    d->space_env  = 0.0;
    d->signal_level = 0.0;
    d->tone_quality = 0.0;
    d->carrier_detect = 0;
    d->discriminator = 0.0;

    d->rx_state = RX_WAIT_MARK;
    d->bit_timer = 0.0;
    d->mark_hold_samples = 0;
    d->bit_index = 0;
    d->rx_byte = 0;
    d->shift_state = RTTY_SHIFT_LTRS;
    d->prev_bit_mark = 1;
}

void rtty_demod_init(rtty_demod_t *d, int sample_rate,
                     int reverse_tones, int uos_enabled,
                     double squelch,
                     rtty_char_cb_t on_char, void *user_data) {
    if (!d) return;
    memset(d, 0, sizeof(*d));
    d->sample_rate   = (sample_rate >= 8000) ? sample_rate : RTTY_DEFAULT_SR;
    d->reverse_tones = reverse_tones ? 1 : 0;
    d->uos_enabled   = uos_enabled ? 1 : 0;
    d->squelch       = squelch;
    d->on_char       = on_char;
    d->cb_user_data  = user_data;

    demod_compute_filters(d);
    rtty_demod_reset(d);
}

void rtty_demod_set_params(rtty_demod_t *d, int reverse_tones,
                           int uos_enabled, double squelch) {
    int rev = reverse_tones ? 1 : 0;
    if (!d) return;
    d->uos_enabled = uos_enabled ? 1 : 0;
    if (squelch < 0.0) squelch = 0.0;
    if (squelch > 1.0) squelch = 1.0;
    d->squelch = squelch;

    if (rev != d->reverse_tones) {
        d->reverse_tones = rev;
        demod_compute_filters(d);
    }
}

void rtty_demod_process(rtty_demod_t *d, const int16_t *pcm, size_t count) {
    size_t i;
    double two_pi = 2.0 * M_PI;
    double atk = 1.0 - exp(-1.0 / (d->sample_rate * 0.030));  /* 30 ms attack */
    double dec = 1.0 - exp(-1.0 / (d->sample_rate * 0.800));  /* 800 ms decay */
    double meter_alpha = 1.0 - exp(-1.0 / (d->sample_rate * 0.010));
    /* Squelch curve: maps slider [0..1] to sensitive logarithmic amplitude floor */
    double amp_thresh = (d->squelch <= 0.001)
                        ? 0.0008
                        : (0.001 + 0.20 * d->squelch * d->squelch);
    /* Tone dominance threshold: in-band FSK power vs bandpass RMS power */
    double qual_thresh = (d->squelch <= 0.001)
                         ? 0.05
                         : (0.12 + 0.35 * d->squelch);

    if (!d || !pcm || count == 0) return;

    for (i = 0; i < count; ++i) {
        double x = (double)pcm[i] / 32768.0;
        double y;
        double cm, sm, cs, ss;
        double im, qm, is, qs;
        double pwr;
        int pos;
        double avg_im, avg_qm, avg_is, avg_qs;
        double m_env, s_env, bp_rms;
        double fsk_rms, quality, sig_lvl;
        double m_adj, s_adj, disc;
        int carrier, is_mark;

        /* 1. Pre-bandpass filter around 2210 Hz */
        y = d->bp_b0 * x + d->bp_b1 * d->bp_x1 + d->bp_b2 * d->bp_x2
            - d->bp_a1 * d->bp_y1 - d->bp_a2 * d->bp_y2;
        d->bp_x2 = d->bp_x1;
        d->bp_x1 = x;
        d->bp_y2 = d->bp_y1;
        d->bp_y1 = y;

        /* 2. Quadrature mix at Mark and Space frequencies */
        cm = cos(d->phase_m);
        sm = sin(d->phase_m);
        cs = cos(d->phase_s);
        ss = sin(d->phase_s);

        d->phase_m += d->inc_m;
        if (d->phase_m >= two_pi) d->phase_m -= two_pi;
        d->phase_s += d->inc_s;
        if (d->phase_s >= two_pi) d->phase_s -= two_pi;

        /* Scale by 2.0 so a unit-amplitude sine wave produces magnitude 1.0 */
        im = 2.0 * y * cm;
        qm = 2.0 * y * sm;
        is = 2.0 * y * cs;
        qs = 2.0 * y * ss;
        pwr = y * y;

        /* 3. O(1) Sliding matched boxcar integrator */
        pos = d->win_pos;
        d->sum_im  += im  - d->buf_im[pos];
        d->sum_qm  += qm  - d->buf_qm[pos];
        d->sum_is  += is  - d->buf_is[pos];
        d->sum_qs  += qs  - d->buf_qs[pos];
        d->sum_pwr += pwr - d->buf_pwr[pos];

        d->buf_im[pos]  = im;
        d->buf_qm[pos]  = qm;
        d->buf_is[pos]  = is;
        d->buf_qs[pos]  = qs;
        d->buf_pwr[pos] = pwr;

        pos++;
        if (pos >= d->win_len) pos = 0;
        d->win_pos = pos;

        /* Periodic exact re-summation to prevent floating-point accumulation drift */
        d->drift_counter++;
        if (d->drift_counter >= 65536) {
            int k;
            double si = 0, sq = 0, ti = 0, tq = 0, sp = 0;
            for (k = 0; k < d->win_len; ++k) {
                si += d->buf_im[k];
                sq += d->buf_qm[k];
                ti += d->buf_is[k];
                tq += d->buf_qs[k];
                sp += d->buf_pwr[k];
            }
            d->sum_im = si;
            d->sum_qm = sq;
            d->sum_is = ti;
            d->sum_qs = tq;
            d->sum_pwr = sp;
            d->drift_counter = 0;
        }

        avg_im = d->sum_im * d->inv_win;
        avg_qm = d->sum_qm * d->inv_win;
        avg_is = d->sum_is * d->inv_win;
        avg_qs = d->sum_qs * d->inv_win;

        /* 4. Mark & Space envelopes */
        m_env = sqrt(avg_im * avg_im + avg_qm * avg_qm);
        s_env = sqrt(avg_is * avg_is + avg_qs * avg_qs);

        /* Bandpass total RMS vs detected tone RMS (for noise/voice rejection) */
        bp_rms  = sqrt((d->sum_pwr > 0.0 ? d->sum_pwr : 0.0) * d->inv_win);
        fsk_rms = 0.70710678 * (m_env > s_env ? m_env : s_env);
        quality = (bp_rms > 1e-7) ? (fsk_rms / (bp_rms + 1e-7)) : 0.0;
        if (quality > 1.0) quality = 1.0;

        sig_lvl = (m_env > s_env) ? m_env : s_env;

        /* 5. Automatic Threshold Correction (handles selective fading gently) */
        if (m_env > d->mark_peak) {
            d->mark_peak += atk * (m_env - d->mark_peak);
        } else {
            d->mark_peak += dec * (m_env - d->mark_peak);
        }
        if (s_env > d->space_peak) {
            d->space_peak += atk * (s_env - d->space_peak);
        } else {
            d->space_peak += dec * (s_env - d->space_peak);
        }

        /* Blend raw envelope difference with gentle ATC once both tones are observed */
        if (d->mark_peak > 0.15 * d->space_peak && d->space_peak > 0.15 * d->mark_peak) {
            m_adj = m_env - 0.25 * d->mark_peak;
            s_adj = s_env - 0.25 * d->space_peak;
            disc  = (m_adj - s_adj) / (m_env + s_env + 1e-6);
        } else {
            disc  = (m_env - s_env) / (m_env + s_env + 1e-6);
        }
        if (disc > 1.0) disc = 1.0;
        if (disc < -1.0) disc = -1.0;

        /* Update UI telemetry */
        d->mark_env     += meter_alpha * (m_env - d->mark_env);
        d->space_env    += meter_alpha * (s_env - d->space_env);
        d->signal_level += meter_alpha * ((sig_lvl > 1.0 ? 1.0 : sig_lvl) - d->signal_level);
        d->tone_quality += meter_alpha * (quality - d->tone_quality);
        d->discriminator = disc;

        /* Carrier detect with slight hysteresis */
        if (d->carrier_detect) {
            carrier = (sig_lvl >= amp_thresh * 0.75) && (quality >= qual_thresh * 0.75);
        } else {
            carrier = (sig_lvl >= amp_thresh) && (quality >= qual_thresh);
        }
        d->carrier_detect = carrier;
        is_mark = (disc >= 0.0) ? 1 : 0;

        /* 6. Asynchronous 5-bit UART Slicer */
        if (!carrier) {
            d->rx_state = RX_WAIT_MARK;
            d->mark_hold_samples = 0;
            d->prev_bit_mark = 1;
            continue;
        }

        switch (d->rx_state) {
            case RX_WAIT_MARK:
                /* Require ~1/2 bit of continuous Mark before arming start-bit detector */
                if (is_mark) {
                    d->mark_hold_samples++;
                    if (d->mark_hold_samples >= (int)(d->samples_per_bit * 0.5)) {
                        d->rx_state = RX_IDLE;
                    }
                } else {
                    d->mark_hold_samples = 0;
                }
                break;

            case RX_IDLE:
                /* Detect Mark -> Space transition (start bit edge) */
                if (!is_mark && d->prev_bit_mark) {
                    d->rx_state = RX_START_VERIFY;
                    d->bit_timer = d->samples_per_bit * 0.5;
                }
                break;

            case RX_START_VERIFY:
                d->bit_timer -= 1.0;
                if (d->bit_timer <= 0.0) {
                    if (!is_mark) {
                        /* Valid start bit at midpoint */
                        d->rx_state = RX_DATA_BITS;
                        d->bit_index = 0;
                        d->rx_byte = 0;
                        d->bit_timer += d->samples_per_bit;
                    } else {
                        /* Glitch/noise spike: return to idle */
                        d->rx_state = RX_IDLE;
                    }
                }
                break;

            case RX_DATA_BITS:
                d->bit_timer -= 1.0;
                if (d->bit_timer <= 0.0) {
                    if (is_mark) {
                        d->rx_byte |= (uint8_t)(1u << d->bit_index);
                    }
                    d->bit_index++;
                    if (d->bit_index < 5) {
                        d->bit_timer += d->samples_per_bit;
                    } else {
                        d->rx_state = RX_STOP_VERIFY;
                        d->bit_timer += d->samples_per_bit;
                    }
                }
                break;

            case RX_STOP_VERIFY:
                d->bit_timer -= 1.0;
                if (d->bit_timer <= 0.0) {
                    if (is_mark) {
                        char decoded = rtty_decode_code(d->rx_byte,
                                                        &d->shift_state,
                                                        d->uos_enabled);
                        if (decoded != 0 && d->on_char != NULL) {
                            d->on_char(decoded, d->cb_user_data);
                        }
                        /* Re-arm immediately for next start bit */
                        d->rx_state = RX_IDLE;
                    } else {
                        /* Framing error: wait for Mark idle again */
                        d->rx_state = RX_WAIT_MARK;
                        d->mark_hold_samples = 0;
                    }
                }
                break;

            default:
                d->rx_state = RX_WAIT_MARK;
                break;
        }

        d->prev_bit_mark = is_mark;
    }
}
