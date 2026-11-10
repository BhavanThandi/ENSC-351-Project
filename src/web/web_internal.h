/*
 * web_internal.h - Web module internals, exposed so tests/test_web.c can
 * exercise message handling without a network. Not for other modules.
 */
#ifndef WEB_WEB_INTERNAL_H
#define WEB_WEB_INTERNAL_H

#include <stddef.h>

#include "interfaces/web_to_behaviour.h"

/* Handle one text message from a browser (refreshes the heartbeat timestamp). */
void web_handle_message(const char *data, size_t len);
/* A WebSocket connection was established / closed. STOP once the last one closes. */
void web_client_opened(void);
void web_client_closed(void);
/* Copy of the settings that web_loop publishes to Behaviour. */
void web_get_settings(web_to_behaviour_t *out);

#endif /* WEB_WEB_INTERNAL_H */
