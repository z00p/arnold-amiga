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
 /*
        CPC+ ASIC CODE


  1. DCSR bit 7 set for normal ints.


  2. Analogue channels report 0x03f when read if nothing attached.
  (From demo by Simon Matthews)

  3. When colours are written to ASIC ram, the data is not latched.
         The effect we see is RB being loaded followed by G being loaded.
         One NOP is required for each.

         So changing colour from Black to white and back again 
         we see: Magenta, white...., green


  4. ASIC ints:

  addr + 0: Specifies DMA channel  or non-raster line ints

*/

/* 9:3:1 summing, green:red:blue */

#include "headers.h"

#include "asic.h"
#include "render.h"
#include "cpcglob.h"    
#include "crtc.h"
#include "cpc.h"
#include "yiq.h"
#include "z80/z80.h"
#include "endian.h"
#include "riff.h"


static ASIC_DATA ASIC_Data;
#ifndef NO_DMA_STAGGER
/* staggered DMA interrupts, see ASIC_DMA_Tick */
struct { int Done; int Delay[3]; } ASIC_DMA_Stagger;
int ASIC_DMA_IntPending;
#endif
#ifndef NO_DMAPHASE
/* Amiga port (asictime, 21 Oct 2026): DMA timing. Arnold ran the DMA channels
 * at the END of HSYNC (12-14 us after its start with the usual HSYNC); the
 * ASIC (and CPCEC) runs them 2-3 us after HSYNC starts. Code driven by DMA
 * interrupts (Sonic GX: split, scroll and palette writes) ran up to 10 us later
 * relative to the beam than in CPCEC. Now the channels run at the HSYNC-start
 * event (ASIC_HSyncStart) and their INT is raised DMAPHASE_DELAY cycles later
 * through the stagger countdown (ASIC_DMA_Tick), which matches CPCEC's write
 * positions in traces. A DCSR write that enables a channel within those
 * cycles runs it at once (Sonic's special stage enables its channels one cycle
 * after HSYNC starts; CPCEC reads DCSR at its DMA cycle). An extra CRTC event
 * at the DMA cycle cost 1 ms a frame on Emu68, so there is none.
 * NO_DMAPHASE: at the end of HSYNC, as before. */
void    ASIC_DMA_HandleChannel(int ChannelIndex);
static int ASIC_DMA_PhaseBase;     /* cycles to add to a DMA INT raised now */
static void ASIC_DMA_RunChannels(int Mask, int Base)
{
	int i;
	ASIC_DMA_Stagger.Done = 0;
	ASIC_DMA_PhaseBase = Base;
	for (i = 0; i < 3; i++)
		if (Mask & (1 << i))
			ASIC_DMA_HandleChannel(i);
	ASIC_DMA_PhaseBase = 0;
}
#endif
/* Amiga port: C. Bit c set = some sprite active on this line covers CRTC column
 * c (0-63). Rebuilt lazily after anything it depends on changes (enable masks,
 * sprite position/size); lets ASIC_BuildDisplayReturnMaskWithPixels skip the
 * 16-sprite loop for the columns no sprite touches. */
unsigned long ASIC_ColMask[2];
int ASIC_ColMaskValid = 0;
int ASIC_SpriteMaskStale = 0;   /* speed14 (crtc.c): the line sprite set was not rebuilt while not drawing; NO_SKIPSPR: always rebuilt */

#if defined(NO_C) && !defined(NO_SPRCOL)
#define NO_SPRCOL	/* needs ASIC_BuildColMask */
#endif
#ifndef NO_SPRCOL
/* Sprites on Emu68 (20 Oct 2026): for each CRTC column, the set of sprites of
 * this line that cover it (bit s = sprite s), rebuilt with ASIC_ColMask (same
 * dependencies). ASIC_MergeEven visits only these sprites instead of testing
 * all 16 bits of SpriteEnableMaskOnLine. NO_SPRCOL: the bit loop. */
static unsigned short ASIC_ColSprites[64];
static unsigned char ASIC_ColUsed[64];
static int ASIC_ColUsedN = 0;
#endif

#ifndef NO_SPRLINE
/* Sonic 50 fps (perf50, 20 Oct 2026): the sprite pixels of one line, composed
 * once per line instead of merged per CRTC column. Byte (c << 3) + k is lores
 * pixel k of column c (even hires pixel 2k of the column): 0 = no sprite, else
 * pen + 16 of the first opaque sprite in priority order. Sprites are drawn from
 * lowest priority (15) to highest (0), opaque pixels only, each over exactly
 * its columns (MinColumn, WidthInColumns), so every byte gets the pixel
 * ASIC_MergeEven gives. Valid (ASIC_LineBufOK) for ASIC_LineBufLine until the
 * column mask is rebuilt (anything that changes the line's sprite set or a
 * sprite's position/size/magnification) or a sprite on this line gets a pixel
 * written (ASIC_WriteRam). NO_SPRLINE: merged per column (ASIC_SpriteCellEven). */
unsigned char ASIC_LineBuf[64 * 8] __attribute__((aligned(4)));
int ASIC_LineBufOK = 0;
unsigned long ASIC_LineBufLine;
static unsigned char ASIC_LineBufUsed[64];
static unsigned long ASIC_LineBufUsedMask[2];
static int ASIC_LineBufUsedN = 0;
#endif

/* rebuild ASIC_ColMask from the sprites active on this line (none: all zero) */
void ASIC_BuildColMask(void)
{
	/* The sprite loop only runs if (EnableMask & OnLine) != 0, but then draws
	 * every sprite in OnLine (13 Oct 2026: using Enable & OnLine here missed
	 * sprites and changed 4 pixels in Pang). */
	unsigned long Active = (ASIC_Data.SpriteEnableMask & ASIC_Data.SpriteEnableMaskOnLine) ?
		ASIC_Data.SpriteEnableMaskOnLine : 0;
	int s, d;
	ASIC_ColMask[0] = ASIC_ColMask[1] = 0;
#ifndef NO_SPRCOL
	while (ASIC_ColUsedN > 0)
		ASIC_ColSprites[ASIC_ColUsed[--ASIC_ColUsedN]] = 0;
#endif
	for (s = 0; s < 16; s++)
		if (Active & (1UL << s))
		{
			unsigned long w = ASIC_Data.SpriteInfo[s].WidthInColumns;
			if (w > 64) w = 64;
			for (d = 0; d < (int)w; d++)
			{
				int c = (int)((ASIC_Data.SpriteInfo[s].MinColumn + d) & 0x03f);
				ASIC_ColMask[c >> 5] |= 1UL << (c & 31);
#ifndef NO_SPRCOL
				if (ASIC_ColSprites[c] == 0)
					ASIC_ColUsed[ASIC_ColUsedN++] = (unsigned char)c;
				ASIC_ColSprites[c] |= (unsigned short)(1U << s);
#endif
			}
		}
	ASIC_ColMaskValid = 1;
#ifndef NO_SPRLINE
	ASIC_LineBufOK = 0;
#endif
}

#ifndef NO_SPRLINE
void ASIC_ComposeLine(unsigned long Line)
{
	unsigned long Active = (ASIC_Data.SpriteEnableMask & ASIC_Data.SpriteEnableMaskOnLine) ?
		ASIC_Data.SpriteEnableMaskOnLine : 0;
	unsigned char *lb = ASIC_LineBuf;
	int i;
	while (ASIC_LineBufUsedN > 0)
	{
		unsigned int *z = (unsigned int *)(lb + (ASIC_LineBufUsed[--ASIC_LineBufUsedN] << 3));
		z[0] = 0; z[1] = 0;
	}
	ASIC_LineBufUsedMask[0] = ASIC_LineBufUsedMask[1] = 0;
	for (i = 15; i >= 0; i--)
	{
		const ASIC_SPRITE_RENDER_INFO *ri;
		const unsigned char *r;
		unsigned long x, w;
		int sh, n, p, d;
		if ((Active & (1UL << i)) == 0)
			continue;
		ri = &ASIC_Data.SpriteInfo[i];
		r = ASIC_Data.ASIC_Ram + (i << 8) + (((((unsigned long)Line - ri->y) & 0x01ff) >> ri->YMagShift) << 4);
		{
			const unsigned int *l = (const unsigned int *)r;
			if (((l[0] | l[1] | l[2] | l[3]) & 0x0f0f0f0fU) == 0)
				continue;
		}
		w = ri->WidthInColumns;
		if (w > 64) w = 64;
		for (d = 0; d < (int)w; d++)
		{
			int c = (int)((ri->MinColumn + d) & 0x03f);
			if ((ASIC_LineBufUsedMask[c >> 5] & (1UL << (c & 31))) == 0)
			{
				ASIC_LineBufUsedMask[c >> 5] |= 1UL << (c & 31);
				ASIC_LineBufUsed[ASIC_LineBufUsedN++] = (unsigned char)c;
			}
		}
		sh = ri->XMagShift;
		n = 16 << sh;
		x = ri->x & 0x3ff;
		/* hires pixel x + p of the line, even ones only */
		for (p = (int)(x & 1); p < n; p += 2)
		{
			int Colour = r[p >> sh] & 0x0f;
			if (Colour != 0)
				lb[((x + p) & 0x3ff) >> 1] = (unsigned char)(Colour + 16);
		}
	}
	ASIC_LineBufLine = Line;
	ASIC_LineBufOK = 1;
}
#endif

static void    ASIC_TriggerInterrupt(void);
void    ASIC_DMA_DisableChannels(unsigned char Data);

#define ASIC_UNUSED_RAM_DATA 0x0b0


/* for colour/greyscale monitor support */
static RGBCOLOUR ASIC_DisplayColours[4096];

static RGBCOLOUR ASIC_PackedRGB[4096];
static RGBCOLOUR ASIC_PackedRGBColour[4096];
static RGBCOLOUR ASIC_PackedRGBGreyScale[4096];

/*#define DO_MONITOR_COLOUR */

static int CurrentLine; 


/* byte mask, which has bits set according to the lines occupied by this sprite */

/* cartridge data */
static  unsigned char   *pCartridge=NULL;

extern char *pLowerRom;
extern int LowerRomIndex;

unsigned char ASIC_GetPRI(void)
{
	return (unsigned char)ASIC_Data.ASIC_RasterInterruptLine;
}

unsigned char ASIC_GetSPLT(void)
{
	return (unsigned char)ASIC_Data.ASIC_RasterSplitLine;
}

unsigned short ASIC_GetSSA(void)
{
	return ASIC_Data.ASIC_SecondaryScreenAddress.Addr_W;
}

unsigned char ASIC_GetSSCR(void)
{
	return (unsigned char)ASIC_Data.ASIC_SoftScroll;
}

unsigned char ASIC_GetIVR(void)
{
	return (unsigned char)ASIC_Data.ASIC_InterruptVector;
}


void ASIC_SetPRI(unsigned char PRI)
{
	ASIC_Data.ASIC_RasterInterruptLine = PRI;
}

void	ASIC_SetSPLT(unsigned char SPLT)
{
	ASIC_Data.ASIC_RasterSplitLine = SPLT;
}

void ASIC_SetSSA(unsigned long SSA)
{
	ASIC_Data.ASIC_SecondaryScreenAddress.Addr_W = (unsigned short)SSA;
}

void ASIC_SetSSCR(unsigned char SSCR)
{
	ASIC_Data.ASIC_SoftScroll = SSCR;
}

void	ASIC_SetIVR(unsigned char IVR)
{
	ASIC_Data.ASIC_InterruptVector = IVR;
}

/* byte 0: upper nibble is red, lower nibble is blue.
   byte 1: lower nibble is green */

#ifdef CPC_LSB_FIRST
/* value is 0GRB for writing LSB first */
#define CPC_TO_ASIC_COLOUR(R,G,B) ((G<<8) | (R<<4) | (B))
#else
/* value is RB0G for writing MSB first */
#define CPC_TO_ASIC_COLOUR(R,G,B) ((R<<12) | (B<<8) | (G))
#endif

/* ASIC RGB of CPC hw colour. These values were obtained by 
sending the CPC colour and reading back the RGB from the ASIC palette,
using a test program */

