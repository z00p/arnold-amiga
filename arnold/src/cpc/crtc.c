#include <stdio.h>
#ifdef TRACE_HW
void Trace_Hw(const char *what, int a, int b);
#endif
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
	CRTC 6845 emulation
	(c) Kevin Thacker

	Emulates:
	Type 0 (HD6845S, UM6845), Type 1 (UM6845R), Type 2 (MC6845)
	Type 3 (CRTC in CPC+ ASIC).
  */
/* THIS CODE IS QUITE SLOW AND COMPLEX, IT WOULD BE GOOD TO SPEED IT UP A LOT AND FIX MORE BUGS IN IT */
void	CRTC_MonitorReset(void);

#define SIMPLE_MONITOR_EMULATION
#define HD6845S
/* shortest line (CRTC chars after hsync) that starts a new monitor line; Pinball Dreams'
   logo alternates 66/62 char lines. NO_MONLINE_FIX keeps Kevin's old 63. */
#ifdef NO_MONLINE_FIX
#define MON_MIN_LINE 63
#else
#define MON_MIN_LINE 62
#endif
/*#define WIP */

#include "crtc.h"
#include "cpcglob.h"
#include "render.h"
#include "asic.h"
#include "z80/z80.h"
#include "cpc.h"

#include "garray.h"

#include "headers.h"


#define LESS_MULTS


/*******************************************************/

/*******************************************************/

void	CRTC_LightPen_Update(unsigned long NopsPassed);

static int CPCHardware = CPC_HW_CPC;

void    CRTC_SetCPCMode(int NewCPCHardware)
{
        CPCHardware = NewCPCHardware;
}


static void     CRTC_GetGraphicsDataCPC_TrueColour(void);
static void     CRTC_GetGraphicsDataPLUS_TrueColour(void);
static void     CRTC_RenderBorder_TrueColour(void);
static void		CRTC_RenderSync_TrueColour(void);

static void     CRTC_GetGraphicsDataCPC_Paletted(void);
static void     CRTC_GetGraphicsDataPLUS_Paletted(void);
static void     CRTC_RenderBorder_Paletted(void);
static void		CRTC_RenderSync_Paletted(void);

static void     CRTC_SetRenderingFunction(void);
/* Amiga port: visible window, set by the renderer (render5.c) */
/* Amiga port D: the paletted renderer is in use (the inline paths in
 * Graphics_Update produce exactly what its functions would). */
static int CRTC_PalettedFast = 0;
extern unsigned long ASIC_ColMask[2];
extern int ASIC_ColMaskValid;
extern int ASIC_SpriteMaskStale;
void ASIC_BuildColMask(void);
extern unsigned ConvertedColourTable[32];
extern int Render_PaletteIndexBlack, Render_PaletteIndexBorder, PIXEL_STEP, ModeHorizontalPixelScroll;
extern unsigned int Render_ScrollGraphicsData(unsigned int Data);
unsigned long ASIC_BuildDisplayReturnMaskWithPixels(int Line, int HCount, int *pPixels);
void Render_Paletted_PutDataWordPLUS(int HorizontalCount, unsigned GraphicsData, int Line, unsigned Mask, int *pPixels);

/* one graphics byte through the remapped-pixel cache, at the draw pointer */
#define CRTC_FastPutByte(Byte)														{																					const RENDER_PIXCACHE *e_ = &pPixCache[Byte];									if (e_->Stamp != Render_RemapStamp) e_ = Render_CachedPixels(Byte);			((unsigned int *)pScreenLine)[0] = e_->u.l[0];									if (PIXEL_STEP == 1) ((unsigned int *)pScreenLine)[1] = e_->u.l[1];			pScreenLine += Render_CellBytes >> 1;										}

/* Same test as Render_SkipCellIfHidden (render5.c), inline: it runs once per
 * microsecond of CPC time. */
extern unsigned char *pScreenLine, *pRowStart;
extern int RenderRowVisible, Render_VisX0, Render_VisX1, Render_CellBytes;
static __inline__ int Render_SkipCellIfHidden(void)
{
	int col = (int)(pScreenLine - pRowStart);
	if (RenderRowVisible && col + Render_CellBytes >= Render_VisX0 && col < Render_VisX1)
		return 0;
	pScreenLine += Render_CellBytes;
	return 1;
}
static void     CRTC_InitVsync(void);
static void CRTC_DoLineChecks(void);
static void CRTC_DoLineChecksCRTC2(void);
static void     CRTC_DoReg8(void);
static void ASICCRTC_VTot(void);
static void     CRTC_DoReg3(void);
static void ASICCRTC_GenerateLineNumber(void);

static char UM6845R_StatusRegister=1;
static unsigned long CRTC_LightPenMA;

static unsigned long ASIC_RasterMA;

#define CRTC_ClearFlag(x) \
	CRTC_InternalState.CRTC_Flags &=~x

#define CRTC_SetFlag(x)	\
	CRTC_InternalState.CRTC_Flags |=x


CRTC_INTERNAL_STATE CRTC_InternalState;

/* Amiga port: for the ASIC's PRI write (see asic.c ASIC_HSyncStart) */
int CRTC_InHSync(int *Line, int *Raster)
{
	*Line = CRTC_InternalState.LineCounter;
	*Raster = CRTC_InternalState.RasterCounter;
	return (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG) != 0;
}

CRTC_INTERNAL_STATE *CRTC_GetInternalState(void)
{
	return &CRTC_InternalState;
}


extern unsigned char *Z80MemoryBase;

extern GATE_ARRAY_STATE GateArray_State;

/* CRTC internal register file */
/* Registers 0-18 are used, 19-31 are not */
static unsigned char            CRTCRegisters[32];
static unsigned char            CRTCRegistersBackup[32];

static void    CRTC0_DoLine(void);
static void    CRTC1_DoLine(void);
static void    CRTC2_DoLine(void);
static void    ASICCRTC_DoLine(void);

static void    CRTC0_UpdateState(int);
static void    CRTC1_UpdateState(int);
static void    CRTC2_UpdateState(int);
static void    ASICCRTC_UpdateState(int);


static void	CRTC_NextRenderStage(unsigned long Flags);
static void CRTC_FirstRenderStage(void);

/* The following table represents the conversion between the CRTC HSync Width,
and the HSync Width passed to the monitor from the Gate Array. Any value >=6
results in a fixed HSync width of 4, any value >5 has a shorter width. */
const unsigned char   GA_HSyncWidth[16]=
{
        0,                      /* 0 */
        0,                      /* 1 */
        0,                      /* 2 */
        1+2,                      /* 3 */
        2+2,                      /* 4 */
        3+2,                      /* 5 */
        4+2,                      /* 6 */
        4+2,                      /* 7 */
        4+2,                      /* 8 */
        4+2,                      /* 9 */
        4+2,                      /* 10 */
        4+2,                      /* 11 */
        4+2,                      /* 12 */
        4+2,                      /* 13 */
        4+2,                      /* 14 */
        4+2,                      /* 15 */
};

/*--------------------------------------------------------------------------*/
/* values OR'd onto values when reading */
/*static unsigned char *pCRTC_ReadMaskTable;*/
/* values to and off values written to registers */
/*static unsigned char    *pCRTC_WriteMaskTable;*/


/* value to OR to status register before returning value */
/*static unsigned long  CRTC_StatusRegReadOR;*/
/* value to AND with status register before returning value */
/*static unsigned long  CRTC_StatusRegReadAND;*/

/*--------------------------------------------------------------------------*/

/*
REG 0: Actual - 1
REG 1: Actual
REG 2: Actual
REG 3: Actual
REG 4: Actual - 1
REG 5: Actual
REG 6: Actual
REG 7: Actual - 1
REG 8:
REG 9: Actual - 1
*/

/*
Type 2A, IIRC, behaves like a type 2 but has the input port of a type 0.
(I had one on my 464, and remember alluding to it in the Equinoxe part
of Inspiration all those years ago.)
*/

/*------------------------------------------------------------------------*/
/* PRE-ASIC CRTC */
/* V-Sync does come when (R2+R3)>R0 */
/* Programmable VSYNC */
/* &BE can be read, &BF can be read . &BExx and &BFxx report register contents */
/* Has Skew? */
const unsigned char PreAsicCRTC_ReadMaskTable[32]=
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x000,
        0x000,
        0x000,
        0x000,

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
};

const unsigned char PreAsicCRTC_WriteMaskTable[32] =
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x0f3,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};


/*-----------------------------------------------------------------------*/
/* ASIC CRTC */
/* Programmable VSYNC. No CRTC 2 type problems. */
/* Port &bexx, &bfxx return contents of readable registers */
/* Writing to registers 18-31 has no effect */
/* Has Skew */
const unsigned char AsicCRTC_ReadMaskTable[32]=
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x000,
        0x000,
        0x000,
        0x000,

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
};

const unsigned char AsicCRTC_WriteMaskTable[32] =
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x0f3,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

/*-----------------------------------------------------------------------*/
/* HD6845S */

/* these are or'ed on before returning result */
const unsigned char HD6845S_ReadMaskTable[32]=
{
        0x0ff,  /* Horizontal Total */
        0x0ff,  /* Horizontal Displayed */
        0x0ff,  /* Horizontal Sync Position */
        0x0ff,  /* Sync Widths */
        0x0ff,  /* Vertical Total */
        0x0ff,  /* Vertical Adjust */
        0x0ff,  /* Vertical Displayed */
        0x0ff,  /* Vertical Sync Position */
        0x0ff,  /* Interlace and Skew */
        0x0ff,  /* Maximum Raster Address */
        0x0ff,  /* Cursor Start */
        0x0ff,  /* Cursor End */
        0x000,  /* Screen Addr (H) */
        0x000,  /* Screen Addr (L) */
        0x000,  /* Cursor (H) */
        0x000,  /* Cursor (L) */

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

/* these are anded before data is written */
const unsigned char HD6845S_WriteMaskTable[32] =
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x0f3,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
};

/*---------------------------------------------------------------------------*/

/* HD6845R */

/* these are or'ed on before returning result */
static unsigned char HD6845R_ReadMaskTable[32]=
{
        0x0ff, /* Horizontal Total */
        0x0ff, /* Horizontal Displayed */
        0x0ff, /* Horizontal Sync Position */
        0x0ff, /* Sync Widths */
        0x0ff, /* Vertical Total */
        0x0ff, /* Vertical Total Adjust */
        0x0ff, /* Vertical Displayed */
        0x0ff, /* Vertical Sync Position */
        0x0ff, /* Interlace and Skew */
        0x0ff, /* Maximum Raster Address */
        0x0ff, /* Cursor Start */
        0x0ff, /* Cursor End */
        0x0ff, /* Screen Addr (H) */
        0x0ff, /* Screen Addr (L) */
        0x000, /* Cursor (H) */
        0x000, /* Cursor (L) */

        0x000, /* Light Pen (H) */
        0x000, /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

/* these are anded before data is written */
static unsigned char HD6845R_WriteMaskTable[32] =
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x00f,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x003,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
};


/*---------------------------------------------------------------------------*/

/* UM6845R */

const unsigned char UM6845R_ReadMaskTable[32]=
{
        0x0ff,  /* Horizontal Total */
        0x0ff,  /* Horizontal Displayed */
        0x0ff,  /* Horizontal Sync Position */
        0x0ff,  /* Sync Width */
        0x0ff,  /* Vertical Total */
        0x0ff,  /* Vertical Total Adjust */
        0x0ff,  /* Vertical Displayed */
        0x0ff,  /* V. Sync Position */
        0x0ff,  /* Interlace Mode and Skew */
        0x0ff,  /* Max Scan Line Address */
        0x0ff,  /* Cursor Start */
        0x0ff,  /* Cursor End */
        0x0ff,  /* Start Address (H) */
        0x0ff,  /* Start Address (L) */
        0x000,  /* Cursor (H) */
        0x000,  /* Cursor (L) */

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x000,
};

const unsigned char UM6845R_WriteMaskTable[32]=
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x00f,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x003,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

/*-------------------------------------------------------------------*/
/* these are or'ed on before returning result */

/* UM6845 is really a type 0 */
static unsigned char UM6845_ReadMaskTable[32]=
{
        0x0ff,  /* Horizontal Total */
        0x0ff,  /* Horizontal Displayed */
        0x0ff,  /* Horizontal Sync Position */
        0x0ff,  /* Sync Widths */
        0x0ff,  /* Vertical Total */
        0x0ff,  /* Vertical Adjust */
        0x0ff,  /* Vertical Displayed */
        0x0ff,  /* Vertical Sync Position */
        0x0ff,  /* Interlace and Skew */
        0x0ff,  /* Maximum Raster Address */
        0x0ff,  /* Cursor Start */
        0x0ff,  /* Cursor End */
        0x000,  /* Screen Addr (H) */
        0x000,  /* Screen Addr (L) */
        0x000,  /* Cursor (H) */
        0x000,  /* Cursor (L) */

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

/*------------------------------------------------------------------*/
/* these are anded before data is written */

static unsigned char UM6845_WriteMaskTable[32] =
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x0f3,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
};


/*---------------------------------------------------------------------------*/

/* MC6845 (type 2) */

