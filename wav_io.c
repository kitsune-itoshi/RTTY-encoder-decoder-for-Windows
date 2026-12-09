#include "wav_io.h"
#include "rtty_dsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *err_buf, size_t err_buf_len, const char *msg) {
    if (err_buf && err_buf_len > 0) {
        strncpy(err_buf, msg, err_buf_len - 1);
        err_buf[err_buf_len - 1] = '\0';
    }
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void write_wav_header(FILE *fp, uint32_t data_bytes, int sample_rate) {
    uint8_t hdr[44];
    uint32_t byte_rate = (uint32_t)sample_rate * 2u;

    memcpy(hdr + 0,  "RIFF", 4);
    put_le32(hdr + 4, 36u + data_bytes);
    memcpy(hdr + 8,  "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    put_le32(hdr + 16, 16u);                  /* PCM fmt chunk size */
    put_le16(hdr + 20, 1u);                   /* PCM format */
    put_le16(hdr + 22, 1u);                   /* Mono */
    put_le32(hdr + 24, (uint32_t)sample_rate);
    put_le32(hdr + 28, byte_rate);
    put_le16(hdr + 32, 2u);                   /* Block align */
    put_le16(hdr + 34, 16u);                  /* Bits per sample */
    memcpy(hdr + 36, "data", 4);
    put_le32(hdr + 40, data_bytes);

    fwrite(hdr, 1, 44, fp);
}

int wav_write_pcm16_mono(const char *wav_path,
                         const int16_t *pcm,
                         size_t sample_count,
                         int sample_rate,
                         char *err_buf, size_t err_buf_len) {
    FILE *fp;
    uint32_t data_bytes;

    if (!wav_path || (!pcm && sample_count > 0) || sample_rate < 8000) {
        set_err(err_buf, err_buf_len, "Invalid WAV write parameters.");
        return 0;
    }

    fp = fopen(wav_path, "wb");
    if (!fp) {
        set_err(err_buf, err_buf_len, "Could not open output WAV file for writing.");
        return 0;
    }

    data_bytes = (uint32_t)(sample_count * 2u);
    write_wav_header(fp, data_bytes, sample_rate);
    if (sample_count > 0) {
        if (fwrite(pcm, sizeof(int16_t), sample_count, fp) != sample_count) {
            fclose(fp);
            set_err(err_buf, err_buf_len, "Failed writing audio data to WAV file.");
            return 0;
        }
    }

    fclose(fp);
    return 1;
}

int wav_export_rtty(const char *wav_path,
                    const char *text, size_t text_len,
                    int sample_rate, int reverse_tones,
                    char *err_buf, size_t err_buf_len) {
    rtty_mod_t mod;
    FILE *fp;
    int16_t chunk[4096];
    uint32_t total_bytes = 0;

    if (!wav_path || !text || text_len == 0) {
        set_err(err_buf, err_buf_len, "No text available to export.");
        return 0;
    }

    if (!rtty_mod_init(&mod, sample_rate, reverse_tones, text, text_len)) {
        set_err(err_buf, err_buf_len, "Failed to initialize RTTY modulator.");
        return 0;
    }

    fp = fopen(wav_path, "wb");
    if (!fp) {
        rtty_mod_free(&mod);
        set_err(err_buf, err_buf_len, "Could not create WAV file.");
        return 0;
    }

    /* Write placeholder header */
    write_wav_header(fp, 0, sample_rate);

    while (!rtty_mod_is_done(&mod)) {
        size_t got = rtty_mod_generate(&mod, chunk, 4096);
        if (got == 0) break;
        if (fwrite(chunk, sizeof(int16_t), got, fp) != got) {
            fclose(fp);
            rtty_mod_free(&mod);
            set_err(err_buf, err_buf_len, "Disk write error while writing WAV file.");
            return 0;
        }
        total_bytes += (uint32_t)(got * 2u);
    }

    /* Patch header with final byte counts */
    fseek(fp, 0, SEEK_SET);
    write_wav_header(fp, total_bytes, sample_rate);

    fclose(fp);
    rtty_mod_free(&mod);
    return 1;
}

int wav_load_pcm16_mono(const char *wav_path,
                        int16_t **out_pcm,
                        size_t *out_sample_count,
                        int *out_sample_rate,
                        char *err_buf, size_t err_buf_len) {
    FILE *fp;
    uint8_t riff[12];
    int got_fmt = 0, got_data = 0;
    uint16_t audio_fmt = 0, num_channels = 0, bits_per_sample = 0;
    uint32_t sample_rate = 0;
    uint32_t data_size = 0;
    long data_offset = 0;
    size_t frame_bytes, num_frames, i;
    uint8_t *raw = NULL;
    int16_t *pcm = NULL;

    if (!wav_path || !out_pcm || !out_sample_count || !out_sample_rate) {
        set_err(err_buf, err_buf_len, "Invalid WAV load arguments.");
        return 0;
    }
    *out_pcm = NULL;
    *out_sample_count = 0;
    *out_sample_rate = 0;

    fp = fopen(wav_path, "rb");
    if (!fp) {
        set_err(err_buf, err_buf_len, "Could not open WAV file.");
        return 0;
    }

    if (fread(riff, 1, 12, fp) != 12 ||
        memcmp(riff, "RIFF", 4) != 0 ||
        memcmp(riff + 8, "WAVE", 4) != 0) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "Not a valid RIFF/WAVE file.");
        return 0;
    }

    /* Walk subchunks (handles LIST, JUNK, fact, bext, etc.) */
    for (;;) {
        uint8_t chdr[8];
        uint32_t csize;
        if (fread(chdr, 1, 8, fp) != 8) {
            break;
        }
        csize = get_le32(chdr + 4);

        if (memcmp(chdr, "fmt ", 4) == 0) {
            uint8_t fmt[16];
            if (csize < 16 || fread(fmt, 1, 16, fp) != 16) {
                fclose(fp);
                set_err(err_buf, err_buf_len, "Corrupted WAV fmt chunk.");
                return 0;
            }
            audio_fmt       = get_le16(fmt + 0);
            num_channels    = get_le16(fmt + 2);
            sample_rate     = get_le32(fmt + 4);
            bits_per_sample = get_le16(fmt + 14);
            got_fmt = 1;
            if (csize > 16) {
                fseek(fp, (long)(csize - 16), SEEK_CUR);
            }
        } else if (memcmp(chdr, "data", 4) == 0) {
            data_offset = ftell(fp);
            data_size   = csize;
            got_data = 1;
            fseek(fp, (long)csize, SEEK_CUR);
        } else {
            fseek(fp, (long)csize, SEEK_CUR);
        }

        /* RIFF chunks are word-aligned */
        if (csize & 1u) {
            fseek(fp, 1, SEEK_CUR);
        }
        if (got_fmt && got_data) {
            break;
        }
    }

    if (!got_fmt || !got_data) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "WAV file is missing fmt or data chunk.");
        return 0;
    }

    /* Support uncompressed PCM (1) and IEEE float (3) */
    if (audio_fmt != 1 && audio_fmt != 3) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "Only uncompressed PCM or 32-bit float WAV files are supported.");
        return 0;
    }
    if (num_channels < 1 || num_channels > 2) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "Only mono or stereo WAV files are supported.");
        return 0;
    }
    if ((audio_fmt == 1 && bits_per_sample != 8 && bits_per_sample != 16) ||
        (audio_fmt == 3 && bits_per_sample != 32)) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "Unsupported WAV bit depth (supported: 8/16-bit PCM, 32-bit float).");
        return 0;
    }
    if (sample_rate < 8000 || sample_rate > 96000) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "Sample rate must be between 8000 Hz and 96000 Hz.");
        return 0;
    }

    frame_bytes = (size_t)num_channels * (size_t)(bits_per_sample / 8);
    num_frames  = (frame_bytes > 0) ? ((size_t)data_size / frame_bytes) : 0;
    if (num_frames == 0) {
        fclose(fp);
        set_err(err_buf, err_buf_len, "WAV file contains no audio samples.");
        return 0;
    }

    raw = (uint8_t *)malloc(num_frames * frame_bytes);
    pcm = (int16_t *)malloc(num_frames * sizeof(int16_t));
    if (!raw || !pcm) {
        free(raw);
        free(pcm);
        fclose(fp);
        set_err(err_buf, err_buf_len, "Out of memory loading WAV file.");
        return 0;
    }

    fseek(fp, data_offset, SEEK_SET);
    if (fread(raw, frame_bytes, num_frames, fp) != num_frames) {
        free(raw);
        free(pcm);
        fclose(fp);
        set_err(err_buf, err_buf_len, "Unexpected end of WAV audio data.");
        return 0;
    }
    fclose(fp);

    if (audio_fmt == 1 && bits_per_sample == 16) {
        if (num_channels == 1) {
            for (i = 0; i < num_frames; ++i) {
                pcm[i] = (int16_t)get_le16(raw + i * 2);
            }
        } else {
            for (i = 0; i < num_frames; ++i) {
                int32_t l = (int16_t)get_le16(raw + i * 4);
                int32_t r = (int16_t)get_le16(raw + i * 4 + 2);
                pcm[i] = (int16_t)((l + r) / 2);
            }
        }
    } else if (audio_fmt == 1 && bits_per_sample == 8) {
        if (num_channels == 1) {
            for (i = 0; i < num_frames; ++i) {
                pcm[i] = (int16_t)(((int)raw[i] - 128) << 8);
            }
        } else {
            for (i = 0; i < num_frames; ++i) {
                int l = ((int)raw[i * 2] - 128) << 8;
                int r = ((int)raw[i * 2 + 1] - 128) << 8;
                pcm[i] = (int16_t)((l + r) / 2);
            }
        }
    } else if (audio_fmt == 3 && bits_per_sample == 32) {
        for (i = 0; i < num_frames; ++i) {
            float v;
            if (num_channels == 1) {
                memcpy(&v, raw + i * 4, 4);
            } else {
                float fl, fr;
                memcpy(&fl, raw + i * 8, 4);
                memcpy(&fr, raw + i * 8 + 4, 4);
                v = 0.5f * (fl + fr);
            }
            if (v > 1.0f) v = 1.0f;
            if (v < -1.0f) v = -1.0f;
            pcm[i] = (int16_t)(v * 32767.0f);
        }
    }

    free(raw);
    *out_pcm = pcm;
    *out_sample_count = num_frames;
    *out_sample_rate = (int)sample_rate;
    return 1;
}
