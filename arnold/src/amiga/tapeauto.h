/* Auto-start tapes (1.5): types the load command after Power ON / Reset and
 * presses a key at "Press PLAY then any key". Plain C, no OS calls; used by the
 * Amiga host and the headless host. */
#ifndef TAPEAUTO_H
#define TAPEAUTO_H
enum { TAPEAUTO_OFF = 0, TAPEAUTO_464, TAPEAUTO_DISC, TAPEAUTO_PLUS };
/* kind: TAPEAUTO_464 (RUN"), TAPEAUTO_DISC (664/6128: |TAPE then RUN"),
 * TAPEAUTO_PLUS (6128 Plus with the system cartridge: f1 for BASIC first) */
void TapeAuto_Start(int kind);
#ifndef NO_AUTODISK
/* Auto-start disks (2.3): kinds after TAPEAUTO_PLUS. TapeAuto_StartDisk types cmd
 * (the core's AMSDOS autorun command: RUN"<name> or |CPM, ending in a newline),
 * after f1 on the Plus (plus = 1); no key at the end. An empty cmd on the Plus
 * presses f1 only (BASIC, not the menu's timeout into the cartridge's game).
 * Returns 0 (nothing started) when cmd is too long, has a character it cannot
 * type, or is empty on a 664/6128. */
enum { TAPEAUTO_DSK = TAPEAUTO_PLUS + 1, TAPEAUTO_DSKPLUS };
int  TapeAuto_StartDisk(int plus, const char *cmd);
#endif
void TapeAuto_Stop(void);
int  TapeAuto_Active(void);
/* once a frame, at the frame end (where key scripts act): presses and releases
 * the CPC keys through setkey(key, down) */
void TapeAuto_Frame(void (*setkey)(int key, int down));
/* save states: 2 values (kind, frame); a disk auto-start is not kept (a state
 * saved while it types resumes without the rest of the command) */
void TapeAuto_GetState(long *v);
void TapeAuto_SetState(const long *v);
#endif
