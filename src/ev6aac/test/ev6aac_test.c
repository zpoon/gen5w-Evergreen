/*
 * Host test of libev6aac's converter set-up (built with -DHOST): stand-in dlopen/dlsym with fake
 * FDK and libopus functions.
 * - Two converters asked for at once while the first is still loading libopus (Siri's decoder and
 *   the microphone's encoder start together) must both be made.
 * - A thread still loading FDK when another has finished must not disturb what that one loaded.
 * - 16-bit LPCM may come with bitsPerChannel 0 when its frames are 2 bytes per channel.
 */
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#define HOST 1
#include "../ev6aac.c"

static int opus_delay_us;
/* The late thread stops at each FDK library it opens: it says so (at), and waits to go on (go). */
static __thread int late;
static sem_t at, go;

/* The first FDK library lacks a function, so the second is the one used. */
#define FDK_PART ((void *)2)
#define FDK_WHOLE ((void *)3)

void *dlopen(const char *name, int flags)
{
    (void)flags;
    if (strstr(name, "opus")) { usleep(opus_delay_us); return (void *)1; }
    if (late) { sem_post(&at); sem_wait(&go); }
    return strstr(name, "stagefright") ? FDK_PART : FDK_WHOLE;
}

static void *f_decCreate(s32 fs, s32 ch, s32 *err) { (void)fs; (void)ch; *err = 0; return malloc(1); }
static s32 f_decode(void *st, const u8 *d, s32 l, s16 *p, s32 n, s32 fec) { (void)st; (void)d; (void)l; (void)p; (void)n; (void)fec; return 0; }
static void f_destroy(void *st) { free(st); }
static void *f_encCreate(s32 fs, s32 ch, s32 app, s32 *err) { (void)fs; (void)ch; (void)app; *err = 0; return malloc(1); }
static s32 f_encode(void *st, const s16 *p, s32 n, u8 *d, s32 m) { (void)st; (void)p; (void)n; (void)d; (void)m; return 0; }
static s32 f_ctl(void *st, s32 r, ...) { (void)st; (void)r; return 0; }
static fdk_handle k_open(s32 t, u32 n) { (void)t; (void)n; return malloc(1); }
static s32 k_configRaw(fdk_handle h, u8 *c[], const u32 l[]) { (void)h; (void)c; (void)l; return 0; }
static s32 k_fill(fdk_handle h, u8 *b[], const u32 s[], u32 *v) { (void)h; (void)b; (void)s; (void)v; return 0; }
static s32 k_decode(fdk_handle h, s16 *p, s32 n, u32 f) { (void)h; (void)p; (void)n; (void)f; return 0; }
static CStreamInfoHead k_si = { 44100, 1024, 2 };
static CStreamInfoHead *k_info(fdk_handle h) { (void)h; return &k_si; }
static s32 k_setParam(fdk_handle h, s32 p, s32 v) { (void)h; (void)p; (void)v; return 0; }
static void k_close(fdk_handle h) { free(h); }

void *dlsym(void *h, const char *n)
{
    if (h == FDK_PART && !strcmp(n, "aacDecoder_Open")) return 0;
    static const struct { const char *n; void *f; } t[] = {
        { "opus_decoder_create", (void *)f_decCreate }, { "opus_decode", (void *)f_decode },
        { "opus_decoder_destroy", (void *)f_destroy }, { "opus_decoder_ctl", (void *)f_ctl },
        { "opus_encoder_create", (void *)f_encCreate }, { "opus_encode", (void *)f_encode },
        { "opus_encoder_destroy", (void *)f_destroy }, { "opus_encoder_ctl", (void *)f_ctl },
        { "aacDecoder_Open", (void *)k_open }, { "aacDecoder_ConfigRaw", (void *)k_configRaw },
        { "aacDecoder_Fill", (void *)k_fill }, { "aacDecoder_DecodeFrame", (void *)k_decode },
        { "aacDecoder_GetStreamInfo", (void *)k_info }, { "aacDecoder_SetParam", (void *)k_setParam },
        { "aacDecoder_Close", (void *)k_close },
    };
    unsigned i;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) if (!strcmp(t[i].n, n)) return t[i].f;
    return 0;
}

static int fails;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "ok   " : "FAIL ", what); if (!ok) fails++; }

static ASBD fmt(u32 id, u32 rate, u32 ch, u32 bits, u32 bpf)
{
    ASBD a;
    memset(&a, 0, sizeof a);
    a.formatID = id; a.sampleRate = rate; a.channelsPerFrame = ch; a.bitsPerChannel = bits; a.bytesPerFrame = bpf;
    a.framesPerPacket = id == FMT_AAC ? 1024 : 960;
    return a;
}