static unsigned short	CPCToASICColours[32]=
{
        CPC_TO_ASIC_COLOUR(0x06,0x06,0x06),                     /* White */
        CPC_TO_ASIC_COLOUR(0x06,0x06,0x06),                     /* White */
        CPC_TO_ASIC_COLOUR(0x00,0x0f,0x06),                     /* Sea Green */
        CPC_TO_ASIC_COLOUR(0x0f,0x0f,0x06),                     /* Pastel yellow */
        CPC_TO_ASIC_COLOUR(0x00,0x00,0x06),                     /* Blue */
        CPC_TO_ASIC_COLOUR(0x0f,0x00,0x06),                     /* Purple */
        CPC_TO_ASIC_COLOUR(0x00,0x06,0x06),                     /* Cyan */
        CPC_TO_ASIC_COLOUR(0x0f,0x06,0x06),                     /* Pink */
        CPC_TO_ASIC_COLOUR(0x0f,0x00,0x06),                     /* Purple */
        CPC_TO_ASIC_COLOUR(0x0f,0x0f,0x06),                    /* Pastel yellow */
        CPC_TO_ASIC_COLOUR(0x0f,0x0f,0x00),                     /* Bright Yellow */
        CPC_TO_ASIC_COLOUR(0x0f,0x0f,0x0f),                     /* Bright White */
        CPC_TO_ASIC_COLOUR(0x0f,0x00,0x00),                     /* Bright Red */
        CPC_TO_ASIC_COLOUR(0x0f,0x00,0x0f),                     /* Bright Magenta */
        CPC_TO_ASIC_COLOUR(0x0f,0x06,0x00),                     /* Orange */
        CPC_TO_ASIC_COLOUR(0x0f,0x06,0x0f),                     /* Pastel Magenta */
        CPC_TO_ASIC_COLOUR(0x00,0x00,0x06),                     /* Blue */
        CPC_TO_ASIC_COLOUR(0x00,0x0f,0x06),                     /* Sea Green */
        CPC_TO_ASIC_COLOUR(0x00,0x0f,0x00),                     /* Bright green */
        CPC_TO_ASIC_COLOUR(0x00,0x0f,0x0f),                     /* Bright Cyan */
        CPC_TO_ASIC_COLOUR(0x00,0x00,0x00),                     /* Black */
        CPC_TO_ASIC_COLOUR(0x00,0x00,0x0f),                     /* Bright Blue */
        CPC_TO_ASIC_COLOUR(0x00,0x06,0x00),                     /* Green */
        CPC_TO_ASIC_COLOUR(0x00,0x06,0x0f),                     /* Sky Blue */
        CPC_TO_ASIC_COLOUR(0x06,0x00,0x06),                     /* Magenta */
        CPC_TO_ASIC_COLOUR(0x06,0x0f,0x06),                     /* Pastel green */
        CPC_TO_ASIC_COLOUR(0x06,0x0f,0x00),                     /* Lime */
        CPC_TO_ASIC_COLOUR(0x06,0x0f,0x0f),                     /* Pastel cyan */
        CPC_TO_ASIC_COLOUR(0x06,0x00,0x00),                     /* Red */
        CPC_TO_ASIC_COLOUR(0x06,0x00,0x0f),                     /* Mauve */
        CPC_TO_ASIC_COLOUR(0x06,0x06,0x00),                     /* Yellow */
        CPC_TO_ASIC_COLOUR(0x06,0x06,0x0f)                      /* Pastel blue */
};

static unsigned char    *CartridgePages[32];                    /* pointer to cartridge pages */
static unsigned long	NumCartridgeBlocks;
static unsigned char	*CartridgeBlocks[32];

static const int ASIC_EnableSequence[]=
{
        0x0ff,0x077,0x0b3,0x051,0x0a8,0x0d4,0x062,0x039,
        0x09c,0x046,0x02b,0x015,0x08a,0x0cd
};

#define ASIC_EnableSequenceLength (sizeof(ASIC_EnableSequence)/sizeof(const int))

typedef enum
{
        SEQUENCE_SYNCHRONISE_FIRST_BYTE = 1,
        SEQUENCE_SYNCHRONISE_SECOND_BYTE,
        SEQUENCE_RECOGNISE,
        SEQUENCE_GET_LOCK_STATUS,
        SEQUENCE_SYNCHRONISE_THIRD_BYTE
} SEQUENCE_STATE;

static SEQUENCE_STATE   RecogniseSequenceState;
static int      CurrentSequencePos;

void	ASIC_SetUnLockState(BOOL State)
{
	if (State)
	{
		ASIC_Data.Flags |= ASIC_ENABLED;	
		CRTC_SetRenderFunction(RENDER_MODE_ASIC_FEATURES);
	}
	else
	{
		ASIC_Data.Flags &=~ASIC_ENABLED;
		CRTC_SetRenderFunction(RENDER_MODE_STANDARD);
	}
}

BOOL	ASIC_GetUnLockState(void)
{
	return ((ASIC_Data.Flags & ASIC_ENABLED)==ASIC_ENABLED);
}


/* when an out to 0x0bc is done, call this code
 this code enables or disables the ASIC depending on the un-locking/locking
 sequence */
void    ASIC_EnableDisable(int Data)
{
	switch (RecogniseSequenceState)
	{
			case    SEQUENCE_SYNCHRONISE_FIRST_BYTE:
			{
					/* we are waiting for the first byte of synchronisation */
					if (Data!=0)
							RecogniseSequenceState = SEQUENCE_SYNCHRONISE_SECOND_BYTE;
			}
			break;
			
			case    SEQUENCE_SYNCHRONISE_SECOND_BYTE:
			{
					/* at this point we already have a non-zero byte to start the synchronisation.

					 we are waiting for the second byte of synchronisation

					 this byte must be zero for synchronisation. If it is non-zero,
					 then it can still count as part of the synchronisation. */

					if (Data==0x00)
					{
							/* got zero. We are now waiting for the first byte of the sequence */
							RecogniseSequenceState = SEQUENCE_SYNCHRONISE_THIRD_BYTE;
					}
			}
			break;

            case SEQUENCE_SYNCHRONISE_THIRD_BYTE:
            {
                    /* we are waiting for the first data byte of the sequence. To get here
                     we must have had a non-zero byte followed by a zero byte */

                    /* have we got the first byte of the sequence? */
                    if (Data==0x0ff)
                    {
                            /* first byte of sequence, get ready to recognise the sequence. */
                            RecogniseSequenceState = SEQUENCE_RECOGNISE;
                            CurrentSequencePos = 1;
                    }
                    else
                    {
                            if (Data!=0)
                            {
                                    /* we got a non-zero byte, and it wasn't the first part of the sequence.
                                    / this could act as the first byte of synchronisation ready for a zero
                                    / to follow. */
                                    RecogniseSequenceState = SEQUENCE_SYNCHRONISE_SECOND_BYTE;
                            }
                    
                            /* if we got a zero, we are still synchronised. We are still waiting for
                            the first byte of sequence. */
                    }

            }
            break;

            case    SEQUENCE_RECOGNISE:
            {
                    /* we want to recognise the sequence. We already recognise the first byte. */

                    if (Data == 0x000)
                    {
                            RecogniseSequenceState = SEQUENCE_SYNCHRONISE_THIRD_BYTE;
                    }
                    else
                    {
                            if (Data==ASIC_EnableSequence[CurrentSequencePos])
                            {
                                    /* data byte the same as sequence */

                                    /* ready for next char in sequence */
                                    CurrentSequencePos++;

                                    if (CurrentSequencePos==ASIC_EnableSequenceLength)
                                    {

                                            /* needs this for KLAX (it unlocks by not sending last 0x0ee) */

                                            /* disable asic. If next byte is 0x0ee, then asic will be enabled */
                                            ASIC_Data.Flags &=~ASIC_ENABLED;	
											ASIC_Data.ASIC_RamMask = 0;

                                            CRTC_SetRenderFunction(RENDER_MODE_STANDARD);

                                            /* sequence is almost complete. If next byte sent is
                                             a 0x0ee then the asic will be enabled.  */
                                            RecogniseSequenceState = SEQUENCE_GET_LOCK_STATUS;
                                            break;                  
                                    }
                            }
                            else
                            {
                                    CurrentSequencePos = 0;
                                    RecogniseSequenceState = SEQUENCE_SYNCHRONISE_SECOND_BYTE;
		                    }
					}
            }
			break;

            case    SEQUENCE_GET_LOCK_STATUS:
            {
                    /* the sequence has been correct up to this point, therefore
                     we want to lock or un-lock the ASIC */

					if (Data==0x0ee)
                    {
                            /* unlock asic */

						ASIC_Data.Flags |= ASIC_ENABLED;	

						CRTC_SetRenderFunction(RENDER_MODE_ASIC_FEATURES);

                    }

                    if (Data!=0)
                    {
                            RecogniseSequenceState = SEQUENCE_SYNCHRONISE_SECOND_BYTE;
                    }
                    else
                    {
                            RecogniseSequenceState = SEQUENCE_SYNCHRONISE_FIRST_BYTE;
                    }
	        }
			break;
	}
}

unsigned char   *ASIC_GetCartPage(int Page)
{
        return CartridgePages[Page & 0x01f];
}

                
/* initialise ASIC emulation */
BOOL    ASIC_Initialise(void)
{
		ASIC_Data.ASIC_Ram = NULL;

		/* allocate ASIC Ram */
        ASIC_Data.ASIC_Ram = (unsigned char *)malloc(16384);

        if (ASIC_Data.ASIC_Ram==NULL)
                return FALSE;

		memset(ASIC_Data.ASIC_Ram, ASIC_UNUSED_RAM_DATA, 16384);

		ASIC_Data.ASIC_Ram_Adjusted = ASIC_Data.ASIC_Ram-(unsigned long)0x04000;

		/* Initialise cartridge pages */
        ASIC_InitCart();

        /* initialise a table of colours and grey-scales. Given a ASIC
        colour, this will give the new colour to pass to the render part
        to give the appearance of a colour or grey-scale/paper-white display */
        ASIC_InitialiseMonitorColourModes();

		/* initial analogue inputs */
		ASIC_Data.AnalogueInputs[0] = 0x03f;
		ASIC_Data.AnalogueInputs[1] = 0x03f;
		ASIC_Data.AnalogueInputs[2] = 0x03f;
		ASIC_Data.AnalogueInputs[3] = 0x03f;
		ASIC_Data.AnalogueInputs[4] = 0x03f;
		ASIC_Data.AnalogueInputs[5] = 0x000;
		ASIC_Data.AnalogueInputs[6] = 0x03f;
		ASIC_Data.AnalogueInputs[7] = 0x000;

        return TRUE;
}

void	ASIC_SetAnalogueInput(int InputID, unsigned char Data)
{
	ASIC_Data.AnalogueInputs[InputID] = Data;
}

unsigned char ASIC_GetAnalogueInput(int InputID)
{
	return ASIC_Data.AnalogueInputs[InputID];
}

void	ASIC_WriteRamFull(int Addr, int Data)
{
	ASIC_Data.ASIC_Ram[Addr & 0x03fff] = Data;
	ASIC_WriteRam(Addr,Data);
}

void    ASIC_Finish(void)
{
        if (ASIC_Data.ASIC_Ram!=NULL)
        {
                free(ASIC_Data.ASIC_Ram);
        }

        ASIC_Data.ASIC_Ram = NULL;

        Cartridge_Remove();
}

void    ASIC_Reset(void)
{
        int     i;

        ASIC_Data.Flags |= (ASIC_ENABLED);
		
        /* disable all sprites */
        for (i=0; i<16; i++)
        {
                ASIC_WriteRamFull(0x06000 + (i<<3) + 4,0);
        }

        ASIC_Data.SpriteEnableMask = 0;
		ASIC_ColMaskValid = 0;

        /* no scan-line interrupt */
        ASIC_Data.ASIC_RasterInterruptLine = 0;
       
        /* no split */
        ASIC_Data.ASIC_RasterSplitLine = 0;
#ifndef NO_DMA_STAGGER
        memset(&ASIC_DMA_Stagger, 0, sizeof(ASIC_DMA_Stagger));
        ASIC_DMA_IntPending = 0;
#endif

        /* no automatic clearing of DMA ints */
		/* bits 7-1 are undefined at reset */
		/* bit 0 set to 1 at reset */
        ASIC_Data.ASIC_InterruptVector |= 1;

        /* set soft scroll register */
        ASIC_Data.ASIC_SoftScroll = 0;

        /* DCSR */
        ASIC_WriteRamFull(0x06c0f,0);

        /* reset analogue input channels */
        for (i=0; i<8; i++)
        {
            ASIC_WriteRamFull(0x06808+i,0x0ff);
        }


        /* disable asic - requires unlocking sequence to use features */
        ASIC_Data.Flags &= ~(ASIC_ENABLED);
		
		ASIC_Data.ASIC_RamMask = 0;
        /* disable access to asic ram */
        CPC_EnableASICRamWrites(FALSE);

        CRTC_SetRenderFunction(RENDER_MODE_STANDARD);

        /* reset unlock sequence state-machine */
        RecogniseSequenceState = SEQUENCE_SYNCHRONISE_FIRST_BYTE;
        
        ASIC_Data.InternalDCSR = 0;

        ASICCRTC_SetSoftScroll(0); ASIC_RESET_REST();

/* CHECK! */
/*		ASIC_SetSecondaryRomMapping(0x0a0); */

}