const unsigned char MC6845_ReadMaskTable[32]=
{
        0x0ff,  /* Horizontal Total */
        0x0ff,  /* Horizontal Displayed */
        0x0ff,  /* Horizontal Sync Position */
        0x0ff,  /* Sync Width */
        0x0ff,  /* Vertical Total */
        0x0ff,  /* Vertical Total Adjust */
        0x0ff,  /* Vertical Displayed */
        0x0ff,  /* V. Sync Position */
        0x0ff,  /* Interlace Mode and Skew */
        0x0ff,  /* Max Scan Line Address */
        0x0ff,  /* Cursor Start */
        0x0ff,  /* Cursor End */
        0x0ff,  /* Start Address (H) */
        0x0ff,  /* Start Address (L) */
        0x000,  /* Cursor (H) */
        0x000,  /* Cursor (L) */

        0x000,  /* Light Pen (H) */
        0x000,  /* Light Pen (L) */
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

const unsigned char MC6845_WriteMaskTable[32]=
{
        0x0ff,
        0x0ff,
        0x0ff,
        0x00f,
        0x07f,
        0x01f,
        0x07f,
        0x07f,
        0x003,
        0x01f,
        0x07f,
        0x01f,
        0x03f,
        0x0ff,
        0x03f,
        0x0ff,

        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,
        0x0ff,

};

void    CRTC_Initialise(void)
{
/*		CRTC_FirstRenderStage(); */

        CRTC_SetType(0);

		CRTC_Reset();
}
#if 0
int		GA_CalculateCyclesToNextInterrupt(void)
{
	int CyclesToInterrupt;
	int NumberOfLinesToInterrupt;
	CyclesToInterrupt = 0;

	/* calc number of lines to interrupt */
	NumberOfLinesToInterrupt = 52 - CRTC_InternalState.GA_State.InterruptLineCount;

	/* we have not passed interrupt point yet */
	NumberOfLinesToInterrupt--;

	/* interrupt triggers on this line? */
	if (NumberOfLinesToInterrupt==0)
	{
		/* yes */
		return (CRTCRegisters[2] - CRTC_InternalState.HCount);
	}

	/* require cycles to end of line */
	CyclesToInterrupt+=CRTCRegisters[0] - CRTC_InternalState.HCount;

	/* number of complete lines to interrupt */
	if (NumberOfLinesToInterrupt!=0)
	{
		CyclesToInterrupt = (NumberOfLinesToInterrupt-1) * CRTCRegisters[0];
	}

	/* number of cycles to hsync on this line */
	CyclesToInterrupt += CRTCRegisters[2];
}
#endif
/* event triggered or not:


Events are:

HStart, HEnd, HTot/2, HTot, HSyncStart, HSyncEnd

  0		40		32		64	46
 */

/*int CyclesToNextCRTCEvent( */


/*---------------------------------------------------------------------------*/
/* holds ASIC Soft Scroll register value - for CRTC use */
static unsigned char ASICCRTC_SoftScroll = 0;
/* holds ASIC vertical soft scroll */
static unsigned char ASICCRTC_VerticalSoftScroll = 0;
/* holds current ASIC CRTC line used for displaying sprites */
static unsigned long ASICCRTC_Line = 0;
/* ASIC RA count */
static unsigned char ASICCRTC_RasterLine;
/* ASIC MA Line */
static int ASICCRTC_MALine;
/* Raster line match flag */
static BOOL     ASIC_RasterLineMatch = FALSE;

/* if TRUE, draw black on the display. This is caused if reg8 delay is set to  ,and the "extend border over garbage" in soft scroll is set */
static BOOL ASICCRTC_BlackDisplay = FALSE;

/* set HStart and HEnd */
static void CRTC_DoReg1(void)
{
        /* if Reg 8 is used, start and end positions are delayed by amount
        programmed. HStart can also be additionally delayed by ASIC. */

        /* set start and end positions of lines */
        CRTC_InternalState.HEnd = (unsigned char)(CRTCRegisters[1] + CRTC_InternalState.HDelayReg8);
        CRTC_InternalState.HStart = CRTC_InternalState.HDelayReg8;

        /* update hstart depending on ASIC Soft scroll */
        if ((ASICCRTC_SoftScroll & 0x080)!=0)
        {
                /* max delay and extend border? */
                if (CRTC_InternalState.HDelayReg8 == 3)
                {
                        /* Reg8 delay is set to max, and extend border is also set */
                        /* on CPC+ this generates a black display */
                        ASICCRTC_BlackDisplay = TRUE;
                }
                else
                {

                        /* do not black the display */
                        ASICCRTC_BlackDisplay=FALSE;

                        /* update H start depending on if ASIC Soft Scroll has been enabled */
                        CRTC_InternalState.HStart++;
                }
        }

        /* set HStart and HEnd to same, because Reg1 is set to 0 */
        if (CRTCRegisters[1]==0)
        {
                CRTC_InternalState.HStart = CRTC_InternalState.HEnd = 0;
        }

        /* update rendering function */
        CRTC_SetRenderingFunction();

}

static void     CRTC_DoReg8(void)
{
        int Delay;

        /* number of characters delay */
        Delay = (CRTCRegisters[8]>>4) & 0x03;
        CRTC_ClearFlag(CRTC_R8DT_FLAG);

        if (Delay==3)
        {
                /* Disable display of graphics */
                CRTC_SetFlag(CRTC_R8DT_FLAG);
				Delay = 0;
        }

        CRTC_InternalState.HDelayReg8 = (unsigned char)Delay;

        CRTC_DoReg1();

        /* interlace mode and video mode*/
        CRTC_InternalState.InterlaceAndVideoMode = (unsigned char)(CRTCRegisters[8] & 0x003);

        CRTC_SetRenderingFunction();

        if (CRTC_InternalState.InterlaceAndVideoMode ==3)
        {
                /* make sure raster counter is even, otherwise the
                interlace and video mode will not always start correctly! */
                CRTC_InternalState.RasterCounter &=~0x01;
        }
}

static void CRTC_DoReg3(void)
{
	int HorizontalSyncWidth = CRTCRegisters[3] & 0x0f;

	/* HORIZONTAL SYNC */

	/* get horizontal sync - CRTC */
    CRTC_InternalState.HorizontalSyncWidth =
		CRTC_InternalState.CRTC_HSyncTable[HorizontalSyncWidth];

	/* get horizontal sync - GA */
	CRTC_InternalState.GA_State.GA_HSyncWidth =
	CRTC_InternalState.GA_HsyncTable[HorizontalSyncWidth];

	/* horizontal sync counter active? */
	if (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)
	{



	}


	/* VERTICAL SYNC */

    /* CRTC has programmable VSYNC width */
    CRTC_InternalState.VerticalSyncWidth = (unsigned char)((CRTCRegisters[3] & 0x0f0)>>4) & 0x0f;

    /* VSYNC Width = 0 */
    if (CRTC_InternalState.VerticalSyncWidth == 0)
         CRTC_InternalState.VerticalSyncWidth = 16;
}



/*
  HD6845S (Hitachi)     - Type 0

  UM6845R (UMC) - Type 1

  MC6845 (Motorola) - Type 2

  CPC+ ASIC CRTC - Type 3 (according to S&KOH) (actually 2 of them)

  Pre-ASIC - type 4

  and type 2b which is a type 2 with a status register at Be00


UM6845 Type 0???--(but some can act like Type 0 - )
HD6845R ???
*/


static void	CRTC_InitialiseHsyncTable(void)
{
}

void    CRTC_SetType(unsigned int Type)
{
        int i;

        CRTC_InternalState.CRTC_Type = (unsigned char)Type;

        /* initialise crtc emulation */

		/* init hsync table */
		for (i=0; i<16; i++)
		{
			CRTC_InternalState.CRTC_HSyncTable[i] = i;
		}

		/* init GA Hsync Table */
		memcpy(CRTC_InternalState.GA_HsyncTable,
				GA_HSyncWidth, 16);


        switch (Type)
        {
                case 0:
                {
                    /* NWC's testing code thinks it's a type 0 */
                    /* The demo thinks it's a type 0 */
                    /* S&KOH thinks it's a type 0 */

					memcpy(CRTC_InternalState.CRTC_ReadMaskTable,
						HD6845S_ReadMaskTable, 16);

					memcpy(CRTC_InternalState.CRTC_WriteMaskTable,
						HD6845S_WriteMaskTable, 16);

					/* set light pen registers - this is what my CPC
					type 0 reports! */
					CRTC_LightPenMA = 0x0147c;
 				}
				break;

                case 1:
                {
                    /* NWC's test code thinks it is a type 1 */
                    /* The demo thinks it's a type 1 */
                    /* S&KOH thinks it's a type 1 */

					memcpy(CRTC_InternalState.CRTC_ReadMaskTable,
						UM6845R_ReadMaskTable, 16);

					memcpy(CRTC_InternalState.CRTC_WriteMaskTable,
						UM6845R_WriteMaskTable, 16);

					/* set light pen registers - this is what my type
					1 reports */
					CRTC_LightPenMA = 0;
                }
                break;

                case 2:
                {
                    /* S&KOH currently thinks it's a type 1 */
                    memcpy(CRTC_InternalState.CRTC_ReadMaskTable,
						MC6845_ReadMaskTable, 16);

					memcpy(CRTC_InternalState.CRTC_WriteMaskTable,
						MC6845_WriteMaskTable, 16);

					/* on type 2, if hsync width programmed as 0,
					then ints are generated. Hsync width is 16! */
					CRTC_InternalState.CRTC_HSyncTable[0] = 16;
					CRTC_InternalState.GA_HsyncTable[0] = 6;
				}
                break;

                case 3:
                {
                        /* The Demo says it's a ASIC. NWC's CRTC test code says ASIC */
                        /* S&KOH says type 3 (meaning ASIC) */
					memcpy(CRTC_InternalState.CRTC_ReadMaskTable,
						AsicCRTC_ReadMaskTable, 16);

					memcpy(CRTC_InternalState.CRTC_WriteMaskTable,
						AsicCRTC_WriteMaskTable, 16);

					/* on type 3, if hsync width programmed as 0,
					then ints are generated. Hsync width is 16! */
					CRTC_InternalState.CRTC_HSyncTable[0] = 16;
					CRTC_InternalState.GA_HsyncTable[0] = 6;
                    CRTC_LightPenMA = 0;
                }
                break;

                case 4:
                {
                        /* The Demo says it's a type 4. NWC's CRTC test code says PreASIC */
                        /* S&KOH says type 4 */
					memcpy(CRTC_InternalState.CRTC_ReadMaskTable,
						PreAsicCRTC_ReadMaskTable, 16);

					memcpy(CRTC_InternalState.CRTC_WriteMaskTable,
						PreAsicCRTC_WriteMaskTable, 16);

					/* on type 3, if hsync width programmed as 0,
					then ints are generated. Hsync width is 16! */
/*					CRTC_InternalState.CRTC_HsyncWidth[0] = 16;
					CRTC_InternalState.GA_HsyncTable[0] = 6;
                  CRTC_LightPenMA = 0;
*/
                }
                break;
        }

        /* take backup registers, and re-mask them according to the selected
        CRTC */
        for (i=0; i<32; i++)
        {
                CRTCRegisters[i] = (unsigned char)(CRTCRegistersBackup[i] & CRTC_InternalState.CRTC_WriteMaskTable[i]);
        }

        /* do these registers now, if these have been setup, but not changed,
        we need to re-do them depending on the CRTC chosen, otherwise we will
        not get the correct display !!! */
        CRTC_DoReg8();
        CRTC_DoReg3();

        /* clear display so that un-rendered bits are black - necessary for Nega Part of "The
        Demo" currently. Some programs do not like it when the CRTC is changed, change CRTC
        at Vsync or VTot?*/
        Render_ClearDisplay();

}

void    CRTC_RegisterSelect(unsigned int RegisterIndex)
{
        CRTC_InternalState.CRTC_Reg = (unsigned char)RegisterIndex;

        /* if CPC mode is CPC Plus */
        if (CPCHardware==CPC_HW_CPCPLUS)
        {
                /* data is passed to ASIC for enable/disable detection */
                ASIC_EnableDisable(RegisterIndex);
        }
}

int             CRTC_GetSelectedRegister(void)
{
        return CRTC_InternalState.CRTC_Reg;
}

unsigned char   CRTC_GetRegisterData(int RegisterIndex)
{
        return (unsigned char)CRTCRegisters[RegisterIndex & 0x01f];
}


#define CRTC_STATUS_IN_VSYNC                    (1<<5)
#define CRTC_STATUS_LPEN_REGISTER_FULL  (1<<6)

unsigned int            CRTC_ReadStatusRegister(void)
{
        switch (CRTC_InternalState.CRTC_Type)
        {
                /* Type 0 and type 2 have no "status register" and
                do not mirror register contents in status register area */
                case 0:
                case 2:
                {
                        return 0x0ff;
                }

                /* Type 1 has a status register */
                case 1:
                {
                        int CRTC_StatusRegister=0;

                        CRTC_StatusRegister&=~CRTC_STATUS_IN_VSYNC;
                        if (CRTC_InternalState.CRTC_Flags & CRTC_VS_FLAG)
                                CRTC_StatusRegister|=CRTC_STATUS_IN_VSYNC;

                        CRTC_StatusRegister|=UM6845R_StatusRegister;

                        return CRTC_StatusRegister &=(0x0ff^CRTC_STATUS_LPEN_REGISTER_FULL);
                }
                break;

                /* Type 3 and 4 mirror their register data in status register area */
                case 3:
                case 4:
                {
                        return CRTC_ReadData();
                }
                break;

                default:
                {
                        return 0x0ff;
                }
        }
}

unsigned char CRTC_ReadData(void)
{
       int CRTC_RegIndex;

        if (CRTC_InternalState.CRTC_Type==3)
        {
                switch (CRTC_InternalState.CRTC_Reg & 0x07)
                {

                        /* light pen high */
                        case 0:
                                return CRTCRegisters[16];
                        /* light pen low */
                        case 1:
                                return CRTCRegisters[17];
                        /* status 1 */
                        case 2:
                        {
				                unsigned char Status;
								unsigned char *pCRTCRegisters = CRTCRegisters;

                                Status = 0x0ff;

                                Status &= ~(0x020 | 0x010 | 0x008 | 0x004 | 0x002 |0x001 );

                                /* bit 5 = 1 if not on last line of vertical sync, 0 if on last line of vsync */
                                if (CRTC_InternalState.VerticalSyncCount!=CRTC_InternalState.VerticalSyncWidth)
                                {
                                        Status |= 0x020;
                                }

								/* bit 0 = 1 if HC == HTOT, 0 otherwise */
								if (CRTC_InternalState.HCount == pCRTCRegisters[0])
								{
										Status |= 0x001;
								}

								/* bit 1 = 1 if HC != HTOT/2, 0 otherwise */
								if (CRTC_InternalState.HCount != (pCRTCRegisters[0]>>1))
								{
										Status |= 0x002;
								}

								/* bit 2 = 1 if HC != HDISP, 0 otherwise. ** confirmed ** */
								if (CRTC_InternalState.HCount != pCRTCRegisters[1])
								{
										Status |= 0x004;
								}

								/* bit 3 = 1 if HC != HSYNC POS, 0 otherwise */
								if (CRTC_InternalState.HCount != pCRTCRegisters[2])
								{
										Status |= 0x008;
								}

								/* never sees end of horizontal sync!?? */
								/* bit 4 = 1 if HC != HSYNC END, 0 otherwise */
								if (CRTC_InternalState.HorizontalSyncCount!=CRTC_InternalState.HorizontalSyncWidth)
								{
										Status |= 0x010;
								}

		                        return Status;

						}

                        /* status 2 */
                        case 3:
		                {
							unsigned char Status;

								Status = 0x0ff;

                               /* clear bits */
                               Status &= ~(0x080 | 0x040 | 0x020);

                               /* bit 7: 1 if RC==0, 0 otherwise */
                               if (CRTC_InternalState.RasterCounter==0)
                               {
                                   Status|=0x080;
                               }

                               /* bit 5: 1 if RC!=MR, 0 otherwise */
                               if (!(CRTC_InternalState.RasterCounter>=CRTCRegisters[9]))
                               {
                                   Status|=0x020;
                               }

							   /* bit 3 -? begining of new line but not every frame??,
							   bit 2 - hend? */

	                           return Status;

						}

                        /* screen addr high */
                        case 4:
                                return CRTCRegisters[12];
                        /* screen addr low */
                        case 5:
                                return CRTCRegisters[13];
                        default:
                                break;

                }

                return 0;
                /* ASIC CRTC - returns same 8 registers repeated; reg 8-15 */
/*              CRTC_RegIndex = (CRTC_InternalState.CRTC_Reg & 0x07)+8; */
        }
        else
        {
                /* not ASIC CRTC - return data from registers - if readable!! */
                CRTC_RegIndex = (CRTC_InternalState.CRTC_Reg & 0x01f);
        }

       if (CRTC_InternalState.CRTC_Type==1)
        {
                if ((CRTC_RegIndex == 16) || (CRTC_RegIndex == 17))
                {
                        /* reading LPEN registers on type 1, clears bit in status register */
                        UM6845R_StatusRegister &=~0x01;
                }
        }


        /* un-readable registers return 0 on CRTC type 0 and type 1 */
        return (CRTCRegisters[CRTC_RegIndex] & (~CRTC_InternalState.CRTC_ReadMaskTable[CRTC_RegIndex]));
}

static void		CRTC_DoLineChecks(void)
{
    /* check Vertical Displayed */
    if (CRTC_InternalState.LineCounter == CRTCRegisters[6])
    {
		if (CRTC_InternalState.CRTC_Type==3)
		{
			if (CRTC_InternalState.RasterCounter == 0)
			{
				CRTC_ClearFlag(CRTC_VDISP_FLAG);

				CRTC_SetRenderingFunction();
			}
		}
		else
		{
				CRTC_ClearFlag(CRTC_VDISP_FLAG);

				CRTC_SetRenderingFunction();
		}
    }

    /* check Vertical sync position */
    if (CRTC_InternalState.LineCounter==CRTCRegisters[7])
    {
		if (CRTC_InternalState.CRTC_Type==3)
		{
			/* on CRTC type 3, Vsync will only be triggered on line 0. */
			if (CRTC_InternalState.RasterCounter==0)
			{
				CRTC_InitVsync();
			}
		}
		else
		{
			/* on CRTC type 0 and 1, Vsync can be triggered on any line of the char. */
			CRTC_InitVsync();
		}
    }
}

/* do line checks for CRTC type 2 */
static void             CRTC_DoLineChecksCRTC2(void)
{
		if (CRTC_InternalState.InterlaceAndVideoMode==3)
		{
		        /* check Vertical Displayed */
        		if ((CRTC_InternalState.LineCounter>>1) == CRTCRegisters[6])
        		{
                		CRTC_ClearFlag(CRTC_VDISP_FLAG);

                		CRTC_SetRenderingFunction();
        		}

        		/* check Vertical sync position */
        		if ((CRTC_InternalState.LineCounter>>1)==CRTCRegisters[7])
        		{
                		CRTC_InitVsync();
       			}
		}
		else
		{
			CRTC_DoLineChecks();
		}
}


#ifdef TRACE_HW
int Trace_On;   /* headless sets it for the frames to trace */
void Trace_Regs(void)
{
	int i;
	{ extern unsigned char Trace_GaRmr(void); fprintf(stderr, "GA RMR %02x (mode %d)\n", Trace_GaRmr(), Trace_GaRmr() & 3); }
	fprintf(stderr, "CRTC regs:");
	for (i = 0; i < 16; i++) fprintf(stderr, " R%d=%02x", i, CRTCRegisters[i]);
	fprintf(stderr, "\n");
}
void Trace_Hw(const char *what, int a, int b)
{
	if (Trace_On) fprintf(stderr, "L%03d H%02d VCC%02d RA%d %s %02x %02x\n", (int)CRTC_InternalState.Monitor_State.MonitorScanLineCount,
		(int)CRTC_InternalState.HCount, (int)CRTC_InternalState.LineCounter, (int)CRTC_InternalState.RasterCounter, what, a & 0xffff, b & 0xff);
}
#endif
void    CRTC_WriteData(unsigned int Data)
{
	     int CRTC_RegIndex = CRTC_InternalState.CRTC_Reg & 0x1f;
#ifdef TRACE_HW
	Trace_Hw("CRTC", CRTC_RegIndex, Data);
#endif


        /* store in backup set, used to change CRTC type */
        CRTCRegistersBackup[CRTC_RegIndex] = (unsigned char)Data;

        /* store registers using current CRTC information - masking out appropiate bits etc for this CRTC*/
        CRTCRegisters[CRTC_RegIndex] = (unsigned char)(Data & CRTC_InternalState.CRTC_WriteMaskTable[CRTC_RegIndex]);

	/* write CRTC specific information back into read-only registers */
	switch (CRTC_InternalState.CRTC_Type)
	{
		case 1:
		{
			/* crtc type 1 has 0x0ff for reg 31 */
			CRTCRegisters[31] = 0x0ff;
		}
		break;

		default:
			break;
	}



		/* Update CRTC state */
		switch (CRTC_InternalState.CRTC_Type)
		{
			case 0:
			{
				CRTC0_UpdateState(CRTC_RegIndex);
			}
			break;

			case 1:
			{
				CRTC1_UpdateState(CRTC_RegIndex);
			}
			break;

			case 2:
			{
				CRTC2_UpdateState(CRTC_RegIndex);
			}
			break;

			case 3:
			{
				ASICCRTC_UpdateState(CRTC_RegIndex);
			}
			break;

			case 4:
			{
				CRTC1_UpdateState(CRTC_RegIndex);
			}
			break;
		}
}




/*

  Bit 15: MA13
  Bit 14: MA12
  Bit 13: RA3
  Bit 12: RA2
  Bit 11: RA0
  Bit 10: MA9
  Bit 9: MA8
  Bit 8: MA7
  Bit 7: MA6
  Bit 6: MA5
  Bit 5: MA4
  Bit 4: MA3
  Bit 3: MA2
  Bit 2: MA1
  Bit 1: MA0
  Bit 0: CCLK
*/


static int CRTC_RenderMode;

void    CRTC_SetRenderFunction(int RenderMode)
{
	CRTC_RenderMode = RenderMode;

    switch (RenderMode)
    {
        case RENDER_MODE_STANDARD:
        {
            CRTC_InternalState.pCRTC_RenderGraphicsFunction = CRTC_InternalState.pCRTC_GetGraphicsDataCPC;
        }
        break;
        case RENDER_MODE_ASIC_FEATURES:
        {
            CRTC_InternalState.pCRTC_RenderGraphicsFunction = CRTC_InternalState.pCRTC_GetGraphicsDataPLUS;
        }
        break;
    }
}

void	CRTC_SetTrueColourRender(BOOL State)
{
	if (State==TRUE)
	{
		CRTC_PalettedFast = 0;
		CRTC_InternalState.pCRTC_GetGraphicsDataCPC = CRTC_GetGraphicsDataCPC_TrueColour;
		CRTC_InternalState.pCRTC_GetGraphicsDataPLUS = CRTC_GetGraphicsDataPLUS_TrueColour;
		CRTC_InternalState.pCRTC_RenderBorder = CRTC_RenderBorder_TrueColour;
		CRTC_InternalState.pCRTC_RenderSync = CRTC_RenderSync_TrueColour;
	}
	else
	{
		CRTC_PalettedFast = 1;
		CRTC_InternalState.pCRTC_GetGraphicsDataCPC = CRTC_GetGraphicsDataCPC_Paletted;
		CRTC_InternalState.pCRTC_GetGraphicsDataPLUS = CRTC_GetGraphicsDataPLUS_Paletted;
		CRTC_InternalState.pCRTC_RenderBorder = CRTC_RenderBorder_Paletted;
		CRTC_InternalState.pCRTC_RenderSync = CRTC_RenderSync_Paletted;
	}

	CRTC_SetRenderFunction(CRTC_RenderMode);
}


void    CRTC_RenderBorder_Paletted(void)
{
        Render_Paletted_PutBorder(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}


void    CRTC_RenderBorder_TrueColour(void)
{
        Render_TrueColourRGB_PutBorder(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}

void    CRTC_GetGraphicsDataCPC_TrueColour(void)
{
        unsigned long Addr;
        unsigned long LocalMA;
        unsigned long GraphicsWord;

        /* CPC version */
        LocalMA = (unsigned long)((CRTC_InternalState.MALine + CRTC_InternalState.HCount)<<1);

        /* get screen scrolling */
        Addr = (unsigned long)(((LocalMA & (0x03000<<1))<<1) | (LocalMA & (0x03ff<<1)));

        /* take address, and put in vertical line count in place of these 3 bits. */
        Addr |= CRTC_InternalState.RasterMA;

        GraphicsWord = ((Z80MemoryBase[(unsigned long)(Addr)])<<8)
                                        | (Z80MemoryBase[(unsigned long)(Addr+1)]);

        Render_TrueColourRGB_PutDataWord(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, GraphicsWord, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}

void    CRTC_GetGraphicsDataCPC_Paletted(void)
{
        unsigned short Addr;
        unsigned short LocalMA;
        unsigned long GraphicsWord;

        /* CPC version */

        LocalMA = (unsigned short)(CRTC_InternalState.MALine + CRTC_InternalState.HCount);

        /* get screen scrolling */
        Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));

        /* take address, and put in vertical line count in place of these 3 bits. */
        Addr |= CRTC_InternalState.RasterMA;


        GraphicsWord = ((Z80MemoryBase[(unsigned long)(Addr)])<<8)
                                        | (Z80MemoryBase[(unsigned long)(Addr+1)]);

        Render_Paletted_PutDataWord(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, GraphicsWord, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}



/* only does vertical soft scroll at this time */
void    CRTC_GetGraphicsDataPLUS_Paletted(void)
{
        unsigned short Addr;
        unsigned short LocalMA;
        unsigned long Mask;

        LocalMA = (unsigned short)(ASICCRTC_MALine + CRTC_InternalState.HCount);

        /* get screen scrolling */
        Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));

        /* take address, and put in vertical line count in place of these 3 bits. */
        Addr |= ASIC_RasterMA;

        /* shift up previous 16 bits of data */
        CRTC_InternalState.GraphicsLong = CRTC_InternalState.GraphicsLong<<16;

        /* add in new 16 bits of data */
        CRTC_InternalState.GraphicsLong = CRTC_InternalState.GraphicsLong |
                                        ((Z80MemoryBase[(unsigned long)(Addr)])<<8)
                                        | (Z80MemoryBase[(unsigned long)(Addr+1)]);

        /* Line, Column, ActualX, ActualY */
        Mask = ASIC_BuildDisplayReturnMaskWithPixels(ASICCRTC_Line /*VisibleRasterCount*/,CRTC_InternalState.HCount, /*MonitorHorizontalCount, MonitorScanLineCount,*/CRTC_InternalState.Pixels);

        Render_Paletted_PutDataWordPLUS(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.GraphicsLong, CRTC_InternalState.Monitor_State.MonitorScanLineCount, Mask,CRTC_InternalState.Pixels);
}

void    CRTC_GetGraphicsDataPLUS_TrueColour(void)
{
        unsigned short Addr;
        unsigned short LocalMA;
        unsigned long Mask;

        LocalMA = (unsigned short)(ASICCRTC_MALine + CRTC_InternalState.HCount);

        /* get screen scrolling */
        Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));

        /* take address, and put in vertical line count in place of these 3 bits. */
        Addr |= ASIC_RasterMA;

        /* shift up previous 16 bits of data */
        CRTC_InternalState.GraphicsLong = CRTC_InternalState.GraphicsLong<<16;

        /* add in new 16 bits of data */
        CRTC_InternalState.GraphicsLong = CRTC_InternalState.GraphicsLong |
                                        ((Z80MemoryBase[(unsigned long)(Addr)])<<8)
                                        | (Z80MemoryBase[(unsigned long)(Addr+1)]);

	   /* Line, Column, ActualX, ActualY */
		Mask = ASIC_BuildDisplayReturnMaskWithPixels(ASICCRTC_Line /*VisibleRasterCount*/,CRTC_InternalState.HCount, /*MonitorHorizontalCount, MonitorScanLineCount,*/CRTC_InternalState.Pixels);

