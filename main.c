#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rtty_dsp.h"
#include "wav_io.h"
#include "audio_winmm.h"

/* =========================================================================
 * Constants & Control IDs
 * ========================================================================= */

#define APP_CLASS_NAME    "RTTYModemHCWndClass"
#define METER_CLASS_NAME  "RTTYMeterControl"
#define PROG_CLASS_NAME   "RTTYProgControl"
#define APP_TITLE         "RTTY 45.45 Modem  (2125 Hz Mark / 2295 Hz Space)"

#define WM_APP_TX_DONE    (WM_APP + 1)
#define TIMER_UI_POLL     101

enum {
    ID_BTN_THEME = 1001,
    ID_BTN_FONT,
    ID_BTN_UOS,
    ID_BTN_REV,
    ID_CMB_OUT,
    ID_CMB_IN,
    ID_BTN_REFRESH,

    ID_BTN_TX_LOAD,
    ID_BTN_TX_START,
    ID_BTN_TX_STOP,
    ID_BTN_TX_WAV,
    ID_BTN_TX_CLEAR,
    ID_EDT_TX,
    ID_CTL_TX_PROG,

    ID_BTN_RX_START,
    ID_BTN_RX_STOP,
    ID_BTN_RX_WAV,
    ID_BTN_RX_AUTOLOG,
    ID_BTN_RX_SAVE,
    ID_BTN_RX_CLEAR,
    ID_SLD_SQUELCH,
    ID_CTL_RX_METER,
    ID_EDT_RX
};

/* Button visual styles for owner-drawn high-contrast buttons */
enum {
    BSTYLE_NORMAL = 0,
    BSTYLE_PRIMARY,
    BSTYLE_SUCCESS,
    BSTYLE_DANGER,
    BSTYLE_TOGGLE_ON
};

/* =========================================================================
 * High-Contrast Theme Palette
 * ========================================================================= */

typedef struct {
    COLORREF bg_window;
    COLORREF bg_panel;
    COLORREF bg_edit;
    COLORREF bg_btn;
    COLORREF bg_btn_hover;
    COLORREF bg_btn_pressed;
    COLORREF bg_btn_disabled;
    COLORREF bg_primary;
    COLORREF bg_success;
    COLORREF bg_danger;
    COLORREF bg_toggle_on;
    COLORREF bg_status;

    COLORREF fg_text;
    COLORREF fg_muted;
    COLORREF fg_edit;
    COLORREF fg_btn_text;
    COLORREF fg_btn_disabled;
    COLORREF fg_accent_text;  /* Text on colored action buttons */
    COLORREF fg_mark;
    COLORREF fg_space;
    COLORREF fg_carrier;
    COLORREF fg_warn;

    COLORREF border_panel;
    COLORREF border_btn;
    COLORREF border_focus;
} hc_theme_t;

static const hc_theme_t g_theme_dark = {
    /* Backgrounds */
    RGB(10,  13,  18),   /* bg_window       */
    RGB(20,  26,  36),   /* bg_panel        */
    RGB(0,   0,   0),    /* bg_edit (21:1!) */
    RGB(30,  39,  54),   /* bg_btn          */
    RGB(46,  60,  82),   /* bg_btn_hover    */
    RGB(18,  24,  34),   /* bg_btn_pressed  */
    RGB(22,  26,  32),   /* bg_btn_disabled */
    RGB(0,   118, 214),  /* bg_primary      */
    RGB(0,   138, 72),   /* bg_success      */
    RGB(198, 34,  34),   /* bg_danger       */
    RGB(214, 158, 0),    /* bg_toggle_on    */
    RGB(16,  21,  29),   /* bg_status       */

    /* Foregrounds */
    RGB(255, 255, 255),  /* fg_text         */
    RGB(186, 202, 222),  /* fg_muted        */
    RGB(255, 255, 255),  /* fg_edit         */
    RGB(255, 255, 255),  /* fg_btn_text     */
    RGB(110, 122, 138),  /* fg_btn_disabled */
    RGB(255, 255, 255),  /* fg_accent_text  */
    RGB(0,   229, 255),  /* fg_mark (cyan)  */
    RGB(255, 212, 0),    /* fg_space (amber)*/
    RGB(0,   230, 118),  /* fg_carrier      */
    RGB(255, 96,  96),   /* fg_warn         */

    /* Borders */
    RGB(92,  114, 142),  /* border_panel    */
    RGB(168, 192, 220),  /* border_btn      */
    RGB(255, 220, 0)     /* border_focus    */
};

static const hc_theme_t g_theme_light = {
    /* Backgrounds */
    RGB(235, 239, 245),  /* bg_window       */
    RGB(255, 255, 255),  /* bg_panel        */
    RGB(255, 255, 255),  /* bg_edit         */
    RGB(244, 246, 250),  /* bg_btn          */
    RGB(222, 232, 248),  /* bg_btn_hover    */
    RGB(200, 214, 235),  /* bg_btn_pressed  */
    RGB(232, 235, 240),  /* bg_btn_disabled */
    RGB(0,   68,  158),  /* bg_primary      */
    RGB(0,   104, 55),   /* bg_success      */
    RGB(176, 0,   32),   /* bg_danger       */
    RGB(0,   68,  158),  /* bg_toggle_on    */
    RGB(224, 230, 240),  /* bg_status       */

    /* Foregrounds */
    RGB(0,   0,   0),    /* fg_text         */
    RGB(42,  52,  66),   /* fg_muted        */
    RGB(0,   0,   0),    /* fg_edit         */
    RGB(0,   0,   0),    /* fg_btn_text     */
    RGB(130, 138, 150),  /* fg_btn_disabled */
    RGB(255, 255, 255),  /* fg_accent_text  */
    RGB(0,   82,  176),  /* fg_mark         */
    RGB(178, 72,  0),    /* fg_space        */
    RGB(0,   112, 58),   /* fg_carrier      */
    RGB(176, 0,   32),   /* fg_warn         */

    /* Borders */
    RGB(32,  42,  56),   /* border_panel    */
    RGB(24,  32,  44),   /* border_btn      */
    RGB(0,   82,  204)   /* border_focus    */
};

/* =========================================================================
 * Application State
 * ========================================================================= */

typedef struct {
    HWND hwnd;
    HINSTANCE hInst;
    double dpi_scale;

    int dark_mode;          /* 1 = Dark HC, 0 = Light HC */
    int font_size_idx;      /* 0 = Medium, 1 = Large, 2 = XL */
    int uos_enabled;        /* 1 = Unshift on Space ON */
    int reverse_tones;      /* 0 = 2125M/2295S, 1 = reversed */
    int squelch_pct;        /* 0..100 */

    /* Fonts & Brushes */
    HFONT hFontUI;
    HFONT hFontUIBold;
    HFONT hFontTitle;
    HFONT hFontMono;
    HBRUSH hBrWindow;
    HBRUSH hBrPanel;
    HBRUSH hBrEdit;

    /* Controls */
    HWND hBtnTheme, hBtnFont, hBtnUos, hBtnRev;
    HWND hLblOut, hCmbOut, hLblIn, hCmbIn, hBtnRefresh;

    HWND hBtnTxLoad, hBtnTxStart, hBtnTxStop, hBtnTxWav, hBtnTxClear;
    HWND hEdtTx, hCtlTxProg;

    HWND hBtnRxStart, hBtnRxStop, hBtnRxWav, hBtnRxAutoLog, hBtnRxSave, hBtnRxClear;
    HWND hLblSquelch, hSldSquelch, hCtlRxMeter;
    HWND hEdtRx;

    /* Hover tracking for owner-drawn buttons */
    HWND hHoverBtn;

    /* Audio devices */
    audio_device_info_t out_devs[AUDIO_MAX_DEVICES];
    int out_dev_count;
    audio_device_info_t in_devs[AUDIO_MAX_DEVICES];
    int in_dev_count;

    /* Engines */
    audio_tx_t tx;
    audio_rx_t rx;

    /* Auto-log file state */
    int autolog_enabled;
    char autolog_path[MAX_PATH];
    FILE *autolog_fp;

    /* Decoded line-ending state for CRLF normalization */
    int rx_last_was_cr;
    size_t rx_total_chars;

    /* UI status & cached layout rects */
    char status_msg[256];
    RECT rcHeader;
    RECT rcTxPanel;
    RECT rcRxPanel;
    RECT rcStatusBar;
    RECT rcTxStats;
    RECT rcRxInfo;

    /* Original edit WndProc for Ctrl+A support */
    WNDPROC origEditProc;
} app_state_t;

static app_state_t g_app;

static const hc_theme_t *cur_theme(void) {
    return g_app.dark_mode ? &g_theme_dark : &g_theme_light;
}

static int S(int px) {
    return (int)(px * g_app.dpi_scale + 0.5);
}

static void set_status(const char *msg) {
    strncpy(g_app.status_msg, msg, sizeof(g_app.status_msg) - 1);
    g_app.status_msg[sizeof(g_app.status_msg) - 1] = '\0';
    if (g_app.hwnd) {
        InvalidateRect(g_app.hwnd, &g_app.rcStatusBar, FALSE);
    }
}