/* initialise cartridge pointers */
void    ASIC_InitCart(void)
{
        int     i;

        for (i=0; i<32; i++)
        {
                CartridgePages[i] = NULL;
		  		CartridgeBlocks[i] = NULL;
		}	
		NumCartridgeBlocks = 0;
}

/* check if cartridge file is valid, return TRUE if it is, else
false */
BOOL    Cartridge_ValidateCartridge(const unsigned char *pData, int FileSize)
{
        RIFF_CHUNK *pHeader = (RIFF_CHUNK *)pData;
        unsigned char *pChunkData;

        /* check header of file has 'RIFF' */
        if (pHeader->ChunkName == RIFF_FOURCC_CODE('R','I','F','F'))
        {
                /* file is a RIFF */

                int FileLength;

                /* get size of file from header chunk */
                FileLength = Riff_GetChunkLength(pHeader); 
                
                if (FileLength==(int)(FileSize-sizeof(RIFF_CHUNK)))
                {
                        /* size ok */

						if (Riff_CheckChunkSizesAreValid((unsigned char *)pHeader, FileSize))
						{


							/* get pointer to chunk data */
							pChunkData = Riff_GetChunkDataPtr(pHeader);

							/* is RIFF of type 'AMS!'? */
							if ((pChunkData[0] == 'A') &&
									(pChunkData[1] == 'M') &&
									(pChunkData[2] == 'S') &&
									(pChunkData[3] == '!'))
							{
									/* RIFF is a AMS! */

									/* check each cart block is of the correct size */

									int i;
                                
									for (i=0; i<32; i++)
									{
											RIFF_CHUNK      *pChunk;
											unsigned long CartBlockChunkName;
											int                     ChunkSize;

											/* create chunk name */
											CartBlockChunkName = RIFF_FOURCC_CODE('c','b',((i/10)+'0'),((i % 10)+'0'));

											/* find chunk */
											pChunk = Riff_FindNamedSubChunk(pHeader, CartBlockChunkName);

											if (pChunk!=NULL)
											{
													/* get chunk size */
													ChunkSize = Riff_GetChunkLength(pChunk);
                                        
													/* block size should be 16384 */
													if (ChunkSize!=16384)
															break;
											}
									}

									/* if i is 32, then all blocks are correct size */
									if (i==32)
											return TRUE;
							}
					}
				}
        }

        return FALSE;
}

/* calc size of cart in blocks */
int             Cartridge_CalcCartSizeInBlocks(int NoOfBlocks)
{
        int i;
        int Temp = NoOfBlocks;
        int BitCount = 32;

        /* get highest bit in number */

        if (Temp==0)
                return 0;

        for (i=32; i>0; i++)
        {
                /* check highest bit */
                if ((Temp & 0x080000000)!=0)
                {
                        /* if it is set we have found the highest bit in the number */
                        break;
                }

                BitCount--;

                /* shift it up */
                Temp = Temp<<1;
        }

        /* calculate no of blocks so that size is a power of two */
        NoOfBlocks = 0x0ffffffff & (~(0x0ffffffff<<BitCount));

        return NoOfBlocks+1;
}


int Cartridge_AttemptInsert(unsigned char *pCartridgeData, unsigned long CartridgeLength)
{
	int Status;

	Status = Cartridge_Insert(pCartridgeData, CartridgeLength);
	if (Status==ARNOLD_STATUS_OK)
	{
		/* if cartridge was inserted ok, then auto-start it */
		Cartridge_Autostart();
	}

	return Status;
}

int		Cartridge_Insert(const unsigned char *pCartridgeData, const unsigned long CartridgeDataLength)
{
    unsigned long CartridgeLength;
    const unsigned char *pCartridge;
  
	pCartridge = pCartridgeData;
	CartridgeLength = CartridgeDataLength;

    if (pCartridge!=NULL)
    {
        /* check cartridge is valid */
        if (Cartridge_ValidateCartridge(pCartridge, CartridgeLength))
        {
            /* cartridge is valid */
			int HighestBlockIndex = 0;
            int CartSizeInBlocks = 0;

            /* get cartridge data blocks */
            RIFF_CHUNK *pHeader = (RIFF_CHUNK *)pCartridge;
            int i;

			NumCartridgeBlocks = 0;

            /* remove old one if it is present */   
            Cartridge_Remove();

            for (i=0; i<32; i++)
            {
                unsigned long CartBlockChunkName = RIFF_FOURCC_CODE('c','b',((i/10)+'0'),((i % 10)+'0'));
                RIFF_CHUNK *pChunk;

                /* find cart block chunk */
                pChunk = Riff_FindNamedSubChunk(pHeader, CartBlockChunkName);

                if (pChunk!=NULL)
                {
                    /* found cart block chunk */
                    unsigned char *pChunkData = Riff_GetChunkDataPtr(pChunk);
					unsigned long ChunkLength = Riff_GetChunkLength(pChunk);
					unsigned long CopyLength;

					CartridgeBlocks[NumCartridgeBlocks] = malloc(16384);

					CopyLength = 16384;
					if (ChunkLength<CopyLength)
						CopyLength = ChunkLength;

					if (CartridgeBlocks[NumCartridgeBlocks]!=NULL)
					{
						memcpy(CartridgeBlocks[NumCartridgeBlocks],pChunkData,CopyLength); 
					}

                    CartridgePages[i] = CartridgeBlocks[NumCartridgeBlocks];

					NumCartridgeBlocks++;

                    HighestBlockIndex  = i;
	            }
            }

            /* the following code works out the size of the cart,
            and then fills in the NULL pointers with other pointers
            to repeat the data */

            CartSizeInBlocks = Cartridge_CalcCartSizeInBlocks(HighestBlockIndex);

            /* convert highest block index, into highest block index
            that is a power of 2 */
            
            /* fill in missing cart pages */
            for (i=0; i<32; i++)
            {
                if (CartridgePages[i] == NULL)
                {
                    CartridgePages[i] = CARTRIDGE_MISSING(i, CartSizeInBlocks);
                }
            }

            return ARNOLD_STATUS_OK;    
        }
    }

    return ARNOLD_STATUS_INVALID;
}

void Cartridge_Autostart()
{
    /* are we in CPC+ mode? */
    if (CPC_GetHardware()!=CPC_HW_CPCPLUS)
    {
		/* set CPC+ hardware */
		CPC_SetHardware(CPC_HW_CPCPLUS); 
    }
	
    /* already in CPC+ mode, just reset */
    CPC_Reset();
}


void    Cartridge_Remove(void)
{
	int i;

	for (i=0; i<32; i++)
	{
		if (CartridgeBlocks[i]!=NULL)
		{
			/* free block */
			free(CartridgeBlocks[i]);
			CartridgeBlocks[i] = NULL;

		}
	}

	for (i=0; i<32; i++)
	{
		CartridgePages[i] = NULL;
	}
}


INLINE static void    ASIC_SetMemPointers(unsigned char **pReadRamPtr, unsigned char **pWriteRamPtr)
{
	unsigned long Mask = ASIC_Data.ASIC_RamMask;
	unsigned char *pPtr;
	
	pPtr = (unsigned char *)(((unsigned long)ASIC_Data.ASIC_Ram_Adjusted & Mask) | ((unsigned long)pReadRamPtr[2] & (~Mask)));

	pReadRamPtr[2] = pWriteRamPtr[2] = pReadRamPtr[3] = pWriteRamPtr[3] = pPtr;	
}

void    ASIC_GateArray_RethinkMemory(unsigned char **pReadRamPtr, unsigned char **pWriteRamPtr)
{
    ASIC_SetMemPointers(pReadRamPtr, pWriteRamPtr);
}

/* initialise expansion rom table */
void	ASIC_RefreshExpansionROMTable(unsigned char **pExpansionROMTable)
{
	int i;
	unsigned char *pExpansionROM;

	/* setup cartridge selections */
	for (i=128; i<256; i++)
	{
		pExpansionROM = (unsigned char *)((unsigned long)ASIC_GetCartPage(i & 0x01f) - (unsigned long)0x0c000);
		pExpansionROMTable[i] = pExpansionROM;
	}


	/* basic */
	pExpansionROM = (unsigned char *)((unsigned long)ASIC_GetCartPage(1) - (unsigned long)0x0c000);

	for (i=0; i<128; i++)
	{
		pExpansionROMTable[i] = pExpansionROM;
	}

	/* amsdos */
	pExpansionROM = (unsigned char *)((unsigned long)ASIC_GetCartPage(3) - (unsigned long)0x0c000);
	pExpansionROMTable[7] = pExpansionROM;
}

int	ASIC_GetSecondaryRomMapping(void)
{
	return ASIC_Data.SecondaryRomMapping;
}

void     ASIC_SetSecondaryRomMapping(unsigned char Data)
{
        unsigned char ASIC_State;

		/* store it for snapshot */
		ASIC_Data.SecondaryRomMapping = Data;
        ASIC_State = (unsigned char)(((Data>>3) & 3));

        if (ASIC_State==0x03)
        {
                /* ASIC Ram enabled, lower rom 0x0000-0x03fff */
                LowerRomIndex = 0;
				ASIC_Data.ASIC_RamMask = (unsigned long)(~0);
                CPC_EnableASICRamWrites(TRUE);

        }
        else
        {
                /* 0, 1 or 2 */
                LowerRomIndex = ASIC_State;
				ASIC_Data.ASIC_RamMask = 0;
                CPC_EnableASICRamWrites(FALSE);

        }

        pLowerRom = (char *)ASIC_GetCartPage(Data & 0x07);

		/* initialise pointers for memory "re-think" */
		pLowerRom = (char *)((unsigned long)pLowerRom - (unsigned long)(LowerRomIndex<<14));

		LowerRomIndex = LowerRomIndex<<1;

		GateArray_RethinkMemory();
}


/* update asic ram with chosen Gate Array colour */
void	ASIC_GateArray_UpdatePaletteRam(unsigned char PenIndex, unsigned char Colour)
{								  
    /* write ASIC RGB version of CPC hardware colour
    to ASIC colour registers */
    ((unsigned short *)(ASIC_Data.ASIC_Ram + 0x02400 + (PenIndex<<1)))[0] = CPCToASICColours[Colour];
}

/* check if secondary rom mapping was chosen, and if so execute it */
BOOL	ASIC_GateArray_CheckForSecondaryRomMapping(unsigned char Function)
{
	if (ASIC_Data.Flags & ASIC_ENABLED)	
	{
		if ((Function & 0x0e0)==0x0a0)
        {
           /* function 101xxxxx */
           ASIC_SetSecondaryRomMapping(Function);
           return TRUE;
        }
	}

	return FALSE;
}


unsigned char *ASIC_GetRamPtr(void)
{
        return ASIC_Data.ASIC_Ram;
}


unsigned char   ASIC_GetRed(int ColourIndex)
{
        return (unsigned char)((ASIC_Data.ASIC_Ram[0x02400 + (ColourIndex<<1)] & 0x0f0)>>4);
}

unsigned char ASIC_GetGreen(int ColourIndex)
{
        return (unsigned char)((ASIC_Data.ASIC_Ram[0x02400 + (ColourIndex<<1)+1] & 0x0f));
}


unsigned char ASIC_GetBlue(int ColourIndex)
{
        return (unsigned char)((ASIC_Data.ASIC_Ram[0x02400 + (ColourIndex<<1)] & 0x0f));
}