/*		if (Mask==0x0ffffffff)
		{
			Render_TrueColourRGB_PutDataWord(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.GraphicsLong, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
		}
		else
		{
*/
		Render_TrueColourRGB_PutDataWordPLUS(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.GraphicsLong, CRTC_InternalState.Monitor_State.MonitorScanLineCount, Mask,CRTC_InternalState.Pixels);
/*		} */
}





void    CRTC_RenderSync_Paletted(void)
{
        Render_Paletted_PutSync(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}

void    CRTC_RenderSync_TrueColour(void)
{
        Render_TrueColourRGB_PutSync(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.Monitor_State.MonitorScanLineCount);
}

/* vertical count:
 vertical total - vertical sync position
 horizontal count:
 horizontal total - horizontal sync position

 Vertical Line Count, VerticalCharCount, MonitorHorizontalCount
 select graphics to pull out
*/
/*unsigned long NewMA; */
/*
void    CRTC_SetMA(int NewMA)
{
        MA = NewMA;
        MALine = MA;

        ASICCRTC_RasterLine = CRTC_InternalState.RasterCounter;
        ASICCRTC_MALine = MALine;

}
*/
/*void  CRTC_SetMAReload(int NewMAToSet)
{
      NewMA = NewMAToSet;
}
*/

/*---------------------------------------------------------------------------*/

#define GET_MA  \
        (CRTCRegisters[12]<<8) | (CRTCRegisters[13])

/*static int Mode = -1; */


#define MONITOR_VSYNC_COUNT	(24+1)

/* executed when Hsync is triggered by CRTC */
void CRTC_DoHsync(void)
{
	/* has vsync state changed? */
	if (((CRTC_InternalState.CRTC_Flags^CRTC_InternalState.CRTC_FlagsAtLastHsync) & CRTC_VS_FLAG)!=0)
	{
		if ((CRTC_InternalState.CRTC_Flags & CRTC_VS_FLAG)!=0)
		{

			/* vsync state has changed since last HSYNC */
			CRTC_InternalState.Monitor_State.MonitorFlags |= MONITOR_IN_VSYNC;
			CRTC_InternalState.Monitor_State.MonitorVsyncCount = MONITOR_VSYNC_COUNT;
			CRTC_SetRenderingFunction();
#ifdef SIMPLE_MONITOR_EMULATION
           /* monitor vsync */
            CRTC_InternalState.Monitor_State.MonitorFlags |= MONITOR_VSYNC_SYNC;
#endif

			/* enable interrupt synchronisation */
/*			CRTC_InternalState.GA_State.GA_Flags |= GA_INT_SYNC_FLAG;
			CRTC_InternalState.GA_State.InterruptSyncCount = 0;
*/
			GateArray_TriggerVsyncSynchronisation();
		}
	}

	/* store new state */
	CRTC_InternalState.CRTC_FlagsAtLastHsync = CRTC_InternalState.CRTC_Flags;


        /* The "InMonitorVsync" is used to render black where
        the Monitor Vsync is active. In some demos such as the
        TwinBlast demo this is very obvious. By reproducing this
        effect we can see this demo screen reproduced exactly as seen */
        if (CRTC_InternalState.Monitor_State.MonitorFlags & MONITOR_IN_VSYNC)
        {
                CRTC_InternalState.Monitor_State.MonitorVsyncCount--;

                if (CRTC_InternalState.Monitor_State.MonitorVsyncCount==0)
                {
                        CRTC_InternalState.Monitor_State.MonitorFlags &= ~MONITOR_IN_VSYNC;

                        CRTC_SetRenderingFunction();
                }
        }


        /* The GA takes the CRTC VSYNC and CRTC HSYNC and generates
         the GA VSYNC which is sent to the monitor.
        */

        /* Maybe we should be using this to synchronise the screen with.
         The effect will be to only shift the screen up or down a bit.
		 */
/*      if (GA_VSyncActive)
        {
                GA_VSyncCounter++;

                if (GA_VSyncCounter == GA_VSyncWidth)
                {
                        GA_VSyncActive = FALSE;

                }
        }
*/


	/* are we operating in CPC Plus mode ? */
	if (CPCHardware==CPC_HW_CPCPLUS)
	{
			/* yes. See if ASIC interrupts are required */
			ASIC_HSync(CRTC_InternalState.LineCounter, CRTC_InternalState.RasterCounter);
	}

	GateArray_Update();

	if (CPCHardware==CPC_HW_KCCOMPACT)
	{
		KCC_Update();
	}
}

/*------------------------------------------------------------------------------*/

static void     CRTC_InitVsync(void)
{
	/* CRTC type 2? */
	if (CRTC_InternalState.CRTC_Type==2)
	{
		/* if hsync is active, don't let vsync start */
		if (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)
		{
			return;
		}
	}

	if (!(CRTC_InternalState.CRTC_Flags & CRTC_VSCNT_FLAG))
	{
		CRTC_InternalState.VerticalSyncCount = 0;
		CRTC_SetFlag(CRTC_VSCNT_FLAG);
	}

#if 0
	/* it has not been triggered.. */
	if (!(CRTC_InternalState.CRTC_Flags & CRTC_VSYNC_TRIGGERED_FLAG))
	{
		/* re-set counter only if it is active */
		if (!(CRTC_InternalState.CRTC_Flags & CRTC_VSCNT_FLAG))
		{
			/* counter is not active! */

			CRTC_SetFlag(CRTC_VSYNC_TRIGGERED_FLAG);

			/* reset vertical sync count */
			CRTC_InternalState.VerticalSyncCount=0;

			/* enable counter */
			CRTC_SetFlag(CRTC_VSCNT_FLAG);


			CRTC_InterlaceControl_VsyncStart();


		}
	}
#endif
}

/*static void CRTC_RenderCycles(); */

/* depending on HDisp, VDisp, Reg8, and Syncs, set the rendering function */
static void     CRTC_SetRenderingFunction(void)
{
/*	int PreviousRenderType = CRTC_InternalState.CRTC_RenderType; */

#if 0

    /* set graphics rendering function - either graphics or border */
    if (
		(CRTC_InternalState.CRTC_Flags & CRTC_HDISP_FLAG) &&
		(CRTC_InternalState.CRTC_Flags & CRTC_VDISP_FLAG) &&
		(!(CRTC_InternalState.CRTC_Flags & CRTC_R8DT_FLAG))
		)
    {
		/* render graphics */
       CRTC_InternalState.CRTC_RenderType = CRTC_RENDER_GRAPHICS;
    }
    else
    {
		/* render border */
        CRTC_InternalState.CRTC_RenderType = CRTC_RENDER_BORDER;
    }
#endif
    /* set graphics rendering function - either graphics or border */
    if (
		((CRTC_InternalState.CRTC_Flags & (CRTC_HDISP_FLAG | CRTC_VDISP_FLAG | CRTC_R8DT_FLAG))==(CRTC_HDISP_FLAG | CRTC_VDISP_FLAG))
		)
    {
		/* render graphics */
       CRTC_InternalState.CRTC_RenderType = CRTC_RENDER_GRAPHICS;
    }
    else
    {
		/* render border */
        CRTC_InternalState.CRTC_RenderType = CRTC_RENDER_BORDER;
    }

    /* change rendering function if we are in vsync or hsync, or
    reg 8 is set to max delay + ASIC extend border is set */
    if ((CRTC_InternalState.Monitor_State.MonitorFlags & MONITOR_IN_VSYNC) || (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG) || ASICCRTC_BlackDisplay)
    {
		/* render sync */
        CRTC_InternalState.CRTC_RenderType = CRTC_RENDER_SYNC;
    }

/*	if (PreviousRenderType!=CRTC_InternalState.CRTC_RenderType)
	{
		CRTC_NextRenderStage(0);
	}
*/
}

static void CRTC_DoVerticalSyncCounter(void)
{
    /* are we counting vertical syncs? */
    if (CRTC_InternalState.CRTC_Flags & CRTC_VSCNT_FLAG)
    {
        /* update vertical sync counter */
        CRTC_InternalState.VerticalSyncCount++;

        /* if vertical sync count = vertical sync width then
         stop vertical sync */
        if (CRTC_InternalState.VerticalSyncCount>=CRTC_InternalState.VerticalSyncWidth)
        {
			/* clear counter */
			CRTC_InternalState.VerticalSyncCount=0;

			/* clear counter */
            CRTC_ClearFlag(CRTC_VSCNT_FLAG);
        }
    }
}

/* appears that on crtc type 0 and type 3, Vertical Sync width can be reprogrammed
while it is active. The Vertical Sync Counter is 4-bit. Comparison for both appears to be equal! */
static void CRTC3_DoVerticalSyncCounter(void)
{
    /* are we counting vertical syncs? */
    if (CRTC_InternalState.CRTC_Flags & CRTC_VSCNT_FLAG)
    {
        /* update vertical sync counter */
        CRTC_InternalState.VerticalSyncCount=(CRTC_InternalState.VerticalSyncCount+1)&0x0f;

        /* if vertical sync count = vertical sync width then
         stop vertical sync */
        if (CRTC_InternalState.VerticalSyncCount==(CRTC_InternalState.VerticalSyncWidth & 0x0f))
        {
			CRTC_InternalState.VerticalSyncCount=0;

            CRTC_ClearFlag(CRTC_VSCNT_FLAG);
        }
    }
}


static BOOL     ASIC_DoScreenSplit = FALSE;
static BOOL ASIC_DoScreenSplitDelayed = FALSE;

static void ASICCRTC_GenerateLineNumber(void)
{
        /* generate line number for sprites etc */
        ASICCRTC_Line = ((CRTC_InternalState.LineCounter<<3) | (CRTC_InternalState.RasterCounter & 0x07));
}

/* do functions required when Vertical Scroll has been set */
void    ASICCRTC_SetSoftScroll(int SoftScroll)
{
        ASICCRTC_SoftScroll = (unsigned char)SoftScroll;

        ASICCRTC_VerticalSoftScroll = (unsigned char)((SoftScroll>>4) & 0x07);

        ASICCRTC_RasterLine = (unsigned char)(((CRTC_InternalState.RasterCounter + ASICCRTC_VerticalSoftScroll)&0x07));

        /* update HStart and HEnd */
        CRTC_DoReg1();
}

/* do functions required at VTot */
static void ASICCRTC_VTot(void)
{
        /* following assumes that the raster counter */
        /* is reloaded at VTot and that scroll cannot be changed */
        /* until next frame */
        if (CPCHardware==CPC_HW_CPCPLUS)
        {
/*              VisibleRasterCount = 0; */

                ASICCRTC_RasterLine = ASICCRTC_VerticalSoftScroll;
                ASICCRTC_MALine = CRTC_InternalState.MALine;
        }
}

void ASICCRTC_ScreenSplit(void)
{
        if (CPCHardware==CPC_HW_CPCPLUS)
        {

                /* this works if scroll is 0,1,2,3,4,5 or 6.
                 When scroll is 7, then it doesn't do the
                 split fault. At a guess, it does do it,
                 but the screen address is also set
                 by the scrolling hardware for the next char
                 and the error is not reproduced.

                 The fault doesn't appear when there is
                 a Vertical Adjust, because the raster count
                 will be different.
				*/
                if (ASIC_DoScreenSplit == TRUE)
                {
#ifdef TRACE_HW
                        Trace_Hw("SPLIT applied, SSA", ASIC_GetSSA(), 0);
#endif
                        ASIC_DoScreenSplit = FALSE;

                        CRTC_InternalState.MA = ASIC_GetSSA();
                        CRTC_InternalState.MALine = CRTC_InternalState.MA;

                        /*ASICCRTC_RasterLine = CRTC_InternalState.RasterCounter; */
                        ASICCRTC_MALine = CRTC_InternalState.MALine;
                }

                if (ASIC_DoScreenSplitDelayed)
                {
                        ASIC_DoScreenSplitDelayed = FALSE;
                        ASIC_DoScreenSplit = TRUE;
                }

                if (ASIC_RasterSplitLineMatch(CRTC_InternalState.LineCounter, CRTC_InternalState.RasterCounter))
                {
#ifdef TRACE_HW
                        Trace_Hw("SPLIT match", CRTC_InternalState.LineCounter, CRTC_InternalState.RasterCounter);
#endif
                        if (!(CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG))
                        {
/*                              if (!ASIC_RasterLineMatch) */
                                {
                                        ASIC_DoScreenSplit = TRUE;
                                }
                        }
                        else
                        {
                                /*if (!ASIC_RasterLineMatch)*/
                                {
                                        ASIC_DoScreenSplitDelayed = TRUE;
                                }
                        }
                }

        }
}


/********************************/
/* CRTC type 3 - CPC+ ASIC CRTC */
/********************************/

void    ASICCRTC_MaxRasterMatch(void)
{
     CRTC_ClearFlag(CRTC_MR_FLAG);

     if (CRTC_InternalState.RasterCounter>=CRTCRegisters[9])
     {
        CRTC_SetFlag(CRTC_MR_FLAG);
     }
}

/* cannot update reg 7 and get it to start mid line...?
 reg 7 must be changed before line 0 starts!
*/

/* ASIC CRTC Update State */
static void ASICCRTC_UpdateState(int RegIndex)
{
  switch (RegIndex)
  {
		case 12:
		{
			 /* With CPC Plus, bit 3 of register 12 determines
				if bit 7 of printer data is 1 or 0 */
			Printer_SetDataBit7State((CRTCRegisters[12]>>3) & 1);
		}
		break;

		case 6:
		{
			if (CRTC_InternalState.RasterCounter>=CRTCRegisters[9])
			{
				CRTC_DoLineChecks();
			}
		}
		break;

		case 7:
		{
			CRTC_DoLineChecks();
		}
		break;


		case 1:
		{
			CRTC_DoReg1();
		}
		break;

		case 8:
		{
			CRTC_DoReg8();
		}
		break;

		case 3:
		{
			CRTC_DoReg3();
		}
		break;


		case 9:
		{

            if (CRTC_InternalState.HCount!=CRTCRegisters[0])
            {
                    /* CRTC_InternalState.RasterCounter>=CRTC_REG9, Not latched */
                    if (CRTC_InternalState.RasterCounter>=CRTCRegisters[9])
                    {
                            CRTC_SetFlag(CRTC_MR_FLAG);

                            if (CRTC_InternalState.LineCounter==CRTCRegisters[4])
                            {
                                    CRTC_SetFlag(CRTC_VTOT_FLAG);
                            }
                    }
                    else
                    {
                            if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
                            {
                                    /* was max raster set? */
                                    if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                                    {
                                            /* we were going to end the frame - but don't!*/
                                            CRTC_ClearFlag(CRTC_VTOT_FLAG);
                                    }
                            }

							CRTC_ClearFlag(CRTC_MR_FLAG);
                    }
            }
		}
		break;

		case 4:
		{
            /* not sure if should be equals or greater.. */
            if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
            {
                    if (CRTC_InternalState.HCount!=CRTCRegisters[0])
                    {
                            if (CRTC_InternalState.LineCounter >= CRTCRegisters[4])
                            {
                                    CRTC_SetFlag(CRTC_VTOT_FLAG);
                            }
                            else
                            {
                                    CRTC_ClearFlag(CRTC_VTOT_FLAG);
                            }
                    }
            }
		}
		break;

		default:
			break;

   }

}

static void ASICCRTC_RestartFrame(void)
{

		CRTC_InternalState.HDispAdd= 0;
        CRTC_InternalState.MA = GET_MA;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;

        CRTC_InternalState.MAStore = CRTC_InternalState.MALine;

        CRTC_InternalState.RasterCounter = 0;
        CRTC_InternalState.LineCounter = 0;

        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                CRTC_InternalState.RasterCounter = CRTC_InternalState.Frame;
        }
        else
        {
                CRTC_InternalState.RasterCounter = 0;
        }

        ASICCRTC_VTot();

        CRTC_SetFlag(CRTC_VDISP_FLAG);

        CRTC_SetRenderingFunction();

        CRTC_DoLineChecks();
}


/* executed for each complete line done by the CRTC */
void    ASICCRTC_DoLine(void)
{

        ASICCRTC_RasterLine = (unsigned char)((ASICCRTC_RasterLine + 1) & 0x07);

        if (CRTC_InternalState.InterlaceAndVideoMode!=3)
        {
                /* increment raster counter */
                CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter + 1) & 0x01f);
        }
        else
        {
                CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter + 2) & 0x01f);
        }


        /* update lines after VSYNC count - DEBUG */
/*        CRTC_InternalState.Monitor_State.LinesAfterVsync++; */

		CRTC3_DoVerticalSyncCounter();

        if (ASIC_RasterLineMatch == TRUE)
        {
                ASIC_RasterLineMatch = FALSE;

                ASICCRTC_MALine += CRTC_InternalState.HDispAdd;
        }


        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
