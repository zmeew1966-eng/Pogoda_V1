#pragma once
#include <stdbool.h>
#include <time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALERT_MAX_ACTIVE   5
#define ALERT_ID_LEN       40
#define ALERT_EVENT_LEN    48
#define ALERT_AREA_LEN     48
#define ALERT_DESC_LEN     500

typedef struct {
    char     id[ALERT_ID_LEN];
    char     event[ALERT_EVENT_LEN];
    char     area[ALERT_AREA_LEN];
    char     description[ALERT_DESC_LEN];
    uint8_t  severity;
    time_t   effective;
    time_t   expires;
    bool     is_read;
} alert_t;

void     alert_client_init(void);
int      alert_client_get_snapshot(alert_t *out, int max);
void     alert_client_mark_all_read(void);
void     alert_client_inject_test(void);
bool     alert_client_consume_ui_dirty(void);  /* For UI test only */
bool     alert_client_has_unread(void);

void     alert_client_request_refresh(void);   /* v19.2: wake alert_task now */
uint8_t  alert_client_max_severity(void);

#ifdef __cplusplus
}
#endif

void alert_client_set_region(const char *region_ru);
