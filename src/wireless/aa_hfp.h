/*
 * The hands-free profile (HFP) of the phone, the head unit side.
 *
 * The phone is the audio gateway and the head unit is the hands-free side: the
 * phone opens the channel and asks the head unit what it is. The answers are
 * what tell the phone that the car is a car and not a headset it cannot talk
 * to. A phone that gets no answer shows the connection as failed.
 */
#ifndef AA_HFP_H
#define AA_HFP_H

#include "wl_stream.h"

/* Answers the phone on the channel of the profile. The answering runs in a
 * thread of its own and lives as long as the channel. Call it when the phone
 * opens the channel of the hands-free profile. */
int aa_hfp_start(struct wl_stream *s);

/* Stops the answering. The channel may also be closed by the phone at any
 * time, and then the answering stops by itself. */
void aa_hfp_stop(void);

#endif