/*			CRTC_ClearFlag(CRTC_VSYNC_TRIGGERED_FLAG); */

			CRTC_ClearFlag(CRTC_MR_FLAG);

                if (CRTC_InternalState.InterlaceAndVideoMode == 3)
                {
                        if (CRTCRegisters[9] & 1)
                        {
                                /* MaxRaster is odd */
                                CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter & 0x01)^ 0x01);
                        }
                        else
                        {
                                /* MaxRaster is even */
                                CRTC_InternalState.RasterCounter = (unsigned char)(CRTC_InternalState.RasterCounter & 0x01);
                        }
                }
                else
                {
                        CRTC_InternalState.RasterCounter = 0;
                }

                CRTC_InternalState.MALine += CRTC_InternalState.HDispAdd;
                /*MALine = MAStore; */

                if (ASICCRTC_VerticalSoftScroll==0)
                {
                        ASICCRTC_MALine += CRTC_InternalState.HDispAdd;
                }

                /* if we are to restart the frame, do not increment counter */
                if (!(CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG))
                {
                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);

                        /*CRTC_DoLineChecks(); */
                }

                /* following assumes that the raster counter */
                /* is reloaded at VTot and that scroll cannot be changed */
                /* until next frame */
                if (CPCHardware==CPC_HW_CPCPLUS)
                {
                        ASICCRTC_RasterLine = ASICCRTC_VerticalSoftScroll;
                }
        }


        /* are we in vertical adjust ? */
        if (CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)
        {
                /* vertical adjust matches counter? */
                if (CRTC_InternalState.RasterCounter>=CRTCRegisters[5])
                {
			CRTC_ClearFlag(CRTC_VADJ_FLAG);

                        ASICCRTC_RestartFrame();
                }
        }




        if (CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG)
        {
		CRTC_ClearFlag(CRTC_VTOT_FLAG);

                CRTC_InternalState.Frame ^= 0x01;

                /* is it active? i.e. VertAdjust!=0 */
                if (CRTCRegisters[5]!=0)
                {
                        /* yes */
                        CRTC_InternalState.VertAdjustCount = 0;
                        CRTC_SetFlag(CRTC_VADJ_FLAG);
		}
                else
                {
                        /* restart frame */

                        ASICCRTC_RestartFrame();
                }
        }



        if (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG))
        {
                if (CRTC_InternalState.RasterCounter>=CRTCRegisters[9])
                {
                        if (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG))
                        {
                                if (CRTC_InternalState.LineCounter >= CRTCRegisters[4])
                                {
                                        /* Vtot match too */

                                        CRTC_SetFlag(CRTC_VTOT_FLAG);

                                }
                        }
                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }
        if ((ASICCRTC_VerticalSoftScroll!=0) && (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)))
        {
                if ((ASICCRTC_RasterLine>=CRTCRegisters[9]) || (ASICCRTC_RasterLine==7))
                {
                        ASIC_RasterLineMatch = TRUE;
                }
        }

        ASICCRTC_ScreenSplit();

        CRTC_InternalState.RasterMA = (CRTC_InternalState.RasterCounter & 0x07)<<11;
		ASIC_RasterMA = ((ASICCRTC_RasterLine & 0x07)<<11);

        ASICCRTC_GenerateLineNumber();

		CRTC_DoLineChecks();

}

/********************************/
/* CRTC type 0 - HD6845S/UM6845 */
/********************************/

static void CRTC0_UpdateState(int RegIndex)
{
  switch (RegIndex)
  {
	  case 1:
          CRTC_DoReg1();
		  break;

	  case 3:
          CRTC_DoReg3();
		  break;

	  case 8:
		  CRTC_DoReg8();
		  break;

	  case 6:
		  CRTC_DoLineChecks();
		  break;

	  case 9:
            /* Reg 9 uses == compare, reg 9 latched! */
            if ((CRTC_InternalState.RasterCounter==CRTCRegisters[9]) &&
				(CRTC_InternalState.HCount<=(CRTCRegisters[0]<<1)))
            {
                    CRTC_SetFlag(CRTC_MR_FLAG);
            }
            else
            {
                    CRTC_ClearFlag(CRTC_MR_FLAG);

            }
			break;

	  default:
		  break;
  }

}

static void CRTC0_RestartFrame(void)
{

        CRTC_InternalState.MA = GET_MA;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;
        /*MAColumn = 0; */
        CRTC_InternalState.RasterCounter = 0;
        CRTC_InternalState.LineCounter = 0;

        CRTC_InternalState.MAStore = GET_MA;
		CRTC_InternalState.HDispAdd = 0;

        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                CRTC_InternalState.RasterCounter = CRTC_InternalState.Frame;
        }
        else
        {
                CRTC_InternalState.RasterCounter = 0;
        }

        ASICCRTC_VTot();

        CRTC_SetFlag(CRTC_VDISP_FLAG);

        CRTC_SetRenderingFunction();

        CRTC_DoLineChecks();


		/* on type 0, the first line is always visible */

#ifdef HD6845S
		/* if type 0 is a HD6845S */
		CRTC_SetFlag(CRTC_VDISP_FLAG);
#endif

}

void    CRTC0_MaxRasterMatch(void)
{
		CRTC_ClearFlag(CRTC_MR_FLAG);

        if (CRTC_InternalState.InterlaceAndVideoMode==3)
        {
                if (CRTC_InternalState.RasterCounter == ((CRTCRegisters[9]>>1) +
                        ((CRTC_InternalState.LineCounter^CRTC_InternalState.Frame) & CRTCRegisters[9] & 0x01)))
                {

                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }
        else
        {

              if (CRTC_InternalState.RasterCounter == CRTCRegisters[9])
              {
                      CRTC_SetFlag(CRTC_MR_FLAG);
              }
        }
}


/* executed for each complete line done by the CRTC */
void    CRTC0_DoLine(void)
{
	/* on type 0 do line 6 check each line */
        ASICCRTC_RasterLine = (unsigned char)((ASICCRTC_RasterLine + 1) & 0x07);

/*      if (InterlaceAndVideoMode!=3)
      {
*/
		/* increment raster counter */
                CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter + 1) & 0x01f);
/*      }
      else
      {
              CRTC_InternalState.RasterCounter = (CRTC_InternalState.RasterCounter + 2) & 0x01f;
      }
*/



		CRTC3_DoVerticalSyncCounter();

        if (ASIC_RasterLineMatch == TRUE)
        {
                ASIC_RasterLineMatch = FALSE;

                ASICCRTC_MALine +=CRTC_InternalState.HDispAdd;
        }


        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
/*			CRTC_ClearFlag(CRTC_VSYNC_TRIGGERED_FLAG); */

				CRTC_ClearFlag(CRTC_MR_FLAG);

                /*if (InterlaceAndVideoMode!=3) */
                {
                        CRTC_InternalState.RasterCounter = 0;
                }
        /*else
              {
                      if (CRTCRegisters[9] & 1)
                      {
                               MaxRaster is odd,  start raster count on zero.
                              CRTC_InternalState.RasterCounter = (CRTC_InternalState.RasterCounter & 0x01)^ 0x01;
                      }
                      else
                     {
                               MaxRaster is even, start it at zero
                              CRTC_InternalState.RasterCounter = CRTC_InternalState.RasterCounter & 0x01;
                      }
              }
*/

                CRTC_InternalState.MALine +=CRTC_InternalState.HDispAdd;

                if (ASICCRTC_VerticalSoftScroll==0)
                {
                        ASICCRTC_MALine += CRTC_InternalState.HDispAdd;
                }

                if (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG))
                {
                        if (!(CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG))
                        {
                                CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);
                        }
                }

                /* following assumes that the raster counter */
                /* is reloaded at VTot and that scroll cannot be changed */
                /* until next frame */
                if (CPCHardware==CPC_HW_CPCPLUS)
                {
                        ASICCRTC_RasterLine = ASICCRTC_VerticalSoftScroll;
                }

        }





        /* are we in vertical adjust ? */
        if (CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)
        {
                CRTC_InternalState.VertAdjustCount = (unsigned char)((CRTC_InternalState.VertAdjustCount+1) & 0x01f);

                /* vertical adjust matches counter? */
                if (CRTC_InternalState.VertAdjustCount==CRTCRegisters[5])
                {
                        CRTC_ClearFlag(CRTC_VADJ_FLAG);

                        CRTC0_RestartFrame();
                }
        }

        if (CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG)
        {
				CRTC_ClearFlag(CRTC_VTOT_FLAG);

                /* toggle frame */
                CRTC_InternalState.Frame ^= 0x01;

                /* is it active? i.e. VertAdjust!=0 */
                if (CRTCRegisters[5]!=0)
                {
                        /* yes */
                        CRTC_InternalState.VertAdjustCount = 0;
                        CRTC_SetFlag(CRTC_VADJ_FLAG);

                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter + 1) & 0x07f);
                }
                else
                {
                        /* restart frame */

                        CRTC0_RestartFrame();
                }
        }

        CRTC0_MaxRasterMatch();

        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
                if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                {
                        CRTC_SetFlag(CRTC_VTOT_FLAG);
                }
        }


		CRTC_DoLineChecks();


        if ((ASICCRTC_VerticalSoftScroll!=0) && (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)))
        {
                if ((ASICCRTC_RasterLine>=CRTCRegisters[9]) || (ASICCRTC_RasterLine==7))
                {
                        ASIC_RasterLineMatch = TRUE;
                }
        }

        ASICCRTC_ScreenSplit();


        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                /* if R9 is odd, this will change between 0 or 1 */
                int Bit0 =      ((CRTC_InternalState.LineCounter^CRTC_InternalState.Frame) & CRTCRegisters[9] & 0x01) |
                /* if R9 is even, we want Frame */
                (((CRTCRegisters[9] & 0x01)^0x01) & CRTC_InternalState.Frame);

                CRTC_InternalState.RasterMA = (CRTC_InternalState.RasterCounter<<1) | Bit0;
        }
        else
        {
                CRTC_InternalState.RasterMA = CRTC_InternalState.RasterCounter;
        }

        CRTC_InternalState.RasterMA = (CRTC_InternalState.RasterMA & 0x07)<<11;
		ASIC_RasterMA = ((ASICCRTC_RasterLine & 0x07)<<11);

        ASICCRTC_GenerateLineNumber();
}

/*************************/
/* CRTC type 1 - UM6845R */
/*************************/

static BOOL	CRTC1_HTotMatch(void)
{
	if (
		(CRTC_InternalState.HCount == CRTCRegisters[0]) ||
		(CRTC_InternalState.HCount == (CRTCRegisters[0] & 0x0fe))
		)
	{
		return TRUE;
	}

	return FALSE;
}



static void CRTC1_UpdateState(int RegIndex)
{
  switch (RegIndex)
  {
		case 0:
		{
			if (!CRTC1_HTotMatch())
            {
                    CRTC_SetFlag(CRTC_HTOT_FLAG);
            }
            else
            {
                    CRTC_ClearFlag(CRTC_HTOT_FLAG);
            }
		}
		break;

		case 7:
		{
         CRTC_DoLineChecks();
		}
		break;

        /* horizontal and vertical sync width registers */
        case 3:
        {
                CRTC_DoReg3();
        }
        break;

        case 8:
        {
                CRTC_DoReg8();
        }
        break;

        case 1:
        {
                CRTC_DoReg1();
        }
        break;

		case 6:
		{
			/* if type 1, we can change reg 6 at any time,and
			it takes effect*/
			CRTC_DoLineChecks();
		}
		break;

		case 9:
		{

		    if (!CRTC1_HTotMatch())
            {
                    if (CRTC_InternalState.RasterCounter==CRTCRegisters[9])
                    {
                            CRTC_SetFlag(CRTC_MR_FLAG);

                            if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                            {
                                    CRTC_SetFlag(CRTC_VTOT_FLAG);
                            }
                    }
                    else
                    {
                            if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
                            {
								if (!CRTC1_HTotMatch())
							   {
                                            if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                                            {
												CRTC_ClearFlag(CRTC_VTOT_FLAG);
                                            }
                                    }
                            }

                            CRTC_ClearFlag(CRTC_MR_FLAG);
					}
            }
		}
		break;

		case 4:
		{
            if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
            {
				    if (!CRTC1_HTotMatch())
	                {
                            if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                            {
                                    CRTC_SetFlag(CRTC_VTOT_FLAG);
                            }
                            else
                            {
								CRTC_ClearFlag(CRTC_VTOT_FLAG);
                            }
                    }
            }
		}
		break;

		default:
			break;
	}
}

static void CRTC1_RestartFrame(void)
{

        CRTC_InternalState.MA = GET_MA;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;
        CRTC_InternalState.MAStore = GET_MA;
		CRTC_InternalState.HDispAdd = 0;

        CRTC_InternalState.LineCounter = 0;
	    CRTC_InternalState.RasterCounter = 0;

        ASICCRTC_VTot();

        CRTC_SetFlag(CRTC_VDISP_FLAG);

        CRTC_SetRenderingFunction();

        CRTC_DoLineChecks();



/*        VertAdjustPush = CRTCRegisters[5]; */

        CRTC_InternalState.MA = GET_MA;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;
        CRTC_InternalState.RasterCounter = 0;
        CRTC_InternalState.LineCounter = 0;


        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                CRTC_InternalState.RasterCounter = CRTC_InternalState.Frame;
        }
        else
        {
                CRTC_InternalState.RasterCounter = 0;
        }

        ASICCRTC_VTot();

        CRTC_SetFlag(CRTC_VDISP_FLAG);

        CRTC_SetRenderingFunction();

        CRTC_DoLineChecks();

}


void	CRTC1_MaxRasterMatch(void)
{
        CRTC_ClearFlag(CRTC_MR_FLAG);

		if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                /* in interlace sync and video mode, the raster counter increments by 1,
                and the RA output is adjusted. This compares 1/2R9 to CRTC_InternalState.RasterCounter. */
                if (CRTC_InternalState.RasterCounter==(CRTCRegisters[9]>>1))
                {
                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }
        else
        {
                if (CRTC_InternalState.RasterCounter==CRTCRegisters[9])
                {

                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }

}





/* on CRTC1, vsync of 40 only accepted if bc00,5 is 9!! */
/* check that if 39 is programmed with bc00,5==0 no vsync is generated */

/* executed for each complete line done by the CRTC */
void    CRTC1_DoLine(void)
{
        ASICCRTC_RasterLine = (unsigned char)((ASICCRTC_RasterLine + 1) & 0x07);

        /* increment raster counter */
        CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter + 1) & 0x01f);


        /* update lines after VSYNC count - used to handle multiple VSYNCs
        per frame*/
/*        CRTC_InternalState.Monitor_State.LinesAfterVsync++; */

		CRTC3_DoVerticalSyncCounter();

        if (ASIC_RasterLineMatch == TRUE)
        {
                ASIC_RasterLineMatch = FALSE;

                ASICCRTC_MALine = CRTC_InternalState.MAStore;
        }


        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {

				CRTC_ClearFlag(CRTC_MR_FLAG);

        /*      if (InterlaceAndVideoMode!=3)
              {
        */
                CRTC_InternalState.RasterCounter = 0;
        /*      }
              else
              {
                      CRTC_InternalState.RasterCounter = CRTC_InternalState.RasterCounter & 0x01;
              }
*/
                CRTC_InternalState.MALine = CRTC_InternalState.MAStore;


                if (ASICCRTC_VerticalSoftScroll==0)
                {
                        ASICCRTC_MALine+=CRTC_InternalState.HDispAdd;
                }

                if (!(CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG))
                {
                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);
                }

                /* following assumes that the raster counter */
                /* is reloaded at VTot and that scroll cannot be changed */
                /* until next frame */
                if (CPCHardware==CPC_HW_CPCPLUS)
                {
                        ASICCRTC_RasterLine = ASICCRTC_VerticalSoftScroll;
                }

        }





        /* are we in vertical adjust ? */
        if (CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)
        {
                CRTC_InternalState.VertAdjustCount = (unsigned char)((CRTC_InternalState.VertAdjustCount+1) & 0x01f);

                /* vertical adjust matches counter? */
                if (CRTC_InternalState.VertAdjustCount==CRTCRegisters[5])
                {
                        CRTC_ClearFlag(CRTC_VADJ_FLAG);
                        CRTC1_RestartFrame();

                }
        }


        /* on CRTC type 1, MA can be changed through char line 0 of frame,
        the address generated depends on MA and what the current RA is, this
        is done in the CRTC_WriteReg */
        if (CRTC_InternalState.LineCounter == 0)
        {
                CRTC_InternalState.MA = GET_MA;
                CRTC_InternalState.MALine = CRTC_InternalState.MA;
        }

        if (CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG)
        {
                CRTC_ClearFlag(CRTC_VTOT_FLAG);

                /* load vertical adjust */
                /*VertAdjust = CRTCRegisters[5]; */

                CRTC_InternalState.Frame ^= 0x01;

                /* is it active? i.e. VertAdjust!=0 */
                if (CRTCRegisters[5]!=0)
                {

                        /* yes */
                        CRTC_InternalState.VertAdjustCount = 0;
                        CRTC_SetFlag(CRTC_VADJ_FLAG);

                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);

                        /*CRTC_DoLineChecks(); */

                }
                else
                {
                        CRTC1_RestartFrame();
                }
        }

        /*
        if (CRTC_InternalState.RasterCounter > CRTCRegisters[9])
        {
                MaxRasterMatch = TRUE;

                if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                {
                        RestartFrame = TRUE;
                }
        }


        if (CRTC_InternalState.LineCounter > CRTCRegisters[4])
        {
                RestartFrame = TRUE;
        }
*/

        CRTC1_MaxRasterMatch();

        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
               if (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG))
                {
                        if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                        {
                                /* Vtot match too */

                                CRTC_SetFlag(CRTC_VTOT_FLAG);
                        }
                }
        }

		CRTC_DoLineChecks();


        if ((ASICCRTC_VerticalSoftScroll!=0) && (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)))
        {
                if ((ASICCRTC_RasterLine>=CRTCRegisters[9]) || (ASICCRTC_RasterLine==7))
                {
                        ASIC_RasterLineMatch = TRUE;
                }
        }

        ASICCRTC_ScreenSplit();

        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                CRTC_InternalState.RasterMA = ((CRTC_InternalState.RasterCounter<<1) | CRTC_InternalState.Frame);
        }
        else
        {
                CRTC_InternalState.RasterMA = CRTC_InternalState.RasterCounter;
        }

        CRTC_InternalState.RasterMA = (CRTC_InternalState.RasterMA & 0x07)<<11;
		ASIC_RasterMA = ((ASICCRTC_RasterLine & 0x07)<<11);

        ASICCRTC_GenerateLineNumber();
}

/*************************/
/* CRTC type 2 - MC6845P */
/*************************/

static void CRTC2_UpdateState(int RegIndex)
{
    /* registers that can be changing immediatly */
    switch (RegIndex)
    {

			case 7:
			{
             CRTC_DoLineChecks();
			}
			break;
            /* horizontal and vertical sync width registers */
            case 3:
            {
                    CRTC_DoReg3();
            }
            break;


            case 8:
            {
                    CRTC_DoReg8();
            }
            break;

            case 1:
            {
                    CRTC_DoReg1();
            }
            break;

            default:
                    break;
    }




}

static void CRTC2_RestartFrame(void)
{
	CRTC_InternalState.HDispAdd = 0;
	CRTC_InternalState.RasterCounter = 0;

        CRTC_InternalState.MA = GET_MA;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;

        CRTC_InternalState.LineCounter = 0;

        ASICCRTC_VTot();

        CRTC_SetFlag(CRTC_VDISP_FLAG);

        CRTC_SetRenderingFunction();

        CRTC_DoLineChecksCRTC2();
}