unsigned char ASIC_GetSpritePixel(int SpriteIndex, int X, int Y)
{
        unsigned char *pSpriteData = &ASIC_Data.ASIC_Ram[(SpriteIndex<<8)];

        return (unsigned char)(pSpriteData[(Y<<4) + X] & 0x0f);
}

static BOOL ASIC_IsSpriteOnLine(ASIC_SPRITE_RENDER_INFO *pRenderInfo, unsigned long Line)
{
	unsigned long DeltaLines;

	/* calculate delta lines */
	/* sprite coordinate range is &000-&1ff */
	DeltaLines = (Line - pRenderInfo->y) & 0x01ff;
		
	return (DeltaLines<pRenderInfo->HeightInLines);
}

#if !defined(SPR_PAD) && !defined(NO_SPRPAD)
#define SPR_PAD 72	/* best of 0/32/72/120/160 in an A1200 scan, 040 -O2 build (20 Oct 2026) */
#endif
#if defined(SPR_PAD) && SPR_PAD > 0 && !defined(NO_SPRPAD)
/* Emu68 layout (20 Oct 2026): SPR_PAD bytes of padding in the code here shift
 * everything after it. The A1200 timing moves with the code layout by up to
 * ~0.9 ms a frame; see Docs/agent_notes/sprites.md. NO_SPRPAD: no padding. */
#define SPR_STR2(x) #x
#define SPR_STR(x) SPR_STR2(x)
void ASIC_LayoutPad(void) { __asm__ volatile (".space " SPR_STR(SPR_PAD) ", 0x4e"); }
#endif
#ifndef NO_SPREVEN
/* Sprites on Emu68 (20 Oct 2026): at PIXEL_STEP 2 (the Amiga's lores output)
 * Render_Paletted_PutDataWordPLUS reads only the even pixels and even mask
 * bits, so only those are merged here. Each even bit gets the same pixel as in
 * the full loop (first opaque sprite in priority order); odd bits come back
 * as 1 (= no sprite), which nothing reads at PIXEL_STEP 2. Loop over the
 * line's sprites by shifting the mask, row-empty test with 4 long reads.
 * NO_SPREVEN: the full 16-pixel loop. */
extern int PIXEL_STEP;
#ifndef SPREVEN_STEP
#define SPREVEN_STEP 2	/* layout test: -DSPREVEN_STEP=99 keeps the code but never calls it */
#endif
static unsigned long ASIC_MergeEven(int Line, int HCount, int *pPixels)
{
	unsigned long GM = 0;
	unsigned long OnLine = ASIC_Data.SpriteEnableMaskOnLine & 0x0ffff;
	const ASIC_SPRITE_RENDER_INFO *ri = &ASIC_Data.SpriteInfo[0];
	const unsigned char *spr = ASIC_Data.ASIC_Ram;

#ifndef NO_SPRCOL
	/* only the sprites covering this column (BuildColMask ran: the caller
	 * checked ASIC_ColMask first); lowest index = highest priority first */
	unsigned long Cov = ASIC_ColSprites[HCount & 0x03f];
	(void)OnLine;
	while (Cov != 0)
	{
		const unsigned char *r;
		unsigned long base;
		int sh, j, i;
		i = 31 - __builtin_clz((unsigned int)(Cov & (0UL - Cov)));
		Cov &= Cov - 1;
		ri = &ASIC_Data.SpriteInfo[i];
		spr = ASIC_Data.ASIC_Ram + (i << 8);
#else
	for (; OnLine != 0; OnLine >>= 1, ri++, spr += 256)
	{
		const unsigned char *r;
		unsigned long base;
		int sh, j;
		if ((OnLine & 1) == 0)
			continue;
		if (((unsigned long)(HCount - ri->MinColumn) & 0x03f) >= ri->WidthInColumns)
			continue;
#endif
		r = spr + (((((unsigned long)Line - ri->y) & 0x01ff) >> ri->YMagShift) << 4);
		{
			const unsigned int *l = (const unsigned int *)r;
			if (((l[0] | l[1] | l[2] | l[3]) & 0x0f0f0f0fU) == 0)
				continue;
		}
		sh = ri->XMagShift;
		/* sprite pixel (before magnification) under screen pixel j is
		 * ((base + j) & 0x3ff) >> sh when that is below 16 (the full loop's
		 * DeltaColumns==0 / XStart cases fold into the wrap) */
		base = ((unsigned long)(HCount << 4) - ri->x) & 0x3ff;
		for (j = 0; j < 16; j += 2)
		{
			unsigned long idx = ((base + j) & 0x3ff) >> sh;
			if (idx < 16)
			{
				int Colour = r[idx] & 0x0f;
				if (Colour != 0 && (GM & (1UL << j)) == 0)
				{
					pPixels[j] = Colour + 16;
					GM |= 1UL << j;
				}
			}
		}
		if (GM == 0x5555)
			break;
	}
	return GM ^ 0x0ffff;
}
#endif

#ifndef NO_SPRINL
/* Sonic 50 fps (perf50, 20 Oct 2026): a sprite cell drawn inline by
 * CRTC_RunCells at PIXEL_STEP 2. The caller has already written the cell's 8
 * lores bytes from the pixel cache (= Render_Paletted_PutDataWordPLUS's
 * pixels where no sprite is); this overwrites the bytes under the first opaque
 * sprite pixel, in priority order, with that pen's palette index, as the
 * PutDataWordPLUS mask path does. Same tests as
 * ASIC_BuildDisplayReturnMaskWithPixels first. One call instead of three and
 * no round trip through the CRTC globals. NO_SPRINL: the original path. */
void ASIC_SpriteCellEven(int Line, int HCount, unsigned char *pCell, const signed int *pRemap)
{
	unsigned long GM = 0, Cov;
	int c = HCount & 0x03f;

	if ((ASIC_Data.SpriteEnableMask & ASIC_Data.SpriteEnableMaskOnLine) == 0)
		return;
	if (!ASIC_ColMaskValid) ASIC_BuildColMask();
	if ((ASIC_ColMask[c >> 5] & (1UL << (c & 31))) == 0)
		return;
	Cov = ASIC_ColSprites[c];
	while (Cov != 0)
	{
		const ASIC_SPRITE_RENDER_INFO *ri;
		const unsigned char *r;
		unsigned long base;
		int sh, j, i;
		i = 31 - __builtin_clz((unsigned int)(Cov & (0UL - Cov)));
		Cov &= Cov - 1;
		ri = &ASIC_Data.SpriteInfo[i];
		r = ASIC_Data.ASIC_Ram + (i << 8) + (((((unsigned long)Line - ri->y) & 0x01ff) >> ri->YMagShift) << 4);
		{
			const unsigned int *l = (const unsigned int *)r;
			if (((l[0] | l[1] | l[2] | l[3]) & 0x0f0f0f0fU) == 0)
				continue;
		}
		sh = ri->XMagShift;
		base = ((unsigned long)(HCount << 4) - ri->x) & 0x3ff;
		for (j = 0; j < 16; j += 2)
		{
			unsigned long idx = ((base + j) & 0x3ff) >> sh;
			if (idx < 16)
			{
				int Colour = r[idx] & 0x0f;
				if (Colour != 0 && (GM & (1UL << j)) == 0)
				{
					pCell[j >> 1] = (unsigned char)pRemap[Colour + 16];
					GM |= 1UL << j;
				}
			}
		}
		if (GM == 0x5555)
			break;
	}
}
#endif

#ifdef SPREVEN_CHECK
static int chk_t[16], chk_on, chk_n; static unsigned long chk_m1;
static unsigned long chk(int Line, int HCount, int *pPixels, unsigned long m2)
{
	int k;
	if (chk_on) { chk_on = 0;
	for (k = 0; k < 16; k += 2)
		if (((chk_m1 ^ m2) & (1UL << k)) || (!(m2 & (1UL << k)) && chk_t[k] != pPixels[k]))
		{ if (chk_n++ < 20) printf("SPREVEN line %d hc %d k %d m1 %04lx m2 %04lx t %d p %d onl %lx\n", Line, HCount, k, chk_m1, m2, chk_t[k], pPixels[k], (unsigned long)ASIC_Data.SpriteEnableMaskOnLine); break; } }
	return m2;
}
#endif
unsigned long ASIC_BuildDisplayReturnMaskWithPixels(int Line, int HCount, /*int MonitorHorizontalCount,*/ /*int ActualY,*/ int *pPixels)
{
	/* based on line we can find which HW sprites are here */

	unsigned long GraphicsMask = 0;

	if ((ASIC_Data.SpriteEnableMask & ASIC_Data.SpriteEnableMaskOnLine)!=0)
	{
		/* Amiga port: no sprite covers this column: same result as the loop */
#ifndef NO_C
		if (!ASIC_ColMaskValid) ASIC_BuildColMask();
		{
			int c = HCount & 0x03f;
			if ((ASIC_ColMask[c >> 5] & (1UL << (c & 31))) == 0)
				return 0x0ffff;
		}
#endif
#ifndef NO_SPREVEN
#ifndef SPREVEN_CHECK
		if (PIXEL_STEP == SPREVEN_STEP)
			return ASIC_MergeEven(Line, HCount, pPixels);
#else
		if (PIXEL_STEP == 2)
		{
			int k;
			for (k = 0; k < 16; k++) chk_t[k] = pPixels[k];
			chk_m1 = ASIC_MergeEven(Line, HCount, chk_t); chk_on = 1;
		}
#endif
#endif
	}

	if ((ASIC_Data.SpriteEnableMask & ASIC_Data.SpriteEnableMaskOnLine)!=0)
	{
		int     i;
		ASIC_SPRITE_RENDER_INFO *pRenderInfo = &ASIC_Data.SpriteInfo[0];

		/* do each sprite in turn (from highest to lowest priority) */
		for (i=0; i<16; i++)
		{
			/* is sprite active on this line? */
			if (ASIC_Data.SpriteEnableMaskOnLine & (1<<i))
			{
				/* sprite is active on this line */
				unsigned long DeltaColumns;

				/* calculate delta columns */
				/* sprite coordinate range is &000-&3ff, and this corresponds to hcount of &00-&3f */
				DeltaColumns = (HCount - pRenderInfo->MinColumn) & 0x03f;
					
				/* if column delta is within width in columns; this sprite is visible
				at this hcount */
				if (DeltaColumns<pRenderInfo->WidthInColumns)
				{
					unsigned char   *pSpriteGraphics;
					int                     SpriteX,SpriteY;
					int                     j, SprY;
					int                     XStart;

		            pSpriteGraphics = ASIC_Data.ASIC_Ram + (i<<8);
  
                    SpriteY = (Line - pRenderInfo->y) & 0x01ff;

                    if (DeltaColumns==0)
                    {
						XStart = pRenderInfo->x & 0x0f;
						SpriteX = 0;
                    }
                    else
                    {
						SpriteX = ((HCount<<4) - pRenderInfo->x) & 0x03ff;
						XStart = 0;
                    }

                    SprY = SpriteY>>ASIC_Data.SpriteInfo[i].YMagShift;

#ifndef NO_SPRROW
					/* Sonic speed (20 Oct 2026): a fully transparent sprite row
					 * (16 pixels of pen 0, only the low nibble counts) draws
					 * nothing; and the pixel loop stops at the sprite's right
					 * edge (SprX only grows with j). Same result.
					 * NO_SPRROW: the original loop only. */
					{
						const unsigned char *r = pSpriteGraphics + (SprY << 4);
						if (((r[0]|r[1]|r[2]|r[3]|r[4]|r[5]|r[6]|r[7]|r[8]|r[9]|r[10]|r[11]|r[12]|r[13]|r[14]|r[15]) & 0x0f) == 0)
						{
							pRenderInfo++;
							continue;
						}
						{
							const int sh = ASIC_Data.SpriteInfo[i].XMagShift;
							int sx = SpriteX;
							for (j = XStart; j < 16 && (sx >> sh) < 16; j++, sx++)
							{
								int Colour = r[sx >> sh] & 0x0f;
								if (Colour != 0 && (GraphicsMask & (1 << j)) == 0)
								{
									pPixels[j] = Colour + 16;
									GraphicsMask |= (1 << j);
								}
							}
							if (GraphicsMask == 0x00000ffff)
								break;
							pRenderInfo++;
							continue;
						}
					}
#endif
                    /* rendering 16 pixels in one go = 1 CRTC char width */
                    for (j=XStart; j<16; j++)
                    {
                        /* if no pixel rendered here */
                        if ((GraphicsMask & (1<<j))==0)
                        {
							unsigned short    SprX;


							SprX = (unsigned short)((SpriteX+(j-XStart))>>ASIC_Data.SpriteInfo[i].XMagShift);

                            if (SprX<16)
                            {
                                    int     Colour;

                                    Colour = (pSpriteGraphics[(SprY<<4) | SprX] & 0x0f);
                            
                                    if (Colour!=0)
                                    {
                                        
                                            pPixels[j] = Colour+16;
                                            /* mark this pixel as used */
                                            GraphicsMask |= (1<<j);
                                    }
                            }
                        }
	                }

                    /* if all are used, quit */
                    if (GraphicsMask == 0x00000ffff)
                            break;
				}
            }
			pRenderInfo++;
		}
	}
#ifdef SPREVEN_CHECK
    return chk(Line, HCount, pPixels, GraphicsMask ^ 0x0ffff);
#endif
    return (GraphicsMask ^ 0x0ffff);
}


BOOL    ASIC_RasterSplitLineMatch(int CRTC_LineCounter, int CRTC_RasterCounter)
{
        unsigned char SplitLine;

        if ((ASIC_Data.Flags & ASIC_ENABLED)==0)	
                return FALSE;

        SplitLine = (unsigned char)((((CRTC_LineCounter & 0x01f)<<3) | (CRTC_RasterCounter & 0x07)));

        if ((ASIC_Data.ASIC_RasterSplitLine==0) || (SplitLine==0))
                return FALSE;

        if (SplitLine == ASIC_Data.ASIC_RasterSplitLine)
        {
                return TRUE;
        }

        return FALSE;
}

                        

/* Amiga port (15 Oct 2026): the programmable raster interrupt (PRI) is raised
 * when HSYNC starts on the matching line, not when it ends as the CPC's own
 * 52-line interrupt is (as CPCEC does). Raising it ~R3 characters late made
 * Sonic GX's chain of PRI interrupts (each handler sets PRI to the next line)
 * miss its next line: its split screens and palette changes stopped. Writing
 * PRI equal to the current line while HSYNC is active raises it at once.
 * NO_PRI_FIX restores the old timing. */
#ifndef NO_PRI_FIX
static int ASIC_PRI_Matches(int CRTC_LineCounter, int CRTC_RasterCounter)
{
	return ASIC_Data.ASIC_RasterInterruptLine != 0 &&
		CRTC_LineCounter == ((ASIC_Data.ASIC_RasterInterruptLine >> 3) & 0x01f) &&
		CRTC_RasterCounter == (ASIC_Data.ASIC_RasterInterruptLine & 0x07);
}
static void     ASIC_TriggerInterrupt(void);
void    ASIC_HSyncStart(int CRTC_LineCounter, int CRTC_RasterCounter)
{
	if ((ASIC_Data.Flags & ASIC_ENABLED) == 0)
		return;
	if (ASIC_PRI_Matches(CRTC_LineCounter, CRTC_RasterCounter))
	{
#ifdef TRACE_HW
		{ extern void Trace_Hw(const char *, int, int); Trace_Hw("PRI fires (hsync start)", ASIC_Data.ASIC_RasterInterruptLine, 0); }
#endif
		ASIC_SetRasterInterrupt();
		ASIC_TriggerInterrupt();
	}
#ifndef NO_DMAPHASE
	if (ASIC_Data.InternalDCSR & 0x07)
	{
		ASIC_DMA_RunChannels(ASIC_Data.InternalDCSR & 0x07, DMAPHASE_DELAY);
		ASIC_TriggerInterrupt();
	}
#endif
}
#endif
void    ASIC_HSync(int CRTC_LineCounter, int CRTC_RasterCounter)
{
        /* if ASIC is not enabled, then functions not
         available */
        if ((ASIC_Data.Flags & ASIC_ENABLED)==0)	
                return;

#ifdef NO_PRI_FIX
        /* is raster interrupt line active? */
        if (ASIC_Data.ASIC_RasterInterruptLine!=0)
        {
                if ((CRTC_LineCounter == ((ASIC_Data.ASIC_RasterInterruptLine>>3) & 0x01f)) &&
                        (CRTC_RasterCounter == (ASIC_Data.ASIC_RasterInterruptLine & 0x07)))
                {
                        /* raster interrupt occured */
#ifdef TRACE_HW
                        { extern void Trace_Hw(const char *, int, int); Trace_Hw("PRI fires", ASIC_Data.ASIC_RasterInterruptLine, 0); }
#endif
                        ASIC_SetRasterInterrupt();
                }
        }
#endif

        /* do a dma cycle and maybe set a dma interrupt */
#ifdef NO_DMAPHASE
        ASIC_DoDMA();
#endif

        /* trigger int if any sources require an interrupt */
        ASIC_TriggerInterrupt();
}

static void     ASIC_UpdateRAMWithInternalDCSR(void)
{
        int i;
        unsigned char thisDCSR = (unsigned char)((ASIC_Data.InternalDCSR & 0x07f) | ASIC_Data.ASIC_DCSR2);
		unsigned char *pAddr = &ASIC_Data.ASIC_Ram[0x02c00];

        DCSR_FILL(i, pAddr, thisDCSR)
        {
			pAddr[i] = (unsigned char)thisDCSR;
        }
}


/* trigger a ASIC generated interrupt (raster or dma) */
static void     ASIC_TriggerInterrupt(void)
{
        /* any interrupting sources? */
        if (ASIC_Data.InternalDCSR & 0x0f0)
        {
                int Vector;

                /* calculate mode 2 interrupt vector based on interrupt that is enabled */
                Vector = ASIC_CalculateInterruptVector();

                /* set Z80 vector base for mode 2 */
                Z80_SetInterruptVector(Vector);

                /* trigger the interrupt */
                Z80_SetInterruptRequest();
        }
}

#ifndef NO_INTHOLD_FIX
/* Amiga port: after an acknowledge, keep requesting any interrupt still
 * pending (cpc.c Z80_AcknowledgeInterrupt). Only the request: the vector of
 * the interrupt being acknowledged is already on the bus, and the next one's
 * is worked out when it is acknowledged (NO_IVEC_FIX off). */
void    ASIC_ReassertInterrupt(void)
{
        if (ASIC_Data.InternalDCSR & 0x0f0)
        {
                Z80_SetInterruptRequest();
        }
}
#endif

/* calculate a interrupt vector to supply in IM2 or ignore in IM1 based on interrupts active. */
int     ASIC_CalculateInterruptVector(void)
{
        unsigned char      Vector = 0;

        /* lowest priority to highest priority */

        /* is DMA channel 0 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x040)
        {
                Vector = 0x04;	
        }

        /* is DMA channel 1 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x020)
        {
                Vector = 0x02;	
        }

        /* is DMA channel 2 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x010)
        {
                Vector = 0x00;	
        }

        /* is raster interrupt triggered */
        if (ASIC_Data.InternalDCSR & 0x080)
        {
                /* raster int line specified */
                Vector = 0x06;	
        }

        return ((ASIC_Data.ASIC_InterruptVector & 0x0f8) | Vector);
}

/* clear dma ints by a manual write to DCSR */
void    ASIC_ClearDMAInterruptsManual(int Data)
{
	ASIC_Data.InternalDCSR = (unsigned char)(ASIC_Data.InternalDCSR & ~(Data & (0x07<<4)));
}

static void ASIC_ClearDMAInterruptsAutomatic(void)
{
        /* is DMA channel 2 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x010)
        {
                /* clear interrupt */
                ASIC_Data.InternalDCSR = (unsigned char)(ASIC_Data.InternalDCSR & (~0x010));
                return;
        }

        /* is DMA channel 1 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x020)
        {
                /* clear interrupt */
                ASIC_Data.InternalDCSR = (unsigned char)(ASIC_Data.InternalDCSR & (~0x020));
                return;
        }
                

        /* is DMA channel 0 interrupt triggered? */
        if (ASIC_Data.InternalDCSR & 0x040)
        {
                /* clear interrupt */
                ASIC_Data.InternalDCSR = (unsigned char)(ASIC_Data.InternalDCSR & (~0x040));
                return;
        }
}

