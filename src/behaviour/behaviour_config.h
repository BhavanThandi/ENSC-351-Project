/*
 * behaviour_config.h - every number Behaviour uses, in one place.
 *
 * Speeds are in m/s, turn rates in deg/s (+ = left), times in seconds.
 */
#ifndef BEHAVIOUR_BEHAVIOUR_CONFIG_H
#define BEHAVIOUR_BEHAVIOUR_CONFIG_H

#define BEHAVIOUR_RATE_HZ 50

/* ---- Inputs older than this count as missing ------------------------------- */
#define VISION_STALE_S 0.5f     /* Vision runs ~9 fps; older than this = target not seen */
#define WEB_STALE_S 1.0f        /* Web publishes ~30 Hz; older = treat as STOP */
#define BALANCE_STALE_S 0.5f    /* Balance publishes 200 Hz; older = Balance is dead: STOP */
#define CONTROLLER_STALE_S 0.25f /* the controller module publishes 50 Hz while connected */
#define VOICE_MAX_AGE_S 2.0f    /* ignore voice commands heard longer ago than this */

/* ---- MANUAL (game controller) ------------------------------------------------ */
#define MANUAL_MAX_SPEED_MPS 0.25f
#define MANUAL_MAX_TURN_DPS 45.0f
#define JOYSTICK_DEADZONE 0.10f
#define MANUAL_HOLD_S 1.0f      /* after the sticks are let go during an override, wait this
                                 * long before going back to following */
#define CAMERA_STICK_DPS 30.0f  /* right stick up/down moves the camera this fast at full tilt */

/* ---- FOLLOW ------------------------------------------------------------------- */
#define FOLLOW_DEFAULT_DISTANCE_M 1.5f /* used if the webpage hasn't sent a sane distance */
#define FOLLOW_MIN_DISTANCE_M 0.5f
#define FOLLOW_MAX_DISTANCE_M 3.0f
#define FOLLOW_DISTANCE_DEADBAND_M 0.15f /* closer than this to the set distance: don't move */
#define FOLLOW_SPEED_KP 0.5f       /* m/s per m of distance error */
#define FOLLOW_MAX_FWD_MPS 0.4f
#define FOLLOW_MAX_BACK_MPS 0.2f   /* backing away from someone who comes too close */
#define FOLLOW_TURN_KP 60.0f       /* deg/s at the image edge (offset_x = +-1) */
#define FOLLOW_TURN_DEADBAND 0.05f /* |offset_x| below this: don't turn */
#define FOLLOW_MAX_TURN_DPS 60.0f
#define TURN_ACCEL_DPS2 240.0f     /* how fast the turn command may change */
#define CAMERA_TRACK_DPS 20.0f     /* camera pitch rate per unit offset_y (target at the edge) */

/* ---- SEARCH (target lost while following) ------------------------------------ */
#define SEARCH_TURN_DPS 30.0f      /* turn slowly toward the side the target was last seen */
#define SEARCH_TIME_S 4.0f         /* then stop and wait for the target to come back */

/* ---- Camera ------------------------------------------------------------------- */
#define CAMERA_MIN_DEG -10.0f
#define CAMERA_MAX_DEG 30.0f

/* ---- Voice -------------------------------------------------------------------- */
#define VOICE_MIN_CONFIDENCE 0.5f  /* for FOLLOW and STAY; STOP is always obeyed */

#endif /* BEHAVIOUR_BEHAVIOUR_CONFIG_H */