void	CRTC2_MaxRasterMatch(void)
{
        CRTC_ClearFlag(CRTC_MR_FLAG);

		if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                /* in interlace sync and video mode, the raster counter increments by 1,
                and the RA output is adjusted. This compares 1/2R9 to CRTC_InternalState.RasterCounter. */
                if (CRTC_InternalState.RasterCounter==(CRTCRegisters[9]>>1))
                {
                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }
        else
        {
                if (CRTC_InternalState.RasterCounter==CRTCRegisters[9])
                {
                        CRTC_SetFlag(CRTC_MR_FLAG);
                }
        }

}





/* on CRTC1, vsync of 40 only accepted if bc00,5 is 9!! */
/* check that if 39 is programmed with bc00,5==0 no vsync is generated */

/* executed for each complete line done by the CRTC */
void    CRTC2_DoLine(void)
{
        ASICCRTC_RasterLine = (unsigned char)((ASICCRTC_RasterLine + 1) & 0x07);

        /* increment raster counter */
        CRTC_InternalState.RasterCounter = (unsigned char)((CRTC_InternalState.RasterCounter + 1) & 0x01f);

        /* update lines after VSYNC count - used to handle multiple VSYNCs
        per frame*/
/*        CRTC_InternalState.Monitor_State.LinesAfterVsync++; */

		CRTC_DoVerticalSyncCounter();

        if (ASIC_RasterLineMatch == TRUE)
        {
                ASIC_RasterLineMatch = FALSE;

              ASICCRTC_MALine += CRTC_InternalState.HDispAdd;
/*                ASICCRTC_MALine = CRTC_InternalState.MAStore; */
        }


        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
/*			CRTC_ClearFlag(CRTC_VSYNC_TRIGGERED_FLAG); */

			CRTC_ClearFlag(CRTC_MR_FLAG);

            CRTC_InternalState.RasterCounter = 0;

                CRTC_InternalState.MALine += CRTC_InternalState.HDispAdd;

                if (ASICCRTC_VerticalSoftScroll==0)
                {
                        ASICCRTC_MALine+=CRTC_InternalState.HDispAdd;
                }

                if (!(CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG))
                {
                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);

                        CRTC_DoLineChecksCRTC2();
                }

                /* following assumes that the raster counter */
                /* is reloaded at VTot and that scroll cannot be changed */
                /* until next frame */
                if (CPCHardware==CPC_HW_CPCPLUS)
                {
                        ASICCRTC_RasterLine = ASICCRTC_VerticalSoftScroll;
                }

        }





        /* are we in vertical adjust ? */
        if (CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)
        {
                CRTC_InternalState.VertAdjustCount = (unsigned char)((CRTC_InternalState.VertAdjustCount+1) & 0x01f);

                /* vertical adjust matches counter? */
                if (CRTC_InternalState.VertAdjustCount==CRTCRegisters[5])
                {
                        CRTC_ClearFlag(CRTC_VADJ_FLAG);
                        CRTC2_RestartFrame();

                }
        }

        if (CRTC_InternalState.CRTC_Flags & CRTC_VTOT_FLAG)
        {
			CRTC_ClearFlag(CRTC_VTOT_FLAG);

                CRTC_InternalState.Frame ^= 0x01;

                /* is it active? i.e. VertAdjust!=0 */
                if (CRTCRegisters[5]!=0)
                {

                        /* yes */
                        CRTC_InternalState.VertAdjustCount = 0;
                        CRTC_SetFlag(CRTC_VADJ_FLAG);

                        CRTC_InternalState.LineCounter = (unsigned char)((CRTC_InternalState.LineCounter+1) & 0x07f);

                        CRTC_DoLineChecksCRTC2();

                }
                else
                {
                        CRTC2_RestartFrame();
                }
        }

        CRTC2_MaxRasterMatch();

        if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
        {
               if (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG))
                {
					if (CRTC_InternalState.InterlaceAndVideoMode == 3)
					{
						if ((CRTC_InternalState.LineCounter>>1) == CRTCRegisters[4])
						{
							CRTC_SetFlag(CRTC_VTOT_FLAG);
						}
					}
					else
					{

                        	if (CRTC_InternalState.LineCounter == CRTCRegisters[4])
                        	{
                                	/* Vtot match too */

                                	CRTC_SetFlag(CRTC_VTOT_FLAG);
                        	}
					}
                }
		}


        if ((ASICCRTC_VerticalSoftScroll!=0) && (!(CRTC_InternalState.CRTC_Flags & CRTC_VADJ_FLAG)))
        {
                if ((ASICCRTC_RasterLine>=CRTCRegisters[9]) || (ASICCRTC_RasterLine==7))
                {
                        ASIC_RasterLineMatch = TRUE;
                }
        }

        ASICCRTC_ScreenSplit();

        if (CRTC_InternalState.InterlaceAndVideoMode == 3)
        {
                CRTC_InternalState.RasterMA = ((CRTC_InternalState.RasterCounter<<1) | CRTC_InternalState.Frame);
        }
        else
        {
                CRTC_InternalState.RasterMA = CRTC_InternalState.RasterCounter;
        }

        CRTC_InternalState.RasterMA = (CRTC_InternalState.RasterMA & 0x07)<<11;
		ASIC_RasterMA = ((ASICCRTC_RasterLine & 0x07)<<11);


        ASICCRTC_GenerateLineNumber();
}





/* code that counts monitor position. If HSYNC occurs at right time,
goes onto next line ok */

void	CRTC_Monitor_NewFrame(void);

#ifdef SIMPLE_MONITOR_EMULATION

#ifndef NO_HFLYWHEEL
/* Horizontal flywheel (Arnold for Amiga). A real monitor's line oscillator averages the
   hsync timing over many lines instead of restarting on every pulse, so a game that
   alternates the hsync position each line (Pinball Dreams' 21st Century logo: lines of
   66 and 62 chars) still gets a straight picture. The beam period HFlyP and the phase
   HFlyU (beam start relative to the hsync, 1/16 char) follow the pulses with a limited
   step per line, like CPCEC. Drawing moves in whole chars (HFlyCells, with hysteresis).
   A steady hsync gives HFlyU near 0 and HFlyCells 0: exactly the old position. */
extern int Render_HShiftLine(int cells);
static int HFlyP = 64*16, HFlyU = 0, HFlyCells = 0;

static void CRTC_HFlyLine(int Chars)
{
	int Lu = Chars << 4;
	int d = Lu - HFlyP;
	int e, corr;

	if (d > 48 || d < -48)
	{
		/* not a steady line length (mode change, short-line trick): lock to it */
		HFlyP = Lu;
		HFlyU = 0;
		HFlyCells = 0;
		return;
	}
	HFlyP += (d + 4) >> 3;
	e = HFlyU + Lu - HFlyP;
	corr = e > 15 ? 5 : e > 5 ? 3 : e > 0 ? 1 : e < -15 ? -5 : e < -5 ? -3 : e < 0 ? -1 : 0;
	e -= corr;
	if (e > 64) e = 64; else if (e < -64) e = -64;
	HFlyU = e;
	if (e - (HFlyCells << 4) > 12 || e - (HFlyCells << 4) < -12)
		HFlyCells = (e + 8) >> 4;
}

static void CRTC_HFlyApply(void)
{
	int cells = HFlyCells;
	if (cells)
	{
		if (!Render_HShiftLine(cells))
			cells = 0;              /* very first row: nothing to the left of it */
		CRTC_InternalState.Monitor_State.MonitorHorizontalCount = (unsigned char)(cells & 0x3f);
	}
}
#endif

void    CRTC_NextMonitorLine()
{
    /* for monitor sync */
    CRTC_InternalState.Monitor_State.MonitorHorizontalCount = 0;

	CRTC_InternalState.Monitor_State.MonitorScanLineCount++;

#ifdef LESS_MULTS
	Render_NextLine();
#endif

    if (CRTC_InternalState.Monitor_State.MonitorScanLineCount>=(39*8))
    {
		CRTC_Monitor_NewFrame();
	}
#ifndef NO_HFLYWHEEL
	CRTC_HFlyApply();
#endif
}
#else

void    CRTC_NextMonitorLine(void)
{

	unsigned long ScanLineCount;

	/* update vsync retrace */
	if (CRTC_InternalState.Monitor_State.VSyncRetraceCount>0)
	{
		CRTC_InternalState.Monitor_State.VSyncRetraceCount--;
		return;
	}


	ScanLineCount = CRTC_InternalState.Monitor_State.MonitorScanLineCount;

	ScanLineCount++;

#ifdef LESS_MULTS
	Render_NextLine();
#endif

    if (ScanLineCount>=(39*8))
    {
			ScanLineCount = 0;

#ifdef LESS_MULTS
			Render_FirstLine();
#endif

	}


	CRTC_InternalState.Monitor_State.MonitorScanLineCount = ScanLineCount;
}
#endif


void	CRTC_MonitorReset(void)
{
	CRTC_InternalState.Monitor_State.CharsAfterHsync = 0;
	CRTC_InternalState.Monitor_State.HSyncRetraceCount = 0;
	CRTC_InternalState.Monitor_State.LinesAfterVsync = 0;
	CRTC_InternalState.Monitor_State.MonitorFlags = 0;
	CRTC_InternalState.Monitor_State.MonitorHorizontalCount = 0;
	CRTC_InternalState.Monitor_State.MonitorScanLineCount = 0;
	CRTC_InternalState.Monitor_State.MonitorVsyncCount = 0;
	CRTC_InternalState.Monitor_State.VSyncRetraceCount = 0;
}


void	CRTC_DoMonitorHsync(void)
{
/*	CRTC_InternalState.Monitor_State.MonitorFlags&=~MONITOR_IN_HSYNC; */

#ifndef NO_HFLYWHEEL
	CRTC_HFlyLine(CRTC_InternalState.Monitor_State.CharsAfterHsync);
#endif
	CRTC_InternalState.Monitor_State.CharsAfterHsync=0;

	CRTC_NextMonitorLine();
}

void	CRTC_Monitor_NewFrame(void)
{
		CRTC_InternalState.Monitor_State.MonitorScanLineCount = 0;

#ifdef LESS_MULTS
        Render_FirstLine();
#endif

#ifndef SIMPLE_MONITOR_EMULATION
	/* set vsync retrace */
	CRTC_InternalState.Monitor_State.VSyncRetraceCount = 312-Y_CRTC_LINE_HEIGHT;
#endif
}

/*
static int AccumulatedCycles;

void	CRTC_RenderCycles(void)
{
	int i;

    if (!CRTC_InternalState.DontRender)
    {
		if (AccumulatedCycles!=0)
		{
			for (i=0; i<AccumulatedCycles; i++)
			{
		        CRTC_InternalState.pCRTC_RenderFunction();
			}
		}
	}

	AccumulatedCycles = 0;
}
*/

/* 46 = hsync pos
62 long

 46, 6 chars hsync (52),10	 62 chars not ok
 46, 6 chars hsync (52),11	 63 chars ok
 46, 6 chars hsync (52),12	 64 chars ok
 46, 6 chars hsync (52),13	 65 chars ok
 46, 6 chars hsync (52),14	 66 chars ok
 46, 6 chars hsync (52),15	 67 chars not ok
*/
void	CRTC_StartMonitorHsync(void)
{
	/* start horizontal sync */
	CRTC_InternalState.Monitor_State.HSyncRetraceCount = 8;


/*	if (CRTC_InternalState.CRTC_Flags & CRTC_HS_Monitor_State.MonitorFlags & MONITOR_IN_HSYNC)
	{
		if (CRTC_InternalState.Monitor_State.HSyncRetraceCount>=CRTC_InternalState.GA_State.GA_HSyncWidth)
		{

			CRTC_InternalState.Monitor_State.HSyncRetraceCount = CRTC_InternalState.GA_State.GA_HSyncWidth;
		}
	}
*/

	/* zeroise counters */
	CRTC_InternalState.Monitor_State.MonitorHorizontalCount = 0;
	CRTC_InternalState.Monitor_State.CharsAfterHsync = 0;
	CRTC_InternalState.Monitor_State.MonitorFlags|=MONITOR_IN_HSYNC;

	CRTC_NextMonitorLine();
}

static void CRTC_InterlaceControl_SetupDelayedVsync(void)
{
	/* don't set VSYNC */

	/* set VSYNC at next HTOT/2 */
	CRTC_InternalState.CRTC_HalfHtotFlags = CRTC_VS_FLAG;
}

static void CRTC_InterlaceControl_FinishDelayedVsync(void)
{
	/* don't clear VSYNC now, clear VSYNC at next HTOT/2 */
	CRTC_InternalState.CRTC_HalfHtotFlags = 0;
}

/* setup a VSYNC to start at the beginning of the line */
static void CRTC_InterlaceControl_SetupStandardVsync(void)
{
	/* set VSYNC immediatly */
	CRTC_SetFlag(CRTC_VS_FLAG);

	/* keep VSYNC set at HTOT/2 */
	CRTC_InternalState.CRTC_HalfHtotFlags = CRTC_VS_FLAG;
}

static void CRTC_InterlaceControl_FinishStandardVsync(void)
{
	/* clear vsync */
	CRTC_ClearFlag(CRTC_VS_FLAG);
	/* no VSYNC on next HTOT/2 */
	CRTC_InternalState.CRTC_HalfHtotFlags = 0;
}

/* call when VSYNC has begun */
static void CRTC_InterlaceControl_VsyncStart(void)
{
	if ((CRTC_InternalState.InterlaceAndVideoMode & 1)==0)
	{
		/* no interlace */
		CRTC_InterlaceControl_SetupStandardVsync();
	}
	else
	{
		/* interlace */

		if (CRTC_InternalState.Frame!=0)
		{
			CRTC_InterlaceControl_SetupStandardVsync();
		}
		else
		{
			CRTC_InterlaceControl_SetupDelayedVsync();
		}
	}

}

static void CRTC_InterlaceControl_VsyncEnd(void)
{
	if ((CRTC_InternalState.InterlaceAndVideoMode & 1)==0)
	{
		/* no interlace */
		CRTC_InterlaceControl_FinishStandardVsync();
	}
	else
	{
		/* interlace */

		if (CRTC_InternalState.Frame!=0)
		{
			CRTC_InterlaceControl_FinishStandardVsync();
		}
		else
		{
			CRTC_InterlaceControl_FinishDelayedVsync();
		}
	}
}

void	Graphics_Update(void)
{
	/* frame-skip render override */
	if (CRTC_InternalState.DontRender)
		return;

	/* in vertical retrace? don't render */
	if (CRTC_InternalState.Monitor_State.VSyncRetraceCount!=0)
		return;

	if (CRTC_InternalState.Monitor_State.HSyncRetraceCount!=0)
		return;

	/* Amiga port: cells outside the window Render_DumpScreen4 copies out are
	 * never seen, so don't draw them (~40% of all cells; the running draw
	 * pointer still moves on, see Render_SkipCellIfHidden). The one thing drawing
	 * does besides pixels is the Plus graphics fetch shifting GraphicsLong (the
	 * next cell's soft scroll uses its top half), so that still happens. */
#ifndef NO_A   /* diagnostic switches NO_A..NO_D turn each speed-up off */
	if (Render_SkipCellIfHidden())
	{
		if (CRTC_RenderMode == RENDER_MODE_ASIC_FEATURES &&
			(CRTC_InternalState.CRTC_Flags & (CRTC_HDISP_FLAG | CRTC_VDISP_FLAG | CRTC_R8DT_FLAG)) == (CRTC_HDISP_FLAG | CRTC_VDISP_FLAG) &&
			!((CRTC_InternalState.Monitor_State.MonitorFlags & MONITOR_IN_VSYNC) || (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG) || ASICCRTC_BlackDisplay))
		{
			unsigned short LocalMA = (unsigned short)(ASICCRTC_MALine + CRTC_InternalState.HCount);
			unsigned short Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));
			Addr |= ASIC_RasterMA;
			CRTC_InternalState.GraphicsLong = (CRTC_InternalState.GraphicsLong<<16) |
				((Z80MemoryBase[(unsigned long)(Addr)])<<8) | (Z80MemoryBase[(unsigned long)(Addr+1)]);
		}
		return;
	}
#endif

	/* do draw */
	CRTC_SetRenderingFunction();

#ifndef NO_D
	/* Amiga port D: the common cells without any function call. Each branch
	 * does exactly what the paletted function it replaces does. */
	if (CRTC_PalettedFast)
	{
		switch (CRTC_InternalState.CRTC_RenderType)
		{
			case CRTC_RENDER_GRAPHICS:
			{
				unsigned short LocalMA, Addr;
				if (CRTC_RenderMode == RENDER_MODE_ASIC_FEATURES)
				{
					/* CRTC_GetGraphicsDataPLUS_Paletted */
					int c;
					LocalMA = (unsigned short)(ASICCRTC_MALine + CRTC_InternalState.HCount);
					Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));
					Addr |= ASIC_RasterMA;
					CRTC_InternalState.GraphicsLong = (CRTC_InternalState.GraphicsLong<<16) |
						((Z80MemoryBase[(unsigned long)(Addr)])<<8) | (Z80MemoryBase[(unsigned long)(Addr+1)]);
					if (!ASIC_ColMaskValid) ASIC_BuildColMask();
					c = CRTC_InternalState.HCount & 0x03f;
#ifdef NO_C
					if (1)
#else
					if (ASIC_ColMask[c >> 5] & (1UL << (c & 31)))
#endif
					{
						/* a sprite may be here: the full path */
						unsigned long Mask = ASIC_BuildDisplayReturnMaskWithPixels(ASICCRTC_Line, CRTC_InternalState.HCount, CRTC_InternalState.Pixels);
						Render_Paletted_PutDataWordPLUS(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.GraphicsLong, CRTC_InternalState.Monitor_State.MonitorScanLineCount, Mask, CRTC_InternalState.Pixels);
					}
					else
					{
						unsigned Data = ModeHorizontalPixelScroll ? Render_ScrollGraphicsData((unsigned)CRTC_InternalState.GraphicsLong) : (unsigned)CRTC_InternalState.GraphicsLong;
						CRTC_FastPutByte((Data & 0x0ff00) >> 8);
						CRTC_FastPutByte(Data & 0x0ff);
					}
				}
				else
				{
					/* CRTC_GetGraphicsDataCPC_Paletted */
					LocalMA = (unsigned short)(CRTC_InternalState.MALine + CRTC_InternalState.HCount);
					Addr = (unsigned short)(((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1));
					Addr |= CRTC_InternalState.RasterMA;
					CRTC_FastPutByte(Z80MemoryBase[(unsigned long)(Addr)]);
					CRTC_FastPutByte(Z80MemoryBase[(unsigned long)(Addr+1)]);
				}
			}
			return;

			case CRTC_RENDER_BORDER:
			{
				/* Render_Paletted_PutBorder: cell = first byte of ConvertedColourTable[16],
				 * the 3 bytes after the cell = its bytes 1-3 */
#ifdef NO_BORDER_FIX
				unsigned v = ConvertedColourTable[16];
				const unsigned char *cb = (const unsigned char *)&v;
				unsigned int fill = (unsigned int)cb[0] * 0x01010101U;
#else
				unsigned char cb[4];   /* border fix: see Render_Paletted_PutBorder */
				unsigned int fill = (unsigned int)(unsigned char)Render_PaletteIndexBorder * 0x01010101U;
				cb[1] = cb[2] = cb[3] = (unsigned char)Render_PaletteIndexBorder;
#endif
				unsigned int *d = (unsigned int *)pScreenLine;
				d[0] = fill; d[1] = fill;
				if (PIXEL_STEP == 1) { d[2] = fill; d[3] = fill; }
				pScreenLine += Render_CellBytes;
				pScreenLine[0] = cb[1]; pScreenLine[1] = cb[2]; pScreenLine[2] = cb[3];
			}
			return;

			case CRTC_RENDER_SYNC:
			{
				unsigned int fill = (unsigned int)(unsigned char)Render_PaletteIndexBlack * 0x01010101U;
				unsigned int *d = (unsigned int *)pScreenLine;
				d[0] = fill; d[1] = fill;
				if (PIXEL_STEP == 1) { d[2] = fill; d[3] = fill; }
				pScreenLine += Render_CellBytes;
			}
			return;
		}
	}
