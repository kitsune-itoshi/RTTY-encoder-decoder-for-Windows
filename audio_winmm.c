#include "audio_winmm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TX_NUM_BUFFERS   4
#define TX_BUF_SAMPLES   2048   /* ~46 ms per buffer at 44100 Hz */

#define RX_NUM_BUFFERS   6
#define RX_BUF_SAMPLES   1024   /* ~23 ms per buffer at 44100 Hz */

static void set_err(char *err_buf, size_t err_buf_len, const char *msg) {
    if (err_buf && err_buf_len > 0) {
        strncpy(err_buf, msg, err_buf_len - 1);
        err_buf[err_buf_len - 1] = '\0';
    }
}

int audio_list_output_devices(audio_device_info_t *list, int max_count) {
    UINT n, i;
    int count = 0;

    if (!list || max_count <= 0) return 0;

    list[count].id = WAVE_MAPPER;
    strncpy(list[count].name, "Default Output Device", sizeof(list[count].name) - 1);
    list[count].name[sizeof(list[count].name) - 1] = '\0';
    count++;

    n = waveOutGetNumDevs();
    for (i = 0; i < n && count < max_count; ++i) {
        WAVEOUTCAPSA caps;
        memset(&caps, 0, sizeof(caps));
        if (waveOutGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            list[count].id = i;
            strncpy(list[count].name, caps.szPname, sizeof(list[count].name) - 1);
            list[count].name[sizeof(list[count].name) - 1] = '\0';
            count++;
        }
    }
    return count;
}

int audio_list_input_devices(audio_device_info_t *list, int max_count) {
    UINT n, i;
    int count = 0;

    if (!list || max_count <= 0) return 0;

    list[count].id = WAVE_MAPPER;
    strncpy(list[count].name, "Default Input Device", sizeof(list[count].name) - 1);
    list[count].name[sizeof(list[count].name) - 1] = '\0';
    count++;

    n = waveInGetNumDevs();
    for (i = 0; i < n && count < max_count; ++i) {
        WAVEINCAPSA caps;
        memset(&caps, 0, sizeof(caps));
        if (waveInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            list[count].id = i;
            strncpy(list[count].name, caps.szPname, sizeof(list[count].name) - 1);
            list[count].name[sizeof(list[count].name) - 1] = '\0';
            count++;
        }
    }
    return count;
}

/* =========================================================================
 * Live TX Implementation
 * ========================================================================= */

