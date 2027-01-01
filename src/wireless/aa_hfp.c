/*
 * The hands-free profile (HFP) of the phone: the head unit is the hands-free
 * side, the phone is the audio gateway.
 *
 * The phone opens the channel and waits for the service level connection. The
 * head unit starts it: it sends AT+BRSF and the phone answers, then the
 * indicators, and the last command of the exchange (AT+CMER) is what tells the
 * phone that the profile is up. A phone that waits and gets nothing closes
 * the channel and shows the connection as failed.
 *
 * The phone has five seconds for the whole exchange: its stack closes the
 * channel when the service level connection is not open in time.
 *
 * The answers are the ones of the head unit that works in the field: the same
 * features, the same indicators and the same values.
 *
 * The audio of the calls does not go over this channel: the projection carries
 * the sound of the car over the network, and the hands-free profile is here
 * for the phone to recognise the car.
 */
#include "aa_hfp.h"

#include <pthread.h>
#include <string.h>

#include "wl_log.h"

#define TAG "hfp"

/* The features of the hands-free side: the calling line identification, the
 * voice recognition and the remote volume. The bits mean what they mean in the
 * numbering of the hands-free side, which is not the numbering of the gateway:
 * the three-way calling and the indicators of the gateway must stay clear. */
#define AA_HFP_FEATURES_STR "28"

/* The indicators of the gateway: the name of each one and the values it can
 * take. */
#define AA_HFP_CIND_LIST \
    "(\"service\",(0,1)),(\"call\",(0,1)),(\"callsetup\",(0-3)),(\"callheld\",(0-2))," \
    "(\"signal\",(0-5)),(\"roam\",(0,1)),(\"battchg\",(0-5))"

/* Their values now: nobody calls, the signal is good and the battery is
 * charged. */
#define AA_HFP_CIND_VALUES "1,0,0,0,5,0,5"

/* The commands of the service level connection, in the order they go out. The
 * phone answers each of them with its own result and with the
 * acknowledgement, and the acknowledgement is what moves the exchange on. */
static const char *const a_slc[] = {
    "AT+BRSF=" AA_HFP_FEATURES_STR "\r",
    "AT+CIND=?\r",
    "AT+CIND?\r",
    "AT+CMER=3,0,0,1\r",
};
#define AA_HFP_SLC_STEPS (sizeof(a_slc) / sizeof(a_slc[0]))

/* The answers to the commands of the gateway, which it may ask at any time. */
static const char a_brsf[] = "\r\n+BRSF: " AA_HFP_FEATURES_STR "\r\nOK\r";
static const char a_cind_list[] = "\r\n+CIND: " AA_HFP_CIND_LIST "\r\nOK\r";
static const char a_cind_values[] = "\r\n+CIND: " AA_HFP_CIND_VALUES "\r\nOK\r";
static const char a_chld[] = "\r\n+CHLD: (0,1,2,3)\r\nOK\r";
static const char a_bind_list[] = "\r\n+BIND: (1,2)\r\nOK\r";
static const char a_bind_values[] = "\r\n+BIND: 1,1\r\n+BIND: 2,1\r\nOK\r";
static const char a_cops[] = "\r\n+COPS: 0,0,\"Carrier\"\r\nOK\r";
static const char a_ok[] = "\r\nOK\r";

/* The longest line the phone sends, and the longest answer to it. */
#define AA_HFP_LINE_MAX 512u
#define AA_HFP_ANS_MAX 512u

struct hfp_state {
    struct wl_stream *s;
    pthread_t tid;
    volatile int stop;
    int running;
    size_t step; /* the command of the exchange that waits for its answer */
    int established;
};

static struct hfp_state g_hfp;

static int hfp_send(struct hfp_state *h, const char *text)
{
    size_t n = strlen(text);
    if (h->s->write(h->s, (const uint8_t *)text, n) != 0) {
        return -1;
    }
    return 0;
}

/* The text of the line, without the white space around it. The phone frames
 * its answers with a carriage return and a line feed, so the text of a line
 * starts with the line feed. */
static void trim(const char *in, char *out, size_t cap)
{
    size_t i = 0;
    size_t o = 0;
    while ((in[i] == ' ') || (in[i] == '\t') || (in[i] == '\n') || (in[i] == '\r')) {
        i++;
    }
    while ((in[i] != 0) && (o + 1u < cap)) {
        out[o++] = in[i++];
    }
    while ((o > 0) && ((out[o - 1u] == ' ') || (out[o - 1u] == '\t') ||
                       (out[o - 1u] == '\n') || (out[o - 1u] == '\r'))) {
        o--;
    }
    out[o] = 0;
}

/* The answer to one command of the gateway. The gateway asks, we answer with
 * the same shape: a result line and the acknowledgement. */
