#include "fdi.h"
#include "fdd.h"
#include "diskimage/diskimg.h"

/* floppy disc interface sits between the fdc and the
fdd */

static FDI fdi;

/* ABBA drive switch; use to swap drives */
static unsigned long FDI_DriveSwitch = 0;
/* side switch; used to swap sides */
static unsigned long FDI_SideSwitch = 0;
/* disc motor output from floppy disc interface */
static int FDI_MotorState;

/* swap drives */
void FDI_SwapDrives(void)
{
	FDI_DriveSwitch^=0x01;
}

/*-----------------------------------------------------------------------*/
/* get state of motor output from floppy disc interface */
BOOL FDI_GetMotorState(void)
{
	if ((FDI_MotorState & 0x01)==0x01)
	{
		return TRUE;
	}
	
	return FALSE;
}

/*-----------------------------------------------------------------------*/
/* set state of motor output from floppy disc interface */
void	FDI_SetMotorState(int MotorStatus)
{	
	int i;

	FDI_MotorState = MotorStatus & 0x01;

	for (i=0; i<2; i++)
	{
		FDD_SetMotorState(i,MotorStatus);
	}

}

#define FDI_UNIT_MASK 0x01

/*-----------------------------------------------------------------------*/
/* floppy disc interface set drive */
void FDI_SetPhysicalDrive(unsigned long Value)
{
	/* map fdc drive output to physical drive selects */
	fdi.PhysicalDrive = Value & FDI_UNIT_MASK;
	fdi.PhysicalDrive = fdi.PhysicalDrive ^ FDI_DriveSwitch;
}

/*-----------------------------------------------------------------------*/

/* update physical side selection based on side output from fdc and
	side switch selection */
void FDI_SetPhysicalSide(unsigned long Value)
{
	fdi.drive = FDD_GetDrive(fdi.PhysicalDrive);

	/* double sided? */
	if (fdi.drive->Flags & FDD_FLAGS_DOUBLE_SIDED)
	{
		/* side can be changed */

		fdi.PhysicalSide = Value^FDI_SideSwitch;
	}
	else
	{
		/* side can't be changed */
		fdi.PhysicalSide = 0;
	}
	fdi.drive->Flags &=~FDD_FLAGS_DRIVE_INDEX;

}
/*-----------------------------------------------------------------------*/
unsigned long FDI_GetSelectedDriveFlags(void)
{
	return FDD_GetFlags(fdi.PhysicalDrive);
}
/*-----------------------------------------------------------------------*/
void FDI_PerformStep(unsigned long DriveIndex, int Direction)
{
	FDI_SetPhysicalDrive(DriveIndex);

	FDD_PerformStep(fdi.PhysicalDrive, Direction);

	fdi.drive->CurrentIDIndex = 0;
	fdi.drive->Flags &=~FDD_FLAGS_DRIVE_INDEX;
}

unsigned long	FDI_GetNextID(CHRN *pCHRN)
{
	unsigned long SPT;

	SPT = DiskImage_GetSectorsPerTrack(
					fdi.PhysicalDrive,
					fdi.drive->CurrentTrack,
					fdi.PhysicalSide);

	if ((SPT==0) || (fdi.Density==0))
	{
		/* if there are no sectors on this track, we see a index pulse */
		return 1;
	}

	/* was index flag set last time around? */
	if ((fdi.drive->Flags & FDD_FLAGS_DRIVE_INDEX)==0)
	{
		/* no */

		/* increment */
		fdi.drive->CurrentIDIndex++;

		/* beyond last sector of this track? */
		if (fdi.drive->CurrentIDIndex FDI_PAST SPT)
		{
			/* yes, reset id */

			fdi.drive->CurrentIDIndex = 0;

			/* set index flag */
			fdi.drive->Flags |= FDD_FLAGS_DRIVE_INDEX;
			/* return index flag state */
			return 1;
		}
	}
	else
	{
		/* clear index flag, don't increment counter this time */
		fdi.drive->Flags &=~FDD_FLAGS_DRIVE_INDEX;
	}


	/* get the id */
	DiskImage_GetID(
		fdi.PhysicalDrive,
		fdi.drive->CurrentTrack,
		fdi.PhysicalSide,
		fdi.drive->CurrentIDIndex,pCHRN);

	return 0;
}


void	FDI_ReadSector(char *pBuffer)
{
	/* get sector data */
	DiskImage_GetSector(
		fdi.PhysicalDrive, 
		fdi.drive->CurrentTrack,
		fdi.PhysicalSide,
		fdi.drive->CurrentIDIndex,pBuffer);
}

void	FDI_WriteSector(char *pBuffer, int Mark)
{
	DiskImage_PutSector(
		fdi.PhysicalDrive,
		fdi.drive->CurrentTrack,
		fdi.PhysicalSide,
		fdi.drive->CurrentIDIndex,pBuffer,Mark);
}

void	FDI_EmptyTrack(void)
{
	DiskImage_EmptyTrack(
		fdi.PhysicalDrive,
		fdi.drive->CurrentTrack,
		fdi.PhysicalSide
		);
}

void	FDI_AddSector(CHRN *pCHRN, int N, int Filler)
{
	DiskImage_AddSector(fdi.PhysicalDrive, 
		fdi.drive->CurrentTrack, 
		fdi.PhysicalSide, pCHRN,N, Filler);
}

void	FDI_SetDensity(int State)
{
	if (State!=0)
	{
		fdi.Density = 1;
	}
	else
	{
		fdi.Density = 0;
	}
}

#ifndef NO_SAVESTATE
/* Amiga port (save states, 28 Oct 2026): the disc interface for cpc/savestate.c (the
 * drive pointer as the drive number, -1: none) */
#include "savestate.h"
void SS_Fdi(SS_IO *io)
{
	long d = -1;
	if (!io->load && fdi.drive) d = fdi.drive == FDD_GetDrive(0) ? 0 : fdi.drive == FDD_GetDrive(1) ? 1 : -2;
	if (d == -2) SS_Fail(io, "Save state: unknown drive selected");
	d = SS_Long(io, d);
	SS_V(io, fdi.PhysicalDrive); SS_V(io, fdi.PhysicalSide); SS_V(io, fdi.Density);
	SS_V(io, FDI_DriveSwitch); SS_V(io, FDI_SideSwitch); SS_V(io, FDI_MotorState);
	if (io->load && !io->err) {
		if (d < -1 || d > 1) SS_Fail(io, "The state is damaged (disc interface)");
		else fdi.drive = d < 0 ? NULL : FDD_GetDrive((int)d);
	}
}
#endif
