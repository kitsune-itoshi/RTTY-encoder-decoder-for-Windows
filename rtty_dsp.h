#ifndef RTTY_DSP_H
#define RTTY_DSP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standard RTTY parameters */
#define RTTY_BAUD_RATE          45.45454545454545
#define RTTY_BIT_DURATION_SEC   0.022
#define RTTY_STOP_BITS          1.5
#define RTTY_MARK_HZ            2125.0
#define RTTY_SPACE_HZ           2295.0
#define RTTY_DEFAULT_SR         44100

/* Baudot shift codes (5-bit) */
#define BAUDOT_NUL   0x00
#define BAUDOT_LF    0x02
#define BAUDOT_SPACE 0x04
#define BAUDOT_CR    0x08
#define BAUDOT_FIGS  0x1B
#define BAUDOT_LTRS  0x1F

/* Shift state */
#define RTTY_SHIFT_LTRS 0
#define RTTY_SHIFT_FIGS 1

/* =========================================================================
 * Baudot US-TTY Encoding / Decoding Helpers
 * ========================================================================= */

/*
 * Encodes an ASCII text string into a stream of 5-bit US-TTY Baudot symbols,
 * automatically inserting LTRS/FIGS shifts (UOS-safe after SPACE and newlines).
 * Returns the number of 5-bit symbols written (or required if out_codes == NULL).
 */
size_t rtty_encode_text(const char *text, size_t text_len,
                        uint8_t *out_codes, size_t max_codes);

/*
 * Decodes a single 5-bit US-TTY Baudot code given current shift_state.
 * Updates *shift_state. If uos_enabled != 0, SPACE resets shift to LTRS.
 * Returns decoded ASCII char, or 0 if control/shift/non-printable.
 */
char rtty_decode_code(uint8_t code, int *shift_state, int uos_enabled);

/* =========================================================================
 * Continuous-Phase FSK (CPFSK) Modulator
 * ========================================================================= */

typedef struct {
    int sample_rate;
    double mark_hz;
    double space_hz;
    double samples_per_bit;
    double stop_samples;
    double amplitude;       /* 0.0 .. 1.0 */

    /* Input Baudot symbol buffer (owned by caller or copied internally) */
    uint8_t *codes;
    size_t code_count;
    size_t code_index;

    /* Streaming synthesis state */
    int state;              /* 0=IDLE, 1=LEADIN, 2=START, 3=DATA, 4=STOP, 5=TAIL, 6=DONE */
    int bit_index;
    uint8_t current_code;
    double sample_accum;    /* Fractional samples remaining in current symbol */
    double phase;           /* Continuous oscillator phase [0, 2*PI) */
    size_t total_samples_est;
    size_t samples_generated;
    int fade_in_samples;
    int fade_out_samples;
    int tail_total_samples;
    int tail_pos;
} rtty_mod_t;

/* Initializes modulator and allocates internal Baudot code buffer for text.
 * Returns 1 on success, 0 on failure. */
int rtty_mod_init(rtty_mod_t *mod, int sample_rate, int reverse_tones,
                  const char *text, size_t text_len);

/* Frees internal buffers allocated by rtty_mod_init. */
void rtty_mod_free(rtty_mod_t *mod);

/* Generates up to max_samples of 16-bit mono PCM audio.
 * Returns actual number of samples written (0 when complete). */
size_t rtty_mod_generate(rtty_mod_t *mod, int16_t *out_pcm, size_t max_samples);

/* Returns 1 if modulation has finished, 0 otherwise. */
int rtty_mod_is_done(const rtty_mod_t *mod);

/* Returns progress fraction in [0.0, 1.0]. */
double rtty_mod_progress(const rtty_mod_t *mod);

/* =========================================================================
 * Dual-Tone Quadrature Matched-Filter FSK Demodulator
 * ========================================================================= */

typedef void (*rtty_char_cb_t)(char ch, void *user_data);

/* Max boxcar length: 17.647 ms @ 96 kHz = ~1695 samples; 2048 covers up to 115 kHz */
#define RTTY_MAX_BOXCAR 2048

typedef struct {
    int sample_rate;
    double mark_hz;
    double space_hz;
    double samples_per_bit;
    int uos_enabled;
    int reverse_tones;
    double squelch;         /* 0.0 .. 1.0 */

    /* Input 2nd-order bandpass filter centered at 2210 Hz */
    double bp_b0, bp_b1, bp_b2, bp_a1, bp_a2;
    double bp_x1, bp_x2, bp_y1, bp_y2;

    /* Quadrature local oscillators */
    double phase_m, inc_m;
    double phase_s, inc_s;

    /* Matched boxcar moving-average filters (length = 3 / 170 Hz = 17.647 ms) */
    int win_len;
    int win_pos;
    double inv_win;
    double buf_im[RTTY_MAX_BOXCAR];
    double buf_qm[RTTY_MAX_BOXCAR];
    double buf_is[RTTY_MAX_BOXCAR];
    double buf_qs[RTTY_MAX_BOXCAR];
    double buf_pwr[RTTY_MAX_BOXCAR];
    double sum_im, sum_qm;
    double sum_is, sum_qs;
    double sum_pwr;
    int drift_counter;

    /* Automatic Threshold Correction (ATC) peak trackers */
    double mark_peak;
    double space_peak;

    /* Live telemetry for UI meters */
    double mark_env;        /* Smoothed Mark envelope [0..1+] */
    double space_env;       /* Smoothed Space envelope [0..1+] */
    double signal_level;    /* Combined signal level [0..1] */
    double tone_quality;    /* In-band FSK energy ratio [0..1] */
    int carrier_detect;     /* 1 when signal above squelch */
    double discriminator;   /* Normalized [-1..+1], >0 = Mark, <0 = Space */

    /* UART framing & Baudot state machine */
    int rx_state;           /* 0=WAIT_MARK, 1=IDLE, 2=START_VERIFY, 3=DATA, 4=STOP */
    double bit_timer;
    int mark_hold_samples;
    int bit_index;
    uint8_t rx_byte;
    int shift_state;
    int prev_bit_mark;

    /* Callback for decoded characters */
    rtty_char_cb_t on_char;
    void *cb_user_data;
} rtty_demod_t;

/* Initializes demodulator for given sample rate. */
void rtty_demod_init(rtty_demod_t *demod, int sample_rate,
                     int reverse_tones, int uos_enabled,
                     double squelch,
                     rtty_char_cb_t on_char, void *user_data);

/* Resets demodulator internal state without changing settings/callback. */
void rtty_demod_reset(rtty_demod_t *demod);

/* Updates runtime parameters safely. */
void rtty_demod_set_params(rtty_demod_t *demod, int reverse_tones,
                           int uos_enabled, double squelch);

/* Processes a block of 16-bit signed mono PCM samples. */
void rtty_demod_process(rtty_demod_t *demod, const int16_t *pcm, size_t count);

#ifdef __cplusplus
}
#endif

#endif /* RTTY_DSP_H */