struct job { ASBD in, out; s32 rc; void *conv; };
static void *run(void *p) { struct job *j = (struct job *)p; j->rc = ev6_AudioConverterNew(&j->in, &j->out, &j->conv); return 0; }

static void *run_late(void *p) { late = 1; return run(p); }

int main(void)
{
    struct job dec, enc, slow;
    pthread_t a, b;
    void *conv = 0;

    /* Siri: the Opus decoder and the microphone's encoder asked for while libopus is still loading */
    opus_delay_us = 200000;
    dec.in = fmt(FMT_OPUS, 24000, 1, 0, 0); dec.out = fmt(FMT_LPCM, 24000, 1, 16, 2);
    enc.in = fmt(FMT_LPCM, 24000, 1, 16, 2); enc.out = fmt(FMT_OPUS, 24000, 1, 0, 0);
    pthread_create(&a, 0, run, &dec);
    usleep(50000);
    pthread_create(&b, 0, run, &enc);
    pthread_join(a, 0); pthread_join(b, 0);
    check("two converters asked for while libopus loads: the decoder is made", dec.rc == 0);
    check("two converters asked for while libopus loads: the encoder is made too", enc.rc == 0);
    if (dec.conv) ev6_AudioConverterDispose(dec.conv);
    if (enc.conv) ev6_AudioConverterDispose(enc.conv);

    /* FDK: one thread is still opening it when another has loaded it and made its converter */
    sem_init(&at, 0, 0); sem_init(&go, 0, 0);
    slow.in = dec.in = fmt(FMT_AAC, 44100, 2, 0, 0); slow.out = dec.out = fmt(FMT_LPCM, 44100, 2, 16, 4);
    slow.conv = dec.conv = 0;
    pthread_create(&a, 0, run_late, &slow);
    sem_wait(&at);                  /* it is at the first library */
    run(&dec);
    check("FDK loaded while another thread is still loading it: the converter is made", dec.rc == 0);
    if (dec.conv) ev6_AudioConverterDispose(dec.conv), dec.conv = 0;
    sem_post(&go); sem_wait(&at);   /* it has read the first library's functions, and is at the second */
    run(&dec);
    check("that thread now past the library without the function: the next converter is made too", dec.rc == 0);
    if (dec.conv) ev6_AudioConverterDispose(dec.conv);
    sem_post(&go);
    pthread_join(a, 0);
    check("and the late thread's own converter is made", slow.rc == 0);
    if (slow.conv) ev6_AudioConverterDispose(slow.conv);

    /* LPCM widths */
    {
        ASBD in = fmt(FMT_AAC, 44100, 2, 0, 0), out = fmt(FMT_LPCM, 44100, 2, 16, 4);
        check("AAC to 16-bit LPCM", ev6_AudioConverterNew(&in, &out, &conv) == 0);
        if (conv) ev6_AudioConverterDispose(conv), conv = 0;
        out = fmt(FMT_LPCM, 44100, 2, 0, 4);
        check("AAC to LPCM with bitsPerChannel 0, 4-byte stereo frames: taken as 16-bit", ev6_AudioConverterNew(&in, &out, &conv) == 0);
        if (conv) ev6_AudioConverterDispose(conv), conv = 0;
        out = fmt(FMT_LPCM, 44100, 2, 0, 0);
        check("AAC to LPCM with bitsPerChannel 0 and no frame size: taken as 16-bit", ev6_AudioConverterNew(&in, &out, &conv) == 0);
        if (conv) ev6_AudioConverterDispose(conv), conv = 0;
        out = fmt(FMT_LPCM, 44100, 2, 0, 6);
        check("AAC to LPCM with bitsPerChannel 0 but 6-byte frames: refused", ev6_AudioConverterNew(&in, &out, &conv) == kUnsupportedErr);
        out = fmt(FMT_LPCM, 44100, 2, 24, 6);
        check("AAC to 24-bit LPCM: refused", ev6_AudioConverterNew(&in, &out, &conv) == kUnsupportedErr);
        ASBD mic = fmt(FMT_LPCM, 24000, 1, 0, 2), op = fmt(FMT_OPUS, 24000, 1, 0, 0);
        check("microphone LPCM with bitsPerChannel 0, 2-byte mono frames, to Opus", ev6_AudioConverterNew(&mic, &op, &conv) == 0);
        if (conv) ev6_AudioConverterDispose(conv), conv = 0;
    }
    printf("ev6aac host test: %s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
}
