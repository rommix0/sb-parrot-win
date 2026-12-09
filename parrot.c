/* Talking Parrot for Windows and the browser.
 * Port of Creative Talking Parrot 1.23 (DOS, 1989-90) and 1.26 (1991). Uses the original
 * EGA pictures and voice bank (embedded via parrot1990.rc / parrot1991.rc, or #embed in the
 * WebAssembly build). Behaviour mirrors the DOS PARROT.EXE + VOICE.DRV:
 *   - startup says clips 0,4,3; Esc says 9,8 and quits
 *   - keys 1..0 say clips 0..9 (2/18 chance, or any other key: random 15..20)
 *   - mic sample above trigger -> record at 8 kHz until 4096 quiet samples,
 *     then play it back at 10 kHz (parrot voice), or 3/15 chance random 10..14
 *   - ~6 s of nothing -> random chatter clip 0..9
 *   - beak frame picked from the sample being played (VOICE.DRV rule)
 * The parrot itself is platform-neutral; the Win32 (GDI + winmm) and browser (web/index.html)
 * layers are at the bottom.
 */
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
typedef unsigned char BYTE;
typedef unsigned int DWORD;
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
#define API EMSCRIPTEN_KEEPALIVE  /* called from web/index.html */
#else
#include <windows.h>
#include <mmsystem.h>
#define API static
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef PARROT_VER                /* build.bat sets "1.26" for the 1991 voice bank */
#define PARROT_VER "1.23"
#endif

#define W 320
#define H 200
#define CLIP_RATE 12000
#define REC_RATE 8000
#define REC_PLAY_RATE 10000
#define REC_MAX 65535
#define SILENCE_END 4096
#define DEAF_MS 300               /* ignore mic right after speaking (own echo) */
#define GAP_MS 500                /* pause between queued clips */
#define DRAIN_MS 1000             /* let the goodbye finish before closing on exit */
#define PAD 1600                  /* trailing silence: a starved stream drops its last ~20 ms */

/* Platform layer, defined at the bottom for Win32 and the browser. */
void fail(const char *msg);
const BYTE *res(int id, int *len);   /* 1-4 pictures, 5 1990 voices, 6 1991 voices */
DWORD now(void);                     /* milliseconds */
void showTitle(const char *t);
void redraw(void);
void audioPlay(const BYTE *p, int n, int rate);  /* playDone() when finished or failed */
DWORD audioPos(void);                /* samples played of the current sound, -1 unknown */
void audioRelease(void);
void after(int id, int ms);          /* one-shot timer -> timer(id) */
void quit(void);

static BYTE frame[4][W * H];
static const BYTE *clip[64];
static int clipLen[64], nClips;
static const char *ver = PARROT_VER;

static int curFrame, trigger = 160, haveMic;
static enum { LISTEN, RECORDING, BUSY } state = BUSY;
static int exiting;
static DWORD idleAt, deafUntil, idleDelay = 6000;

static BYTE rec[REC_MAX];
static int recLen, silent;

static struct { const BYTE *p; int n, rate; } q[8];
static int qn, playing;
static const BYTE *playP;
static int playN;
static BYTE playBuf[REC_MAX + PAD];

/* Standard 16-colour CGA/EGA palette, as in the CGA (text-mode) pictures and
 * what EGA mode 0Dh shows. The PCX headers carry a non-standard palette
 * (olive for 6, odd 8-15) that gave a mint face and brown beak. */
static const RGBQUAD cgaPal[16] = {   /* blue, green, red */
    {0x00,0x00,0x00}, {0xAA,0x00,0x00}, {0x00,0xAA,0x00}, {0xAA,0xAA,0x00},
    {0x00,0x00,0xAA}, {0xAA,0x00,0xAA}, {0x00,0x55,0xAA}, {0xAA,0xAA,0xAA},
    {0x55,0x55,0x55}, {0xFF,0x55,0x55}, {0x55,0xFF,0x55}, {0xFF,0xFF,0x55},
    {0x55,0x55,0xFF}, {0xFF,0x55,0xFF}, {0x55,0xFF,0xFF}, {0xFF,0xFF,0xFF},
};

/* 320x200, 4 planes x 1 bit, RLE PCX (PCX Programmer's Toolkit output) */
static void loadPcx(int id, BYTE *out)
{
    int len, i = 128, x, y, p;
    const BYTE *d = res(id, &len);
    BYTE line[160];
    if (len < 128 || d[0] != 10 || d[2] != 1 || d[3] != 1 || d[65] != 4 || d[66] != 40)
        fail("bad picture data");
    for (y = 0; y < H; y++) {
        for (x = 0; x < 160;) {
            int b, n = 1;
            if (i >= len) fail("truncated picture data");
            b = d[i++];
            if ((b & 0xC0) == 0xC0) {
                n = b & 0x3F;
                if (i >= len) fail("truncated picture data");
                b = d[i++];
            }
            while (n-- && x < 160) line[x++] = b;
        }
        for (x = 0; x < W; x++) {
            BYTE c = 0;
            for (p = 0; p < 4; p++)
                if (line[p * 40 + x / 8] & (0x80 >> (x & 7))) c |= 1 << p;
            out[y * W + x] = c;
        }
    }
}

