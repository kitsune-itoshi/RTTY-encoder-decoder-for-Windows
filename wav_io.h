#ifndef WAV_IO_H
#define WAV_IO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Writes a standard 16-bit signed mono PCM WAV file from an RTTY text string.
 * Returns 1 on success, 0 on error (with optional error message).
 */
int wav_export_rtty(const char *wav_path,
                    const char *text, size_t text_len,
                    int sample_rate, int reverse_tones,
                    char *err_buf, size_t err_buf_len);

/*
 * Loads a PCM WAV file (8-bit unsigned or 16-bit signed, mono or stereo)
 * into a newly malloc'd 16-bit signed mono PCM buffer.
 * Stereo is averaged to mono cleanly.
 * Caller must free(*out_pcm).
 * Returns 1 on success, 0 on error.
 */
int wav_load_pcm16_mono(const char *wav_path,
                        int16_t **out_pcm,
                        size_t *out_sample_count,
                        int *out_sample_rate,
                        char *err_buf, size_t err_buf_len);

/*
 * Writes raw 16-bit signed mono PCM samples to a WAV file.
 * Returns 1 on success, 0 on error.
 */
int wav_write_pcm16_mono(const char *wav_path,
                         const int16_t *pcm,
                         size_t sample_count,
                         int sample_rate,
                         char *err_buf, size_t err_buf_len);

#ifdef __cplusplus
}
#endif

#endif /* WAV_IO_H */
