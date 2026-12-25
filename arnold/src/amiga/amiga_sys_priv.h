/* Arnold on AmigaOS: what amiga_sys.c shares with the files split off it
 * (split16, 30 Oct 2026): former statics one other file needs. Only for
 * amiga_sys.c and those files; host_amiga.c uses amiga_sys.h. */
#ifndef AMIGA_SYS_PRIV_H
#define AMIGA_SYS_PRIV_H

/* amiga_audio.c: the block queue, for the heartbeat line (Sys_Heartbeat) */
extern volatile int Sys_AudioCount;
extern volatile unsigned long Sys_AudioUnderruns, Sys_AudioDrops;

/* 2.6 (24 Dec 2026). NO_HOST26: the small faults the review of 2.4 found:
 * no chip RAM for the sound's buffers: the audio interrupt was not taken yet, so there is nothing to give back;
 * the plane fit leaves the copper list alone while another screen is in front of Arnold's (what is drawn meanwhile
 * counts as 8 planes; the place in the list is kept: found again only when graphics has made a new list) */
#ifndef NO_HOST26
#define AUD_UNHOOKED aud_mode = 0;
#define BPU_FRONT if (IntuitionBase->FirstScreen != scr) { bpu_need[next] = 8; return; }
#else
#define AUD_UNHOOKED
#define BPU_FRONT
#endif
#endif