/* "VC", count byte, count x u16 lengths, then raw 8-bit unsigned PCM */
static void loadVcb(int id)
{
    int len, k, off;
    const BYTE *d = res(id, &len);
    if (len < 3 || d[0] != 'V' || d[1] != 'C') fail("bad voice data");
    nClips = d[2];
    off = 3 + 2 * nClips;
    for (k = 0; k < nClips; k++) {
        clipLen[k] = d[3 + k * 2] | d[4 + k * 2] << 8;
        clip[k] = d + off;
        off += clipLen[k];
        if (off > len) fail("bad voice data");
    }
}

static void setTitle(void)
{
    char t[160];
    sprintf(t, "Talking Parrot %s  -  1-0: talk   Esc: quit   Up/Down: mic trigger %d%s",
            ver, trigger, haveMic ? "" : "  (no microphone)");
    showTitle(t);
}

static void setFrame(int f)
{
    if (f != curFrame) { curFrame = f; redraw(); }
}

static void startNext(void)
{
    int rate = q[0].rate;
    memcpy(playBuf, q[0].p, q[0].n);
    memset(playBuf + q[0].n, 0x80, PAD);
    playP = playBuf;
    playN = q[0].n + PAD;
    qn--;
    memmove(q, q + 1, qn * sizeof q[0]);
    playing = 1;
    audioPlay(playP, playN, rate);
}

static void say(const BYTE *p, int n, int rate)
{
    if (qn == 8 || n <= 0) return;
    q[qn].p = p; q[qn].n = n; q[qn].rate = rate; qn++;
    state = BUSY;
    if (!playing && qn == 1) startNext();
}

static void sayClip(int k)
{
    if (k >= 0 && k < nClips) say(clip[k], clipLen[k], CLIP_RATE);
}

API void playDone(void)
{
    audioRelease();
    playing = 0;
    setFrame(0);
    if (qn) { after(2, GAP_MS); return; }
    if (exiting) { after(3, DRAIN_MS); return; }
    state = LISTEN;
    deafUntil = now() + DEAF_MS;
    idleAt = now() + idleDelay;
    idleDelay = 6000;
}

API void timer(int id)
{
    if (id == 2) { if (qn && !playing) startNext(); }
    else if (id == 3) quit();
}

/* VOICE.DRV: loud sample -> beak open (1 in 8: blink frame), else closed (1 in 8: half) */
static int beak(BYTE s)
{
    if (s > 150) return (s & 7) ? 2 : 3;
    return (s & 7) ? 0 : 1;
}

/* every 30 ms: move the beak with the sound, or chatter when left alone */
API void tick(void)
{
    if (playing) {
        DWORD s = audioPos();
        if (s != (DWORD)-1 && playN) setFrame(beak(playP[s < (DWORD)playN ? s : playN - 1]));
    } else if (state == LISTEN && (int)(now() - idleAt) > 0) {
        sayClip(rand() % 10);
    }
}

/* n mic samples, 8-bit unsigned at 8 kHz */
API void hear(const BYTE *s, int n)
{
    int i;
    if (state == BUSY || (state == LISTEN && now() < deafUntil)) return;
    for (i = 0; i < n; i++) {
        if (state == LISTEN) {
            if (s[i] > trigger) { state = RECORDING; recLen = silent = 0; }
            continue;
        }
        rec[recLen++] = s[i];
        silent = s[i] < trigger ? silent + 1 : 0;
        if (silent >= SILENCE_END || recLen == REC_MAX) {
            if (rand() % 15 > 11) sayClip(rand() % 5 + 10);
            else say(rec, recLen, REC_PLAY_RATE);
            return;
        }
    }
}

API void trig(int up)
{
    trigger += up ? 5 : -5;
    trigger = trigger < 140 ? 140 : trigger > 230 ? 230 : trigger;
    setTitle();
}

/* k = 0..9 for keys 1..0, anything higher for any other key */
API void press(int k)
{
    if (state != LISTEN) return;
    if (rand() % 18 > 15 || k > 9) k = rand() % 6 + 15;
    sayClip(k);
    idleDelay = 8000;
}

API void goodbye(void)
{
    if (exiting) return;
    exiting = 1;
    if (state == RECORDING) state = BUSY;
    sayClip(9);
    sayClip(8);
}

static void hello(void)
{
    sayClip(0);
    sayClip(4);
    sayClip(3);
}