/* clear dma interrupts automatically when ints are done, only clears */
/* highest priority DMA int active, so other ints may be done too */
void    ASIC_ClearDMAInterrupts()
{
        /* clear dma interrupts in order of priority */
        ASIC_ClearDMAInterruptsAutomatic();

        /* update asic ram with DCSR value */
        ASIC_UpdateRAMWithInternalDCSR();
}

/* set raster interrupt */
void    ASIC_SetRasterInterrupt(void)
{
        ASIC_Data.ASIC_DCSR2 = 0x080;
        ASIC_Data.InternalDCSR|=0x080;
}

/* clear raster interrupt */
void    ASIC_ClearRasterInterrupt(void)
{
        ASIC_Data.InternalDCSR&=0x07f;    

		ASIC_TriggerInterrupt();
}

/* this function is called whenever the Z80 acknowledges a interrupt */
void    ASIC_AcknowledgeInterrupt()
{
        if ((ASIC_Data.InternalDCSR & 0x080)==0)
        {
                /* not a raster interrupt. Is it a DMA interrupt ? */

                ASIC_Data.ASIC_DCSR2 = 0x00;

                /* if vector supplied had bit 0 not set,
                then we automatically clear dma interrupts on a acknowledge */
                if ((ASIC_Data.ASIC_InterruptVector & 0x001)==0)
                {
                        /* clear the dma interrupt */
                        ASIC_ClearDMAInterrupts();
                }
        }
        else
        {
                /* clear raster int */
                ASIC_ClearRasterInterrupt();
        }

        /* write InternalDCSR to ram */
        ASIC_UpdateRAMWithInternalDCSR();

        ASIC_Data.ASIC_DCSR2 = 0x00;
}



/******************************************/
/* ASIC handling code */



static void ASIC_SetupSpriteRenderInfo(int SpriteIndex)
{
        /* write sprite info */

        unsigned char SpriteMag;
        ASIC_SPRITE_RENDER_INFO *pRenderInfo;
        
        pRenderInfo = &ASIC_Data.SpriteInfo[SpriteIndex];

        SpriteMag = ASIC_Data.Sprites[SpriteIndex].SpriteMag;

        /* is sprite renderable ? */
		/* is XMag!=0 and YMag!=0. For both to be not equal to zero, then they must be
		greater or equal to %0101! */

        if (SpriteMag>=5)		
        {

                /* sprite is renderable */
		        unsigned int    XMag,YMag;

				/* get X and Y mag */
		        XMag = (SpriteMag>>2) & 0x003;
				YMag = SpriteMag & 0x003;

                /* enable rendering of sprite */

                pRenderInfo->XMagShift = XMag-1;
                pRenderInfo->YMagShift = YMag-1;

                /* get sprite min coordinates */

                pRenderInfo->x = (unsigned short)(ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_W);
                pRenderInfo->y = (unsigned short)(ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_W);
                
                /* get sprite max coordinates */
//                pRenderInfo->SpriteMaxXPixel = (unsigned short)(/*pRenderInfo->SpriteMinXPixel +*/ (1<<(XMag-1+4)));
                pRenderInfo->HeightInLines = (1<<(YMag-1+4));	

				pRenderInfo->WidthInColumns = ((pRenderInfo->x & 0x0f) + 15 + (1<<(XMag-1+4)))>>4;
				pRenderInfo->MinColumn = (pRenderInfo->x>>4) & 0x03f;
				ASIC_ColMaskValid = 0;

                ASIC_Data.SpriteEnableMask |= (1<<SpriteIndex);
                
                /* active on this line? */
				if (ASIC_IsSpriteOnLine(pRenderInfo, CurrentLine))
                {
                        /* say it's active in the mask */
                        ASIC_Data.SpriteEnableMaskOnLine |= (1<<SpriteIndex);

                }
        }
        else
        {

                ASIC_Data.SpriteEnableMask &= ~(1<<SpriteIndex);
				ASIC_ColMaskValid = 0;

                /* active on this line */
//				if (ASIC_IsSpriteOnLine(pRenderInfo, CurrentLine))
                {
                        /* say it's active in the mask */
                        ASIC_Data.SpriteEnableMaskOnLine &= ~(1<<SpriteIndex);
                }

        }
}


