/* 
 *  Arnold emulator (c) Copyright, Kevin Thacker 1995-2001
 *  
 *  This file is part of the Arnold emulator source code distribution.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */
#ifndef __ASIC_HEADER_INCLUDED__
#define __ASIC_HEADER_INCLUDED__

#include "cpcglob.h"    
#include "garray.h"

typedef struct 
{
        BOOL    PauseActive;
        int             PauseCount;                     /* pause current count */
        int             PrescaleCount;                  /* channel prescalar current count */
        int             LoopStart;                      /* reload address for loop */
        int             RepeatCount;            /* number of times to repeat the loop */
} ASIC_DMA_CHANNEL;

BOOL    ASIC_Initialise(void);
void    ASIC_Finish(void);

void    ASIC_InitCart(void);
void    ASIC_Reset(void);
void    ASIC_EnableDisable(int);
int		ASIC_DMA_GetChannelAddr(int);
int		ASIC_DMA_GetChannelPrescale(int);
unsigned char   *ASIC_GetCartPage(int);
void    ASIC_SetRasterInterrupt(void);
void    ASIC_ClearRasterInterrupt(void);

/*char    *ASIC_DebugDMACommand(int,int); */

unsigned char *ASIC_GetRamPtr(void);


unsigned long ASIC_BuildDisplayReturnMaskWithPixels(int Line, int HCount, /*int MonitorHorizontalCount, int ActualY,*/ int *pPixels);
#if defined(NO_SPREVEN) || defined(NO_SPRCOL) || defined(NO_C) || defined(SPREVEN_CHECK)
#ifndef NO_SPRINL
#define NO_SPRINL	/* needs the even merge, the column sets and the column mask */
#endif
#endif
#ifndef NO_SPRINL
void ASIC_SpriteCellEven(int Line, int HCount, unsigned char *pCell, const signed int *pRemap);
#endif
#if defined(NO_SPRINL) && !defined(NO_SPRLINE)
#define NO_SPRLINE	/* builds on the inline sprite cells */
#endif
#ifndef NO_SPRLINE
extern unsigned char ASIC_LineBuf[64 * 8];
extern int ASIC_LineBufOK;
extern unsigned long ASIC_LineBufLine;
void ASIC_ComposeLine(unsigned long Line);
#endif

void    ASIC_DoDMA(void);
#if (defined(NO_PRI_FIX) || defined(NO_DMA_STAGGER)) && !defined(NO_DMAPHASE)
#define NO_DMAPHASE   /* needs the HSYNC-start hook and the stagger countdown */
#endif
#ifndef NO_DMAPHASE
/* asictime: DMA interrupts are raised this many cycles after HSYNC starts (asic.c) */
#ifndef DMAPHASE_DELAY
#define DMAPHASE_DELAY 2
#endif
int     CRTC_HSyncCount(void);
#endif
#ifndef NO_DMA_STAGGER
/* Amiga port: DMA interrupts raised a microsecond per lower channel later */
extern int ASIC_DMA_IntPending;
void    ASIC_DMA_Tick(int Cycles);
#endif
#ifndef NO_INTHOLD_FIX
void    ASIC_ReassertInterrupt(void);
#endif

void    ASIC_HSync(int,int);

/* asic functions to be executed when Htot reached */
void    ASIC_HTot(int);

int             ASIC_CalculateInterruptVector(void);

/* get lock state of ASIC (features locked/unlocked) for snapshot */
BOOL	ASIC_GetUnLockState(void);
/* set lock state of ASIC (features locked/unlocked) for snapshot */
void	ASIC_SetUnLockState(BOOL);

void	ASIC_SetSecondaryRomMapping(unsigned char Data);
int ASIC_GetSecondaryRomMapping(void);

/* reset gate array in ASIC */
void    ASIC_GateArray_Reset(void);

/* trap writes to asic ram */
void    ASIC_WriteRam(int Addr,int Data);

/* used when setting up ASIC in reset or from snapshots */
void	ASIC_WriteRamFull(int Addr, int Data);