#ifdef __EMSCRIPTEN__
/* Browser: the drawing, sound, mic and timers are the hooks web/index.html passes to createParrot(). */

void fail(const char *msg) { EM_ASM({ throw new Error(UTF8ToString($0)); }, msg); }
void showTitle(const char *t) { EM_ASM({ Module.title(UTF8ToString($0)); }, t); }
void redraw(void)
{
    EM_ASM({ Module.draw(HEAPU8.subarray($0, $0 + $1), HEAPU8.subarray($2, $2 + 64)); },
           frame[curFrame], W * H, cgaPal);
}
void audioPlay(const BYTE *p, int n, int rate)
{
    EM_ASM({ Module.play(HEAPU8.slice($0, $0 + $1), $2); }, p, n, rate);
}
DWORD audioPos(void) { return EM_ASM_INT({ return Module.pos(); }); }
void after(int id, int ms) { EM_ASM({ setTimeout(() => Module._timer($0), $1); }, id, ms); }
void quit(void) { EM_ASM({ Module.quit(); }); }
DWORD now(void) { return (DWORD)emscripten_get_now(); }
void audioRelease(void) {}

const BYTE *res(int id, int *len)
{
    static const BYTE e0[] = {
#embed "data/pictures/PARROT.E0"
    }, e1[] = {
#embed "data/pictures/PARROT.E1"
    }, e2[] = {
#embed "data/pictures/PARROT.E2"
    }, e3[] = {
#embed "data/pictures/PARROT.E3"
    }, v1990[] = {
#embed "data/1990/PARROTV.VCB"
    }, v1991[] = {
#embed "data/1991/PARROTV.VCB"
    };
    static const struct { const BYTE *p; int n; } r[] = {
        {0, 0}, {e0, sizeof e0}, {e1, sizeof e1}, {e2, sizeof e2}, {e3, sizeof e3},
        {v1990, sizeof v1990}, {v1991, sizeof v1991},
    };
    if (id < 1 || id > 6) fail("missing embedded data");
    *len = r[id].n;
    return r[id].p;
}

/* draw the parrot, beak closed */
API void show(void)
{
    static int loaded;
    int k;
    if (!loaded) {
        for (k = 0; k < 4; k++) loadPcx(1 + k, frame[k]);
        srand((unsigned)time(NULL));
        loaded = 1;
    }
    curFrame = -1;
    setFrame(0);
}

/* bank 0 = 1990 voices (1.23), 1 = 1991 (1.26); mic = whether the page got a microphone */
API void begin(int bank, int mic)
{
    show();
    loadVcb(bank ? 6 : 5);
    ver = bank ? "1.26" : "1.23";
    haveMic = mic;
    qn = playing = exiting = 0;
    state = BUSY;
    idleDelay = 6000;
    setTitle();
    hello();
}

#else
/* Win32: GDI for the picture, winmm for sound. */

#define IN_BUF 400                /* 50 ms at 8 kHz */
#define IN_NBUF 4

static HWND hwnd;
static struct { BITMAPINFOHEADER h; RGBQUAD pal[16]; } bmi;
/* One output per rate (clips 12 kHz, echo 10 kHz), kept open for the whole
 * session: closing right after MM_WOM_DONE throws away the ~40 ms still
 * buffered downstream, which cut the end off every sound. */
static HWAVEOUT wo[2];
static int cur = -1;              /* device playing now, -1 = idle */
static DWORD playBase;            /* device sample position when this sound started */
static WAVEHDR woh;

static HWAVEIN wi;
static WAVEHDR wih[IN_NBUF];
static BYTE inbuf[IN_NBUF][IN_BUF];

void fail(const char *msg)
{
    MessageBoxA(NULL, msg, "Talking Parrot", MB_ICONERROR);
    ExitProcess(1);
}

const BYTE *res(int id, int *len)
{
    HRSRC r = FindResourceA(NULL, MAKEINTRESOURCEA(id), (LPCSTR)RT_RCDATA);
    if (!r) fail("missing embedded data");
    *len = SizeofResource(NULL, r);
    return LockResource(LoadResource(NULL, r));
}

DWORD now(void) { return GetTickCount(); }
void showTitle(const char *t) { SetWindowTextA(hwnd, t); }
void redraw(void) { InvalidateRect(hwnd, NULL, FALSE); }
void after(int id, int ms) { SetTimer(hwnd, id, ms, NULL); }
void quit(void) { DestroyWindow(hwnd); }