unsigned char ASIC_GetDCSR(void)
{
	return (unsigned char)((ASIC_Data.InternalDCSR & 0x07f) | ASIC_Data.ASIC_DCSR2);
}


unsigned short ASIC_GetSpriteX(int SpriteIndex)
{
	return (unsigned short)ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_W;
}

unsigned short ASIC_GetSpriteY(int SpriteIndex)
{
	return (unsigned short)ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_W;

}

unsigned char ASIC_GetSpriteMagnification(int SpriteIndex)
{
	return ASIC_Data.Sprites[SpriteIndex].SpriteMag;
}


/* data will have already been poked into ram */
void    ASIC_WriteRam(int Addr,int Data)
{
#ifdef TRACE_HW
	{ extern void Trace_Hw(const char *, int, int); if ((Addr & 0x3fff) >= 0x2800) Trace_Hw("ASIC", Addr, Data); }
#endif
        if ((Addr & 0x0c000)!=0x04000)
                return;
       
		Addr = Addr & 0x03fff;

        if ((Addr & 0x0f000)==0x00000)	
        {
                /* write to sprite ram */

                /* remove upper nibble from sprite data */
                ASIC_Data.ASIC_Ram[Addr/* & 0x0fff*/] = (unsigned char)(Data & 0x0f);
#ifndef NO_SPRLINE
                /* perf50: a sprite of this line changed: compose the line again */
                if (ASIC_Data.SpriteEnableMaskOnLine & (1UL << (Addr >> 8)))
                        ASIC_LineBufOK = 0;
#endif
                return;
        }

        if ((Addr & 0x03f80)==0x02000)  
        {
                int SpriteIndex = (Addr & 0x078)>>3;
                
                switch (Addr & 0x07)
                {
                        case 0:
                        {
							if (ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_B.l == Data)
							{
								return;
							}
                                
							/* set X coordinate low byte */
                            ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_B.l = (unsigned char)Data;
                                
							/* mirror */
							ASIC_Data.ASIC_Ram[Addr+4] = Data; 
                        }
                        break;

                        case 1:
                        {
							/* if bit 0 = 1 and bit 1 = 1, then reading this byte will return 0x0ff */
							/* otherwise bit 7-2 are forced to zero */
							
							unsigned char LocalData = Data & 0x03;
							unsigned char PokeData;

							PokeData = LocalData;
							if (PokeData==3)
							{
								PokeData = 0x0ff;
							}

							/* change value in ram and mirror */
							ASIC_Data.ASIC_Ram[Addr] = (ASIC_Data.ASIC_Ram[Addr+4] = PokeData);

							/* move this ahead if possible to speed things up a bit */
							if (ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_B.h == LocalData)
							{
								return;
							}

							/* set X coordinate high byte */
							ASIC_Data.Sprites[SpriteIndex].SpriteX.SpriteX_B.h = LocalData;   
	
                        }
                        break;

                        case 2:
                        {
							if (ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_B.l == Data)
							{
								return;
							}

                            /* set Y coordinate low byte */
                            ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_B.l = (unsigned char)Data;
							
							/* mirror */
							ASIC_Data.ASIC_Ram[Addr+4] = Data; 
                        }
                        break;

                        case 3:
                        {

							/* if bit 0 = 1 then reading this byte will return 0x0ff */
							/* otherwise bit 7-1 are forced to zero */

							unsigned char LocalData = Data & 0x01;
							unsigned char PokeData;
                       
							PokeData = LocalData;
							if (PokeData!=0)
							{
								PokeData=0x0ff;
							}

							ASIC_Data.ASIC_Ram[Addr] = (ASIC_Data.ASIC_Ram[Addr+4] = PokeData);


							/* watch out if this is moved; if bit 0 is set, then 0x0ff must be poked into
							ASIC ram!*/
							if (ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_B.h == LocalData)
							{
								return;
							}

							/* set Y coordinate high byte */
							ASIC_Data.Sprites[SpriteIndex].SpriteY.SpriteY_B.h = (unsigned char)LocalData;   
 

                        }
						break;


						default:
                        {
							if (ASIC_Data.Sprites[SpriteIndex].SpriteMag==(Data & 0x0f))
							{
	                            /* offset 4, mirrors offset 0, 
		                        offset 3, mirrors offset 1.. */
			                    ASIC_Data.ASIC_Ram[Addr] = ASIC_Data.ASIC_Ram[Addr & 0x03ffb];
								return;
							}

                            /* store sprite magnification */
                            ASIC_Data.Sprites[SpriteIndex].SpriteMag = (unsigned char)(Data & 0x0f);

                            /* offset 4, mirrors offset 0, 
                            offset 3, mirrors offset 1.. */
                            ASIC_Data.ASIC_Ram[Addr] = ASIC_Data.ASIC_Ram[Addr & 0x03ffb];
                        }
                        break;
                
                
                }

                /* update sprite render information */
                ASIC_SetupSpriteRenderInfo(SpriteIndex);
        
                return;
        }

		if ((Addr & 0x0fff8) == 0x02800)
		{
			switch (Addr & 0x07)
			{
				case 0:
				{
#ifndef NO_PRI_CLEAR
					unsigned char OldPRI = (unsigned char)ASIC_Data.ASIC_RasterInterruptLine;
#endif
					ASIC_Data.ASIC_RasterInterruptLine = (unsigned char)Data;
#ifndef NO_PRI_FIX
					{
						extern int CRTC_InHSync(int *Line, int *Raster);
						int l, r;
						if (CRTC_InHSync(&l, &r) && ASIC_PRI_Matches(l, r))
						{
							ASIC_SetRasterInterrupt();
							ASIC_TriggerInterrupt();
						}
#ifndef NO_PRI_CLEAR
						/* Amiga port (9 Nov 2026, the I/O test cart, tools/iotest): a new
						 * non-zero PRI value clears a pending raster interrupt (the Gate
						 * Array's, marked as raster in Plus mode, or a PRI one), as CPCEC
						 * does (its source names Eerie Forest). NO_PRI_CLEAR: kept pending. */
						else if (Data != 0 && Data != OldPRI && (ASIC_Data.InternalDCSR & 0x080))
						{
							ASIC_Data.InternalDCSR &= 0x07f;
							if ((ASIC_Data.InternalDCSR & 0x0f0) == 0)
								Z80_ClearInterruptRequest();
						}
#endif
					}
#endif
					return;
				}

				case 1:
				{
					ASIC_Data.ASIC_RasterSplitLine = (unsigned char)Data;

					/* split line */
					ASICCRTC_ScreenSplit();
					return;
				}

		
				case 2:
				{
					ASIC_Data.ASIC_SecondaryScreenAddress.Addr_B.h = (unsigned char)Data;
					return;
				}

				case 3:
				{
					ASIC_Data.ASIC_SecondaryScreenAddress.Addr_B.l = (unsigned char)Data;
					return;
				}

				case 4:
				{
					ASIC_Data.ASIC_SoftScroll = (unsigned char)Data;

					Render_SetHorizontalPixelScroll(Data & 0x0f);
                
					ASICCRTC_SetSoftScroll(Data);
					return;
				}

				
				case 5:
				{
	                /* interrupt vector supplied by ASIC */
		            ASIC_Data.ASIC_InterruptVector = (unsigned char)Data;    
			        return;
				}

				default:
					return;

			}
		}
			
        /* analogue input channels */
        if ((Addr & 0x03ff8)==0x02808)  
        {
			ASIC_Data.ASIC_Ram[Addr] = ASIC_Data.AnalogueInputs[Addr & 0x07];
			return;
        }


        /* write colour palette */
        if ((Addr & 0x0ffc0)==0x02400)	
        {
                int             Index;

                Addr=Addr & 0x03ffe;
                Index= (Addr & 0x003f)>>1;

                /* Cliff's Test code checks for this */
                ASIC_Data.ASIC_Ram[Addr+1] &= 0x00f;
                        
                {
                        unsigned PackedRGBLookup;

//#ifdef CPC_LSB_FIRST
//						PackedRGBLookup = ((unsigned long *)(ASIC_Data.ASIC_Ram + Addr))[0];
//#else
						PackedRGBLookup = ASIC_Data.ASIC_Ram[Addr] | ((ASIC_Data.ASIC_Ram[Addr+1])<<8);
//#endif
//						PackedRGBLookup = PackedRGBLookup & 0x0fff;
				
						Render_SetColour(&ASIC_DisplayColours[PackedRGBLookup], Index);

                }
                return;
        }

		if ((Addr & 0x0fff0)==0x02c00)
        {
			if (Addr==0x02c0f)
			{
                /* writing 1 to DMA int bits */

                /* clear dma interrupts */
                ASIC_ClearDMAInterruptsManual(Data);

                if ((Data & 0x07)!=0x07)
                {
						/* writing 0's to DMA enable bits */

                        /* disable channel(s) */

                        ASIC_DMA_DisableChannels((unsigned char)Data);
                }

#ifndef NO_DMAPHASE
                /* asictime: a channel enabled within DMAPHASE_DELAY cycles of the
                 * HSYNC start still runs on this line (its INT at the usual cycle) */
                {
                        int hc = CRTC_HSyncCount(), New = Data & 0x07 & ~ASIC_Data.InternalDCSR;
                        if (New && hc >= 0 && hc < DMAPHASE_DELAY)
                        {
                                ASIC_Data.InternalDCSR |= New;   /* HandleChannel needs it set */
                                ASIC_DMA_RunChannels(New, DMAPHASE_DELAY - hc);
                        }
                }
#endif
                /* keep info about channels enabled and the channels interrupting */
#ifndef NO_IVEC_FIX
                /* Amiga port (18 Oct 2026): a DCSR write does not cancel a
                 * pending raster (Gate Array 52-line or PRI) interrupt, as in
                 * CPCEC; dropping bit 7 here made the next acknowledge look
                 * like a DMA one (see Z80_AcknowledgeInterrupt in cpc.c). */
                ASIC_Data.InternalDCSR = (unsigned char)((ASIC_Data.InternalDCSR & 0x0f0) | (Data & 0x07));
#else
                ASIC_Data.InternalDCSR = (unsigned char)((ASIC_Data.InternalDCSR & 0x070) | (Data & 0x07));
#endif
#ifndef NO_INTHOLD_FIX
                /* Amiga port (19 Oct 2026): the INT line follows the pending
                 * sources (see Z80_AcknowledgeInterrupt): clearing the last one
                 * drops the request. Copter 271 (IM1, no automatic clear) clears
                 * its DMA interrupt here and would otherwise take a phantom one. */
                if ((ASIC_Data.InternalDCSR & 0x0f0) == 0)
                {
                        Z80_ClearInterruptRequest();
                }
#endif

                ASIC_UpdateRAMWithInternalDCSR();


				return;
			}
			else
			{
				int ChannelIndex = (Addr & 0x0f)>>2; DMA_CHECK3(ChannelIndex)
        
                switch (Addr & 0x03)
                {
                        case 0:
                        {
                                ASIC_Data.DMA[ChannelIndex].Addr.Addr_B.l = (unsigned char)(Data & 0x0fe);
                        }
                        break;

                        case 1:
                        {
                                ASIC_Data.DMA[ChannelIndex].Addr.Addr_B.h = (unsigned char)Data;
                        }
                        break;

                        case 2:
                        {
                                ASIC_Data.DMA[ChannelIndex].Prescale = (unsigned char)Data;
                        }
                        break;
                }

                ASIC_UpdateRAMWithInternalDCSR();
        
	            return;
			}
		}

		/* write data for unused ram so that if a write and then a read is dopne the unused ram data byte will 
		be returned */
		ASIC_Data.ASIC_Ram[Addr] = ASIC_UNUSED_RAM_DATA;
}


/********************/
/* ASIC SOUND "DMA" */
/********************/

INLINE static Z80_WORD ASIC_DMA_GetOpcode(Z80_WORD Addr)
{
        return Z80_RD_BASE_WORD(Addr);
}

int ASIC_DMA_GetChannelPrescale(int ChannelIndex)
{
        /* get pre-scalar */
        return (ASIC_Data.DMA[ChannelIndex].Prescale);
}