#endif

	switch (CRTC_InternalState.CRTC_RenderType)
	{
		case CRTC_RENDER_GRAPHICS:
		{
			CRTC_InternalState.pCRTC_RenderGraphicsFunction();
		}
		break;

		case CRTC_RENDER_BORDER:
		{
			CRTC_InternalState.pCRTC_RenderBorder();
		}
		break;

		case CRTC_RENDER_SYNC:
		{
			CRTC_InternalState.pCRTC_RenderSync();
		}
		break;
	}
}

/*HD6845S_MONITOR_HSYNC_LEN       8 */

unsigned long PreviousHsyncFlags = 0;

void	Monitor_UpdateHorizontal(void)
{


	if (CRTC_InternalState.Monitor_State.HSyncRetraceCount>0)
	{

	/* changed state? */
	if (((CRTC_InternalState.CRTC_Flags^PreviousHsyncFlags) & CRTC_HS_FLAG)!=0)
	{
		/* high-low */
		if ((CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)==0)
		{
			CRTC_InternalState.Monitor_State.HSyncRetraceCount = 0;
			return;
		}
	}
#ifndef SIMPLE_MONITOR_EMULATION
/*		if (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)
		{
			int GA_HsyncEnd = CRTC_InternalState.GA_State.GA_HSyncWidth;

			if (CRTC_InternalState.HorizontalSyncCount<=GA_HsyncEnd)
			{
				CRTC_InternalState.Monitor_State.HSyncRetraceCount = CRTC_InternalState.HorizontalSyncCount - GA_HsyncEnd;
			}
		}
		else
		{
*/
	CRTC_InternalState.Monitor_State.HSyncRetraceCount--;
/*	} */
#endif
		return;
	}


	CRTC_InternalState.Monitor_State.MonitorFlags&=~MONITOR_IN_HSYNC;

	/* update horizontal count */
	CRTC_InternalState.Monitor_State.MonitorHorizontalCount++;
	CRTC_InternalState.Monitor_State.CharsAfterHsync++;

#if 0
	/* changed state? */
	if (((CRTC_InternalState.CRTC_Flags^PreviousHsyncFlags) & CRTC_HS_FLAG)!=0)
	{
		/* low-high */
		if ((CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)!=0)
		{

		/*	if ((CRTC_InternalState.Monitor_State.CharsAfterHsync>49) &&
				(CRTC_InternalState.Monitor_State.CharsAfterHsync<64))
			{
		*/
			if (CRTC_InternalState.Monitor_State.CharsAfterHsync>49)
			{
				CRTC_StartMonitorHsync();
				return;
			}
		}

	}
#endif

	PreviousHsyncFlags = CRTC_InternalState.CRTC_Flags;

	if (CRTC_InternalState.Monitor_State.CharsAfterHsync==(64-8))
	{
		CRTC_StartMonitorHsync();
	}
}


/* executed each NOP cycle performed by the Z80 */
/* Amiga port: one microsecond of CRTC time - the original body of the
 * CRTC_DoCycles loop, unchanged. */
static __inline__ void CRTC_DoOneCycle(void)
{
            /* increment horizontal count */
            CRTC_InternalState.HCount=(unsigned char)((CRTC_InternalState.HCount+1) & 0x0ff);

#ifdef SIMPLE_MONITOR_EMULATION
            CRTC_InternalState.Monitor_State.MonitorHorizontalCount = (unsigned char)((CRTC_InternalState.Monitor_State.MonitorHorizontalCount+1) & 0x03f);

                CRTC_InternalState.Monitor_State.CharsAfterHsync++;


				if (CRTC_InternalState.Monitor_State.CharsAfterHsync>=64)
				{
					if (CRTC_InternalState.HorizontalSyncWidth==0)
					{
						CRTC_DoMonitorHsync();
					}
				}

#else

			Monitor_UpdateHorizontal();
#endif
            if (CRTC_InternalState.CRTC_Flags & CRTC_HTOT_FLAG)
            {
				unsigned long PreviousFlags = CRTC_InternalState.CRTC_Flags;
				CRTC_ClearFlag(CRTC_HTOT_FLAG);

		       /* update lines after VSYNC count - used to handle multiple VSYNCs
				per frame*/
					CRTC_InternalState.Monitor_State.LinesAfterVsync++;

                    /* zero count */
                    CRTC_InternalState.HCount = 0;

					switch (CRTC_InternalState.CRTC_Type)
					{
						case 0:
						{
							CRTC0_DoLine();
						}
						break;

						case 1:
						{
							CRTC1_DoLine();
						}
						break;

						case 2:
						{
							CRTC2_DoLine();
						}
						break;

						case 3:
						{
							ASICCRTC_DoLine();
						}
						break;

						case 4:
						{
							CRTC1_DoLine();
						}
						break;
					}

                    if ((ASICCRTC_SoftScroll & 0x080)!=0)
                    {
                            /* doesn't work if the extend border is not set */


                            /* initialise graphics long data with data hidden by soft scroll
                            extended border */
                            {
                                    unsigned short Addr;
                                    unsigned short LocalMA;

                                    LocalMA = ASICCRTC_MALine + CRTC_InternalState.HCount;

                                    /* get screen scrolling */
                                    Addr = ((LocalMA & 0x03000)<<2) | ((LocalMA & 0x03ff)<<1);

                                    /* take address, and put in vertical line count in place of these 3 bits. */
                                    Addr |= (Addr & (0x0ffff^0x03800)) | ((ASICCRTC_RasterLine & 0x07)<<11);

                                    CRTC_InternalState.GraphicsLong = ((Z80MemoryBase[(unsigned long)(Addr)])<<8)
                                                                    | (Z80MemoryBase[(unsigned long)(Addr+1)]);
                            }
                    }


					if (((PreviousFlags^CRTC_InternalState.CRTC_Flags) & CRTC_VSCNT_FLAG)!=0)
					{
						/* vsync counter bit has changed state */
						if (CRTC_InternalState.CRTC_Flags & CRTC_VSCNT_FLAG)
						{
							/* change from vsync counter inactive to active */
							CRTC_InterlaceControl_VsyncStart();
						}
						else
						{
							/* change from counter active to inactive */
							CRTC_InterlaceControl_VsyncEnd();
						}
					}


					{
						{
							/* monitor vsync */

							/* if we want to perform a monitor vsync, do this */
							if (CRTC_InternalState.Monitor_State.MonitorFlags & MONITOR_VSYNC_SYNC)
							{
									CRTC_InternalState.Monitor_State.MonitorFlags &=~MONITOR_VSYNC_SYNC;

									if ((CRTC_InternalState.Monitor_State.LinesAfterVsync>=272))
									{
										CRTC_InternalState.Monitor_State.LinesAfterVsync = 0;

										CRTC_Monitor_NewFrame();
									}
							}
						}

					}

					CRTC_InternalState.CRTC_FlagsAtLastHtot = CRTC_InternalState.CRTC_Flags;

                    /* must be called each line to turn on the correct sprites! */
#ifndef NO_SKIPSPR
                    /* speed14: only drawing reads the line's sprite set, so an undrawn
                     * line leaves it stale; CRTC_SetRenderState rebuilds it when drawing
                     * comes back on (mid-line, in the lead-in lines a drawn frame redraws) */
                    if (CRTC_InternalState.DontRender) ASIC_SpriteMaskStale = 1; else
#endif
                    ASIC_GenerateSpriteActiveMaskForLine(ASICCRTC_Line);

			 }


			/* does horizontal equal Htot? */
			if (CRTC_InternalState.HCount == CRTCRegisters[0])
			{
				CRTC_SetFlag(CRTC_HTOT_FLAG);
			}

			if (CRTC_InternalState.HCount == (CRTCRegisters[0]>>1))
			{
					unsigned long Flags;

					/* get flags */
					Flags = CRTC_InternalState.CRTC_Flags;
					/* clear VSYNC flag */
					Flags &= ~CRTC_VS_FLAG;
					/* set/clear VSYNC flag */
					Flags |= CRTC_InternalState.CRTC_HalfHtotFlags;
					/* store new flags */
					CRTC_InternalState.CRTC_Flags = Flags;
			}

            /* Horizontal Sync Width Counter */
            /* are we counting horizontal syncs? */
            if (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)
            {
                    CRTC_InternalState.HorizontalSyncCount++;

#ifdef SIMPLE_MONITOR_EMULATION
				   /* has count just been cut? or has it run it's natural course? */
                        if ((CRTC_InternalState.HorizontalSyncCount==CRTC_InternalState.GA_State.GA_HSyncWidth))			/*|| (CRTC_InternalState.GA_State.GA_HSyncWidth==0))*/
                        {
							if (CRTC_InternalState.Monitor_State.CharsAfterHsync >= MON_MIN_LINE)
							{
								CRTC_DoMonitorHsync();
							}
                        }
#endif
                    /* if horizontal sync count = Horizontal Sync Width then
                     stop horizontal sync */
                    if (CRTC_InternalState.HorizontalSyncCount==CRTC_InternalState.HorizontalSyncWidth)
                    {
							CRTC_InternalState.HorizontalSyncCount=0;

                            /* stop horizontal sync counter */
                            CRTC_ClearFlag(CRTC_HS_FLAG);


                            /* call functions that would happen on a HSYNC */
                            CRTC_DoHsync();
                    }
            }

            /* does current horizontal count equal position to start horizontal sync? */
            if (CRTC_InternalState.HCount == CRTCRegisters[2])
            {
                    /* if horizontal sync = 0, in the HD6845S no horizontal
                    sync is generated. The input to the flip-flop is 1 from
                    both Horizontal Sync Position and HorizontalSyncWidth, and
                    the HSYNC is not even started */
                    if (CRTC_InternalState.HorizontalSyncWidth!=0)
                    {
							/* are we already in a HSYNC? */
                            if (!(CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG))
                            {
                                    /* no.. */

                                    /* enable horizontal sync counter */
                                    CRTC_SetFlag(CRTC_HS_FLAG);
#ifndef NO_PRI_FIX
                                    if (CPCHardware == CPC_HW_CPCPLUS)
                                    {
                                            extern void ASIC_HSyncStart(int, int);
                                            ASIC_HSyncStart(CRTC_InternalState.LineCounter, CRTC_InternalState.RasterCounter);
                                    }
#endif

                                    /* initialise counter */
                                    CRTC_InternalState.HorizontalSyncCount = 0;

                            }
                    }
            }


            if (CRTC_InternalState.HCount == CRTC_InternalState.HStart)
            {
                    /* enable horizontal display */
                    CRTC_SetFlag(CRTC_HDISP_FLAG);

            }

            /* register 8 only defines delay to add to HDisp */
            if (CRTC_InternalState.HCount == CRTC_InternalState.HEnd)
            {
                    CRTC_ClearFlag(CRTC_HDISP_FLAG);

                    CRTC_InternalState.HDispAdd = CRTCRegisters[1];

                    /* if max raster matches, store current MA */
                    if (CRTC_InternalState.CRTC_Flags & CRTC_MR_FLAG)
                    {
                            CRTC_InternalState.MAStore = CRTC_InternalState.MALine + CRTC_InternalState.HCount;
                    }
           }
#if 0
#ifdef WIP
				if (CRTC_InternalState.Monitor_State.CharsAfterHsync==50)
				{
					CRTC_InternalState.Monitor_State.MonitorFlags|=MONITOR_IN_HSYNC;
				}

				if (CRTC_InternalState.Monitor_State.CharsAfterHsync==66)
				{
					CRTC_DoMonitorHsync();
				}
#endif
#endif
		Graphics_Update();

	}

/* ---- Amiga port: run-based CRTC stepping (13 Oct 2026) ----------------
 * CRTC_DoCycles used to run the whole per-microsecond body for every cycle.
 * Between two events the only effects of a cycle are counter increments
 * (HCount, MonitorHorizontalCount, CharsAfterHsync, and HorizontalSyncCount
 * while HSYNC runs) and one Graphics_Update cell at an unchanging render
 * type. Those "quiet" cycles go through CRTC_RunCells using a context that
 * CRTC_PrepareRun computes once: the distance to the next event cycle and
 * everything the cells need. Event cycles run CRTC_DoOneCycle, the original
 * body verbatim, and invalidate the context. So does anything between calls
 * that could change it: Z80 OUT (CRTC, GA pens/mode, ASIC paging), writes
 * while ASIC RAM is paged in, CRTC_SetRenderState and CRTC_Reset
 * (CRTC_InvalidateRun). NO_E (diagnostic) restores the per-cycle loop. */

static struct
{
	int valid;                 /* 0: CRTC_PrepareRun before the next run */
	int draw;                  /* 0 nothing (DontRender/retrace), 1 graphics, 2 border, 3 sync */
	int plus, step1, cb, visible, x0, x1, scroll, hs;
	int inl;                   /* perf50: sprite cells drawn inline (Plus, PIXEL_STEP 2) */
	const unsigned short *stab;    /* soft scroll table (render5.c), NULL: Render_ScrollGraphicsData */
	unsigned char *pRow;
	const RENDER_PIXCACHE *cache;
	unsigned long stamp;
	unsigned int maline, rasterma, fill;
	unsigned char o1, o2, o3;
	unsigned long cm0, cm1;
} CRTC_Run;

#ifdef STATS_E
unsigned long StatsE_Prepare, StatsE_Invalidate, StatsE_Runs, StatsE_RunCycles, StatsE_Events, StatsE_Calls;
#define STATS(x) (x)
#else
#define STATS(x)
#endif

/* Deferred quiet cycles (Sonic speed, 20 Oct 2026). CRTC_DoCycles is called
 * after every Z80 instruction with its 1-6 cycles, and setting up a run of so
 * few cells cost more than drawing them. Quiet cycles that don't reach the next
 * event are now only counted (CRTC_Pending) and drawn in one run later: before
 * the next event cycle, before anything that may change what they draw (every
 * CRTC_InvalidateRun caller: OUT to CRTC/GA, ASIC register writes, render state,
 * reset), before every Z80 memory write and IN (z80.c, cpc.c), and at the end
 * of each frame (arnold.c). So they see exactly the memory and state they saw
 * when drawn after each instruction. Not while a staggered DMA interrupt is
 * counting down. NO_DEFER (define): drawn after every instruction, as before. */
int CRTC_Pending;
/* quiet cycles before the next event cycle (0 while the run is not valid);
 * global so arnold.c can defer an instruction's cycles without a call */
int CRTC_RunLeft;
static void CRTC_RunCells(int Count);

void CRTC_Flush(void)
{
	if (CRTC_Pending)
	{
		int n = CRTC_Pending;
		CRTC_Pending = 0;
		CRTC_RunCells(n);
	}
}

void CRTC_InvalidateRun(void)
{
	CRTC_Flush();
	STATS(StatsE_Invalidate += CRTC_Run.valid);
	CRTC_Run.valid = 0;
	CRTC_RunLeft = 0;
}

static __inline__ int CRTC_Distance8(unsigned int Target, unsigned int Now)
{
	/* cycles until an 8-bit counter, incremented before each compare, equals Target */
	int d = (int)((Target - Now) & 0x0ff);
	return d ? d : 256;
}

static void CRTC_PrepareRun(void)
{
	int best, d;
	unsigned int hc = CRTC_InternalState.HCount;

	CRTC_Run.valid = 1;
	STATS(StatsE_Prepare++);

	/* distance to the next event cycle */
	if (CRTC_InternalState.CRTC_Flags & CRTC_HTOT_FLAG)
		best = 1;
	else
	{
		best = CRTC_Distance8(CRTCRegisters[0], hc);
		if (CRTC_HALFLINE_DUE) { d = CRTC_Distance8(CRTCRegisters[0] >> 1, hc);	if (d < best) best = d; }
		d = CRTC_Distance8(CRTCRegisters[2], hc);				if (d < best) best = d;
		d = CRTC_Distance8(CRTC_InternalState.HStart, hc);		if (d < best) best = d;
		d = CRTC_Distance8(CRTC_InternalState.HEnd, hc);		if (d < best) best = d;
		if (CRTC_InternalState.HorizontalSyncWidth == 0)
		{
			/* monitor hsync once CharsAfterHsync (incremented first) reaches 64 */
			d = 64 - CRTC_InternalState.Monitor_State.CharsAfterHsync;
			if (d < 1) d = 1;
			if (d < best) best = d;
		}
		if (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG)
		{
			/* HSYNC counting: GA width (monitor hsync) and R3 width compares */
			unsigned int c = CRTC_InternalState.HorizontalSyncCount;
			d = CRTC_Distance8(CRTC_InternalState.GA_State.GA_HSyncWidth, c);	if (d < best) best = d;
			d = CRTC_Distance8(CRTC_InternalState.HorizontalSyncWidth, c);		if (d < best) best = d;
		}
	}
	CRTC_RunLeft = best - 1;
	CRTC_Run.hs = (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG) != 0;

	/* what the quiet cells draw */
	if (!CRTC_PalettedFast || CRTC_InternalState.DontRender ||
		CRTC_InternalState.Monitor_State.VSyncRetraceCount != 0 ||
		CRTC_InternalState.Monitor_State.HSyncRetraceCount != 0)
	{
		CRTC_Run.draw = CRTC_PalettedFast ? 0 : -1;
		return;
	}
	CRTC_SetRenderingFunction();          /* constant until the next event */
	CRTC_Run.plus = (CRTC_RenderMode == RENDER_MODE_ASIC_FEATURES);
	CRTC_Run.step1 = (PIXEL_STEP == 1);
#ifndef NO_SPRINL
	CRTC_Run.inl = (PIXEL_STEP == 2);
#else
	CRTC_Run.inl = 0;
#endif
	CRTC_Run.cb = Render_CellBytes;
	CRTC_Run.visible = RenderRowVisible;
	CRTC_Run.x0 = Render_VisX0;
	CRTC_Run.x1 = Render_VisX1;
	CRTC_Run.pRow = pRowStart;
	switch (CRTC_InternalState.CRTC_RenderType)
	{
		case CRTC_RENDER_GRAPHICS:
			CRTC_Run.draw = 1;
			CRTC_Run.cache = pPixCache;
			CRTC_Run.stamp = Render_RemapStamp;
			CRTC_Run.scroll = ModeHorizontalPixelScroll;
			{ extern const unsigned short *Render_ScrollTable(void); CRTC_Run.stab = CRTC_Run.scroll ? Render_ScrollTable() : NULL; }
			if (CRTC_Run.plus)
			{
				CRTC_Run.maline = (unsigned int)ASICCRTC_MALine;
				CRTC_Run.rasterma = (unsigned int)ASIC_RasterMA;
				if (!ASIC_ColMaskValid) ASIC_BuildColMask();
				CRTC_Run.cm0 = ASIC_ColMask[0];
				CRTC_Run.cm1 = ASIC_ColMask[1];
			}
			else
			{
				CRTC_Run.maline = (unsigned int)CRTC_InternalState.MALine;
				CRTC_Run.rasterma = (unsigned int)CRTC_InternalState.RasterMA;
				CRTC_Run.cm0 = CRTC_Run.cm1 = 0;
			}
			break;
		case CRTC_RENDER_BORDER:
		{
#ifdef NO_BORDER_FIX
			unsigned v = ConvertedColourTable[16];
			const unsigned char *bcol = (const unsigned char *)&v;
			CRTC_Run.draw = 2;
			CRTC_Run.fill = (unsigned int)bcol[0] * 0x01010101U;
			CRTC_Run.o1 = bcol[1]; CRTC_Run.o2 = bcol[2]; CRTC_Run.o3 = bcol[3];
#else
			unsigned char b = (unsigned char)Render_PaletteIndexBorder;   /* border fix */
			CRTC_Run.draw = 2;
			CRTC_Run.fill = (unsigned int)b * 0x01010101U;
			CRTC_Run.o1 = CRTC_Run.o2 = CRTC_Run.o3 = b;
#endif
			break;
		}
		default:
			CRTC_Run.draw = 3;
			CRTC_Run.fill = (unsigned int)(unsigned char)Render_PaletteIndexBlack * 0x01010101U;
			break;
	}
}

