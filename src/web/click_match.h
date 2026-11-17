/*
 * click_match.h - which person did the user click?
 *
 * The video the browser shows lags the camera, so the click is checked against
 * the boxes of the frame the user was looking at, not the newest ones
 * (docs/interfaces.md, "web_to_vision_t"). This keeps a short history of the
 * vision_to_web_t messages for that.
 */
#ifndef WEB_CLICK_MATCH_H
#define WEB_CLICK_MATCH_H

#include <stdbool.h>
#include <stdint.h>

#include "interfaces/vision_to_web.h"

#define BOX_HISTORY_FRAMES 64      /* ~2 s at 30 fps */
#define BOX_HISTORY_FRAME_SLACK 3  /* accept a stored frame this close if the exact one was skipped */

typedef struct {
    vision_to_web_t frames[BOX_HISTORY_FRAMES];
    unsigned next;  /* where the next push goes */
    unsigned count; /* valid entries */
} box_history_t;

void box_history_init(box_history_t *h);
void box_history_push(box_history_t *h, const vision_to_web_t *v);
/* Boxes for `frame` (or the closest stored frame within the slack). False if none. */
bool box_history_find_frame(const box_history_t *h, uint32_t frame, vision_to_web_t *out);
/*
 * ID of the person whose box contains (x, y) in that frame, else PERSON_ID_NONE.
 * If several boxes contain the point, the smallest one wins (equal area: the lower ID).
 * Boxes with an ID below 1, a non-finite coordinate or no area are never selected, and a
 * non-finite x or y selects nobody.
 */
int32_t box_history_person_at(const box_history_t *h, uint32_t frame, float x, float y);

#endif /* WEB_CLICK_MATCH_H */