int Cartridge_AttemptInsert(unsigned char *pCartridgeData, unsigned long CartridgeLength);
int		Cartridge_Insert(const unsigned char *pCartridgeData, const unsigned long CartridgeDataLength);
void	Cartridge_Autostart(void);
void    Cartridge_Remove(void);

BOOL    ASIC_RasterIntEnabled(void);

void    ASIC_DoRomSelection(void);
void    ASIC_AcknowledgeInterrupt(void);

void    ASIC_DMA_EnableChannels(unsigned char);

/* debugger */
unsigned char   ASIC_GetRed(int);
unsigned char ASIC_GetGreen(int);
unsigned char ASIC_GetBlue(int);
unsigned char ASIC_GetSpritePixel(int SpriteIndex, int X, int Y);

typedef struct 
{
	/* width of sprite in 16-pixel wide columns */
	unsigned long WidthInColumns;
	/* HCount of column that min sprite x is in */
	unsigned long MinColumn;
	/* height of sprite in scan-lines */
	unsigned long HeightInLines;

    unsigned int    XMagShift,YMagShift;
    unsigned long    x, y;

//	unsigned long    SpriteMaxXPixel, SpriteMaxYPixel;
} ASIC_SPRITE_RENDER_INFO;

#define ASIC_RAM_ENABLED	0x0002
#define ASIC_ENABLED		0x0001

/* this structure represents what is stored in internal ASIC registers */
typedef struct 
{
        union
        {
                unsigned short    SpriteX_W;

#ifdef CPC_LSB_FIRST        

                struct 
                {
                        unsigned char l;
                        unsigned char h;
                } SpriteX_B;
#else
	  struct
	  {
	    unsigned char h;
	    unsigned char l;
	  } SpriteX_B;
#endif

        } SpriteX;

        union
        {
                unsigned short    SpriteY_W;
#ifdef CPC_LSB_FIRST
                struct
                {
                        unsigned char l;
                        unsigned char h;
                } SpriteY_B;
#else
	    struct
	    {
	      unsigned char h;
	      unsigned char l;
	    } SpriteY_B;
#endif

      } SpriteY;
        
        unsigned char   SpriteMag;

		unsigned char	pad[3];
} ASIC_SPRITE_INFO;

typedef struct 
{
        union
        {
                unsigned short Addr_W;
#ifdef CPC_LSB_FIRST
                struct
                {
                        unsigned char l;
                        unsigned char h;
                } Addr_B;
#else
	  struct
	  {
	    unsigned char h;
	    unsigned char l;
	  } Addr_B;
#endif

        } Addr;

        unsigned char Prescale;
		unsigned char pad;
} ASIC_DMA_INFO;

typedef struct 
{
	/* status flags */
	unsigned long	Flags;
	/* pointer to asic ram */
	unsigned char    *ASIC_Ram;
	/* pointer to asic ram for "re-thinking memory" */
	unsigned char	 *ASIC_Ram_Adjusted;
	/* a mask used for memory paging */
	unsigned long	ASIC_RamMask;

	/* SPRITES */
	unsigned long SpriteEnableMask;
	unsigned long SpriteEnableMaskOnLine;
	ASIC_SPRITE_INFO Sprites[16];
	ASIC_SPRITE_RENDER_INFO SpriteInfo[16];

	/* DMA */
	unsigned long	DMAPauseActive;
	ASIC_DMA_INFO    DMA[3];
	ASIC_DMA_CHANNEL DMAChannel[3];

	/* interrupt vector */
	unsigned char ASIC_InterruptVector;
	/* raster interrupt line */
	unsigned char ASIC_RasterInterruptLine;
	/* soft scroll */
	unsigned char ASIC_SoftScroll;
	/* raster split line */
	unsigned char ASIC_RasterSplitLine;

	/* Secondary Screen Address */
    union
    {
        unsigned short Addr_W;
#ifdef CPC_LSB_FIRST
        struct
        {
                unsigned char l;
                unsigned char h;
        } Addr_B;
#else
	  struct
	  {
	    unsigned char h;
	    unsigned char l;
	  } Addr_B;
#endif
    } ASIC_SecondaryScreenAddress;

	/* bit 7 = 1 if raster interrupt triggered */
	/* bit 6 = 1 if DMA channel 0 interrupt triggered */
	/* bit 5 = 1 if DMA channel 1 interrupt triggered */
	/* bit 4 = 1 if DMA channel 2 interrupt triggered */ 
	unsigned char InternalDCSR;
	unsigned char ASIC_DCSR2;

	unsigned char SecondaryRomMapping;

	unsigned char AnalogueInputs[8];

} ASIC_DATA;