#ifndef NO_EMUBR
/* Sonic 50 fps (perf50, 20 Oct 2026): Plus graphics cells at PIXEL_STEP 2
 * shaped for Emu68. Emu68 has no block chaining: a conditional branch is
 * predicted not taken when it goes forward (or backward by more than 128
 * bytes) and taken when it goes backward by less; a wrong guess leaves the
 * translated unit and goes through the dispatcher's block lookup (a 4-way,
 * 128-set cache on the 68k address). The old cell loop took about five such
 * exits per cell. Here the hidden cells are split off before and after (no
 * visibility test per cell), the scroll is always a table (identity when 0),
 * rare paths (stale pixel cache entry, sprite column) are out of line, and
 * the loop body is small enough for its back branch to stay in the unit.
 * Same pixels and GraphicsLong as the generic loop. NO_EMUBR: generic loop. */
static unsigned short CRTC_IdScroll[1024];
static int CRTC_IdScrollInit;

static void __attribute__((noinline)) CRTC_SpriteCell(unsigned char *d, int c, unsigned int hc)
{
	extern const signed int *const Render_PaletteRemap;
	const signed int *remap = Render_PaletteRemap;
#ifndef NO_SPRLINE
	if (ASIC_ColMaskValid)
	{
		const unsigned char *s;
		int k;
		if (!ASIC_LineBufOK || ASIC_LineBufLine != ASICCRTC_Line)
			ASIC_ComposeLine(ASICCRTC_Line);
		s = ASIC_LineBuf + (c << 3);
		for (k = 0; k < 8; k++)
		{
			unsigned int v = s[k];
			unsigned int m = 0U - (unsigned int)(v != 0);
			d[k] = (unsigned char)((d[k] & ~m) | ((unsigned int)remap[v] & m));
		}
		return;
	}
#endif
#ifndef NO_SPRINL	/* with NO_SPRINL, CRTC_Run.inl is 0 and CRTC_PlusCells is not used */
	ASIC_SpriteCellEven(ASICCRTC_Line, (int)hc, d, remap);
#endif
}

static __inline__ int CRTC_Ceil8(int a, int lim)
{
	/* ceil(a / 8) (arithmetic shift = floor), at most lim (no overflow near INT_MAX) */
	if (a >= (lim << 3)) return lim;
	return (a + 7) >> 3;
}

/* returns the new line pointer; draws Count cells from hc + 1 */
static unsigned char *CRTC_PlusCells(unsigned char *pLine, unsigned int hc, int Count)
{
	const RENDER_PIXCACHE *cache = CRTC_Run.cache;
	const unsigned long stamp = CRTC_Run.stamp;
	const unsigned char *ram = Z80MemoryBase;
	unsigned long glong = CRTC_InternalState.GraphicsLong;
	const unsigned short *t = CRTC_Run.stab;
	const unsigned int maline = CRTC_Run.maline, rasterma = CRTC_Run.rasterma;
	unsigned long cm[2];
	int col0 = (int)(pLine - CRTC_Run.pRow), klo, khi, k;

	cm[0] = CRTC_Run.cm0; cm[1] = CRTC_Run.cm1;
	if (t == NULL)
	{
		if (!CRTC_IdScrollInit)
		{
			for (k = 0; k < 256; k++) { CRTC_IdScroll[k] = (unsigned short)k; CRTC_IdScroll[256 + k] = (unsigned short)(k << 8); }
			CRTC_IdScrollInit = 1;
		}
		t = CRTC_IdScroll;
	}
	/* visible cells: k with visible && col0 + 8k + 8 >= x0 && col0 + 8k < x1 */
	if (CRTC_Run.visible)
	{
		klo = CRTC_Ceil8(CRTC_Run.x0 - 8 - col0, Count);
		khi = CRTC_Ceil8(CRTC_Run.x1 - col0, Count);
		if (klo < 0) klo = 0;
		if (khi > Count) khi = Count;
		if (khi < klo) khi = klo;
	}
	else
		klo = khi = Count;
	if (klo > Count) klo = khi = Count;

	/* hidden cells before: GraphicsLong still shifts */
	for (k = 0; k < klo; k++)
	{
		unsigned short ma, addr;
		hc = (hc + 1) & 0x0ff;
		ma = (unsigned short)(maline + hc);
		addr = (unsigned short)((((ma & 0x03000) << 2) | ((ma & 0x03ff) << 1)) | rasterma);
		glong = (glong << 16) | ((unsigned long)ram[addr] << 8) | ram[(unsigned long)addr + 1];
	}
	pLine += klo << 3;
	/* visible cells, in segments with no wrap of hc (8 bits) or of the
	 * address's low 10 MA bits (so the source address just steps by 2),
	 * and at most 32 cells (one long of the column sprite mask) */
	while (k < khi)
	{
		unsigned int h1 = (hc + 1) & 0x0ff, c0 = h1 & 0x03f, ma, w;
		int n = khi - k, j;
		const unsigned char *src;
		ma = (maline + h1) & 0x0ffff;
		if (n > (int)(256 - h1)) n = (int)(256 - h1);
		if (n > (int)(0x400 - (ma & 0x3ff))) n = (int)(0x400 - (ma & 0x3ff));
		if (n > 32) n = 32;
		src = ram + ((((ma & 0x03000) << 2) | ((ma & 0x03ff) << 1)) | rasterma);
		/* bit j = column c0 + j (mod 64) may have a sprite */
		if (c0 == 0) w = (unsigned int)cm[0];
		else if (c0 < 32) w = (unsigned int)(cm[0] >> c0) | (unsigned int)(cm[1] << (32 - c0));
		else if (c0 == 32) w = (unsigned int)cm[1];
		else w = (unsigned int)(cm[1] >> (c0 - 32)) | (unsigned int)(cm[0] << (64 - c0));
		{
		unsigned char *const pStart = pLine, *const pEnd = pLine + (n << 3);
		do
		{
			unsigned int d, b;
			const RENDER_PIXCACHE *e;
#ifdef CPC_LSB_FIRST
			glong = (glong << 16) | ((unsigned long)src[0] << 8) | src[1];
#else
			glong = (glong << 16) | *(const unsigned short *)src;
#endif
			src += 2;
			d = (unsigned)t[glong & 0x0ff] | t[256 + ((glong >> 8) & 0x0ff)] | t[512 + ((glong >> 16) & 0x0ff)] | t[768 + ((glong >> 24) & 0x0ff)];
			b = (d >> 8) & 0x0ff;
			e = &cache[b];
			if (__builtin_expect(e->Stamp != stamp, 0)) e = Render_CachedPixels(b);
			((unsigned int *)pLine)[0] = e->u.l[0];
			b = d & 0x0ff;
			e = &cache[b];
			if (__builtin_expect(e->Stamp != stamp, 0)) e = Render_CachedPixels(b);
			((unsigned int *)pLine)[1] = e->u.l[0];
			if (__builtin_expect(w & 1, 0))
			{
				j = (int)((pLine - pStart) >> 3);
				CRTC_SpriteCell(pLine, (int)((c0 + j) & 0x03f), (h1 + j) & 0x0ff);
			}
			w >>= 1;
			pLine += 8;
		} while (pLine != pEnd);
		}
		k += n;
		hc = (hc + n) & 0x0ff;
	}
	/* hidden cells after */
	for (; k < Count; k++)
	{
		unsigned short ma, addr;
		hc = (hc + 1) & 0x0ff;
		ma = (unsigned short)(maline + hc);
		addr = (unsigned short)((((ma & 0x03000) << 2) | ((ma & 0x03ff) << 1)) | rasterma);
		glong = (glong << 16) | ((unsigned long)ram[addr] << 8) | ram[(unsigned long)addr + 1];
		pLine += 8;
	}
	CRTC_InternalState.GraphicsLong = glong;
	return pLine;
}
#endif

#ifndef NO_EMUBR
/* border (2) / sync (3) cells at PIXEL_STEP 2, shaped for Emu68 like
 * CRTC_PlusCells: visible range computed once, no tests per cell. A border
 * cell also writes o1-o3 into the first 3 bytes of the next cell, which the
 * next visible cell overwrites, so only the last visible cell's survive. */
static unsigned char *CRTC_FillCells(unsigned char *pLine, int Count)
{
	const unsigned int fill = CRTC_Run.fill;
	int col0 = (int)(pLine - CRTC_Run.pRow), klo, khi;
	if (CRTC_Run.visible)
	{
		klo = CRTC_Ceil8(CRTC_Run.x0 - 8 - col0, Count);
		khi = CRTC_Ceil8(CRTC_Run.x1 - col0, Count);
		if (klo < 0) klo = 0;
		if (khi > Count) khi = Count;
	}
	else
		klo = khi = Count;
	if (klo < khi)
	{
		unsigned int *d = (unsigned int *)(pLine + (klo << 3)), *end = (unsigned int *)(pLine + (khi << 3));
		do { d[0] = fill; d[1] = fill; d += 2; } while (d != end);
		if (CRTC_Run.draw == 2)
		{
			unsigned char *x = (unsigned char *)end;
			x[0] = CRTC_Run.o1; x[1] = CRTC_Run.o2; x[2] = CRTC_Run.o3;
		}
	}
	return pLine + (Count << 3);
}
#endif

/* Count quiet cycles (Count <= CRTC_RunLeft) */
static void CRTC_RunCells(int Count)
{
	int k, total = Count;
	unsigned int hc = CRTC_InternalState.HCount;

	if (CRTC_Run.draw < 0)
	{
		/* not the paletted renderer: the original per-cycle sequence */
		for (k = 0; k < Count; k++)
		{
			CRTC_InternalState.HCount = (unsigned char)((CRTC_InternalState.HCount + 1) & 0x0ff);
			CRTC_InternalState.Monitor_State.MonitorHorizontalCount = (unsigned char)((CRTC_InternalState.Monitor_State.MonitorHorizontalCount + 1) & 0x03f);
			CRTC_InternalState.Monitor_State.CharsAfterHsync++;
			if (CRTC_Run.hs) CRTC_InternalState.HorizontalSyncCount++;
			Graphics_Update();
		}
		return;
	}

	if (CRTC_Run.draw == 0)
		hc = (hc + Count) & 0x0ff;
	else
	{
		unsigned char *pLine = pScreenLine;
		unsigned char *pRow = CRTC_Run.pRow;
		const int visible = CRTC_Run.visible, x0 = CRTC_Run.x0, x1 = CRTC_Run.x1, cb = CRTC_Run.cb;
		const int step1 = CRTC_Run.step1;

#ifndef NO_EMUBR
		/* Count > 0: a count of 0 or less (asictime, see arnold.c IO_AHEAD_TAKE) takes
		 * the generic path, which draws nothing and leaves hc and pLine alone */
		if (Count > 0 && CRTC_Run.draw == 1 && CRTC_Run.plus && CRTC_Run.inl && cb == 8 && (CRTC_Run.stab || !CRTC_Run.scroll))
		{
			pLine = CRTC_PlusCells(pLine, hc, Count);
			hc = (hc + Count) & 0x0ff;
		}
		else
#endif
		if (CRTC_Run.draw == 1)
		{
			const RENDER_PIXCACHE *cache = CRTC_Run.cache;
			const unsigned long stamp = CRTC_Run.stamp;
			const unsigned char *ram = Z80MemoryBase;
			unsigned long glong = CRTC_InternalState.GraphicsLong;
			const int scroll = CRTC_Run.scroll, plus = CRTC_Run.plus;
			const unsigned short *stab = CRTC_Run.stab;
			const unsigned int maline = CRTC_Run.maline, rasterma = CRTC_Run.rasterma;
			const unsigned long cm0 = CRTC_Run.cm0, cm1 = CRTC_Run.cm1;
#ifndef NO_SPRINL
			extern const signed int *const Render_PaletteRemap;
			const int inl = CRTC_Run.inl;
#endif

			for (k = 0; k < Count; k++)
			{
				unsigned short LocalMA, Addr;
				int col;
				hc = (hc + 1) & 0x0ff;
				LocalMA = (unsigned short)(maline + hc);
				Addr = (unsigned short)((((LocalMA & 0x03000) << 2) | ((LocalMA & 0x03ff) << 1)) | rasterma);
				col = (int)(pLine - pRow);
				if (!(visible && col + cb >= x0 && col < x1))
				{
					/* hidden: pointer moves on; Plus still shifts GraphicsLong */
					if (plus)
						glong = (glong << 16) | ((unsigned long)ram[Addr] << 8) | ram[(unsigned long)Addr + 1];
					pLine += cb;
					continue;
				}
				if (plus)
				{
					int c = hc & 0x03f;
					glong = (glong << 16) | ((unsigned long)ram[Addr] << 8) | ram[(unsigned long)Addr + 1];
					int spr = 0;
					if ((c < 32 ? cm0 : cm1) & (1UL << (c & 31)))
#ifndef NO_SPRINL
					if (inl) spr = 1; else
#endif
					{
						/* a sprite may be here: the original path, on the globals */
						unsigned long Mask;
						int done = k + 1;
						CRTC_InternalState.HCount = (unsigned char)hc;
						CRTC_InternalState.Monitor_State.MonitorHorizontalCount = (unsigned char)((CRTC_InternalState.Monitor_State.MonitorHorizontalCount + done) & 0x03f);
						CRTC_InternalState.Monitor_State.CharsAfterHsync += done;
						if (CRTC_Run.hs) CRTC_InternalState.HorizontalSyncCount = (unsigned char)(CRTC_InternalState.HorizontalSyncCount + done);
						CRTC_InternalState.GraphicsLong = glong;
						pScreenLine = pLine;
						Mask = ASIC_BuildDisplayReturnMaskWithPixels(ASICCRTC_Line, CRTC_InternalState.HCount, CRTC_InternalState.Pixels);
						Render_Paletted_PutDataWordPLUS(CRTC_InternalState.Monitor_State.MonitorHorizontalCount, CRTC_InternalState.GraphicsLong, CRTC_InternalState.Monitor_State.MonitorScanLineCount, Mask, CRTC_InternalState.Pixels);
						pLine = pScreenLine;
						Count -= done; total = Count; k = -1;   /* counters are written up to here */
						continue;
					}
					{
						unsigned Data;
						unsigned b;
						if (stab) Data = (unsigned)stab[glong & 0x0ff] | stab[256 + ((glong >> 8) & 0x0ff)] | stab[512 + ((glong >> 16) & 0x0ff)] | stab[768 + ((glong >> 24) & 0x0ff)];
						else Data = scroll ? Render_ScrollGraphicsData((unsigned)glong) : (unsigned)glong;
						const RENDER_PIXCACHE *e;
						b = (Data & 0x0ff00) >> 8;
						e = &cache[b]; if (e->Stamp != stamp) e = Render_CachedPixels(b);
						((unsigned int *)pLine)[0] = e->u.l[0];
						if (step1) ((unsigned int *)pLine)[1] = e->u.l[1];
						pLine += cb >> 1;
						b = Data & 0x0ff;
						e = &cache[b]; if (e->Stamp != stamp) e = Render_CachedPixels(b);
						((unsigned int *)pLine)[0] = e->u.l[0];
						if (step1) ((unsigned int *)pLine)[1] = e->u.l[1];
						pLine += cb >> 1;
					}
#ifndef NO_SPRINL
					/* perf50: a sprite may be here; its pixels go over the cell
					 * just drawn (see asic.c ASIC_SpriteCellEven) */
					if (spr)
					{
#ifndef NO_SPRLINE
						/* the line's composed sprite pixels (asic.c ASIC_ComposeLine) */
						if (ASIC_ColMaskValid)
						{
							const unsigned char *s;
							if (!ASIC_LineBufOK || ASIC_LineBufLine != ASICCRTC_Line)
								ASIC_ComposeLine(ASICCRTC_Line);
							s = ASIC_LineBuf + (c << 3);
							if (((const unsigned int *)s)[0] | ((const unsigned int *)s)[1])
							{
								unsigned char *d = pLine - cb;
								if (s[0]) d[0] = (unsigned char)Render_PaletteRemap[s[0]];
								if (s[1]) d[1] = (unsigned char)Render_PaletteRemap[s[1]];
								if (s[2]) d[2] = (unsigned char)Render_PaletteRemap[s[2]];
								if (s[3]) d[3] = (unsigned char)Render_PaletteRemap[s[3]];
								if (s[4]) d[4] = (unsigned char)Render_PaletteRemap[s[4]];
								if (s[5]) d[5] = (unsigned char)Render_PaletteRemap[s[5]];
								if (s[6]) d[6] = (unsigned char)Render_PaletteRemap[s[6]];
								if (s[7]) d[7] = (unsigned char)Render_PaletteRemap[s[7]];
							}
						}
						else
#endif
						ASIC_SpriteCellEven(ASICCRTC_Line, (int)hc, pLine - cb, Render_PaletteRemap);
					}
#endif
				}
				else
				{
					unsigned b;
					const RENDER_PIXCACHE *e;
					b = ram[Addr];
					e = &cache[b]; if (e->Stamp != stamp) e = Render_CachedPixels(b);
					((unsigned int *)pLine)[0] = e->u.l[0];
					if (step1) ((unsigned int *)pLine)[1] = e->u.l[1];
					pLine += cb >> 1;
					b = ram[(unsigned long)Addr + 1];
					e = &cache[b]; if (e->Stamp != stamp) e = Render_CachedPixels(b);
					((unsigned int *)pLine)[0] = e->u.l[0];
					if (step1) ((unsigned int *)pLine)[1] = e->u.l[1];
					pLine += cb >> 1;
				}
			}
			CRTC_InternalState.GraphicsLong = glong;
		}
#ifndef NO_EMUBR
		else if (Count > 0 && cb == 8 && !step1)
		{
			pLine = CRTC_FillCells(pLine, Count);
			hc = (hc + Count) & 0x0ff;
		}
#endif
		else
		{
			/* border (2) or sync (3): the same fill each cell */
			const unsigned int fill = CRTC_Run.fill;
			const int border = (CRTC_Run.draw == 2);
			for (k = 0; k < Count; k++)
			{
				int col = (int)(pLine - pRow);
				hc = (hc + 1) & 0x0ff;
				if (visible && col + cb >= x0 && col < x1)
				{
					unsigned int *d = (unsigned int *)pLine;
					d[0] = fill; d[1] = fill;
					if (step1) { d[2] = fill; d[3] = fill; }
					if (border) { pLine[cb] = CRTC_Run.o1; pLine[cb + 1] = CRTC_Run.o2; pLine[cb + 2] = CRTC_Run.o3; }
				}
				pLine += cb;
			}
		}
		pScreenLine = pLine;
	}

	CRTC_InternalState.HCount = (unsigned char)hc;
	CRTC_InternalState.Monitor_State.MonitorHorizontalCount = (unsigned char)((CRTC_InternalState.Monitor_State.MonitorHorizontalCount + total) & 0x03f);
	CRTC_InternalState.Monitor_State.CharsAfterHsync += total;
	if (CRTC_Run.hs) CRTC_InternalState.HorizontalSyncCount = (unsigned char)(CRTC_InternalState.HorizontalSyncCount + total);
}