static DWORD WINAPI tx_thread_proc(LPVOID param) {
    audio_tx_t *tx = (audio_tx_t *)param;
    WAVEHDR hdrs[TX_NUM_BUFFERS];
    int16_t *bufs[TX_NUM_BUFFERS];
    int in_flight = 0;
    int i;
    int mod_finished = 0;

    memset(hdrs, 0, sizeof(hdrs));
    memset(bufs, 0, sizeof(bufs));

    for (i = 0; i < TX_NUM_BUFFERS; ++i) {
        bufs[i] = (int16_t *)malloc(TX_BUF_SAMPLES * sizeof(int16_t));
        if (!bufs[i]) goto cleanup;
        hdrs[i].lpData = (LPSTR)bufs[i];
        hdrs[i].dwBufferLength = TX_BUF_SAMPLES * sizeof(int16_t);
        if (waveOutPrepareHeader(tx->hwo, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            goto cleanup;
        }
        /* Mark initially "done" so loop fills and submits it */
        hdrs[i].dwFlags |= WHDR_DONE;
    }

    while (!InterlockedCompareExchange(&tx->stop_flag, 0, 0)) {
        int submitted_any = 0;

        for (i = 0; i < TX_NUM_BUFFERS; ++i) {
            if ((hdrs[i].dwFlags & WHDR_DONE) && !mod_finished) {
                size_t got;
                EnterCriticalSection(&tx->cs);
                got = rtty_mod_generate(&tx->mod, bufs[i], TX_BUF_SAMPLES);
                if (rtty_mod_is_done(&tx->mod)) {
                    mod_finished = 1;
                }
                LeaveCriticalSection(&tx->cs);

                if (got > 0) {
                    hdrs[i].dwBufferLength = (DWORD)(got * sizeof(int16_t));
                    hdrs[i].dwFlags &= ~WHDR_DONE;
                    if (waveOutWrite(tx->hwo, &hdrs[i], sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
                        submitted_any = 1;
                    }
                }
            }
        }

        /* Count still playing */
        in_flight = 0;
        for (i = 0; i < TX_NUM_BUFFERS; ++i) {
            if (!(hdrs[i].dwFlags & WHDR_DONE)) {
                in_flight++;
            }
        }

        if (mod_finished && in_flight == 0) {
            break;
        }

        if (!submitted_any) {
            WaitForSingleObject(tx->hEvent, 50);
        }
    }

cleanup:
    if (tx->hwo) {
        waveOutReset(tx->hwo);
        for (i = 0; i < TX_NUM_BUFFERS; ++i) {
            if (hdrs[i].dwFlags & WHDR_PREPARED) {
                waveOutUnprepareHeader(tx->hwo, &hdrs[i], sizeof(WAVEHDR));
            }
        }
        waveOutClose(tx->hwo);
        tx->hwo = NULL;
    }
    for (i = 0; i < TX_NUM_BUFFERS; ++i) {
        free(bufs[i]);
    }

    EnterCriticalSection(&tx->cs);
    rtty_mod_free(&tx->mod);
    LeaveCriticalSection(&tx->cs);

    InterlockedExchange(&tx->running, 0);

    if (tx->notify_hwnd && tx->notify_msg_done) {
        PostMessageA(tx->notify_hwnd, tx->notify_msg_done, 0, 0);
    }
    return 0;
}

void audio_tx_init(audio_tx_t *tx, HWND notify_hwnd, UINT msg_done) {
    memset(tx, 0, sizeof(*tx));
    tx->notify_hwnd = notify_hwnd;
    tx->notify_msg_done = msg_done;
    InitializeCriticalSection(&tx->cs);
    tx->hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
}

void audio_tx_destroy(audio_tx_t *tx) {
    audio_tx_stop(tx);
    if (tx->hEvent) {
        CloseHandle(tx->hEvent);
        tx->hEvent = NULL;
    }
    DeleteCriticalSection(&tx->cs);
}

int audio_tx_start(audio_tx_t *tx, UINT device_id, int reverse_tones,
                   const char *text, size_t text_len,
                   char *err_buf, size_t err_buf_len) {
    WAVEFORMATEX wfx;
    MMRESULT mr;

    audio_tx_stop(tx);

    if (!text || text_len == 0) {
        set_err(err_buf, err_buf_len, "No text to transmit.");
        return 0;
    }

    EnterCriticalSection(&tx->cs);
    if (!rtty_mod_init(&tx->mod, RTTY_DEFAULT_SR, reverse_tones, text, text_len)) {
        LeaveCriticalSection(&tx->cs);
        set_err(err_buf, err_buf_len, "Failed to initialize RTTY modulator.");
        return 0;
    }
    if (rtty_mod_is_done(&tx->mod)) {
        rtty_mod_free(&tx->mod);
        LeaveCriticalSection(&tx->cs);
        set_err(err_buf, err_buf_len, "Text contains no transmittable US-TTY characters.");
        return 0;
    }
    LeaveCriticalSection(&tx->cs);

    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 1;
    wfx.nSamplesPerSec  = RTTY_DEFAULT_SR;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 2;
    wfx.nAvgBytesPerSec = RTTY_DEFAULT_SR * 2;

    ResetEvent(tx->hEvent);
    mr = waveOutOpen(&tx->hwo, device_id, &wfx,
                     (DWORD_PTR)tx->hEvent, 0, CALLBACK_EVENT);
    if (mr != MMSYSERR_NOERROR) {
        EnterCriticalSection(&tx->cs);
        rtty_mod_free(&tx->mod);
        LeaveCriticalSection(&tx->cs);
        set_err(err_buf, err_buf_len, "Could not open audio output device.");
        return 0;
    }

    InterlockedExchange(&tx->stop_flag, 0);
    InterlockedExchange(&tx->running, 1);

    tx->hThread = CreateThread(NULL, 0, tx_thread_proc, tx, 0, NULL);
    if (!tx->hThread) {
        waveOutClose(tx->hwo);
        tx->hwo = NULL;
        EnterCriticalSection(&tx->cs);
        rtty_mod_free(&tx->mod);
        LeaveCriticalSection(&tx->cs);
        InterlockedExchange(&tx->running, 0);
        set_err(err_buf, err_buf_len, "Could not start transmit worker thread.");
        return 0;
    }

    return 1;
}

void audio_tx_stop(audio_tx_t *tx) {
    if (!tx) return;
    InterlockedExchange(&tx->stop_flag, 1);
    if (tx->hEvent) SetEvent(tx->hEvent);
    if (tx->hThread) {
        WaitForSingleObject(tx->hThread, 3000);
        CloseHandle(tx->hThread);
        tx->hThread = NULL;
    }
    InterlockedExchange(&tx->running, 0);
}

int audio_tx_is_running(audio_tx_t *tx) {
    return (tx && InterlockedCompareExchange(&tx->running, 0, 0) != 0);
}

double audio_tx_progress(audio_tx_t *tx) {
    double p = 0.0;
    if (!tx) return 0.0;
    EnterCriticalSection(&tx->cs);
    p = rtty_mod_progress(&tx->mod);
    LeaveCriticalSection(&tx->cs);
    return p;
}

/* =========================================================================
 * Live RX Implementation
 * ========================================================================= */

static void rx_on_decoded_char(char ch, void *user_data) {
    audio_rx_t *rx = (audio_rx_t *)user_data;
    size_t next;

    EnterCriticalSection(&rx->cs);
    next = (rx->ring_head + 1) % RX_RING_CAPACITY;
    if (next != rx->ring_tail) {
        rx->char_ring[rx->ring_head] = ch;
        rx->ring_head = next;
    }
    LeaveCriticalSection(&rx->cs);
}

static DWORD WINAPI rx_thread_proc(LPVOID param) {
    audio_rx_t *rx = (audio_rx_t *)param;
    WAVEHDR hdrs[RX_NUM_BUFFERS];
    int16_t *bufs[RX_NUM_BUFFERS];
    int i;

    memset(hdrs, 0, sizeof(hdrs));
    memset(bufs, 0, sizeof(bufs));

    for (i = 0; i < RX_NUM_BUFFERS; ++i) {
        bufs[i] = (int16_t *)malloc(RX_BUF_SAMPLES * sizeof(int16_t));
        if (!bufs[i]) goto cleanup;
        hdrs[i].lpData = (LPSTR)bufs[i];
        hdrs[i].dwBufferLength = RX_BUF_SAMPLES * sizeof(int16_t);
        if (waveInPrepareHeader(rx->hwi, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            goto cleanup;
        }
        if (waveInAddBuffer(rx->hwi, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            goto cleanup;
        }
    }

    if (waveInStart(rx->hwi) != MMSYSERR_NOERROR) {
        goto cleanup;
    }

    while (!InterlockedCompareExchange(&rx->stop_flag, 0, 0)) {
        int processed = 0;

        /* Apply any updated UI parameters */
        {
            int rev = (int)InterlockedCompareExchange(&rx->param_reverse, 0, 0);
            int uos = (int)InterlockedCompareExchange(&rx->param_uos, 0, 0);
            double sq = (double)InterlockedCompareExchange(&rx->param_squelch_x1000, 0, 0) / 1000.0;
            rtty_demod_set_params(&rx->demod, rev, uos, sq);
        }

        for (i = 0; i < RX_NUM_BUFFERS; ++i) {
            if (hdrs[i].dwFlags & WHDR_DONE) {
                size_t samples = hdrs[i].dwBytesRecorded / sizeof(int16_t);
                if (samples > 0) {
                    rtty_demod_process(&rx->demod, bufs[i], samples);
                }

                EnterCriticalSection(&rx->cs);
                rx->telemetry.mark_env       = rx->demod.mark_env;
                rx->telemetry.space_env      = rx->demod.space_env;
                rx->telemetry.signal_level   = rx->demod.signal_level;
                rx->telemetry.tone_quality   = rx->demod.tone_quality;
                rx->telemetry.discriminator  = rx->demod.discriminator;
                rx->telemetry.carrier_detect = rx->demod.carrier_detect;
                rx->telemetry.shift_state    = rx->demod.shift_state;
                LeaveCriticalSection(&rx->cs);

                if (!InterlockedCompareExchange(&rx->stop_flag, 0, 0)) {
                    hdrs[i].dwBytesRecorded = 0;
                    hdrs[i].dwFlags &= ~WHDR_DONE;
                    waveInAddBuffer(rx->hwi, &hdrs[i], sizeof(WAVEHDR));
                }
                processed = 1;
            }
        }

        if (!processed) {
            WaitForSingleObject(rx->hEvent, 50);
        }
    }

cleanup:
    if (rx->hwi) {
        waveInStop(rx->hwi);
        waveInReset(rx->hwi);
        for (i = 0; i < RX_NUM_BUFFERS; ++i) {
            if (hdrs[i].dwFlags & WHDR_PREPARED) {
                waveInUnprepareHeader(rx->hwi, &hdrs[i], sizeof(WAVEHDR));
            }
        }
        waveInClose(rx->hwi);
        rx->hwi = NULL;
    }
    for (i = 0; i < RX_NUM_BUFFERS; ++i) {
        free(bufs[i]);
    }

    EnterCriticalSection(&rx->cs);
    memset(&rx->telemetry, 0, sizeof(rx->telemetry));
    LeaveCriticalSection(&rx->cs);

    InterlockedExchange(&rx->running, 0);
    return 0;
}

void audio_rx_init(audio_rx_t *rx) {
    memset(rx, 0, sizeof(*rx));
    InitializeCriticalSection(&rx->cs);
    rx->hEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
}

void audio_rx_destroy(audio_rx_t *rx) {
    audio_rx_stop(rx);
    if (rx->hEvent) {
        CloseHandle(rx->hEvent);
        rx->hEvent = NULL;
    }
    DeleteCriticalSection(&rx->cs);
}

int audio_rx_start(audio_rx_t *rx, UINT device_id,
                   int reverse_tones, int uos_enabled, double squelch,
                   char *err_buf, size_t err_buf_len) {
    WAVEFORMATEX wfx;
    MMRESULT mr;

    audio_rx_stop(rx);

    InterlockedExchange(&rx->param_reverse, reverse_tones ? 1 : 0);
    InterlockedExchange(&rx->param_uos, uos_enabled ? 1 : 0);
    InterlockedExchange(&rx->param_squelch_x1000, (LONG)(squelch * 1000.0 + 0.5));

    rtty_demod_init(&rx->demod, RTTY_DEFAULT_SR, reverse_tones, uos_enabled,
                    squelch, rx_on_decoded_char, rx);

    EnterCriticalSection(&rx->cs);
    rx->ring_head = 0;
    rx->ring_tail = 0;
    memset(&rx->telemetry, 0, sizeof(rx->telemetry));
    LeaveCriticalSection(&rx->cs);

    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 1;
    wfx.nSamplesPerSec  = RTTY_DEFAULT_SR;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 2;
    wfx.nAvgBytesPerSec = RTTY_DEFAULT_SR * 2;

    ResetEvent(rx->hEvent);
    mr = waveInOpen(&rx->hwi, device_id, &wfx,
                    (DWORD_PTR)rx->hEvent, 0, CALLBACK_EVENT);
    if (mr != MMSYSERR_NOERROR) {
        set_err(err_buf, err_buf_len, "Could not open audio input device.");
        return 0;
    }

    InterlockedExchange(&rx->stop_flag, 0);
    InterlockedExchange(&rx->running, 1);

    rx->hThread = CreateThread(NULL, 0, rx_thread_proc, rx, 0, NULL);
    if (!rx->hThread) {
        waveInClose(rx->hwi);
        rx->hwi = NULL;
        InterlockedExchange(&rx->running, 0);
        set_err(err_buf, err_buf_len, "Could not start receive worker thread.");
        return 0;
    }

    return 1;
}

void audio_rx_stop(audio_rx_t *rx) {
    if (!rx) return;
    InterlockedExchange(&rx->stop_flag, 1);
    if (rx->hEvent) SetEvent(rx->hEvent);
    if (rx->hThread) {
        WaitForSingleObject(rx->hThread, 3000);
        CloseHandle(rx->hThread);
        rx->hThread = NULL;
    }
    InterlockedExchange(&rx->running, 0);
}

int audio_rx_is_running(audio_rx_t *rx) {
    return (rx && InterlockedCompareExchange(&rx->running, 0, 0) != 0);
}

void audio_rx_set_params(audio_rx_t *rx, int reverse_tones, int uos_enabled, double squelch) {
    if (!rx) return;
    if (squelch < 0.0) squelch = 0.0;
    if (squelch > 1.0) squelch = 1.0;
    InterlockedExchange(&rx->param_reverse, reverse_tones ? 1 : 0);
    InterlockedExchange(&rx->param_uos, uos_enabled ? 1 : 0);
    InterlockedExchange(&rx->param_squelch_x1000, (LONG)(squelch * 1000.0 + 0.5));
}

size_t audio_rx_pop_chars(audio_rx_t *rx, char *out_buf, size_t max_len) {
    size_t count = 0;
    if (!rx || !out_buf || max_len == 0) return 0;

    EnterCriticalSection(&rx->cs);
    while (count < max_len && rx->ring_tail != rx->ring_head) {
        out_buf[count++] = rx->char_ring[rx->ring_tail];
        rx->ring_tail = (rx->ring_tail + 1) % RX_RING_CAPACITY;
    }
    LeaveCriticalSection(&rx->cs);
    return count;
}

void audio_rx_get_telemetry(audio_rx_t *rx, rx_telemetry_t *out) {
    if (!rx || !out) return;
    EnterCriticalSection(&rx->cs);
    *out = rx->telemetry;
    LeaveCriticalSection(&rx->cs);
}