BOOL    ASIC_SpritesActive(void);

void ASIC_GenerateSpriteActiveMaskForLine(int Line);

BOOL    ASIC_RasterSplitLineMatch(int,int);

void    ASIC_SetMonitorColourMode(MONITOR_COLOUR_MODE Mode);
void    ASIC_InitialiseMonitorColourModes(void);

void    ASIC_SetDebug(BOOL);
void	ASIC_UpdateColours(void);

unsigned char ASIC_GetDCSR(void);
unsigned char ASIC_GetPRI(void);
unsigned char ASIC_GetSPLT(void);
unsigned short ASIC_GetSSA(void);
unsigned char ASIC_GetSSCR(void);
unsigned char ASIC_GetIVR(void);

void	ASIC_SetPRI(unsigned char);
void	ASIC_SetSPLT(unsigned char);
void	ASIC_SetSSA(unsigned long);
void	ASIC_SetSSCR(unsigned char);
void	ASIC_SetIVR(unsigned char);

unsigned short ASIC_GetSpriteX(int SpriteIndex);
unsigned short ASIC_GetSpriteY(int SpriteIndex);
unsigned char ASIC_GetSpriteMagnification(int SpriteIndex);

/* update palette ram */
void	ASIC_GateArray_UpdatePaletteRam(unsigned char PaletteIndex, unsigned char Colour);

/* set secondary rom mapping? */
BOOL	ASIC_GateArray_CheckForSecondaryRomMapping(unsigned char Function);

/* initialise Expansion ROM Table with cartridge pages */
void	ASIC_RefreshExpansionROMTable(unsigned char **pExpansionROMTable);

void	ASIC_GateArray_RethinkMemory(unsigned char **pReadRamPtr, unsigned char **pWriteRamPtr);
void	ASIC_SetAnalogueInput(int InputID, unsigned char Data);
unsigned char ASIC_GetAnalogueInput(int InputID);

/* Amiga port (24 Dec 2026): what a reset left of the last game (asic.c, end) */
#ifndef NO_COLDCHIPS
void	ASIC_ResetRest(void);
void	ASIC_Cold(void);
#define ASIC_RESET_REST() ASIC_ResetRest()
#else
#define ASIC_RESET_REST()
#endif
/* Amiga port: a cartridge page with no block of its own (asic.c, end) */
#ifndef NO_CARTGAPS
unsigned char	*Cartridge_MissingPage(int Page, int CartSizeInBlocks);
#define CARTRIDGE_MISSING(i, size) Cartridge_MissingPage(i, size)
#else
#define CARTRIDGE_MISSING(i, size) CartridgeBlocks[(i) & ((size)-1)]
#endif

/* asic.c: the sixteen copies of the DMA status register, four at a time (NO_DCSRLONG: one at a time) */
#ifndef NO_DCSRLONG
#define DCSR_FILL(i, p, d) { unsigned int *l = (unsigned int *)(p), v = (d) * 0x01010101U; l[0] = v; l[1] = v; l[2] = v; l[3] = v; i = -1; } for (; i>=0; i--)
#else
#define DCSR_FILL(i, p, d) for (i=15; i>=0; i--)
#endif
/* asic.c, sound DMA. PAUSE 0 is no pause (it was a very long one) and PAUSE 1 lasts one step of the prescaler
 * (it did nothing): NO_DMAPAUSE. &6C0C-&6C0E belong to no channel (they changed channel 0's state): NO_DMACH3. */
#ifndef NO_DMAPAUSE
#define DMA_PAUSES(n) (n)!=0
#else
#define DMA_PAUSES(n) (n)-1!=0
#endif
#ifndef NO_DMACH3
#define DMA_CHECK3(c) if ((c) == 3) return;
#else
#define DMA_CHECK3(c)
#endif
#endif