/* Cycles from now up to and including the next event cycle (>= 1). Used to
 * fast-forward a halted Z80: interrupts are only raised in event cycles. */
int CRTC_CyclesToEvent(void)
{
#ifdef NO_E
	return 1;
#else
#ifndef NO_DMA_STAGGER
	/* a staggered DMA interrupt is due within a cycle or two */
	if (ASIC_DMA_IntPending) return 1;
#endif
	if (!CRTC_Run.valid) CRTC_PrepareRun();
	return CRTC_RunLeft + 1;
#endif
}

#ifndef NO_DMAPHASE
/* asictime (asic.c): cycles since HSYNC started, -1 outside HSYNC */
int CRTC_HSyncCount(void)
{
	return (CRTC_InternalState.CRTC_Flags & CRTC_HS_FLAG) ? (int)CRTC_InternalState.HorizontalSyncCount : -1;
}
#endif
void CRTC_DoCycles(int Cycles)
{
/* Amiga port (19 Oct 2026): count down staggered DMA interrupts (asic.c
 * ASIC_DMA_Tick) over the cycles run after the HSYNC that set them, so one
 * due within this Z80 instruction is pending at its end, as on the CPC+. */
#ifndef NO_DMA_STAGGER
#define ASIC_DMA_IntPending_Now() ASIC_DMA_IntPending
#define DMA_TICK(n) do { if (ASIC_DMA_IntPending) ASIC_DMA_Tick(n); } while (0)
#else
#define ASIC_DMA_IntPending_Now() 0
#define DMA_TICK(n) do { } while (0)
#endif
#ifdef NO_E
	while (Cycles-- > 0)
	{
		int Pending = ASIC_DMA_IntPending_Now();
		CRTC_DoOneCycle();
		if (Pending) DMA_TICK(1);
	}
#else
	STATS(StatsE_Calls++);
	while (Cycles > 0)
	{
		int Pending;
		if (!CRTC_Run.valid) CRTC_PrepareRun();
		if (CRTC_RunLeft > 0)
		{
			int m = CRTC_RunLeft < Cycles ? CRTC_RunLeft : Cycles;
#ifndef NO_DEFER
			if (m == Cycles && m < CRTC_RunLeft && !ASIC_DMA_IntPending_Now())
			{
				/* quiet cycles short of the event: draw them later */
				CRTC_Pending += m;
				CRTC_RunLeft -= m;
				break;
			}
			if (CRTC_Pending) { int n = CRTC_Pending; CRTC_Pending = 0; CRTC_RunCells(n + m); }
			else
#endif
			CRTC_RunCells(m);
			STATS((StatsE_Runs++, StatsE_RunCycles += m));
			CRTC_RunLeft -= m;
			Cycles -= m;
			DMA_TICK(m);
			if (Cycles == 0) break;
		}
		CRTC_Flush();           /* cells before the event (left was 0) */
		Pending = ASIC_DMA_IntPending_Now();
		CRTC_DoOneCycle();      /* the event cycle */
		if (Pending) DMA_TICK(1);   /* not those this cycle's HSYNC set */
		STATS(StatsE_Events++);
		CRTC_Run.valid = 0;
		Cycles--;
	}
#endif
#undef DMA_TICK
#undef ASIC_DMA_IntPending_Now
}


#if 0

/* HStage_Types */
#define		CRTC_HSTAGE_CHECK_HTOT			0x0001
#define		CRTC_HSTAGE_CHECK_HEND			0x0002
#define		CRTC_HSTAGE_CHECK_HSYNC_START	0x0004
#define		CRTC_HSTAGE_CHECK_HSYNC_END		0x0008
#define		CRTC_HSTAGE_CHECK_HSTART		0x0010

/* HCount of next stage */
unsigned char HStage_Next;
/* describes what to check at this h stage */
unsigned char HStage_Type;

unsigned char HStageCheck;

static void	CRTC_HStage_UpdateClosestStage(void)
{
	HStage_Type = 0;
	HStage_Next = 0x0ff;

	/* check HTOT */
	if (HStageCheck & CRTC_HSTAGE_CHECK_HTOT)
	{
		/* is HTOT closer than current H Stage? */
		if (CRTCRegisters[0]<=HStage_Next)
		{
			HStage_Type|=CRTC_HSTAGE_CHECK_HTOT;

			if (CRTCRegisters[0]<HStage_Next)
			{
				/* if less, then we do not want to check any other bits, but this one.
				if equal, we check this too as well as previously set flags */
				HStage_Type&=CRTC_HSTAGE_CHECK_HTOT;
			}

			HStage_Next = CRTCRegisters[0];
		}
	}

	/* check HEND */
	if (HStageCheck & CRTC_HSTAGE_CHECK_HEND)
	{
		/* is HEND closer than current H Stage? */
		if (CRTC_InternalState.HEnd<=HStage_Next)
		{
			HStage_Type|=CRTC_HSTAGE_CHECK_HEND;

			if (CRTC_InternalState.HEnd<HStage_Next)
			{
				/* if less, then we do not want to check any other bits, but this one.
				if equal, we check this too as well as previously set flags */
				HStage_Type&=CRTC_HSTAGE_CHECK_HEND;
			}

			HStage_Next = CRTC_InternalState.HEnd;
		}
	}


	if (HStageCheck & CRTC_HSTAGE_CHECK_HSTART)
	{
		/* is HSTART closer than current H Stage? */
		if (CRTC_InternalState.HStart<=HStage_Next)
		{
			HStage_Type |= CRTC_HSTAGE_CHECK_HSTART;

			if (CRTC_InternalState.HStart<HStage_Next)
			{
				/* if less, then we do not want to check any other bits, but this one.
				if equal, we check this too as well as previously set flags */
				HStage_Type &= CRTC_HSTAGE_CHECK_HSTART;
			}

			HStage_Next = CRTC_InternalState.HStart;
		}
	}
}



#endif

#if 0
static int AccumulatedCycles;
static int RenderStageCount;
static CRTC_RENDER_STAGE	*pCurrentRenderStage;
static CRTC_RENDER_STAGE	RenderStages[64];


static void CRTC_EndRenderStage(void)
{
	/* set number of cycles in this stage */
	pCurrentRenderStage->Count = AccumulatedCycles;
	AccumulatedCycles = 0;
}

static void	CRTC_NextRenderStage(unsigned long Flags)
{
	CRTC_EndRenderStage();

	/* next render stage */
	pCurrentRenderStage++;
	/* update number of render stages */
	RenderStageCount++;

	/* store current MA */
	pCurrentRenderStage->MA = CRTC_InternalState.MALine + CRTC_InternalState.HCount;
	/* store rendering method to use */
	pCurrentRenderStage->RenderType = CRTC_InternalState.CRTC_RenderType;
	pCurrentRenderStage->Flags = Flags;
}

static void	CRTC_FirstRenderStage(void)
{
	RenderStageCount=1;
	pCurrentRenderStage = &RenderStages[0];
	pCurrentRenderStage->MA = CRTC_InternalState.MALine + CRTC_InternalState.HCount;
	pCurrentRenderStage->RenderType = CRTC_InternalState.CRTC_RenderType;
	pCurrentRenderStage->Flags = 0;
}
#endif

void    CRTC_Reset(void)
{
	CRTC_InvalidateRun();   /* Amiga port */
        int i;


		CRTC_InternalState.DontRender = TRUE;

		/* vsync counter not active */
        CRTC_ClearFlag(CRTC_VSCNT_FLAG);
		/* not in hsync */
        CRTC_ClearFlag(CRTC_HS_FLAG);
		/* not in a vsync */
        CRTC_ClearFlag(CRTC_VS_FLAG);
		/* not reached end of line */
		CRTC_ClearFlag(CRTC_HTOT_FLAG);
		/* not reached end of frame */
		CRTC_ClearFlag(CRTC_VTOT_FLAG);

		CRTC_InternalState.GA_State.GA_Flags &=~GA_HSYNC_FLAG;
		CRTC_InternalState.GA_State.GA_Flags &=~GA_VSYNC_FLAG;

		/* not reached last raster in char */
		CRTC_ClearFlag(CRTC_MR_FLAG);
		/* not in vertical adjust */
        CRTC_ClearFlag(CRTC_VADJ_FLAG);
		/* do not display graphics */
		CRTC_ClearFlag(CRTC_VDISP_FLAG);
		CRTC_ClearFlag(CRTC_HDISP_FLAG);

		CRTC_ClearFlag(CRTC_R8DT_FLAG);

        /* reset all registers */
        for (i=0; i<16; i++)
        {
                /* select register */
                CRTC_RegisterSelect(i);

                /* write data */
                CRTC_WriteData(0);
        }

        /* reset CRTC internal registers */

        /* reset horizontal count */
        CRTC_InternalState.HCount = 0;
        /* reset line counter (vertical count) */
        CRTC_InternalState.LineCounter = 0;
        /* reset raster count */
        CRTC_InternalState.RasterCounter = 0;
        /* reset MA */
        CRTC_InternalState.MA = 0;
        CRTC_InternalState.MALine = CRTC_InternalState.MA;
        CRTC_InternalState.Frame = 0;

		CRTC_MonitorReset();

#ifdef LESS_MULTS
        Render_FirstLine();
#endif
}

void	CRTC_SetRenderState(BOOL State)
{
	CRTC_InvalidateRun();   /* Amiga port */
	CRTC_InternalState.DontRender = State;
#ifndef NO_SKIPSPR
	if (!State && ASIC_SpriteMaskStale)
	{
		ASIC_SpriteMaskStale = 0;
		ASIC_GenerateSpriteActiveMaskForLine(ASICCRTC_Line);
	}
#endif
}

static unsigned long ClocksToLightPenTrigger;
static unsigned long LightPen_Strobe = 0;
#if 0
/* x pos in pixel coords, y pos in pixel coords */
void	CRTC_LightPen_Trigger(int XPos, int YPos)
{
	unsigned long NopsInX, NopsInY;
	/* x pos is in mode 2 pixels
	 y pos is in mode 2 pixels

	 x,y pos are in visible display area

	 in mode 2, there are 16 pixels per nop.
	 each nop is 2 bytes

	 not correct.
*/
	/* us per x position */
	NopsInX = (XPos>>4);
	/* 64 us per line */
	NopsInY = (YPos<<6);

	ClocksToLightPenTrigger = NopsInY + NopsInX;


	LightPen_Strobe = 1;

}

void	CRTC_LightPen_Trigger(int X, int Y)
{
	unsigned long Nops;
	unsigned long MonitorLine;
	unsigned long LinesToTrigger;
	unsigned long MonitorX;
	unsigned long CharsToTrigger;

	/* get current monitor line we are on. */
	MonitorLine = CRTC_InternalState.Monitor_State.MonitorScanLineCount;

	/* work out number of complete lines until the trigger should occur */
	if (Y>MonitorLine)
	{
		LinesToTrigger = Y - MonitorLine;
	}
	else
	{
		LinesToTrigger = (312 - MonitorLine) + Y;
	}

	Nops = (LinesToTrigger<<6);

	MonitorX = CRTC_InternalState.Monitor_State.MonitorHorizontalCount;

	X = (X>>(4-1)) + X_CRTC_CHAR_OFFSET;

	if (X>MonitorX)
	{
		CharsToTrigger = X - MonitorX;
	}
	else
	{
		CharsToTrigger = (64 - MonitorX) + X;
	}

	Nops += (CharsToTrigger>>1);


/*		unsigned long Nops;

		Nops = (YPos<<6) + (XPos>>5) + ((8*10)*64);
*/
//		CRTC_LightPen_Trigger(Nops);



	LightPen_Strobe = 1;

	ClocksToLightPenTrigger = Nops;
}

void	CRTC_LightPen_Update(unsigned long NopsPassed)
{
	if (LightPen_Strobe)
	{
		if (NopsPassed>=ClocksToLightPenTrigger)
		{
			/* signal that light pen register is full */
			UM6845R_StatusRegister |=0x01;

			/* grab current MA */
			CRTC_LightPenMA = CRTC_InternalState.MALine + CRTC_InternalState.HCount;

			CRTC_LightPenMA &= ~0x0c000;

			/* re-write Light Pen data (read-only!) */
			CRTCRegisters[16] = (CRTC_LightPenMA>>8) & 0x0ff;
			CRTCRegisters[17] = CRTC_LightPenMA & 0x0ff;


			LightPen_Strobe = 0;
		}

		ClocksToLightPenTrigger -= NopsPassed;

	}
}
#endif

#ifndef NO_SAVESTATE
/* Amiga port (save states, 28 Oct 2026): the CRTC, monitor and Plus CRTC state for
 * cpc/savestate.c. Cells still deferred (CRTC_Pending) are drawn first: what they
 * draw cannot change any more. The render functions and the run context are set
 * up again on load (the run is worked out afresh before the next cycles). */
#include "savestate.h"
void SS_Crtc(SS_IO *io)
{
	CRTC_INTERNAL_STATE *s = &CRTC_InternalState;
	MONITOR_INTERNAL_STATE *m = &s->Monitor_State;
	GA_INTERNAL_STATE *g = &s->GA_State;
	int fp = 64 * 16, fu = 0, fc = 0;
#ifndef NO_HFLYWHEEL
	fp = HFlyP; fu = HFlyU; fc = HFlyCells;
#endif
	if (!io->load) CRTC_Flush();
	SS_V(io, s->CRTC_Flags); SS_V(io, s->CRTC_HalfHtotFlags); SS_V(io, s->CRTC_FlagsAtLastHsync); SS_V(io, s->CRTC_FlagsAtLastHtot);
	SS_V(io, s->HCount); SS_V(io, s->HStart); SS_V(io, s->HEnd); SS_V(io, s->HorizontalSyncWidth); SS_V(io, s->HorizontalSyncCount);
	SS_V(io, s->RasterCounter); SS_V(io, s->LineCounter); SS_V(io, s->VerticalSyncWidth); SS_V(io, s->VerticalSyncCount);
	SS_A(io, s->CRTC_HSyncTable); SS_A(io, s->GA_HsyncTable); SS_A(io, s->CRTC_WriteMaskTable); SS_A(io, s->CRTC_ReadMaskTable);
	SS_V(io, s->InterlaceAndVideoMode); SS_V(io, s->Frame); SS_V(io, s->VertAdjustCount); SS_V(io, s->HDelayReg8);
	SS_V(io, s->CRTC_RenderType); SS_V(io, s->CRTC_Type); SS_V(io, s->CRTC_Reg); SS_V(io, s->HDispAdd);
	SS_V(io, s->Reg9Mask); SS_V(io, s->RasterMA); SS_V(io, s->MA); SS_V(io, s->MALine); SS_V(io, s->MAStore);
	SS_V(io, m->LinesAfterVsync); SS_V(io, m->CharsAfterHsync); SS_V(io, m->MonitorScanLineCount);
	SS_V(io, m->VSyncRetraceCount); SS_V(io, m->HSyncRetraceCount); SS_V(io, m->MonitorVsyncCount);
	SS_V(io, m->MonitorFlags); SS_V(io, m->pad); SS_V(io, m->MonitorHorizontalCount);
	SS_V(io, g->GA_Flags); SS_V(io, g->GA_HSyncWidth); SS_V(io, g->GA_HSyncCount); SS_V(io, g->GA_VSyncWidth);
	SS_V(io, g->GA_VSyncCounter); SS_V(io, g->CRTC_PreviousVsyncState);
	SS_V(io, s->DontRender); SS_V(io, s->GraphicsLong); SS_A(io, s->Pixels);
	SS_A(io, CRTCRegisters); SS_A(io, CRTCRegistersBackup);
	SS_V(io, UM6845R_StatusRegister); SS_V(io, CRTC_LightPenMA); SS_V(io, ASIC_RasterMA);
	SS_V(io, ASICCRTC_SoftScroll); SS_V(io, ASICCRTC_VerticalSoftScroll); SS_V(io, ASICCRTC_Line);
	SS_V(io, ASICCRTC_RasterLine); SS_V(io, ASICCRTC_MALine); SS_V(io, ASIC_RasterLineMatch);
	SS_V(io, ASICCRTC_BlackDisplay); SS_V(io, ASIC_DoScreenSplit); SS_V(io, ASIC_DoScreenSplitDelayed);
	SS_V(io, PreviousHsyncFlags); SS_V(io, fp); SS_V(io, fu); SS_V(io, fc);
	SS_V(io, CRTC_RenderMode); SS_V(io, CPCHardware);
	if (io->load && !io->err) {
#ifndef NO_HFLYWHEEL
		HFlyP = fp; HFlyU = fu; HFlyCells = fc;
#endif
		CRTC_SetRenderFunction(CRTC_RenderMode);
		CRTC_Run.valid = 0;
		CRTC_RunLeft = 0;
		CRTC_Pending = 0;
	}
}
#endif

#ifndef NO_COLDCHIPS
/* Amiga port (24 Dec 2026): power off and on (CPC_PowerCycleMemory; CRTC_Reset follows). CRTC_Reset leaves
 * many counters and flags of the last game. Kept: the CRTC type with its tables and masks, the hardware
 * and the render mode, which are the set-up and not the machine's state. */
void	CRTC_Cold(void)
{
	CRTC_INTERNAL_STATE *s = &CRTC_InternalState;
	CRTC_InvalidateRun();
	s->CRTC_Flags = 0; s->CRTC_HalfHtotFlags = 0; s->CRTC_FlagsAtLastHsync = 0; s->CRTC_FlagsAtLastHtot = 0;
	s->HCount = 0; s->HStart = 0; s->HEnd = 0; s->HorizontalSyncWidth = 0; s->HorizontalSyncCount = 0;
	s->RasterCounter = 0; s->LineCounter = 0; s->VerticalSyncWidth = 0; s->VerticalSyncCount = 0;
	s->InterlaceAndVideoMode = 0; s->Frame = 0; s->VertAdjustCount = 0; s->HDelayReg8 = 0;
	s->CRTC_Reg = 0; s->HDispAdd = 0; s->RasterMA = 0; s->MA = 0; s->MALine = 0; s->MAStore = 0;
	memset(&s->Monitor_State, 0, sizeof s->Monitor_State);
	memset(&s->GA_State, 0, sizeof s->GA_State);
	s->GraphicsLong = 0; memset(s->Pixels, 0, sizeof s->Pixels);
	memset(CRTCRegisters, 0, sizeof CRTCRegisters); memset(CRTCRegistersBackup, 0, sizeof CRTCRegistersBackup);
	UM6845R_StatusRegister = 0; CRTC_LightPenMA = 0; ASIC_RasterMA = 0;
	ASICCRTC_SoftScroll = 0; ASICCRTC_VerticalSoftScroll = 0; ASICCRTC_Line = 0; ASICCRTC_RasterLine = 0;
	ASICCRTC_MALine = 0; ASIC_RasterLineMatch = 0; ASICCRTC_BlackDisplay = 0; ASIC_DoScreenSplit = 0;
	ASIC_DoScreenSplitDelayed = 0; PreviousHsyncFlags = 0;
#ifndef NO_HFLYWHEEL
	HFlyP = 64 * 16; HFlyU = 0; HFlyCells = 0;
#endif
}
#endif