void audioPlay(const BYTE *p, int n, int rate)
{
    WAVEFORMATEX f = { WAVE_FORMAT_PCM, 1, 0, 0, 1, 8, 0 };
    int d = rate != CLIP_RATE;
    MMTIME t = { TIME_SAMPLES };
    f.nSamplesPerSec = f.nAvgBytesPerSec = rate;
    ZeroMemory(&woh, sizeof woh);
    woh.lpData = (LPSTR)p;
    woh.dwBufferLength = n;
    if (!wo[d] && waveOutOpen(&wo[d], WAVE_MAPPER, &f, (DWORD_PTR)hwnd, 0, CALLBACK_WINDOW)) {
        wo[d] = 0;
        PostMessage(hwnd, MM_WOM_DONE, 0, 0);
        return;
    }
    cur = d;
    waveOutGetPosition(wo[d], &t, sizeof t);
    playBase = t.wType == TIME_SAMPLES ? t.u.sample : 0;
    waveOutPrepareHeader(wo[d], &woh, sizeof woh);
    waveOutWrite(wo[d], &woh, sizeof woh);
}

DWORD audioPos(void)
{
    MMTIME t = { TIME_SAMPLES };
    if (cur < 0) return (DWORD)-1;
    waveOutGetPosition(wo[cur], &t, sizeof t);
    return t.wType == TIME_SAMPLES ? t.u.sample - playBase : (DWORD)-1;
}

void audioRelease(void)
{
    if (cur >= 0) {
        waveOutUnprepareHeader(wo[cur], &woh, sizeof woh);
        cur = -1;
    }
}

static void openMic(void)
{
    WAVEFORMATEX f = { WAVE_FORMAT_PCM, 1, REC_RATE, REC_RATE, 1, 8, 0 };
    int k;
    if (waveInOpen(&wi, WAVE_MAPPER, &f, (DWORD_PTR)hwnd, 0, CALLBACK_WINDOW)) { wi = 0; return; }
    for (k = 0; k < IN_NBUF; k++) {
        wih[k].lpData = (LPSTR)inbuf[k];
        wih[k].dwBufferLength = IN_BUF;
        waveInPrepareHeader(wi, &wih[k], sizeof wih[k]);
        waveInAddBuffer(wi, &wih[k], sizeof wih[k]);
    }
    haveMic = waveInStart(wi) == 0;
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(h, &ps);
        GetClientRect(h, &r);
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, r.right, r.bottom, 0, 0, W, H, frame[curFrame],
                      (BITMAPINFO *)&bmi, DIB_RGB_COLORS, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (wp == 1) tick();
        else { KillTimer(h, wp); timer((int)wp); }
        return 0;
    case MM_WOM_DONE:
        playDone();
        return 0;
    case MM_WIM_DATA: {
        WAVEHDR *wh = (WAVEHDR *)lp;
        hear((BYTE *)wh->lpData, wh->dwBytesRecorded);
        if (wi) waveInAddBuffer(wi, wh, sizeof *wh);
        return 0;
    }
    case WM_KEYDOWN: {
        int k = ((lp >> 16) & 0xFF) - 2;   /* scan codes 2..11 = keys 1..0 */
        if (wp == VK_UP || wp == VK_DOWN) { trig(wp == VK_UP); return 0; }
        if (wp == VK_ESCAPE) { goodbye(); return 0; }
        if ((lp & (1 << 30)) || wp == VK_SHIFT || wp == VK_CONTROL ||
            wp == VK_MENU || wp == VK_CAPITAL || wp == VK_LWIN || wp == VK_RWIN || k < 0)
            return 0;
        press(k);
        return 0;
    }
    case WM_DESTROY: {
        HWAVEIN w = wi;
        int k;
        wi = 0;
        if (w) {
            waveInReset(w);
            for (k = 0; k < IN_NBUF; k++) waveInUnprepareHeader(w, &wih[k], sizeof wih[k]);
            waveInClose(w);
        }
        for (k = 0; k < 2; k++) {
            if (!wo[k]) continue;
            waveOutReset(wo[k]);
            if (cur == k) waveOutUnprepareHeader(wo[k], &woh, sizeof woh);
            waveOutClose(wo[k]);
        }
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASSA wc = { 0 };
    RECT r = { 0, 0, 640, 480 };   /* EGA 320x200 shown at 4:3 */
    MSG msg;
    int k;

    for (k = 0; k < 4; k++) loadPcx(1 + k, frame[k]);
    loadVcb(5);
    memcpy(bmi.pal, cgaPal, sizeof cgaPal);
    bmi.h.biSize = sizeof bmi.h;
    bmi.h.biWidth = W;
    bmi.h.biHeight = -H;
    bmi.h.biPlanes = 1;
    bmi.h.biBitCount = 8;
    bmi.h.biClrUsed = 16;
    srand((unsigned)time(NULL));

    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(100));
    wc.lpszClassName = "TalkingParrot";
    RegisterClassA(&wc);
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowA("TalkingParrot", "", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                         r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    openMic();
    setTitle();
    ShowWindow(hwnd, show);
    SetTimer(hwnd, 1, 30, NULL);
    hello();

    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
#endif
