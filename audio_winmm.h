#ifndef AUDIO_WINMM_H
#define AUDIO_WINMM_H

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stddef.h>
#include <stdint.h>
#include "rtty_dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_MAX_DEVICES 32

typedef struct {
    UINT id;                /* WAVE_MAPPER or 0..N-1 */
    char name[128];
} audio_device_info_t;

/* Enumerates playback/capture devices (first entry is always System Default / WAVE_MAPPER). */
int audio_list_output_devices(audio_device_info_t *list, int max_count);
int audio_list_input_devices(audio_device_info_t *list, int max_count);

/* =========================================================================
 * Live TX (Playback) Engine
 * ========================================================================= */

typedef struct {
    HWAVEOUT hwo;
    HANDLE hThread;
    HANDLE hEvent;
    volatile LONG stop_flag;
    volatile LONG running;
    rtty_mod_t mod;
    HWND notify_hwnd;
    UINT notify_msg_done;
    CRITICAL_SECTION cs;
} audio_tx_t;

void audio_tx_init(audio_tx_t *tx, HWND notify_hwnd, UINT msg_done);
void audio_tx_destroy(audio_tx_t *tx);
int  audio_tx_start(audio_tx_t *tx, UINT device_id, int reverse_tones,
                    const char *text, size_t text_len,
                    char *err_buf, size_t err_buf_len);
void audio_tx_stop(audio_tx_t *tx);
int  audio_tx_is_running(audio_tx_t *tx);
double audio_tx_progress(audio_tx_t *tx);

/* =========================================================================
 * Live RX (Capture + Live Demodulation) Engine
 * ========================================================================= */

#define RX_RING_CAPACITY 8192

typedef struct {
    double mark_env;
    double space_env;
    double signal_level;
    double tone_quality;
    double discriminator;
    int carrier_detect;
    int shift_state;
} rx_telemetry_t;

typedef struct {
    HWAVEIN hwi;
    HANDLE hThread;
    HANDLE hEvent;
    volatile LONG stop_flag;
    volatile LONG running;
    rtty_demod_t demod;

    /* Pending parameters applied safely on RX thread */
    volatile LONG param_reverse;
    volatile LONG param_uos;
    volatile LONG param_squelch_x1000;

    /* Thread-safe decoded character ring buffer + telemetry */
    CRITICAL_SECTION cs;
    char char_ring[RX_RING_CAPACITY];
    size_t ring_head;
    size_t ring_tail;
    rx_telemetry_t telemetry;
} audio_rx_t;

void audio_rx_init(audio_rx_t *rx);
void audio_rx_destroy(audio_rx_t *rx);
int  audio_rx_start(audio_rx_t *rx, UINT device_id,
                    int reverse_tones, int uos_enabled, double squelch,
                    char *err_buf, size_t err_buf_len);
void audio_rx_stop(audio_rx_t *rx);
int  audio_rx_is_running(audio_rx_t *rx);
void audio_rx_set_params(audio_rx_t *rx, int reverse_tones, int uos_enabled, double squelch);

/* Pops up to max_len decoded characters into out_buf. Returns count popped. */
size_t audio_rx_pop_chars(audio_rx_t *rx, char *out_buf, size_t max_len);

/* Reads snapshot of live meter telemetry. */
void audio_rx_get_telemetry(audio_rx_t *rx, rx_telemetry_t *out);

#ifdef __cplusplus
}
#endif

#endif /* AUDIO_WINMM_H */