int ASIC_DMA_GetChannelAddr(int ChannelIndex)
{
        return (ASIC_Data.DMA[ChannelIndex].Addr.Addr_W);
}

INLINE static void ASIC_DMA_WriteChannelAddr(int ChannelIndex, int Addr)
{
        ASIC_Data.DMA[ChannelIndex].Addr.Addr_W = (unsigned short)Addr;
}

#ifndef NO_DMA_STAGGER
/* Amiga port (19 Oct 2026): the ASIC runs the three DMA channels one after
 * another during HSYNC, about a microsecond each (CPCEC: one command fetch or
 * parse per microsecond, channel 0 first). Arnold ran them at the same
 * instant, so when channels 0 and 1 both reached an INT on the same line both
 * requests were already pending at the Z80's next instruction and DMA 1 won
 * on priority; on the real machine a halted Z80 takes DMA 0's interrupt
 * before DMA 1 raises its own. Sonic GX restarts all its DMA lists from the
 * DMA 0 handler; served second, and with the request dropped after DMA 1's
 * acknowledge (NO_INTHOLD_FIX, cpc.c), it ran a line late and pushed the
 * whole frame (DMA 2's split interrupt included) one line later for good:
 * the Green Hill split was written after its line had passed and the lower
 * screen showed the wrong band. Now a channel's INT is raised one
 * microsecond after each lower channel that ran a command on this line
 * (CRTC_DoCycles counts it down). NO_DMA_STAGGER: the old behaviour. */
void   ASIC_DMA_Tick(int Cycles)
{
        int i, Raised = 0;

        ASIC_DMA_IntPending = 0;
        for (i = 0; i < 3; i++)
        {
                if (ASIC_DMA_Stagger.Delay[i] > 0)
                {
                        ASIC_DMA_Stagger.Delay[i] -= Cycles;
                        if (ASIC_DMA_Stagger.Delay[i] <= 0)
                        {
                                ASIC_DMA_Stagger.Delay[i] = 0;
                                ASIC_Data.InternalDCSR |= 1<<(6-i);
                                Raised = 1;
                        }
                        else
                        {
                                ASIC_DMA_IntPending = 1;
                        }
                }
        }
        if (Raised)
        {
                ASIC_UpdateRAMWithInternalDCSR();
                ASIC_TriggerInterrupt();
        }
}
#endif