static void hfp_answer(const char *cmd, char *out, size_t cap)
{
    const char *a = a_ok;
    if (strncmp(cmd, "AT+BRSF=", 8) == 0) {
        a = a_brsf;
    } else if (strcmp(cmd, "AT+CIND=?") == 0) {
        a = a_cind_list;
    } else if (strcmp(cmd, "AT+CIND?") == 0) {
        a = a_cind_values;
    } else if (strncmp(cmd, "AT+CHLD=?", 9) == 0) {
        a = a_chld;
    } else if (strncmp(cmd, "AT+BIND=?", 9) == 0) {
        a = a_bind_list;
    } else if (strncmp(cmd, "AT+BIND?", 8) == 0) {
        a = a_bind_values;
    } else if (strncmp(cmd, "AT+COPS", 7) == 0) {
        /* The network: the test of the supported names is answered with the
         * plain acknowledgement, the reading with the name of the network. */
        if ((strstr(cmd, "=?") == NULL) && (strchr(cmd, '?') != NULL)) {
            a = a_cops;
        }
    }
    /* The answers are short and the buffer is large, but the copy is bounded
     * anyway: an answer that does not fit is no answer at all. */
    size_t n = strlen(a);
    if (n < cap) {
        memcpy(out, a, n + 1u);
    } else {
        out[0] = 0;
    }
}

/* One line of the phone. The acknowledgement moves the exchange on, a command
 * is answered, and everything else (the results of the gateway, the
 * indications of the calls) is of no use here. */
static void hfp_line(struct hfp_state *h, const char *raw)
{
    char line[AA_HFP_LINE_MAX];
    char out[AA_HFP_ANS_MAX];

    trim(raw, line, sizeof line);
    if (line[0] == 0) {
        return;     /* an empty line: the phone frames its answers */
    }
    if (strcmp(line, "OK") == 0) {
        /* The phone answered the command we sent: the next one goes out. */
        if (h->step + 1u < AA_HFP_SLC_STEPS) {
            h->step++;
            (void)hfp_send(h, a_slc[h->step]);
            return;
        }
        if (!h->established) {
            h->established = 1;
            LOGI(TAG, "the hands-free profile of the phone is up");
        }
        return;
    }
    if (strncmp(line, "AT+", 3) == 0) {
        hfp_answer(line, out, sizeof out);
        (void)hfp_send(h, out);
        return;
    }
    if (strncmp(line, "+CME ERROR", 10) == 0) {
        /* The phone did not take a command of ours: the exchange stops here. */
        LOGW(TAG, "the phone refused a command: %s", line);
        return;
    }
    /* A result of the gateway that the head unit does not need. */
}

/* Runs the exchange and answers what the phone asks. */
static void *hfp_thread(void *arg)
{
    struct hfp_state *h = (struct hfp_state *)arg;
    char line[AA_HFP_LINE_MAX];
    uint8_t buf[256];
    size_t n = 0;

    /* The exchange starts at once: the phone has five seconds for it. */
    if (hfp_send(h, a_slc[0]) != 0) {
        return 0;
    }
    h->step = 0;

    for (;;) {
        int r = h->s->read(h->s, buf, sizeof buf, 200);
        if (r < 0) {
            break;      /* the channel is gone */
        }
        if (r == 0) {
            if (h->stop != 0) {
                break;
            }
            continue;
        }
        for (int i = 0; i < r; i++) {
            uint8_t c = buf[i];
            if (c == '\r') {
                line[n] = 0;
                hfp_line(h, line);
                n = 0;
                continue;
            }
            if (n + 1u < sizeof line) {
                line[n++] = (char)c;
            } else {
                /* Too long for a line: the phone is not talking AT. */
                n = 0;
            }
        }
    }
    LOGI(TAG, "the hands-free channel with the phone is gone");
    return 0;
}

int aa_hfp_start(struct wl_stream *s)
{
    if (s == NULL) {
        return -1;
    }
    /* One channel at a time: a phone that opens a second one replaces the
     * first. */
    aa_hfp_stop();
    g_hfp.s = s;
    g_hfp.stop = 0;
    g_hfp.step = 0;
    g_hfp.established = 0;
    if (pthread_create(&g_hfp.tid, NULL, hfp_thread, &g_hfp) != 0) {
        g_hfp.s = NULL;
        LOGE(TAG, "cannot start the answering of the phone");
        return -1;
    }
    g_hfp.running = 1;
    LOGI(TAG, "the hands-free profile of the phone: starting the exchange");
    return 0;
}

void aa_hfp_stop(void)
{
    if (!g_hfp.running) {
        return;
    }
    g_hfp.stop = 1;
    pthread_join(g_hfp.tid, NULL);
    g_hfp.running = 0;
    g_hfp.s = NULL;
}