/* =========================================================================
 * Font & Brush Creation (XP -> Win11 safe)
 * ========================================================================= */

static int font_exists(const char *face) {
    HDC hdc = GetDC(NULL);
    LOGFONTA lf;
    HFONT hf, old;
    char actual[LF_FACESIZE] = {0};

    memset(&lf, 0, sizeof(lf));
    strncpy(lf.lfFaceName, face, LF_FACESIZE - 1);
    hf = CreateFontIndirectA(&lf);
    old = (HFONT)SelectObject(hdc, hf);
    GetTextFaceA(hdc, LF_FACESIZE, actual);
    SelectObject(hdc, old);
    DeleteObject(hf);
    ReleaseDC(NULL, hdc);

    return (_stricmp(actual, face) == 0);
}

static void rebuild_fonts_and_brushes(void) {
    static const int mono_pts[3] = { 11, 14, 17 };
    const char *ui_face   = font_exists("Segoe UI") ? "Segoe UI" : "Tahoma";
    const char *mono_face = font_exists("Consolas") ? "Consolas" : "Lucida Console";
    const hc_theme_t *th  = cur_theme();
    int dpi = (int)(96.0 * g_app.dpi_scale + 0.5);

    if (g_app.hFontUI)     DeleteObject(g_app.hFontUI);
    if (g_app.hFontUIBold) DeleteObject(g_app.hFontUIBold);
    if (g_app.hFontTitle)  DeleteObject(g_app.hFontTitle);
    if (g_app.hFontMono)   DeleteObject(g_app.hFontMono);
    if (g_app.hBrWindow)   DeleteObject(g_app.hBrWindow);
    if (g_app.hBrPanel)    DeleteObject(g_app.hBrPanel);
    if (g_app.hBrEdit)     DeleteObject(g_app.hBrEdit);

    g_app.hFontUI = CreateFontA(
        -MulDiv(10, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, ui_face);

    g_app.hFontUIBold = CreateFontA(
        -MulDiv(10, dpi, 72), 0, 0, 0, FW_BOLD, 0, 0, 0,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, ui_face);

    g_app.hFontTitle = CreateFontA(
        -MulDiv(12, dpi, 72), 0, 0, 0, FW_BOLD, 0, 0, 0,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, ui_face);

    g_app.hFontMono = CreateFontA(
        -MulDiv(mono_pts[g_app.font_size_idx], dpi, 72), 0, 0, 0, FW_BOLD, 0, 0, 0,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, mono_face);

    g_app.hBrWindow = CreateSolidBrush(th->bg_window);
    g_app.hBrPanel  = CreateSolidBrush(th->bg_panel);
    g_app.hBrEdit   = CreateSolidBrush(th->bg_edit);

    if (g_app.hwnd) {
        HWND ctls[] = {
            g_app.hBtnTheme, g_app.hBtnFont, g_app.hBtnUos, g_app.hBtnRev,
            g_app.hLblOut, g_app.hCmbOut, g_app.hLblIn, g_app.hCmbIn, g_app.hBtnRefresh,
            g_app.hBtnTxLoad, g_app.hBtnTxStart, g_app.hBtnTxStop, g_app.hBtnTxWav, g_app.hBtnTxClear,
            g_app.hBtnRxStart, g_app.hBtnRxStop, g_app.hBtnRxWav, g_app.hBtnRxAutoLog,
            g_app.hBtnRxSave, g_app.hBtnRxClear, g_app.hLblSquelch
        };
        size_t i;
        for (i = 0; i < sizeof(ctls) / sizeof(ctls[0]); ++i) {
            if (ctls[i]) {
                SendMessageA(ctls[i], WM_SETFONT, (WPARAM)g_app.hFontUIBold, TRUE);
            }
        }
        if (g_app.hCmbOut) SendMessageA(g_app.hCmbOut, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
        if (g_app.hCmbIn)  SendMessageA(g_app.hCmbIn,  WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
        if (g_app.hEdtTx)  SendMessageA(g_app.hEdtTx,  WM_SETFONT, (WPARAM)g_app.hFontMono, TRUE);
        if (g_app.hEdtRx)  SendMessageA(g_app.hEdtRx,  WM_SETFONT, (WPARAM)g_app.hFontMono, TRUE);
        RedrawWindow(g_app.hwnd, NULL, NULL,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
}

/* =========================================================================
 * Subclass for Edit Controls (Ctrl+A Select All)
 * ========================================================================= */

static LRESULT CALLBACK edit_subclass_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN && wParam == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        SendMessageA(hwnd, EM_SETSEL, 0, -1);
        return 0;
    }
    return CallWindowProcA(g_app.origEditProc, hwnd, msg, wParam, lParam);
}

/* =========================================================================
 * Helper: Read TX text as malloc'd string
 * ========================================================================= */

static char *get_edit_text(HWND hEdit, size_t *out_len) {
    int len = GetWindowTextLengthA(hEdit);
    char *buf;
    if (len < 0) len = 0;
    buf = (char *)malloc((size_t)len + 1);
    if (!buf) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    GetWindowTextA(hEdit, buf, len + 1);
    if (out_len) *out_len = (size_t)len;
    return buf;
}

static void update_tx_stats_area(void) {
    if (g_app.hwnd) {
        InvalidateRect(g_app.hwnd, &g_app.rcTxStats, FALSE);
    }
}

static void update_button_states(void) {
    int tx_on = audio_tx_is_running(&g_app.tx);
    int rx_on = audio_rx_is_running(&g_app.rx);

    EnableWindow(g_app.hBtnTxStart, !tx_on);
    EnableWindow(g_app.hBtnTxStop,   tx_on);
    EnableWindow(g_app.hBtnTxLoad,  !tx_on);
    EnableWindow(g_app.hBtnTxWav,   !tx_on);
    EnableWindow(g_app.hBtnTxClear, !tx_on);

    EnableWindow(g_app.hBtnRxStart, !rx_on);
    EnableWindow(g_app.hBtnRxStop,   rx_on);
    EnableWindow(g_app.hBtnRxWav,   !rx_on);

    SetWindowTextA(g_app.hBtnTheme, g_app.dark_mode ? "Theme: Dark HC" : "Theme: Light HC");
    SetWindowTextA(g_app.hBtnFont,
        g_app.font_size_idx == 0 ? "Font: M" :
        (g_app.font_size_idx == 1 ? "Font: L" : "Font: XL"));
    SetWindowTextA(g_app.hBtnUos, g_app.uos_enabled ? "UOS: ON" : "UOS: OFF");
    SetWindowTextA(g_app.hBtnRev, g_app.reverse_tones ? "REV: ON" : "REV: OFF");
    SetWindowTextA(g_app.hBtnRxAutoLog,
        g_app.autolog_enabled ? "Auto-Log .TXT: ON" : "Auto-Log .TXT: OFF");

    InvalidateRect(g_app.hwnd, &g_app.rcTxStats, FALSE);
    InvalidateRect(g_app.hwnd, &g_app.rcRxInfo, FALSE);
}

/* =========================================================================
 * RX Text Stream Appender + Live Auto-Log Writer
 * ========================================================================= */

static void append_rx_chars(const char *chars, size_t count) {
    char formatted[4096];
    size_t fi = 0;
    size_t i;

    if (!chars || count == 0) return;

    for (i = 0; i < count && fi + 2 < sizeof(formatted); ++i) {
        char c = chars[i];
        if (c == '\r') {
            formatted[fi++] = '\r';
            formatted[fi++] = '\n';
            g_app.rx_last_was_cr = 1;
            g_app.rx_total_chars++;
        } else if (c == '\n') {
            if (!g_app.rx_last_was_cr) {
                formatted[fi++] = '\r';
                formatted[fi++] = '\n';
                g_app.rx_total_chars++;
            }
            g_app.rx_last_was_cr = 0;
        } else {
            formatted[fi++] = c;
            g_app.rx_last_was_cr = 0;
            g_app.rx_total_chars++;
        }
    }
    formatted[fi] = '\0';

    if (fi > 0) {
        /* Append to RX edit box cleanly and scroll to end */
        int cur_len = GetWindowTextLengthA(g_app.hEdtRx);
        /* Cap display buffer at ~200 KB so XP edit control never hits limits */
        if (cur_len > 200000) {
            SendMessageA(g_app.hEdtRx, EM_SETSEL, 0, 50000);
            SendMessageA(g_app.hEdtRx, EM_REPLACESEL, FALSE, (LPARAM)"");
            cur_len = GetWindowTextLengthA(g_app.hEdtRx);
        }
        SendMessageA(g_app.hEdtRx, EM_SETSEL, (WPARAM)cur_len, (LPARAM)cur_len);
        SendMessageA(g_app.hEdtRx, EM_REPLACESEL, FALSE, (LPARAM)formatted);
        SendMessageA(g_app.hEdtRx, EM_SCROLLCARET, 0, 0);

        /* Write to live auto-log .txt file immediately if enabled */
        if (g_app.autolog_enabled && g_app.autolog_fp) {
            fwrite(formatted, 1, fi, g_app.autolog_fp);
            fflush(g_app.autolog_fp);
        }
    }
}

/* =========================================================================
 * File Operations: Load TX .txt, Export TX .wav, Decode .wav, Save RX .txt
 * ========================================================================= */

static void load_txt_file_path(const char *path) {
    FILE *fp = fopen(path, "rb");
    long sz;
    char *raw;
    char *norm;
    size_t i, o = 0;
    char msg[320];

    if (!fp) {
        MessageBoxA(g_app.hwnd, "Could not open the selected text file.", APP_TITLE, MB_ICONERROR);
        return;
    }
    fseek(fp, 0, SEEK_END);
    sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    if (sz < 0) sz = 0;
    if (sz > 512 * 1024) {
        fclose(fp);
        MessageBoxA(g_app.hwnd, "Text file exceeds 512 KB limit.", APP_TITLE, MB_ICONWARNING);
        return;
    }

    raw = (char *)malloc((size_t)sz + 1);
    norm = (char *)malloc((size_t)sz * 2 + 2);
    if (!raw || !norm) {
        free(raw);
        free(norm);
        fclose(fp);
        return;
    }
    if (sz > 0) {
        size_t rd = fread(raw, 1, (size_t)sz, fp);
        raw[rd] = '\0';
        sz = (long)rd;
    } else {
        raw[0] = '\0';
    }
    fclose(fp);

    /* Skip UTF-8 BOM if present */
    i = 0;
    if (sz >= 3 && (unsigned char)raw[0] == 0xEF &&
        (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
        i = 3;
    }

    /* Normalize newlines to CRLF for Win32 edit box */
    for (; i < (size_t)sz; ++i) {
        if (raw[i] == '\r') {
            if (i + 1 < (size_t)sz && raw[i + 1] == '\n') i++;
            norm[o++] = '\r';
            norm[o++] = '\n';
        } else if (raw[i] == '\n') {
            norm[o++] = '\r';
            norm[o++] = '\n';
        } else if (raw[i] != '\0') {
            norm[o++] = raw[i];
        }
    }
    norm[o] = '\0';

    SetWindowTextA(g_app.hEdtTx, norm);
    free(raw);
    free(norm);

    _snprintf(msg, sizeof(msg), "Loaded text file (%ld bytes): %s", sz, path);
    msg[sizeof(msg) - 1] = '\0';
    set_status(msg);
    update_tx_stats_area();
}

static void action_tx_load(void) {
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = {0};

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = g_app.hwnd;
    ofn.lpstrFilter = "Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    ofn.lpstrTitle  = "Load Text File for RTTY Transmission";

    if (GetOpenFileNameA(&ofn)) {
        load_txt_file_path(path);
    }
}

static void action_tx_save_wav(void) {
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = "rtty_output.wav";
    size_t len = 0;
    char *text = get_edit_text(g_app.hEdtTx, &len);
    char err[256] = {0};

    if (!text || len == 0) {
        free(text);
        MessageBoxA(g_app.hwnd, "Please load or type text in the Transmit box first.",
                    APP_TITLE, MB_ICONINFORMATION);
        return;
    }

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = g_app.hwnd;
    ofn.lpstrFilter = "WAV Audio (*.wav)\0*.wav\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = "wav";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle  = "Export RTTY Audio to WAV File";

    if (GetSaveFileNameA(&ofn)) {
        HCURSOR oldCur = SetCursor(LoadCursorA(NULL, IDC_WAIT));
        int ok = wav_export_rtty(path, text, len, RTTY_DEFAULT_SR,
                                 g_app.reverse_tones, err, sizeof(err));
        SetCursor(oldCur);
        if (ok) {
            char msg[320];
            _snprintf(msg, sizeof(msg), "Exported 45.45 baud RTTY WAV: %s", path);
            msg[sizeof(msg) - 1] = '\0';
            set_status(msg);
        } else {
            MessageBoxA(g_app.hwnd, err, APP_TITLE, MB_ICONERROR);
        }
    }
    free(text);
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} decode_accum_t;

static void wav_decode_cb(char ch, void *ud) {
    decode_accum_t *acc = (decode_accum_t *)ud;
    if (acc->len + 1 >= acc->cap) {
        size_t ncap = (acc->cap == 0) ? 4096 : acc->cap * 2;
        char *nb = (char *)realloc(acc->buf, ncap);
        if (!nb) return;
        acc->buf = nb;
        acc->cap = ncap;
    }
    acc->buf[acc->len++] = ch;
}

static void decode_wav_file_path(const char *path) {
    int16_t *pcm = NULL;
    size_t samples = 0;
    int sr = 0;
    char err[256] = {0};
    rtty_demod_t demod;
    decode_accum_t acc;
    HCURSOR oldCur;

    memset(&acc, 0, sizeof(acc));
    oldCur = SetCursor(LoadCursorA(NULL, IDC_WAIT));
    if (!wav_load_pcm16_mono(path, &pcm, &samples, &sr, err, sizeof(err))) {
        SetCursor(oldCur);
        MessageBoxA(g_app.hwnd, err, APP_TITLE, MB_ICONERROR);
        return;
    }

    rtty_demod_init(&demod, sr, g_app.reverse_tones, g_app.uos_enabled,
                    (double)g_app.squelch_pct / 100.0, wav_decode_cb, &acc);
    rtty_demod_process(&demod, pcm, samples);
    free(pcm);
    SetCursor(oldCur);

    if (acc.len > 0) {
        char msg[320];
        append_rx_chars(acc.buf, acc.len);
        _snprintf(msg, sizeof(msg), "Decoded %u characters from %s (%d Hz)",
                  (unsigned)acc.len, path, sr);
        msg[sizeof(msg) - 1] = '\0';
        set_status(msg);
    } else {
        set_status("No RTTY signal decoded from WAV (check Squelch or REV tone setting).");
        MessageBoxA(g_app.hwnd,
            "No valid 45.45 baud RTTY characters were detected in this WAV file.\n"
            "Try lowering the Squelch slider or toggling REV if tones are inverted.",
            APP_TITLE, MB_ICONINFORMATION);
    }
    free(acc.buf);
    InvalidateRect(g_app.hwnd, &g_app.rcRxInfo, FALSE);
}

static void action_rx_decode_wav(void) {
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = {0};

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = g_app.hwnd;
    ofn.lpstrFilter = "WAV Audio (*.wav)\0*.wav\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    ofn.lpstrTitle  = "Select RTTY WAV File to Decode";

    if (GetOpenFileNameA(&ofn)) {
        decode_wav_file_path(path);
    }
}

static void action_rx_save_txt(void) {
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = "rtty_decoded.txt";
    size_t len = 0;
    char *text = get_edit_text(g_app.hEdtRx, &len);

    if (!text) return;

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = g_app.hwnd;
    ofn.lpstrFilter = "Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = "txt";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle  = "Save Decoded RTTY Text";

    if (GetSaveFileNameA(&ofn)) {
        FILE *fp = fopen(path, "wb");
        if (fp) {
            if (len > 0) fwrite(text, 1, len, fp);
            fclose(fp);
            {
                char msg[320];
                _snprintf(msg, sizeof(msg), "Saved decoded text (%u bytes): %s",
                          (unsigned)len, path);
                msg[sizeof(msg) - 1] = '\0';
                set_status(msg);
            }
        } else {
            MessageBoxA(g_app.hwnd, "Could not save decoded text file.",
                        APP_TITLE, MB_ICONERROR);
        }
    }
    free(text);
}

static void action_rx_toggle_autolog(void) {
    if (g_app.autolog_enabled) {
        if (g_app.autolog_fp) {
            fclose(g_app.autolog_fp);
            g_app.autolog_fp = NULL;
        }
        g_app.autolog_enabled = 0;
        g_app.autolog_path[0] = '\0';
        set_status("Auto-logging to .txt stopped.");
        update_button_states();
        return;
    }

    {
        OPENFILENAMEA ofn;
        char path[MAX_PATH] = "rtty_live_log.txt";
        FILE *fp;

        memset(&ofn, 0, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner   = g_app.hwnd;
        ofn.lpstrFilter = "Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile   = path;
        ofn.nMaxFile    = MAX_PATH;
        ofn.lpstrDefExt = "txt";
        ofn.Flags       = OFN_PATHMUSTEXIST;
        ofn.lpstrTitle  = "Choose Live Auto-Log Text File (Appends Decoded Stream)";

        if (GetSaveFileNameA(&ofn)) {
            fp = fopen(path, "ab");
            if (!fp) {
                MessageBoxA(g_app.hwnd, "Could not open auto-log file for writing.",
                            APP_TITLE, MB_ICONERROR);
                return;
            }
            g_app.autolog_fp = fp;
            g_app.autolog_enabled = 1;
            strncpy(g_app.autolog_path, path, MAX_PATH - 1);
            g_app.autolog_path[MAX_PATH - 1] = '\0';
            {
                char msg[320];
                _snprintf(msg, sizeof(msg), "Auto-logging decoded stream to: %s", path);
                msg[sizeof(msg) - 1] = '\0';
                set_status(msg);
            }
            update_button_states();
        }
    }
}

/* =========================================================================
 * Audio Device Enumeration & Live TX/RX Controls
 * ========================================================================= */

static void refresh_audio_devices(void) {
    int i;
    int prev_out = (int)SendMessageA(g_app.hCmbOut, CB_GETCURSEL, 0, 0);
    int prev_in  = (int)SendMessageA(g_app.hCmbIn,  CB_GETCURSEL, 0, 0);

    SendMessageA(g_app.hCmbOut, CB_RESETCONTENT, 0, 0);
    g_app.out_dev_count = audio_list_output_devices(g_app.out_devs, AUDIO_MAX_DEVICES);
    for (i = 0; i < g_app.out_dev_count; ++i) {
        SendMessageA(g_app.hCmbOut, CB_ADDSTRING, 0, (LPARAM)g_app.out_devs[i].name);
    }
    SendMessageA(g_app.hCmbOut, CB_SETCURSEL,
                 (prev_out >= 0 && prev_out < g_app.out_dev_count) ? prev_out : 0, 0);

    SendMessageA(g_app.hCmbIn, CB_RESETCONTENT, 0, 0);
    g_app.in_dev_count = audio_list_input_devices(g_app.in_devs, AUDIO_MAX_DEVICES);
    for (i = 0; i < g_app.in_dev_count; ++i) {
        SendMessageA(g_app.hCmbIn, CB_ADDSTRING, 0, (LPARAM)g_app.in_devs[i].name);
    }
    SendMessageA(g_app.hCmbIn, CB_SETCURSEL,
                 (prev_in >= 0 && prev_in < g_app.in_dev_count) ? prev_in : 0, 0);
}

static UINT selected_out_device(void) {
    int idx = (int)SendMessageA(g_app.hCmbOut, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx >= g_app.out_dev_count) return WAVE_MAPPER;
    return g_app.out_devs[idx].id;
}

static UINT selected_in_device(void) {
    int idx = (int)SendMessageA(g_app.hCmbIn, CB_GETCURSEL, 0, 0);
    if (idx < 0 || idx >= g_app.in_dev_count) return WAVE_MAPPER;
    return g_app.in_devs[idx].id;
}

static void action_tx_start(void) {
    size_t len = 0;
    char *text = get_edit_text(g_app.hEdtTx, &len);
    char err[256] = {0};

    if (!text || len == 0) {
        free(text);
        MessageBoxA(g_app.hwnd, "Please load a .txt file or enter text to transmit.",
                    APP_TITLE, MB_ICONINFORMATION);
        return;
    }

    if (audio_tx_start(&g_app.tx, selected_out_device(), g_app.reverse_tones,
                       text, len, err, sizeof(err))) {
        set_status("Transmitting RTTY audio (45.45 baud, 2125 Hz Mark / 2295 Hz Space)...");
        update_button_states();
    } else {
        MessageBoxA(g_app.hwnd, err, APP_TITLE, MB_ICONERROR);
    }
    free(text);
}

static void action_tx_stop(void) {
    audio_tx_stop(&g_app.tx);
    set_status("Transmission stopped.");
    update_button_states();
    if (g_app.hCtlTxProg) InvalidateRect(g_app.hCtlTxProg, NULL, FALSE);
}

static void action_rx_start(void) {
    char err[256] = {0};
    if (audio_rx_start(&g_app.rx, selected_in_device(),
                       g_app.reverse_tones, g_app.uos_enabled,
                       (double)g_app.squelch_pct / 100.0,
                       err, sizeof(err))) {
        set_status("Listening on audio input for 45.45 baud RTTY...");
        update_button_states();
    } else {
        MessageBoxA(g_app.hwnd, err, APP_TITLE, MB_ICONERROR);
    }
}

static void action_rx_stop(void) {
    audio_rx_stop(&g_app.rx);
    set_status("Live receive stopped.");
    update_button_states();
    if (g_app.hCtlRxMeter) InvalidateRect(g_app.hCtlRxMeter, NULL, FALSE);
}

/* =========================================================================
 * Custom GDI Control: High-Contrast TX Progress Bar
 * ========================================================================= */

static LRESULT CALLBACK prog_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        HDC memDC;
        HBITMAP hBmp, hOldBmp;
        const hc_theme_t *th = cur_theme();
        double prog = audio_tx_is_running(&g_app.tx) ? audio_tx_progress(&g_app.tx) : 0.0;
        int fill_w;
        HBRUSH hBrBg, hBrFill, hBrBorder;
        char lbl[64];

        GetClientRect(hwnd, &rc);
        memDC = CreateCompatibleDC(hdc);
        hBmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        hOldBmp = (HBITMAP)SelectObject(memDC, hBmp);

        hBrBg = CreateSolidBrush(th->bg_edit);
        FillRect(memDC, &rc, hBrBg);
        DeleteObject(hBrBg);

        fill_w = (int)((rc.right - 4) * prog + 0.5);
        if (fill_w > 0) {
            RECT rFill = { 2, 2, 2 + fill_w, rc.bottom - 2 };
            hBrFill = CreateSolidBrush(th->bg_primary);
            FillRect(memDC, &rFill, hBrFill);
            DeleteObject(hBrFill);
        }

        hBrBorder = CreateSolidBrush(th->border_btn);
        FrameRect(memDC, &rc, hBrBorder);
        DeleteObject(hBrBorder);

        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, (prog > 0.45 && !g_app.dark_mode) ? th->fg_accent_text : th->fg_text);
        SelectObject(memDC, g_app.hFontUIBold);
        if (audio_tx_is_running(&g_app.tx)) {
            _snprintf(lbl, sizeof(lbl), "TX: %d%%", (int)(prog * 100.0 + 0.5));
        } else {
            _snprintf(lbl, sizeof(lbl), "IDLE");
        }
        lbl[sizeof(lbl) - 1] = '\0';
        DrawTextA(memDC, lbl, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, hOldBmp);
        DeleteObject(hBmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* =========================================================================
 * Custom GDI Control: High-Contrast Live Mark/Space Tuning & Signal Meter
 * ========================================================================= */

static LRESULT CALLBACK meter_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        HDC memDC;
        HBITMAP hBmp, hOldBmp;
        const hc_theme_t *th = cur_theme();
        rx_telemetry_t tel;
        int rx_on = audio_rx_is_running(&g_app.rx);
        HBRUSH hBrBg, hBrBorder;
        int pad = S(6);
        int badge_w = S(132);
        int shift_w = S(64);
        int bars_left = pad;
        int bars_right;
        int mid_y;
        int lbl_w = S(96);

        GetClientRect(hwnd, &rc);
        if (rx_on) {
            audio_rx_get_telemetry(&g_app.rx, &tel);
        } else {
            memset(&tel, 0, sizeof(tel));
        }

        memDC = CreateCompatibleDC(hdc);
        hBmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        hOldBmp = (HBITMAP)SelectObject(memDC, hBmp);

        hBrBg = CreateSolidBrush(th->bg_edit);
        FillRect(memDC, &rc, hBrBg);
        DeleteObject(hBrBg);

        bars_right = rc.right - badge_w - shift_w - pad * 3;
        if (bars_right < bars_left + lbl_w + S(40)) {
            bars_right = bars_left + lbl_w + S(40);
        }
        mid_y = rc.bottom / 2;

        SetBkMode(memDC, TRANSPARENT);
        SelectObject(memDC, g_app.hFontUIBold);

        /* MARK 2125 Hz Bar */
        {
            RECT rLbl = { bars_left, pad / 2, bars_left + lbl_w, mid_y };
            RECT rBar = { bars_left + lbl_w + S(4), pad / 2 + S(2), bars_right, mid_y - S(2) };
            double v = tel.mark_env * 1.4;
            int w;
            if (v > 1.0) v = 1.0;
            if (v < 0.0) v = 0.0;

            SetTextColor(memDC, th->fg_mark);
            DrawTextA(memDC, g_app.reverse_tones ? "MARK 2295" : "MARK 2125",
                      -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            hBrBorder = CreateSolidBrush(th->border_panel);
            FrameRect(memDC, &rBar, hBrBorder);
            DeleteObject(hBrBorder);

            w = (int)((rBar.right - rBar.left - 2) * v + 0.5);
            if (w > 0) {
                RECT rF = { rBar.left + 1, rBar.top + 1, rBar.left + 1 + w, rBar.bottom - 1 };
                HBRUSH hb = CreateSolidBrush(th->fg_mark);
                FillRect(memDC, &rF, hb);
                DeleteObject(hb);
            }
        }

        /* SPACE 2295 Hz Bar */
        {
            RECT rLbl = { bars_left, mid_y, bars_left + lbl_w, rc.bottom - pad / 2 };
            RECT rBar = { bars_left + lbl_w + S(4), mid_y + S(2), bars_right, rc.bottom - pad / 2 - S(2) };
            double v = tel.space_env * 1.4;
            int w;
            if (v > 1.0) v = 1.0;
            if (v < 0.0) v = 0.0;

            SetTextColor(memDC, th->fg_space);
            DrawTextA(memDC, g_app.reverse_tones ? "SPACE 2125" : "SPACE 2295",
                      -1, &rLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            hBrBorder = CreateSolidBrush(th->border_panel);
            FrameRect(memDC, &rBar, hBrBorder);
            DeleteObject(hBrBorder);

            w = (int)((rBar.right - rBar.left - 2) * v + 0.5);
            if (w > 0) {
                RECT rF = { rBar.left + 1, rBar.top + 1, rBar.left + 1 + w, rBar.bottom - 1 };
                HBRUSH hb = CreateSolidBrush(th->fg_space);
                FillRect(memDC, &rF, hb);
                DeleteObject(hb);
            }
        }

        /* Carrier Lock Pill Badge */
        {
            RECT rBadge = {
                bars_right + pad,
                pad,
                bars_right + pad + badge_w,
                rc.bottom - pad
            };
            COLORREF bg = !rx_on ? th->bg_btn_disabled :
                          (tel.carrier_detect ? th->bg_success : th->bg_panel);
            COLORREF fg = !rx_on ? th->fg_btn_disabled :
                          (tel.carrier_detect ? th->fg_accent_text : th->fg_muted);
            const char *txt = !rx_on ? "RX STOPPED" :
                              (tel.carrier_detect ? "CARRIER LOCK" : "LISTENING...");
            HBRUSH hb = CreateSolidBrush(bg);
            FillRect(memDC, &rBadge, hb);
            DeleteObject(hb);

            hBrBorder = CreateSolidBrush(tel.carrier_detect ? th->fg_carrier : th->border_btn);
            FrameRect(memDC, &rBadge, hBrBorder);
            DeleteObject(hBrBorder);

            SetTextColor(memDC, fg);
            DrawTextA(memDC, txt, -1, &rBadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        /* Shift State Badge (LTRS / FIGS) */
        {
            RECT rShift = {
                rc.right - pad - shift_w,
                pad,
                rc.right - pad,
                rc.bottom - pad
            };
            int figs = (rx_on && tel.shift_state == RTTY_SHIFT_FIGS);
            HBRUSH hb = CreateSolidBrush(figs ? th->bg_toggle_on : th->bg_panel);
            FillRect(memDC, &rShift, hb);
            DeleteObject(hb);

            hBrBorder = CreateSolidBrush(th->border_btn);
            FrameRect(memDC, &rShift, hBrBorder);
            DeleteObject(hBrBorder);

            SetTextColor(memDC, figs ? (g_app.dark_mode ? RGB(0, 0, 0) : th->fg_accent_text) : th->fg_text);
            DrawTextA(memDC, figs ? "FIGS" : "LTRS", -1, &rShift,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }

        /* Outer Frame */
        hBrBorder = CreateSolidBrush(th->border_btn);
        FrameRect(memDC, &rc, hBrBorder);
        DeleteObject(hBrBorder);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
        SelectObject(memDC, hOldBmp);
        DeleteObject(hBmp);
        DeleteDC(memDC);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* =========================================================================
 * Owner-Drawn High-Contrast Buttons
 * ========================================================================= */

static int get_button_style(UINT id) {
    switch (id) {
        case ID_BTN_TX_START:   return BSTYLE_PRIMARY;
        case ID_BTN_RX_START:   return BSTYLE_SUCCESS;
        case ID_BTN_TX_STOP:
        case ID_BTN_RX_STOP:    return BSTYLE_DANGER;
        case ID_BTN_UOS:        return g_app.uos_enabled ? BSTYLE_TOGGLE_ON : BSTYLE_NORMAL;
        case ID_BTN_REV:        return g_app.reverse_tones ? BSTYLE_TOGGLE_ON : BSTYLE_NORMAL;
        case ID_BTN_RX_AUTOLOG: return g_app.autolog_enabled ? BSTYLE_TOGGLE_ON : BSTYLE_NORMAL;
        default:                return BSTYLE_NORMAL;
    }
}

static void draw_hc_button(const DRAWITEMSTRUCT *dis) {
    const hc_theme_t *th = cur_theme();
    int style = get_button_style(dis->CtlID);
    int disabled = (dis->itemState & ODS_DISABLED) != 0;
    int pressed  = (dis->itemState & ODS_SELECTED) != 0;
    int focused  = (dis->itemState & ODS_FOCUS) != 0;
    int hovered  = (dis->hwndItem == g_app.hHoverBtn) && !disabled;
    COLORREF bg, fg, bdr;
    RECT rc = dis->rcItem;
    HBRUSH hBr;
    HPEN hPen, hOldPen;
    char text[128];

    if (disabled) {
        bg  = th->bg_btn_disabled;
        fg  = th->fg_btn_disabled;
        bdr = th->border_panel;
    } else if (style == BSTYLE_PRIMARY) {
        bg  = pressed ? RGB(0, 82, 158) : (hovered ? RGB(20, 140, 238) : th->bg_primary);
        fg  = th->fg_accent_text;
        bdr = th->fg_text;
    } else if (style == BSTYLE_SUCCESS) {
        bg  = pressed ? RGB(0, 96, 48) : (hovered ? RGB(10, 168, 90) : th->bg_success);
        fg  = th->fg_accent_text;
        bdr = th->fg_text;
    } else if (style == BSTYLE_DANGER) {
        bg  = pressed ? RGB(140, 18, 18) : (hovered ? RGB(224, 48, 48) : th->bg_danger);
        fg  = th->fg_accent_text;
        bdr = th->fg_text;
    } else if (style == BSTYLE_TOGGLE_ON) {
        bg  = th->bg_toggle_on;
        fg  = g_app.dark_mode ? RGB(0, 0, 0) : th->fg_accent_text;
        bdr = th->fg_text;
    } else {
        bg  = pressed ? th->bg_btn_pressed : (hovered ? th->bg_btn_hover : th->bg_btn);
        fg  = th->fg_btn_text;
        bdr = hovered ? th->fg_text : th->border_btn;
    }

    hBr = CreateSolidBrush(bg);
    FillRect(dis->hDC, &rc, hBr);
    DeleteObject(hBr);

    /* Crisp 2px outer border */
    hPen = CreatePen(PS_SOLID, focused ? 2 : 1, focused ? th->border_focus : bdr);
    hOldPen = (HPEN)SelectObject(dis->hDC, hPen);
    SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
    Rectangle(dis->hDC, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dis->hDC, hOldPen);
    DeleteObject(hPen);

    if (focused && !disabled) {
        RECT rf = rc;
        InflateRect(&rf, -3, -3);
        DrawFocusRect(dis->hDC, &rf);
    }

    GetWindowTextA(dis->hwndItem, text, sizeof(text));
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, fg);
    SelectObject(dis->hDC, g_app.hFontUIBold);
    if (pressed) OffsetRect(&rc, 1, 1);
    DrawTextA(dis->hDC, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static HWND create_hc_btn(HWND parent, UINT id, const char *label) {
    return CreateWindowExA(
        0, "BUTTON", label,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 100, 32,
        parent, (HMENU)(UINT_PTR)id, g_app.hInst, NULL);
}

/* =========================================================================
 * Responsive Layout Engine
 * ========================================================================= */

static void layout_controls(int cw, int ch) {
    int pad   = S(12);
    int gap   = S(8);
    int hdr_h = S(44);
    int dev_h = S(32);
    int sb_h  = S(28);
    int btn_h = S(32);
    int y;
    int body_top, body_h, tx_h, rx_h;
    int inner_x, inner_w;

    if (cw < 400 || ch < 350) return;

    /* Header bar */
    SetRect(&g_app.rcHeader, 0, 0, cw, hdr_h);
    {
        int bw_theme = S(130);
        int bw_font  = S(86);
        int bw_uos   = S(88);
        int bw_rev   = S(88);
        int bx = cw - pad;
        int by = (hdr_h - S(28)) / 2;

        bx -= bw_rev;
        MoveWindow(g_app.hBtnRev,   bx, by, bw_rev,   S(28), TRUE);
        bx -= (gap + bw_uos);
        MoveWindow(g_app.hBtnUos,   bx, by, bw_uos,   S(28), TRUE);
        bx -= (gap + bw_font);
        MoveWindow(g_app.hBtnFont,  bx, by, bw_font,  S(28), TRUE);
        bx -= (gap + bw_theme);
        MoveWindow(g_app.hBtnTheme, bx, by, bw_theme, S(28), TRUE);
    }

    /* Audio device row */
    y = hdr_h + S(8);
    {
        int lbl_w = S(58);
        int ref_w = S(86);
        int avail = cw - pad * 2 - lbl_w * 2 - ref_w - gap * 4;
        int cmb_w = avail / 2;
        int x = pad;
        if (cmb_w < S(120)) cmb_w = S(120);

        MoveWindow(g_app.hLblOut, x, y + S(5), lbl_w, S(22), TRUE);
        x += lbl_w + S(4);
        MoveWindow(g_app.hCmbOut, x, y + S(2), cmb_w, S(240), TRUE);
        x += cmb_w + gap * 2;
        MoveWindow(g_app.hLblIn, x, y + S(5), lbl_w, S(22), TRUE);
        x += lbl_w + S(4);
        MoveWindow(g_app.hCmbIn, x, y + S(2), cmb_w, S(240), TRUE);
        x += cmb_w + gap;
        MoveWindow(g_app.hBtnRefresh, cw - pad - ref_w, y, ref_w, S(28), TRUE);
    }

    /* Split body into TX (45%) and RX (55%) panels */
    body_top = y + dev_h + S(6);
    body_h   = ch - body_top - sb_h - pad;
    tx_h     = (body_h - gap) * 44 / 100;
    rx_h     = (body_h - gap) - tx_h;

    /* TX Panel */
    SetRect(&g_app.rcTxPanel, pad, body_top, cw - pad, body_top + tx_h);
    inner_x = g_app.rcTxPanel.left + pad;
    inner_w = (g_app.rcTxPanel.right - g_app.rcTxPanel.left) - pad * 2;

    {
        int py = g_app.rcTxPanel.top + S(10);
        int prog_w = S(180);
        int bx = inner_x;
        int row_y;

        SetRect(&g_app.rcTxStats, inner_x, py, inner_x + inner_w - prog_w - gap, py + S(24));
        MoveWindow(g_app.hCtlTxProg, inner_x + inner_w - prog_w, py, prog_w, S(24), TRUE);

        row_y = py + S(30);
        MoveWindow(g_app.hBtnTxLoad,  bx, row_y, S(138), btn_h, TRUE); bx += S(138) + gap;
        MoveWindow(g_app.hBtnTxStart, bx, row_y, S(140), btn_h, TRUE); bx += S(140) + gap;
        MoveWindow(g_app.hBtnTxStop,  bx, row_y, S(92),  btn_h, TRUE); bx += S(92)  + gap;
        MoveWindow(g_app.hBtnTxWav,   bx, row_y, S(140), btn_h, TRUE); bx += S(140) + gap;
        MoveWindow(g_app.hBtnTxClear, inner_x + inner_w - S(86), row_y, S(86), btn_h, TRUE);

        {
            int edt_y = row_y + btn_h + gap;
            int edt_h = g_app.rcTxPanel.bottom - pad - edt_y;
            if (edt_h < S(40)) edt_h = S(40);
            MoveWindow(g_app.hEdtTx, inner_x, edt_y, inner_w, edt_h, TRUE);
        }
    }

    /* RX Panel */
    SetRect(&g_app.rcRxPanel, pad, g_app.rcTxPanel.bottom + gap, cw - pad, ch - sb_h - pad);
    {
        int py = g_app.rcRxPanel.top + S(10);
        int bx = inner_x;
        int row_y, meter_y, meter_h, edt_y, edt_h;
        int sq_lbl_w = S(106);
        int sq_sld_w = S(150);

        SetRect(&g_app.rcRxInfo, inner_x, py, inner_x + inner_w, py + S(24));

        row_y = py + S(28);
        MoveWindow(g_app.hBtnRxStart,   bx, row_y, S(130), btn_h, TRUE); bx += S(130) + gap;
        MoveWindow(g_app.hBtnRxStop,    bx, row_y, S(92),  btn_h, TRUE); bx += S(92)  + gap;
        MoveWindow(g_app.hBtnRxWav,     bx, row_y, S(148), btn_h, TRUE); bx += S(148) + gap;
        MoveWindow(g_app.hBtnRxAutoLog, bx, row_y, S(162), btn_h, TRUE); bx += S(162) + gap;
        MoveWindow(g_app.hBtnRxSave,    bx, row_y, S(160), btn_h, TRUE);
        MoveWindow(g_app.hBtnRxClear, inner_x + inner_w - S(86), row_y, S(86), btn_h, TRUE);

        meter_y = row_y + btn_h + gap;
        meter_h = S(46);
        MoveWindow(g_app.hCtlRxMeter, inner_x, meter_y,
                   inner_w - sq_lbl_w - sq_sld_w - gap * 2, meter_h, TRUE);
        MoveWindow(g_app.hLblSquelch,
                   inner_x + inner_w - sq_lbl_w - sq_sld_w - gap,
                   meter_y + S(12), sq_lbl_w, S(22), TRUE);
        MoveWindow(g_app.hSldSquelch,
                   inner_x + inner_w - sq_sld_w,
                   meter_y + S(8), sq_sld_w, S(30), TRUE);

        edt_y = meter_y + meter_h + gap;
        edt_h = g_app.rcRxPanel.bottom - pad - edt_y;
        if (edt_h < S(50)) edt_h = S(50);
        MoveWindow(g_app.hEdtRx, inner_x, edt_y, inner_w, edt_h, TRUE);
    }

    /* Status bar */
    SetRect(&g_app.rcStatusBar, 0, ch - sb_h, cw, ch);
    InvalidateRect(g_app.hwnd, NULL, TRUE);
}

/* =========================================================================
 * Main Window Painting
 * ========================================================================= */

static void paint_main_window(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    const hc_theme_t *th = cur_theme();
    RECT rcClient;
    HBRUSH hBr;
    HPEN hPen, hOldPen;

    GetClientRect(hwnd, &rcClient);

    /* Background */
    FillRect(hdc, &rcClient, g_app.hBrWindow);

    /* Top Header Bar */
    hBr = CreateSolidBrush(th->bg_status);
    FillRect(hdc, &g_app.rcHeader, hBr);
    DeleteObject(hBr);

    hPen = CreatePen(PS_SOLID, 2, th->border_panel);
    hOldPen = (HPEN)SelectObject(hdc, hPen);
    MoveToEx(hdc, 0, g_app.rcHeader.bottom - 1, NULL);
    LineTo(hdc, rcClient.right, g_app.rcHeader.bottom - 1);

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, th->fg_text);
    SelectObject(hdc, g_app.hFontTitle);
    {
        RECT rTitle = g_app.rcHeader;
        rTitle.left = S(14);
        DrawTextA(hdc, "RTTY 45.45 MODEM  |  2125 / 2295 Hz", -1, &rTitle,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    /* TX & RX Panel Containers */
    FillRect(hdc, &g_app.rcTxPanel, g_app.hBrPanel);
    FillRect(hdc, &g_app.rcRxPanel, g_app.hBrPanel);

    SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, g_app.rcTxPanel.left, g_app.rcTxPanel.top,
              g_app.rcTxPanel.right, g_app.rcTxPanel.bottom);
    Rectangle(hdc, g_app.rcRxPanel.left, g_app.rcRxPanel.top,
              g_app.rcRxPanel.right, g_app.rcRxPanel.bottom);

    /* TX Section Header & Live Stats */
    {
        int len = GetWindowTextLengthA(g_app.hEdtTx);
        double est_sec = (len > 0) ? (0.60 + (double)len * 0.175) : 0.0;
        char hdr[160];
        _snprintf(hdr, sizeof(hdr),
                  "TRANSMIT (TX)  -  Text to 45.45 Baud RTTY Audio    [%d chars, ~%.1fs]",
                  len, est_sec);
        hdr[sizeof(hdr) - 1] = '\0';
        SetTextColor(hdc, th->fg_mark);
        SelectObject(hdc, g_app.hFontUIBold);
        DrawTextA(hdc, hdr, -1, &g_app.rcTxStats, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    /* RX Section Header & Auto-Log Indicator */
    {
        char hdr[320];
        if (g_app.autolog_enabled) {
            _snprintf(hdr, sizeof(hdr),
                      "RECEIVE (RX)  -  Live Audio / WAV Decoder    [Decoded: %u chars  |  AUTO-LOG: %s]",
                      (unsigned)g_app.rx_total_chars, g_app.autolog_path);
        } else {
            _snprintf(hdr, sizeof(hdr),
                      "RECEIVE (RX)  -  Live Audio / WAV Decoder    [Decoded: %u chars]",
                      (unsigned)g_app.rx_total_chars);
        }
        hdr[sizeof(hdr) - 1] = '\0';
        SetTextColor(hdc, th->fg_carrier);
        SelectObject(hdc, g_app.hFontUIBold);
        DrawTextA(hdc, hdr, -1, &g_app.rcRxInfo,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    /* Bottom Status Bar */
    hBr = CreateSolidBrush(th->bg_status);
    FillRect(hdc, &g_app.rcStatusBar, hBr);
    DeleteObject(hBr);
    MoveToEx(hdc, 0, g_app.rcStatusBar.top, NULL);
    LineTo(hdc, rcClient.right, g_app.rcStatusBar.top);

    SelectObject(hdc, g_app.hFontUI);
    SetTextColor(hdc, th->fg_text);
    {
        RECT rLeft = g_app.rcStatusBar;
        RECT rRight = g_app.rcStatusBar;
        rLeft.left += S(12);
        rLeft.right -= S(340);
        rRight.right -= S(12);
        DrawTextA(hdc, g_app.status_msg, -1, &rLeft,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SetTextColor(hdc, th->fg_muted);
        DrawTextA(hdc, "US-TTY 5-bit  |  45.45 Baud  |  2125M / 2295S  |  1.5 Stop",
                  -1, &rRight, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(hdc, hOldPen);
    DeleteObject(hPen);
    EndPaint(hwnd, &ps);
}

/* =========================================================================
 * Main Window Procedure
 * ========================================================================= */

static void update_squelch_label(void) {
    char buf[32];
    _snprintf(buf, sizeof(buf), "Squelch: %d%%", g_app.squelch_pct);
    buf[sizeof(buf) - 1] = '\0';
    SetWindowTextA(g_app.hLblSquelch, buf);
}

static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE: {
            g_app.hwnd = hwnd;
            DragAcceptFiles(hwnd, TRUE);

            audio_tx_init(&g_app.tx, hwnd, WM_APP_TX_DONE);
            audio_rx_init(&g_app.rx);

            /* Header buttons */
            g_app.hBtnTheme = create_hc_btn(hwnd, ID_BTN_THEME, "Theme: Dark HC");
            g_app.hBtnFont  = create_hc_btn(hwnd, ID_BTN_FONT,  "Font: M");
            g_app.hBtnUos   = create_hc_btn(hwnd, ID_BTN_UOS,   "UOS: ON");
            g_app.hBtnRev   = create_hc_btn(hwnd, ID_BTN_REV,   "REV: OFF");

            /* Audio device row */
            g_app.hLblOut = CreateWindowExA(0, "STATIC", "Output:",
                WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 50, 20, hwnd, NULL, g_app.hInst, NULL);
            g_app.hCmbOut = CreateWindowExA(0, "COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                0, 0, 200, 200, hwnd, (HMENU)ID_CMB_OUT, g_app.hInst, NULL);
            g_app.hLblIn = CreateWindowExA(0, "STATIC", "Input:",
                WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 50, 20, hwnd, NULL, g_app.hInst, NULL);
            g_app.hCmbIn = CreateWindowExA(0, "COMBOBOX", "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                0, 0, 200, 200, hwnd, (HMENU)ID_CMB_IN, g_app.hInst, NULL);
            g_app.hBtnRefresh = create_hc_btn(hwnd, ID_BTN_REFRESH, "Refresh");

            /* TX controls */
            g_app.hBtnTxLoad  = create_hc_btn(hwnd, ID_BTN_TX_LOAD,  "Load .TXT File...");
            g_app.hBtnTxStart = create_hc_btn(hwnd, ID_BTN_TX_START, "Transmit Audio");
            g_app.hBtnTxStop  = create_hc_btn(hwnd, ID_BTN_TX_STOP,  "Stop TX");
            g_app.hBtnTxWav   = create_hc_btn(hwnd, ID_BTN_TX_WAV,   "Save .WAV File...");
            g_app.hBtnTxClear = create_hc_btn(hwnd, ID_BTN_TX_CLEAR, "Clear");

            g_app.hCtlTxProg = CreateWindowExA(0, PROG_CLASS_NAME, "",
                WS_CHILD | WS_VISIBLE, 0, 0, 160, 24,
                hwnd, (HMENU)ID_CTL_TX_PROG, g_app.hInst, NULL);

            g_app.hEdtTx = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT",
                "THE QUICK BROWN FOX JUMPS OVER THE LAZY DOG 1234567890.\r\n"
                "LOAD A .TXT FILE OR TYPE TEXT HERE, THEN CLICK TRANSMIT AUDIO OR SAVE .WAV FILE.",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                0, 0, 400, 140, hwnd, (HMENU)ID_EDT_TX, g_app.hInst, NULL);
            SendMessageA(g_app.hEdtTx, EM_SETLIMITTEXT, 262144, 0);

            /* RX controls */
            g_app.hBtnRxStart   = create_hc_btn(hwnd, ID_BTN_RX_START,   "Start Live RX");
            g_app.hBtnRxStop    = create_hc_btn(hwnd, ID_BTN_RX_STOP,    "Stop RX");
            g_app.hBtnRxWav     = create_hc_btn(hwnd, ID_BTN_RX_WAV,     "Decode .WAV File...");
            g_app.hBtnRxAutoLog = create_hc_btn(hwnd, ID_BTN_RX_AUTOLOG, "Auto-Log .TXT: OFF");
            g_app.hBtnRxSave    = create_hc_btn(hwnd, ID_BTN_RX_SAVE,    "Save Decoded .TXT...");
            g_app.hBtnRxClear   = create_hc_btn(hwnd, ID_BTN_RX_CLEAR,   "Clear");

            g_app.hCtlRxMeter = CreateWindowExA(0, METER_CLASS_NAME, "",
                WS_CHILD | WS_VISIBLE, 0, 0, 400, 44,
                hwnd, (HMENU)ID_CTL_RX_METER, g_app.hInst, NULL);

            g_app.hLblSquelch = CreateWindowExA(0, "STATIC", "Squelch: 15%",
                WS_CHILD | WS_VISIBLE | SS_RIGHT, 0, 0, 90, 22, hwnd, NULL, g_app.hInst, NULL);
            g_app.hSldSquelch = CreateWindowExA(0, TRACKBAR_CLASSA, "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS,
                0, 0, 140, 28, hwnd, (HMENU)ID_SLD_SQUELCH, g_app.hInst, NULL);
            SendMessageA(g_app.hSldSquelch, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
            SendMessageA(g_app.hSldSquelch, TBM_SETPOS, TRUE, g_app.squelch_pct);

            g_app.hEdtRx = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
                0, 0, 400, 180, hwnd, (HMENU)ID_EDT_RX, g_app.hInst, NULL);
            SendMessageA(g_app.hEdtRx, EM_SETLIMITTEXT, 262144, 0);

            /* Subclass both edit boxes for Ctrl+A */
            g_app.origEditProc = (WNDPROC)SetWindowLongPtrA(
                g_app.hEdtTx, GWLP_WNDPROC, (LONG_PTR)edit_subclass_proc);
            SetWindowLongPtrA(
                g_app.hEdtRx, GWLP_WNDPROC, (LONG_PTR)edit_subclass_proc);

            rebuild_fonts_and_brushes();
            refresh_audio_devices();
            update_squelch_label();
            update_button_states();
            set_status("Ready. Tip: Drag & drop a .txt file to transmit, or a .wav file to decode.");

            SetTimer(hwnd, TIMER_UI_POLL, 40, NULL);
            return 0;
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lParam;
            mmi->ptMinTrackSize.x = S(880);
            mmi->ptMinTrackSize.y = S(600);
            return 0;
        }

        case WM_SIZE:
            layout_controls(LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            paint_main_window(hwnd);
            return 0;

        case WM_DRAWITEM:
            draw_hc_button((const DRAWITEMSTRUCT *)lParam);
            return TRUE;

        case WM_SETCURSOR: {
            HWND hUnder = (HWND)wParam;
            char cls[32] = {0};
            GetClassNameA(hUnder, cls, sizeof(cls));
            if (_stricmp(cls, "BUTTON") == 0) {
                if (g_app.hHoverBtn != hUnder) {
                    HWND prev = g_app.hHoverBtn;
                    g_app.hHoverBtn = hUnder;
                    if (prev) InvalidateRect(prev, NULL, FALSE);
                    InvalidateRect(hUnder, NULL, FALSE);
                }
            } else if (g_app.hHoverBtn != NULL) {
                HWND prev = g_app.hHoverBtn;
                g_app.hHoverBtn = NULL;
                InvalidateRect(prev, NULL, FALSE);
            }
            break;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND hCtl = (HWND)lParam;
            const hc_theme_t *th = cur_theme();
            if (hCtl == g_app.hEdtRx) {
                SetTextColor(hdc, th->fg_edit);
                SetBkColor(hdc, th->bg_edit);
                return (LRESULT)g_app.hBrEdit;
            }
            SetTextColor(hdc, th->fg_text);
            if (hCtl == g_app.hLblSquelch || hCtl == g_app.hSldSquelch) {
                SetBkColor(hdc, th->bg_panel);
                return (LRESULT)g_app.hBrPanel;
            }
            SetBkColor(hdc, th->bg_window);
            return (LRESULT)g_app.hBrWindow;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = (HDC)wParam;
            const hc_theme_t *th = cur_theme();
            SetTextColor(hdc, th->fg_edit);
            SetBkColor(hdc, th->bg_edit);
            return (LRESULT)g_app.hBrEdit;
        }

        case WM_NOTIFY: {
            NMHDR *nm = (NMHDR *)lParam;
            if (nm && nm->idFrom == ID_SLD_SQUELCH && nm->code == NM_CUSTOMDRAW) {
                NMCUSTOMDRAW *cd = (NMCUSTOMDRAW *)lParam;
                if (cd->dwDrawStage == CDDS_PREPAINT) {
                    FillRect(cd->hdc, &cd->rc, g_app.hBrPanel);
                    return CDRF_DODEFAULT;
                }
            }
            break;
        }

        case WM_HSCROLL: {
            if ((HWND)lParam == g_app.hSldSquelch) {
                g_app.squelch_pct = (int)SendMessageA(g_app.hSldSquelch, TBM_GETPOS, 0, 0);
                update_squelch_label();
                audio_rx_set_params(&g_app.rx, g_app.reverse_tones, g_app.uos_enabled,
                                    (double)g_app.squelch_pct / 100.0);
            }
            return 0;
        }

        case WM_DROPFILES: {
            HDROP hDrop = (HDROP)wParam;
            char path[MAX_PATH] = {0};
            if (DragQueryFileA(hDrop, 0, path, MAX_PATH) > 0) {
                const char *ext = strrchr(path, '.');
                if (ext && _stricmp(ext, ".wav") == 0) {
                    if (!audio_rx_is_running(&g_app.rx)) {
                        decode_wav_file_path(path);
                    }
                } else {
                    if (!audio_tx_is_running(&g_app.tx)) {
                        load_txt_file_path(path);
                    }
                }
            }
            DragFinish(hDrop);
            return 0;
        }

        case WM_COMMAND: {
            UINT id = LOWORD(wParam);
            UINT code = HIWORD(wParam);

            if (id == ID_EDT_TX && code == EN_CHANGE) {
                update_tx_stats_area();
                return 0;
            }

            switch (id) {
                case ID_BTN_THEME:
                    g_app.dark_mode = !g_app.dark_mode;
                    rebuild_fonts_and_brushes();
                    update_button_states();
                    break;

                case ID_BTN_FONT:
                    g_app.font_size_idx = (g_app.font_size_idx + 1) % 3;
                    rebuild_fonts_and_brushes();
                    update_button_states();
                    break;

                case ID_BTN_UOS:
                    g_app.uos_enabled = !g_app.uos_enabled;
                    audio_rx_set_params(&g_app.rx, g_app.reverse_tones, g_app.uos_enabled,
                                        (double)g_app.squelch_pct / 100.0);
                    update_button_states();
                    set_status(g_app.uos_enabled
                               ? "Unshift on Space (UOS) enabled."
                               : "Unshift on Space (UOS) disabled.");
                    break;

                case ID_BTN_REV:
                    g_app.reverse_tones = !g_app.reverse_tones;
                    audio_rx_set_params(&g_app.rx, g_app.reverse_tones, g_app.uos_enabled,
                                        (double)g_app.squelch_pct / 100.0);
                    update_button_states();
                    if (g_app.hCtlRxMeter) InvalidateRect(g_app.hCtlRxMeter, NULL, FALSE);
                    set_status(g_app.reverse_tones
                               ? "Tone polarity REVERSED (Mark 2295 Hz / Space 2125 Hz)."
                               : "Standard tone polarity (Mark 2125 Hz / Space 2295 Hz).");
                    break;

                case ID_BTN_REFRESH:
                    refresh_audio_devices();
                    set_status("Refreshed audio input and output devices.");
                    break;

                case ID_BTN_TX_LOAD:  action_tx_load(); break;
                case ID_BTN_TX_START: action_tx_start(); break;
                case ID_BTN_TX_STOP:  action_tx_stop(); break;
                case ID_BTN_TX_WAV:   action_tx_save_wav(); break;
                case ID_BTN_TX_CLEAR:
                    SetWindowTextA(g_app.hEdtTx, "");
                    update_tx_stats_area();
                    set_status("Transmit buffer cleared.");
                    break;

                case ID_BTN_RX_START:   action_rx_start(); break;
                case ID_BTN_RX_STOP:    action_rx_stop(); break;
                case ID_BTN_RX_WAV:     action_rx_decode_wav(); break;
                case ID_BTN_RX_AUTOLOG: action_rx_toggle_autolog(); break;
                case ID_BTN_RX_SAVE:    action_rx_save_txt(); break;
                case ID_BTN_RX_CLEAR:
                    SetWindowTextA(g_app.hEdtRx, "");
                    g_app.rx_total_chars = 0;
                    g_app.rx_last_was_cr = 0;
                    InvalidateRect(g_app.hwnd, &g_app.rcRxInfo, FALSE);
                    set_status("Receive buffer cleared.");
                    break;
            }
            return 0;
        }

        case WM_APP_TX_DONE:
            update_button_states();
            if (g_app.hCtlTxProg) InvalidateRect(g_app.hCtlTxProg, NULL, FALSE);
            set_status("RTTY transmission complete.");
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_UI_POLL) {
                if (audio_tx_is_running(&g_app.tx) && g_app.hCtlTxProg) {
                    InvalidateRect(g_app.hCtlTxProg, NULL, FALSE);
                }
                if (audio_rx_is_running(&g_app.rx)) {
                    char chunk[512];
                    size_t got = audio_rx_pop_chars(&g_app.rx, chunk, sizeof(chunk));
                    if (got > 0) {
                        append_rx_chars(chunk, got);
                        InvalidateRect(g_app.hwnd, &g_app.rcRxInfo, FALSE);
                    }
                    if (g_app.hCtlRxMeter) {
                        InvalidateRect(g_app.hCtlRxMeter, NULL, FALSE);
                    }
                }
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_POLL);
            audio_tx_destroy(&g_app.tx);
            audio_rx_destroy(&g_app.rx);
            if (g_app.autolog_fp) {
                fclose(g_app.autolog_fp);
                g_app.autolog_fp = NULL;
            }
            if (g_app.hFontUI)     DeleteObject(g_app.hFontUI);
            if (g_app.hFontUIBold) DeleteObject(g_app.hFontUIBold);
            if (g_app.hFontTitle)  DeleteObject(g_app.hFontTitle);
            if (g_app.hFontMono)   DeleteObject(g_app.hFontMono);
            if (g_app.hBrWindow)   DeleteObject(g_app.hBrWindow);
            if (g_app.hBrPanel)    DeleteObject(g_app.hBrPanel);
            if (g_app.hBrEdit)     DeleteObject(g_app.hBrEdit);
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

static void enable_dpi_awareness_xp_safe(void) {
    /* Dynamically call SetProcessDPIAware on Vista..Win11; harmlessly skipped on XP */
    typedef BOOL (WINAPI *pfnSetProcessDPIAware)(void);
    HMODULE hUser32 = GetModuleHandleA("user32.dll");
    if (hUser32) {
        pfnSetProcessDPIAware fn = (pfnSetProcessDPIAware)GetProcAddress(
            hUser32, "SetProcessDPIAware");
        if (fn) fn();
    }
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nCmdShow) {
    WNDCLASSA wc;
    INITCOMMONCONTROLSEX icc;
    HDC hdc;
    int dpi;
    HWND hwnd;
    MSG msg;

    (void)hPrev;
    (void)lpCmdLine;

    enable_dpi_awareness_xp_safe();

    memset(&g_app, 0, sizeof(g_app));
    g_app.hInst         = hInst;
    g_app.dark_mode     = 1;  /* High-Contrast Dark by default */
    g_app.font_size_idx = 1;  /* Large crisp monospace font by default */
    g_app.uos_enabled   = 1;
    g_app.reverse_tones = 0;
    g_app.squelch_pct   = 15;

    hdc = GetDC(NULL);
    dpi = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);
    g_app.dpi_scale = (dpi > 0) ? ((double)dpi / 96.0) : 1.0;

    icc.dwSize = sizeof(icc);
    icc.dwICC  = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES;
    InitCommonControlsEx(&icc);

    /* Register custom GDI meter & progress classes */
    memset(&wc, 0, sizeof(wc));
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = meter_wnd_proc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = METER_CLASS_NAME;
    RegisterClassA(&wc);

    wc.lpfnWndProc   = prog_wnd_proc;
    wc.lpszClassName = PROG_CLASS_NAME;
    RegisterClassA(&wc);

    /* Register main application window */
    memset(&wc, 0, sizeof(wc));
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = main_wnd_proc;
    wc.hInstance     = hInst;
    wc.hIcon         = LoadIconA(NULL, IDI_APPLICATION);
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = APP_CLASS_NAME;
    RegisterClassA(&wc);

    hwnd = CreateWindowExA(
        0,
        APP_CLASS_NAME,
        APP_TITLE,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        S(1020), S(740),
        NULL, NULL, hInst, NULL);

    if (!hwnd) {
        MessageBoxA(NULL, "Failed to create main application window.", APP_TITLE, MB_ICONERROR);
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageA(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    return (int)msg.wParam;
}