void    ASIC_DMA_ExecuteCommand(int ChannelIndex)
{
        Z80_WORD        Command;
        int CommandOpcode;
        int     Addr;
        ASIC_DMA_CHANNEL        *pChannel = &ASIC_Data.DMAChannel[ChannelIndex];
	
        Addr = ASIC_Data.DMA[ChannelIndex].Addr.Addr_W;
		
        Command = ASIC_DMA_GetOpcode((Z80_WORD)(Addr & 0x0fffe));
#ifdef TRACE_HW
	{ extern void Trace_Hw(const char *, int, int); Trace_Hw(ChannelIndex == 0 ? "DMA0 cmd" : ChannelIndex == 1 ? "DMA1 cmd" : "DMA2 cmd", Addr, Command >> 8); }
#endif
        
        CommandOpcode = (Command & 0x07000)>>12;

        Addr = Addr+2;

        if (CommandOpcode == 0)
        {
                /* LOAD R,D */

                int     Register;
                int     Data;

                int PreviousRegisterSelected;

                /* PSG register */
                Register = (Command>>8) & 0x0f;
                /* data to write */
                Data = (Command & 0x0ff);

                /* store current selected PSG address register */
                PreviousRegisterSelected = PSG_GetSelectedRegister();

                /* select new register */
                PSG_RegisterSelect(Register);

                /* write data */
#ifdef SOUNDQ_TRACE
                { extern int SoundQ_FromDMA; SoundQ_FromDMA = 1; PSG_WriteData(Data); SoundQ_FromDMA = 0; }
#else
                PSG_WriteData(Data);
#endif

                /* select previous register again - not to upset other code */
                PSG_RegisterSelect(PreviousRegisterSelected);
        }
        else
        {
                if (CommandOpcode & 0x01)
                {
                        /* PAUSE n */

                        /* pause of 0 is equivalent to a NOP */
                        int PauseCount = Command & 0x0fff;

                        if (DMA_PAUSES(PauseCount))
                        {
							pChannel->PauseCount = PauseCount-1;
                            pChannel->PrescaleCount = ASIC_Data.DMA[ChannelIndex].Prescale;
                            pChannel->PauseActive = TRUE;
                        }

                }

                if (CommandOpcode & 0x02)
                {
                        /* REPEAT n */

                        /* store repeat count */
                        pChannel->RepeatCount = Command & 0x0fff;

                        /* set next instruction as loop start */
                        pChannel->LoopStart = Addr & 0x0ffff;
                }

                if (CommandOpcode & 0x04)
                {
                        /* NOP, LOOP, INT, STOP */

                        if (Command & 0x0001)
                        {
                                /* LOOP */

                                /* if loop count is 0, this acts like a NOP */

                                /* check repeat count */
                                if (pChannel->RepeatCount!=0)
                                {
                                        /* decrement count */
                                        pChannel->RepeatCount--;
                                        
                                        /* reload channel addr from stored loop start */
                                        Addr = pChannel->LoopStart;
                                }

                        
                        }

                        if (Command & 0x0010)
                        {
                                /* INT */

                                /* set channel interrupt */
#ifndef NO_DMA_STAGGER
#ifndef NO_DMAPHASE
                                if (ASIC_DMA_Stagger.Done + ASIC_DMA_PhaseBase != 0)
                                {
                                        /* raised later (see ASIC_DMA_Tick) */
                                        ASIC_DMA_Stagger.Delay[ChannelIndex] = ASIC_DMA_Stagger.Done + ASIC_DMA_PhaseBase;
#else
                                if (ASIC_DMA_Stagger.Done != 0)
                                {
                                        /* raised later (see ASIC_DMA_Tick) */
                                        ASIC_DMA_Stagger.Delay[ChannelIndex] = ASIC_DMA_Stagger.Done;
#endif
                                        ASIC_DMA_IntPending = 1;
                                }
                                else
#endif
                                ASIC_Data.InternalDCSR|=1<<(6-ChannelIndex);
                        }

                        if (Command & 0x0020)
                        {
                                /* STOP */

                                /* stop channel */
                                ASIC_Data.InternalDCSR&=~(1<<ChannelIndex);
                        }
                }
        }

		ASIC_DMA_WriteChannelAddr(ChannelIndex, Addr);
#ifndef NO_DMA_STAGGER
		ASIC_DMA_Stagger.Done++;
#endif

/*        ASIC_Data.DMA[ChannelIndex].Addr.Addr_W=(unsigned short)Addr; */

        ASIC_UpdateRAMWithInternalDCSR();

}


void    ASIC_DMA_HandleChannel(int ChannelIndex)
{
        ASIC_DMA_CHANNEL        *pChannel = &ASIC_Data.DMAChannel[ChannelIndex];

        if (pChannel->PauseActive)
        {
                /* is prescale count = 0? i.e. count has finished? */
                if (pChannel->PrescaleCount==0)
                {
                        /* channel prescale count finished */

                        /* get new prescale */
                        pChannel->PrescaleCount = ASIC_Data.DMA[ChannelIndex].Prescale;

                        /* is there a pause active? */
                        if (pChannel->PauseCount == 0)
                        {
                                pChannel->PauseActive = FALSE;
                        }
                        else
                        {
                                pChannel->PauseCount--;
                        }
                }
                else
                {
                        /* update pre-scale count */
                        pChannel->PrescaleCount--;
                }
        }
	
        if (!(pChannel->PauseActive))
        {
                /* execute DMA command */
                ASIC_DMA_ExecuteCommand(ChannelIndex);
        }
}

#if 0
void    ASIC_DMA_EnableChannel(int ChannelIndex)
{
}
#endif

static void    ASIC_DMA_DisableChannel(int ChannelIndex)
{
        ASIC_DMA_CHANNEL        *pChannel = &ASIC_Data.DMAChannel[ChannelIndex];

        /* set pause and prescale to 0 */
        /* at the end of the next HSYNC, the first opcode in the list
        will be executed for this channel, and the prescalar will be re-loaded */
        pChannel->PrescaleCount = 0; 
        pChannel->PauseCount = 0;
        pChannel->PauseActive = FALSE;
        pChannel->RepeatCount = 0;
}



#if 0
void    ASIC_DMA_EnableChannels(unsigned char Data)
{
        if (Data & 0x01)
        {
                ASIC_DMA_EnableChannel(0);
        }

        if (Data & 0x02)
        {
                ASIC_DMA_EnableChannel(1);
        }

        if (Data & 0x04)
        {
                ASIC_DMA_EnableChannel(2);
        }
}
#endif

void    ASIC_DMA_DisableChannels(unsigned char Data)
{
        if ((Data & 0x01)==0)
        {
                ASIC_DMA_DisableChannel(0);
        }

        if ((Data & 0x02)==0)
        {
                ASIC_DMA_DisableChannel(1);
        }

        if ((Data & 0x04)==0)
        {
                ASIC_DMA_DisableChannel(2);
        }
}



void    ASIC_DoDMA()
{
	if ((ASIC_Data.InternalDCSR & (0x001|0x002|0x04))==0)
		return;
#ifndef NO_DMA_STAGGER
	ASIC_DMA_Stagger.Done = 0;
#endif

        if (ASIC_Data.InternalDCSR & 0x001)
        {
                /* channel 0 is enabled */
                ASIC_DMA_HandleChannel(0);
        }

        if (ASIC_Data.InternalDCSR & 0x002)
        {
                /* channel 1 is enabled */
                ASIC_DMA_HandleChannel(1);
        }

        if (ASIC_Data.InternalDCSR & 0x004)
        {
                /* channel 2 is enabled */
                ASIC_DMA_HandleChannel(2);
        }
}

/* return TRUE if raster ints are enabled, FALSE if not */
BOOL    ASIC_RasterIntEnabled()
{
        if (ASIC_Data.ASIC_RasterInterruptLine!=0)        
                return TRUE;
        else
                return FALSE;
}


BOOL    ASIC_SpritesActive()
{
        if (ASIC_Data.SpriteEnableMask!=0)
        {
                return TRUE;
        }
        else
        {
                return FALSE;
        }
}

void	ASIC_GenerateSpriteActiveMaskForLine(int Line)
{
        unsigned long SpriteActiveMask = 0;
        int i;
		unsigned long EnableTestMask = (1<<15);

        if ((ASIC_Data.Flags & ASIC_ENABLED)==0)	
                return;

        CurrentLine = Line;

		{
			ASIC_SPRITE_RENDER_INFO *pRenderInfo = &ASIC_Data.SpriteInfo[15];

			/* do each sprite in turn */
			for (i=15; i>=0; i--)
			{
				/* enabled ? */
				if (ASIC_Data.SpriteEnableMask & EnableTestMask)	
				{
					/* active on this line */
					if (ASIC_IsSpriteOnLine(pRenderInfo, CurrentLine))
					{
							/* say it's active in the mask */
							SpriteActiveMask |= EnableTestMask;
					}
				}
        
				pRenderInfo--;
				EnableTestMask = EnableTestMask>>1;
			}
		}

        /* return mask */
		ASIC_KEEPMASK(SpriteActiveMask)
        ASIC_Data.SpriteEnableMaskOnLine = SpriteActiveMask; ASIC_DROPMASK

/*		return SpriteActiveMask; */
}


#include "yiq.h"


void    ASIC_InitialiseMonitorColourModes()
{
        int i;

        for (i=0; i<4096; i++)
        {
                unsigned char Red, Green, Blue;
/*                unsigned long PackedRGB; */


                /* R,G,B that would be represented by this colour index */
                Red = (unsigned char)((i>>4) & 0x0f);
                Green = (unsigned char)((i>>8) & 0x0f);
                Blue = (unsigned char)((i) & 0x0f);


                /* generate a 8:8:8 packed RGB */
                /* store colour as is without conversion */
                ASIC_PackedRGBColour[i].u.element.Red = Red;
				ASIC_PackedRGBColour[i].u.element.Green = Green;
				ASIC_PackedRGBColour[i].u.element.Blue = Blue;


                {
                        RGB_CHAR        SourceRGB;
                        RGB_CHAR        GreyScaleRGB;

                        SourceRGB.R = (unsigned char)(Red<<4);
                        SourceRGB.G = (unsigned char)(Green<<4);
                        SourceRGB.B = (unsigned char)(Blue<<4);

                        /* generate grey scale for this colour */
                        BrightnessControl_GenerateGreyScaleFromColour(&SourceRGB, &GreyScaleRGB);
#if 0                        
                        /* store grey scale */
                        ASIC_PackedRGBGreyScale[i] = (((GreyScaleRGB.R & 0x0ff)<<16) |
                                                     ((GreyScaleRGB.G & 0x0ff)<<8) |
                                                     (GreyScaleRGB.B & 0x0ff));
#endif
					ASIC_PackedRGBGreyScale[i].u.element.Red = GreyScaleRGB.R;
					ASIC_PackedRGBGreyScale[i].u.element.Green = GreyScaleRGB.G;
					ASIC_PackedRGBGreyScale[i].u.element.Blue = GreyScaleRGB.B;

				}
        }
}


void    ASIC_SetMonitorColourMode(MONITOR_COLOUR_MODE MonitorMode)
{
        int i;

        switch (MonitorMode)
        {
                case MONITOR_MODE_COLOUR:
                {
                        /* int Brightness = CPC_GetMonitorBrightness(); */
					
                        for (i=0; i<4096; i++)
                        {
                                unsigned char Red, Green, Blue;
/*                                unsigned long PackedRGB; */
                                RGB_CHAR SourceRGB, DestRGB;


                /* R,G,B that would be represented by this colour index */
                Red = (unsigned char)((i>>4) & 0x0f);
                Green = (unsigned char)((i>>8) & 0x0f);
                Blue = (unsigned char)((i) & 0x0f);


                                /* R,G,B that would be represented by this colour index */

                                /* as 8:8:8 */
                                SourceRGB.R = (unsigned char)(Red<<4);
                                SourceRGB.G = (unsigned char)(Green<<4);
                                SourceRGB.B = (unsigned char)(Blue<<4);

                              /* adjust it's brightness */
/*                              BrightnessControl_AdjustBrightness(&SourceRGB, &DestRGB, Brightness); */

								DestRGB.R = SourceRGB.R;
								DestRGB.G = SourceRGB.G;
								DestRGB.B = SourceRGB.B;

							ASIC_PackedRGBColour[i].u.element.Red = DestRGB.R;
							ASIC_PackedRGBColour[i].u.element.Green = DestRGB.G;
							ASIC_PackedRGBColour[i].u.element.Blue = DestRGB.B;
                        }

						memcpy(&ASIC_DisplayColours, &ASIC_PackedRGBColour, 4096*sizeof(unsigned));

              }
                break;
                
                case MONITOR_MODE_GREEN_SCREEN:
                case MONITOR_MODE_GREY_SCALE:
                {
              			memcpy(&ASIC_DisplayColours, &ASIC_PackedRGBGreyScale, 4096*sizeof(unsigned));

                }
                break;
        }

	ASIC_UpdateColours();
}

void	ASIC_UpdateColours(void)
{        
    if (ASIC_Data.ASIC_Ram!=NULL)
    {
		int i;

        /* update colours using colour scale */
        for (i=0; i<32; i++)
        {

            unsigned PackedRGBLookup;

#ifdef CPC_LSB_FIRST
						PackedRGBLookup = ((unsigned *)(ASIC_Data.ASIC_Ram + 0x02400 + (i<<1)))[0];
#else
						PackedRGBLookup = ASIC_Data.ASIC_Ram[0x02400 + (i<<1)] | ((ASIC_Data.ASIC_Ram[0x02400 + (i<<1) + 1])<<8);
#endif
						PackedRGBLookup = PackedRGBLookup & 0x0fff;

						/* set the colour */
            Render_SetColour(&ASIC_DisplayColours[PackedRGBLookup],/*Red,Green,Blue,*/ i);
        }
    }
}


#ifdef NO_DMA_STAGGER
int ASIC_DMA_IntPending;   /* always 0: arnold.c's deferral reads it (NO_DMA_STAGGER did not link before; here at the end so no line above moves: PGO) */
#endif

#ifndef NO_SAVESTATE
/* Amiga port (save states, 28 Oct 2026): the ASIC for cpc/savestate.c. The RAM
 * paging mask is stored as on/off (it is a pointer mask); the sprite column and
 * line caches are rebuilt on first use after a load. The cartridge itself is not
 * stored: ASIC_CartCrc identifies it (its blocks and how the 32 pages use them). */
#include "savestate.h"
unsigned long ASIC_CartCrc(void)
{
	unsigned long crc = 0;
	unsigned char map[32];
	int i, j;
	if (NumCartridgeBlocks == 0) return 0;
	for (i = 0; i < (int)NumCartridgeBlocks && i < 32; i++)
		if (CartridgeBlocks[i]) crc = SaveState_Crc32(crc, CartridgeBlocks[i], 16384);
	for (i = 0; i < 32; i++) {
		map[i] = 0x0ff;
		for (j = 0; j < (int)NumCartridgeBlocks && j < 32; j++)
			if (CartridgePages[i] == CartridgeBlocks[j]) { map[i] = (unsigned char)j; break; }
	}
	crc = SaveState_Crc32(crc, map, 32);
	return crc ? crc : 1;
}

void SS_Asic(SS_IO *io)
{
	ASIC_DATA *a = &ASIC_Data;
	long rammask = a->ASIC_RamMask != 0;
	int i, done = 0, d0 = 0, d1 = 0, d2 = 0, pend = 0, base = 0;
	int stale = ASIC_SpriteMaskStale;   /* speed14: a state saved after an undrawn line keeps the rebuild due (crtc.c) */
#ifndef NO_DMA_STAGGER
	done = ASIC_DMA_Stagger.Done; d0 = ASIC_DMA_Stagger.Delay[0]; d1 = ASIC_DMA_Stagger.Delay[1]; d2 = ASIC_DMA_Stagger.Delay[2];
	pend = ASIC_DMA_IntPending;
#endif
#ifndef NO_DMAPHASE
	base = ASIC_DMA_PhaseBase;
#endif
	SS_V(io, a->Flags); rammask = SS_Long(io, rammask);
	SS_V(io, a->SpriteEnableMask); SS_V(io, a->SpriteEnableMaskOnLine);
	for (i = 0; i < 16; i++) {
		SS_V(io, a->Sprites[i].SpriteX.SpriteX_W); SS_V(io, a->Sprites[i].SpriteY.SpriteY_W); SS_V(io, a->Sprites[i].SpriteMag);
		SS_V(io, a->SpriteInfo[i].WidthInColumns); SS_V(io, a->SpriteInfo[i].MinColumn); SS_V(io, a->SpriteInfo[i].HeightInLines);
		SS_V(io, a->SpriteInfo[i].XMagShift); SS_V(io, a->SpriteInfo[i].YMagShift);
		SS_V(io, a->SpriteInfo[i].x); SS_V(io, a->SpriteInfo[i].y);
	}
	SS_V(io, a->DMAPauseActive);
	for (i = 0; i < 3; i++) {
		SS_V(io, a->DMA[i].Addr.Addr_W); SS_V(io, a->DMA[i].Prescale);
		SS_V(io, a->DMAChannel[i].PauseActive); SS_V(io, a->DMAChannel[i].PauseCount);
		SS_V(io, a->DMAChannel[i].PrescaleCount); SS_V(io, a->DMAChannel[i].LoopStart);
		SS_V(io, a->DMAChannel[i].RepeatCount);
	}
	SS_V(io, a->ASIC_InterruptVector); SS_V(io, a->ASIC_RasterInterruptLine); SS_V(io, a->ASIC_SoftScroll);
	SS_V(io, a->ASIC_RasterSplitLine); SS_V(io, a->ASIC_SecondaryScreenAddress.Addr_W); SS_V(io, a->InternalDCSR);
	SS_V(io, a->ASIC_DCSR2); SS_V(io, a->SecondaryRomMapping); SS_A(io, a->AnalogueInputs);
	SS_Pack(io, a->ASIC_Ram, 16384);
	SS_V(io, RecogniseSequenceState); SS_V(io, CurrentSequencePos); SS_V(io, CurrentLine);
	SS_V(io, done); SS_V(io, d0); SS_V(io, d1); SS_V(io, d2); SS_V(io, pend); SS_V(io, base);
	SS_V(io, stale);
	if (io->load && !io->err) {
		a->ASIC_RamMask = rammask ? (unsigned long)~0UL : 0;
#ifndef NO_DMA_STAGGER
		ASIC_DMA_Stagger.Done = done; ASIC_DMA_Stagger.Delay[0] = d0; ASIC_DMA_Stagger.Delay[1] = d1; ASIC_DMA_Stagger.Delay[2] = d2;
		ASIC_DMA_IntPending = pend;
#endif
#ifndef NO_DMAPHASE
		ASIC_DMA_PhaseBase = base;
#endif
		ASIC_SpriteMaskStale = stale;
		ASIC_ColMaskValid = 0;
#ifndef NO_SPRLINE
		ASIC_LineBufOK = 0;
#endif
	}
}
#endif

#ifndef NO_COLDCHIPS
/* Amiga port (24 Dec 2026): the rest of ASIC_Reset. The soft scroll register was cleared but the
 * renderer kept its last value, so a game that never writes it was drawn up to 15 pixels to the right
 * after one that does (Ghosts'n Goblins GX after Sonic GX); a DMA channel's prescaler and pause went on
 * into the next game, so its first sound interrupt came late. */
void	ASIC_ResetRest(void)
{
	int i;
	Render_SetHorizontalPixelScroll(0);
	ASIC_Data.DMAPauseActive = 0;
	for (i = 0; i < 3; i++) {
		ASIC_Data.DMA[i].Prescale = 0;
		memset(&ASIC_Data.DMAChannel[i], 0, sizeof ASIC_Data.DMAChannel[i]);
	}
}

/* power off and on (CPC_PowerCycleMemory; the reset follows): the registers a reset leaves alone */
void	ASIC_Cold(void)
{
	int i;
	ASIC_Data.Flags = 0;
	ASIC_Data.SpriteEnableMask = ASIC_Data.SpriteEnableMaskOnLine = 0;
	for (i = 0; i < 16; i++) {
		ASIC_Data.Sprites[i].SpriteX.SpriteX_W = 0; ASIC_Data.Sprites[i].SpriteY.SpriteY_W = 0; ASIC_Data.Sprites[i].SpriteMag = 0;
		memset(&ASIC_Data.SpriteInfo[i], 0, sizeof ASIC_Data.SpriteInfo[i]);
	}
	for (i = 0; i < 3; i++) ASIC_Data.DMA[i].Addr.Addr_W = 0;
	ASIC_Data.ASIC_InterruptVector = 0;
	ASIC_Data.ASIC_SecondaryScreenAddress.Addr_W = 0;
	ASIC_Data.ASIC_DCSR2 = 0;
	CurrentSequencePos = 0; CurrentLine = 0;
	ASIC_ColMaskValid = 0;
	/* the palette black: the fill byte of the unused RAM is dark red as a colour, and every game but the
	 * first started on a red screen until it set its own */
	if (ASIC_Data.ASIC_Ram) memset(ASIC_Data.ASIC_Ram + 0x02400, 0, 64);
}
#endif

#ifndef NO_CARTGAPS
/* Amiga port (24 Dec 2026): a cartridge page whose block is not in the file. It repeats the block found
 * with the unused high address bits dropped, as a smaller ROM does; a cartridge without block 0 reads
 * &FF there. Before, a cartridge of 1 or 3 blocks (or with a gap) left the page NULL: the CPU then read
 * the Amiga's own low memory. Pages are asked for in rising order, so the lower ones are set. */
unsigned char	*Cartridge_MissingPage(int Page, int CartSizeInBlocks)
{
	static unsigned char *pBlank;
	int size = CartSizeInBlocks > 0 ? CartSizeInBlocks : 1, bit;
	if (Page >= size) return CartridgePages[Page & (size - 1)];
	for (bit = 16; bit; bit >>= 1) if (Page & bit) return CartridgePages[Page & ~bit];
	if (!pBlank) { pBlank = malloc(16384); if (pBlank) memset(pBlank, 0xff, 16384); }
	return pBlank;
}
#endif
