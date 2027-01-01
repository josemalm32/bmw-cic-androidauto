/* Logging. One line per call, timestamped, to stderr or wl_log_sink.
 *
 * No line may hold what the phone says about its owner (streets and destinations, callers, what is playing),
 * names, serial numbers, MAC and IPv6 addresses, pairing identifiers, a key or a password. */
#ifndef WL_LOG_H
#define WL_LOG_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* WL_LOG_OFF is a threshold only (no line has it): nothing is formatted. */
enum wl_log_level { WL_LOG_OFF = -1, WL_LOG_ERROR, WL_LOG_WARN, WL_LOG_INFO, WL_LOG_DEBUG, WL_LOG_TRACE };

extern enum wl_log_level wl_log_threshold;
/* Whether a line at this level would be written at all (wl_log returns at once otherwise).
 * Hot paths keep statistics that only feed a log line under it, so with logging off they
 * cost nothing. */
#define WL_LOG_ON(level) ((int)(level) <= (int)wl_log_threshold)
/* When set, each finished line (no newline) goes here instead of stderr.
 * Called with the log lock held: do not log from it. The CIC build sets it,
 * since the plugin runs inside HmiMain and stderr is not ours. */
extern void (*wl_log_sink)(const char *line);

void wl_log(enum wl_log_level level, const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
/* Logs "label (n bytes): xx xx ..." at the given level, truncated to max bytes. */
void wl_log_hex(enum wl_log_level level, const char *tag, const char *label,
                const uint8_t *data, size_t len, size_t max);

/* The length of a text that must not be logged itself; 0 also for NULL. */
static inline unsigned wl_log_len(const char *text)
{
    return text ? (unsigned)strlen(text) : 0;
}

#define LOGE(tag, ...) wl_log(WL_LOG_ERROR, tag, __VA_ARGS__)
#define LOGW(tag, ...) wl_log(WL_LOG_WARN, tag, __VA_ARGS__)
#define LOGI(tag, ...) wl_log(WL_LOG_INFO, tag, __VA_ARGS__)
#define LOGD(tag, ...) wl_log(WL_LOG_DEBUG, tag, __VA_ARGS__)
#define LOGT(tag, ...) wl_log(WL_LOG_TRACE, tag, __VA_ARGS__)

#endif
