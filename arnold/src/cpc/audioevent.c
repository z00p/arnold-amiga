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
#include "audioevent.h"
#include "cpc.h"
//#include "debugmain.h"  
#include "psg.h"

#include "headers.h"

#include "host.h"

#ifndef NO_SNDAA
extern unsigned long PSG_RenderSpan(unsigned long Span, unsigned long *pRight);
#endif

void	Digiblaster_Reset(void);

int SamplesToGenerate;
int AudioEvent_SampleBits;
int AudioEvent_SampleChannels;

void	AudioEvent_ConvertToOutputFormat_8BitStereo(char *pSrcBuffer, char *pDestBuffer, int Count);

static int *pVolumeLookupPSG;
static int (*pAudioWriteFunc)(unsigned char *, unsigned long, unsigned long);
int AudioEvent_Mix8BitStereo(unsigned char *, unsigned long, unsigned long);
int AudioEvent_Mix8BitMono(unsigned char *, unsigned long, unsigned long);
int AudioEvent_Mix16BitStereo(unsigned char *, unsigned long, unsigned long);
int AudioEvent_Mix16BitMono(unsigned char *, unsigned long, unsigned long);
void    Audio_Init(int newFrequency, int newBitsPerSample, int newNoOfChannels);

unsigned char *Digiblaster_Buffer = NULL;
unsigned char *pMixedSampleData = NULL;




int     AudioSampleRate;
/*int AudioNopCount=0; */
/*int NopCountVol=0; */
/*int NopCountVolBase = 0; */
unsigned char Vol;
BOOL DAC_AudioActive = TRUE;


float   NopScale;
float   SamplesPerPSGEvent;
FIXED_POINT16   fNopScale;
float   NopsPerSample;


/* screen refresh frequency */
float ScreenRefreshFrequency;
/* no of samples per screen refresh */
float   SamplesPerScreen;
/* no of bytes per sample element. */
int             BytesPerSample;
/* bytes per sample part - e.g. for a single channel */
int BytesPerSamplePart;

/* size of sample buffer */
int             AudioBufferSize;

int AudioBufSize;

/* addr of audio buffer */
unsigned char *pAudioBuffer = NULL;
unsigned char *pAudioBuffer2 = NULL;

/* sample rate */
unsigned long SampleRate;
/* bits per sample */
int BitsPerSample;
/* no of channels */
int NoOfChannels;
/* no of samples per Nop-Cycle */
float SamplesPerNop;
/* no of PSG events per sample */
float PSGEventsPerSample;
/* no of nops per sample */
float NopsPerSample;

FIXED_POINT16   fSamplesPerPSGEvent;
FIXED_POINT16   fNopsPerSample;
FIXED_POINT16   fPSGEventsPerSample;
FIXED_POINT16   fSamplesPerNop;

int NoOfSamplesInSampleBuffer;


/* use this to store volume in logarithmic steps */
static unsigned long             VolumeLookup8Bit[32];
static unsigned long             VolumeLookup16Bit[32];

static unsigned long			Digiblaster_Lookup16Bit[256];
static unsigned long			Digiblaster_Lookup8Bit[256];



/*---------- EVENT BUFFER -----------*/
/* size of event buffer to store events */
static unsigned long EventBufferLength;
/* pointer to base of event buffer */
static char *pEventBuffer;
/* pointer to position to add next event */
static char *pEventBufferStartPtr;
static char *pEventBufferPtr;
/* no of events currently in buffer */
static int NoOfEventsInBuffer;
/* NOP count at which this event buffer was started */
static int EventBufferNopCount;

static FIXED_POINT16    NopCount;

void    AudioEvent_Initialise(void)
{
        int NoOfEvents;

        /* max number of events in a frame is dictated by the total number of nops
        in a frame. (19968). In practice, the maximum achieveable update rate is
        15khz (CPC+ DMA), or about 11khz (CPC). */

        NoOfEvents = 19968;

        EventBufferLength = NoOfEvents*sizeof(AUDIO_EVENT);

        pEventBuffer = malloc(EventBufferLength);

        if (pEventBuffer!=NULL)
        {

                AudioEvent_RestartEventBuffer(0);
        }

        NopCount.FixedPoint.L = 0;
}

static int	AY_VolumeTranslation[]= {0,0,0,1,1,1,2,3,4,6,8,10,14,19,24,31};

void	Audio_Reset(void)
{
		/* empty event buffer ready for next re-fill */
		AudioEvent_RestartEventBuffer(CPC_GetNopCount());

		Digiblaster_Reset();
}

void    Audio_Init(int newFrequency, int newBitsPerSample, int newNoOfChannels)
{
        SampleRate = newFrequency;
        BitsPerSample = newBitsPerSample;
        NoOfChannels = newNoOfChannels;

        ScreenRefreshFrequency = 50.08f;
	
        /* no of samples per screen refresh */
        SamplesPerScreen = (float)SampleRate/(float)ScreenRefreshFrequency;
	


		


        /* no of bytes per sample element */

        /* calculate size of sample buffer */
        AudioBufSize = (int)(SamplesPerScreen * 4.0f);	/*BytesPerSample; */
		AudioBufferSize = AudioBufSize;

        NoOfSamplesInSampleBuffer = (int)SamplesPerScreen;
#ifndef NO_SNDLUT_FIX
        /* soundq (21 Oct 2026): the first block was converted with SamplesToGenerate
           still 0 (it is set after the conversion), so the host got the buffer's
           uninitialised memory (0xDEDE in WinUAE: a click/thump at the start) */
        SamplesToGenerate = NoOfSamplesInSampleBuffer;
#endif


        /* allocate memory for sample buffer */
        pAudioBuffer = (unsigned char *)malloc(AudioBufSize);
        pAudioBuffer2 = (unsigned char *)malloc(AudioBufSize);
		Digiblaster_Buffer = (unsigned char *)malloc(AudioBufSize);
		pMixedSampleData  = (unsigned char *)malloc(AudioBufSize);
	
		Digiblaster_Init();

        if (pAudioBuffer!=NULL)
        {
                /* initialise buffer */
                memset(pAudioBuffer, 0x080, AudioBufferSize);
        }

        /* samples per nop */
        SamplesPerNop = (float)SamplesPerScreen/(float)NOPS_PER_FRAME;

        NopsPerSample = (float)NOPS_PER_FRAME/(float)SamplesPerScreen;

        /* samples per psg event */
        /* the PSG clock is divided by 8, and used for tone and noise
        generation.
        Therefore, we only really need a clock resolution of PSG_CLOCK_FREQUENCY/8 */
        PSGEventsPerSample = (float)(PSG_CLOCK_FREQUENCY>>3)/(float)SampleRate;
                   PSGEventsPerSample =
//(float)(PSG_CLOCK_FREQUENCY>>3)/(float)SampleRate;

        /* fixed point versions */
        fSamplesPerPSGEvent.FixedPoint.L = (int)(PSGEventsPerSample*65536.0f);
        fNopScale.FixedPoint.L = (int)(SamplesPerNop*65536.0f);
        fNopsPerSample.FixedPoint.L = (int)(NopsPerSample*65536.0f);
        fPSGEventsPerSample.FixedPoint.L = (int)(PSGEventsPerSample*65536.0f);
        /* samples per nop */
        fSamplesPerNop.FixedPoint.L = (int)(SamplesPerNop*65536.0f);

		{
			float NopsPerSecond;
			float NopsPerSample;
			float PSGEventsPerSample;

			NopsPerSecond = 19968*ScreenRefreshFrequency;
			
			NopsPerSample = NopsPerSecond/SampleRate;

			PSGEventsPerSample = (float)(PSG_CLOCK_FREQUENCY>>3)/(float)SampleRate;

			fNopsPerSample.FixedPoint.L = (int)(NopsPerSample*65536.0f);
			fPSGEventsPerSample.FixedPoint.L = (int)(PSGEventsPerSample*65536.0f); 
		}



		PSG_InitialiseToneUpdates(&fPSGEventsPerSample);


        /* initialise format that samples will be written to file as */
    //    WavOutput_InitialiseFormat(NoOfChannels, SampleRate, BitsPerSample);
        {
                int i;

                /* initialise volume lookup - could store logarithmic scale if wanted */
                /* value in table is 8-bit byte to write to sample */
                for (i=0; i<32; i++)
                {
					VolumeLookup8Bit[i] = (i<<2);	/*^0x080; */
               
				}

                for (i=0; i<32; i++)
                {
                        VolumeLookup16Bit[i] = (i<<(11-1)); 
                }
        
				for (i=0; i<256; i++)
				{
					Digiblaster_Lookup8Bit[i] = i;
					Digiblaster_Lookup16Bit[i] = i<<7;
				}

		}
}

void    Audio_Finish(void)
{
        if (pAudioBuffer!=NULL)
        {
                free(pAudioBuffer);
        }
        if (pAudioBuffer2!=NULL)
        {
                free(pAudioBuffer2);
        }

		if (Digiblaster_Buffer!=NULL)
			free(Digiblaster_Buffer);


}

void    Audio_Enable(BOOL State)
{
        DAC_AudioActive = State;
}


void    AudioEvent_SetFormat(int SampleRate, int SampleBits, int SampleChannels)
{
        AudioEvent_SampleBits = SampleBits;
		AudioEvent_SampleChannels = SampleChannels;
        Audio_Init(SampleRate, SampleBits, SampleChannels);

}

void    AudioEvent_Finish(void)
{
        if (pEventBuffer!=NULL)
        {
                free(pEventBuffer);
                pEventBuffer = NULL;
        }

        Audio_Finish();
}

/* start entering new events from start of buffer */
void    AudioEvent_RestartEventBuffer(int CPCNopCount)
{
        pEventBufferPtr = pEventBuffer;
        NoOfEventsInBuffer = 0;
        EventBufferNopCount = CPCNopCount;      
}

/* add event to buffer as long as there is space, otherwise silently ignore it */
void    AudioEvent_AddEventToBuffer(unsigned long EventType, unsigned long Value1, unsigned long Value2)
{
        if (pEventBuffer!=NULL)
        {
                if (pEventBufferPtr<(pEventBuffer + EventBufferLength))
                {
                        AUDIO_EVENT *pEvent = (AUDIO_EVENT *)pEventBufferPtr;

                        pEvent->NopCount = CPC_GetNopCount();
                        pEvent->Type = EventType;

                        switch (EventType)
						{
							case AUDIO_EVENT_PSG:
							{
                                pEvent->AudioEvent.PSG_Event.PSG_Register = Value1;
                                pEvent->AudioEvent.PSG_Event.PSG_RegisterData = Value2;
							}
							break;

							case AUDIO_EVENT_DIGIBLASTER:
							{
                                pEvent->AudioEvent.Digiblaster_Event.Volume = Value1;
							}
							break;

							case AUDIO_EVENT_TAPE:
							{
                                pEvent->AudioEvent.Tape_Event.Volume = Value1;
							}
							break;

							default:
								break;
						}

                        pEventBufferPtr+=sizeof(AUDIO_EVENT);
                        NoOfEventsInBuffer++;
                }
        }
}


/* left and right audio channel volumes from digiblaster sound device */
unsigned long Digiblaster_Volume=0x080;
unsigned long Tape_Volume = 0;








char *AudioEvent_UpdateCycle(char *pAudioPtr)
{
	PSG_OUTPUT_VOLUME PSG_Output;
    signed char LeftVolume;
	signed char RightVolume;
	
	/* update PSG and get volume outputs for channel A,B and C */
	PSG_Output = PSG_UpdateChannels(&fPSGEventsPerSample);
    
	/* Mix Volume channels as on a real CPC */

	LeftVolume = (signed char)((PSG_Output.VolA>>1) + (PSG_Output.VolB>>1));
	RightVolume = (signed char)((PSG_Output.VolC>>1) + (PSG_Output.VolB>>1));

	/* Left Volume = A + (C>>1); Right Volume = B + (C>>1); */
/*	ChannelBVolume = AY_VolumeTranslation[PSG_Output.VolB]>>1; */

/*  LeftVolume = (AY_VolumeTranslation[PSG_Output.VolA]>>1) + ChannelBVolume; */
/*	RightVolume = (AY_VolumeTranslation[PSG_Output.VolC]>>1) + ChannelBVolume; */

	/* store outputs */
	pAudioPtr[0] = LeftVolume;
	pAudioPtr[1] = RightVolume;
#ifndef NO_SNDLUT_FIX
	pAudioPtr[2] = 0;   /* no fraction (see AudioEvent_ConvertToOutputFormat_16BitStereo) */
	pAudioPtr[3] = 0;
#endif
/*	pAudioPtr[2] = Digiblaster_Volume; */
	pAudioPtr+=4;

	return pAudioPtr;       
}


#if 0
void	AudioEvent_ConvertToOutputFormat_8BitStereo(char *pSrcBuffer, char *pDestBuffer, int Count)
{
	int i;

	char *pSrcAudioPtr = pSrcBuffer;
	char *pDestAudioPtr = pDestBuffer;

	for (i=0; i<Count; i++)
	{
		unsigned char PSG_LeftVolume, PSG_RightVolume;
		unsigned char Digiblaster_Vol;

		/* get left volume, get right volume */
		PSG_LeftVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		PSG_RightVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		pSrcAudioPtr+=2;

		pDestAudioPtr[0] = PSG_LeftVolume;
		pDestAudioPtr++;
		pDestAudioPtr[0] = PSG_RightVolume;
		pDestAudioPtr++;
	}

/*	{
		for (i=0; i<Count; i++)
		{
			unsigned char *pSource;

			unsigned char Data;

			Data = pSource[0];

			Data = (Data>>1) + 
		}
	}
*/
}
#endif

void	AudioEvent_ConvertToOutputFormat_8BitMono(char *pSrcBuffer, char *pDestBuffer, int Count)
{
	int i;

	char *pSrcAudioPtr = pSrcBuffer;
	char *pDestAudioPtr = pDestBuffer;

	for (i=0; i<Count; i++)
	{
		unsigned char PSG_LeftVolume, PSG_RightVolume;
		unsigned long PSG_Volume;
/*		unsigned char Digiblaster_Vol; */

		/* get left volume, get right volume */
		PSG_LeftVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		PSG_RightVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
/*		Digiblaster_Vol = Digiblaster_Lookup8Bit[pSrcAudioPtr[0]]>>1; */
		pSrcAudioPtr+=2;
		
		/* mix it */
		PSG_Volume = (PSG_LeftVolume + PSG_RightVolume)>>1;

		pDestAudioPtr[0] = PSG_Volume;	/*(VolumeLookup8Bit[PSG_Volume]>>1) + Digiblaster_Vol; */
		pDestAudioPtr++;
	}
}


void	AudioEvent_ConvertToOutputFormat_16BitStereo(char *pSrcBuffer, char *pDestBuffer, int Count)
{
	int i;

	/* Amiga port (14 Oct 2026): the source holds 4 bytes a sample (left, right,
	   2 unused; AudioEvent_UpdateCycle). It was read as 16-bit words, taking two
	   samples per output one: the first half of each block played at half speed,
	   the rest was silence (and on big-endian the wrong byte). */
	unsigned char *pSrcAudioPtr = (unsigned char *)pSrcBuffer;
	unsigned short *pDestAudioPtr = (unsigned short *)pDestBuffer;

	for (i=0; i<Count; i++)
	{
		unsigned char PSG_LeftVolume, PSG_RightVolume;
	
		/* get left volume, get right volume */
		PSG_LeftVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		PSG_RightVolume = pSrcAudioPtr[0];
		pSrcAudioPtr+=3;
		
#ifndef NO_SNDLUT_FIX
		/* soundq (21 Oct 2026): the mixed bytes are 4..252 (AudioEvent_UpdateCycle),
		   but VolumeLookup16Bit has 32 entries. On the Amiga indices >= 32 read the
		   next table in .bss (Digiblaster_Lookup16Bit, (i-32)<<7, linear by luck),
		   and indices < 32 gave i<<10: loud negative peaks turned into big positive
		   spikes (crackle when two loud channels on a side are low together). Now
		   linear for all: byte << 7, plus the 7-bit fraction the sub-sample PSG
		   render leaves in the spare bytes 2 and 3 (0 without it). 0..32383. */
		pDestAudioPtr[0] = (unsigned short)((PSG_LeftVolume << 7) | (pSrcAudioPtr[-2] & 0x7f));
		pDestAudioPtr++;
		pDestAudioPtr[0] = (unsigned short)((PSG_RightVolume << 7) | (pSrcAudioPtr[-1] & 0x7f));
		pDestAudioPtr++;
#else
		/* mix 8-bit stereo */
		pDestAudioPtr[0] = VolumeLookup16Bit[PSG_LeftVolume];
		pDestAudioPtr++;
		pDestAudioPtr[0] = VolumeLookup16Bit[PSG_RightVolume];
		pDestAudioPtr++;
#endif
	}
}

void	AudioEvent_ConvertToOutputFormat_16BitMono(char *pSrcBuffer, char *pDestBuffer, int Count)
{
	int i;

	/* Amiga port (14 Oct 2026): the source holds 4 bytes a sample (left, right,
	   2 unused; AudioEvent_UpdateCycle). It was read as 16-bit words, taking two
	   samples per output one: the first half of each block played at half speed,
	   the rest was silence (and on big-endian the wrong byte). */
	unsigned char *pSrcAudioPtr = (unsigned char *)pSrcBuffer;
	unsigned short *pDestAudioPtr = (unsigned short *)pDestBuffer;

	for (i=0; i<Count; i++)
	{
		unsigned char PSG_LeftVolume, PSG_RightVolume;
		unsigned long PSG_Volume;

		/* get left volume, get right volume */
		PSG_LeftVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		PSG_RightVolume = pSrcAudioPtr[0];
		pSrcAudioPtr+=3;
		
		/* mix it */
		PSG_Volume = (PSG_LeftVolume + PSG_RightVolume)>>1;

#ifndef NO_SNDLUT_FIX
		pDestAudioPtr[0] = (unsigned short)(PSG_Volume << 7);   /* see the stereo one */
#else
		pDestAudioPtr[0] = VolumeLookup16Bit[PSG_Volume];	/* + Digiblaster_Vol; */
#endif
		pDestAudioPtr++;
	}
}



void	AudioEvent_ConvertToOutputFormat(void)
{
/*    unsigned char *pAudioPtr = pAudioBuffer; */
	unsigned char *pAudio1 = NULL, *pAudio2 = NULL;
	unsigned long AudioBlock1Size = 0, AudioBlock2Size = 0;

	SamplesToGenerate = NoOfSamplesInSampleBuffer;
	AudioBufferSize = (SamplesToGenerate * AudioEvent_SampleChannels * (AudioEvent_SampleBits>>3));

	if (Host_LockAudioBuffer(&pAudio1, &AudioBlock1Size, &pAudio2, &AudioBlock2Size, AudioBufferSize))
	{
		memcpy(pAudio1, pMixedSampleData, AudioBlock1Size);
		
		if (pAudio2!=NULL)
		{
			memcpy(pAudio2, pMixedSampleData+AudioBlock1Size, AudioBlock2Size);
		}

#if 0
		pSrcAudioPtr1 =	pAudioBuffer2;	
		pSrcAudioPtr2 = pSrcAudioPtr1 + (Block1Count<<2);

		switch (AudioEvent_SampleBits)
		{
			case 8:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_8BitStereo(pSrcAudioPtr1,pAudio1,Block1Count);

					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_8BitStereo(pSrcAudioPtr2,pAudio2,Block2Count);
					}
				}
				else
				{
					AudioEvent_ConvertToOutputFormat_8BitMono(pAudioBuffer2, pAudioBuffer, Block1Count);
								
					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_8BitMono(pAudioBuffer2,pAudioBuffer,Block2Count);
					}
				}
			}
			break;

			case 16:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_16BitStereo(pSrcAudioPtr1,pAudio1,Block1Count);

					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_16BitStereo(pSrcAudioPtr2,pAudio2,Block2Count);
					}
				}
				else
				{
					AudioEvent_ConvertToOutputFormat_16BitMono(pAudioBuffer2, pAudioBuffer, Block1Count);
								
					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_16BitMono(pAudioBuffer2,pAudioBuffer,Block2Count);
					}
				}
			}
			break;
		}
#endif
		/* if wave output is enabled, then dump sound data to a wav file */
//		WavOutput_WriteBlock((char *)pAudio1, AudioBlock1Size);
		
		if (pAudio2!=NULL)
		{
//			WavOutput_WriteBlock((char *)pAudio2, AudioBlock2Size);
		}

		/* unlock */
		Host_UnLockAudioBuffer();
	}
}

#if 0
void	AudioEvent_ConvertToOutputFormat(void)
{
    unsigned char *pAudioPtr = pAudioBuffer;
	unsigned char *pAudio1 = NULL, *pAudio2 = NULL;
	unsigned long AudioBlock1Size = 0, AudioBlock2Size = 0;

	AudioBufferSize = (NoOfSamplesInSampleBuffer * AudioEvent_SampleChannels * (AudioEvent_SampleBits>>3));

	if (Host_LockAudioBuffer(&pAudio1, &AudioBlock1Size, &pAudio2, &AudioBlock2Size, AudioBufferSize))
	{
		unsigned char *pSrcAudioPtr1;
		unsigned char *pSrcAudioPtr2;
		int Block1Count = AudioBlock1Size / (AudioEvent_SampleChannels* (AudioEvent_SampleBits>>3));
		int Block2Count = AudioBlock2Size / (AudioEvent_SampleChannels* (AudioEvent_SampleBits>>3));

		pSrcAudioPtr1 =	pAudioBuffer2;	
		pSrcAudioPtr2 = pSrcAudioPtr1 + (Block1Count<<2);

		switch (AudioEvent_SampleBits)
		{
			case 8:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_8BitStereo(pSrcAudioPtr1,pAudio1,Block1Count);

					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_8BitStereo(pSrcAudioPtr2,pAudio2,Block2Count);
					}
				}
				else
				{
					AudioEvent_ConvertToOutputFormat_8BitMono(pAudioBuffer2, pAudioBuffer, Block1Count);
								
					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_8BitMono(pAudioBuffer2,pAudioBuffer,Block2Count);
					}
				}
			}
			break;

			case 16:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_16BitStereo(pSrcAudioPtr1,pAudio1,Block1Count);

					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_16BitStereo(pSrcAudioPtr2,pAudio2,Block2Count);
					}
				}
				else
				{
					AudioEvent_ConvertToOutputFormat_16BitMono(pAudioBuffer2, pAudioBuffer, Block1Count);
								
					if (pAudio2!=NULL)
					{
						AudioEvent_ConvertToOutputFormat_16BitMono(pAudioBuffer2,pAudioBuffer,Block2Count);
					}
				}
			}
			break;
		}

		/* if wave output is enabled, then dump sound data to a wav file */
		WavOutput_WriteBlock(pAudio1, AudioBlock1Size);
		
		if (pAudio2!=NULL)
		{
			WavOutput_WriteBlock(pAudio2, AudioBlock2Size);
		}

		/* unlock */
		Host_UnLockAudioBuffer();
	}
}
#endif

unsigned long AudioEvent_PreviousFraction = 0;

/* go through all events and build sample data */
int     AudioEvent_TraverseAudioEventsAndBuildSampleData(int CPCNopCount, int NopsPerFrameUpdate)
{
        int i;
/*        int EventBufferNopEnd; */

        
        {
        AUDIO_EVENT *pCurrentEvent = (AUDIO_EVENT *)pEventBuffer;

        unsigned char *pAudioPtr = pAudioBuffer2;

        int EventCount = NoOfEventsInBuffer;
        int NopOffset;

        int NopsCountedThisFrame = CPCNopCount - EventBufferNopCount;

        FIXED_POINT16   NopScale;
        FIXED_POINT16   NopsPerSampleScaled;
/*        FIXED_POINT16   PSGEventsPerSample; */

        if (NopsCountedThisFrame==0)
        {
                NopsCountedThisFrame = NopsPerFrameUpdate;
        }

        NopCount.FixedPoint.L = AudioEvent_PreviousFraction;	

        /* nop scale will be 1 if running at exact speed.  */

		/* NopsCountThisFrame = Number Of Nops that have passed between this and the last audio update */
		/* NopsPerFrameUpdate = 19968 = Number Of Nops which should occur in frame for 1:1 sound output */
		
        NopScale.FixedPoint.L = (NopsCountedThisFrame<<16)/NopsPerFrameUpdate;
        
		/* we want the increment to add to the NOP count so that at the end of NoOfSamplesInSampleBuffer it
		gives the number of nops */
		

		NopsPerSampleScaled.FixedPoint.L = fNopsPerSample.FixedPoint.L;	

        if (EventCount<=0)
        {
                /* no events in buffer, therefore, no event data should be looked at */
                NopOffset = -1;
        }
        else
        {
                /* no of nops to first event in buffer */
                NopOffset = pCurrentEvent->NopCount - EventBufferNopCount;
        }

		{
#ifndef NO_SNDAA
			/* soundq (21 Oct 2026, psgplay.c NO_SNDAA): an event splits its sample;
			   the PSG is rendered up to the event, then from it, and the sample is
			   the time-weighted average. SpanRecip turns the NOPs (16.16, >> 8)
			   from the sample's start into a 16.16 fraction of the sample. */
			unsigned long SpanRecip = (1UL<<28) / (unsigned long)(NopsPerSampleScaled.FixedPoint.L>>8);
#endif
			/* for each sample in sample buffer */
			for (i=0; i<NoOfSamplesInSampleBuffer; i++)
			{
#ifndef NO_SNDAA
				unsigned long AccL = 0, AccR = 0, SpanPos = 0, OutL, OutR;
				int Split = 0;
#endif
				/* compare current NopCount to NopCount of next event */
				/* if it is equal or greater, then we must perform this
				event */
#ifndef NO_EVKEEP
/* an event's place in 16.16 NOPs: one from before the block at its start, one too far for 16.16 never */
#define EVENT_AT(o) ((o) < 0 ? 0 : (o) > 32767 ? 0x7fffffff : (o) << 16)
				if (EventCount > 0)
#else
				if (NopOffset!=-1)
#endif
				{
					int NopCountBefore = NopCount.FixedPoint.L;
					int NopCountAfter = NopCount.FixedPoint.L + NopsPerSampleScaled.FixedPoint.L;
#ifndef NO_EVKEEP
					/* Amiga port (24 Dec 2026): every event is played. A block's samples cover about 19964
					 * of its 19968 NOPs, so events in the last few were thrown away; one at the very start,
					 * before the first sample's carried fraction, was never "reached" and held up all the
					 * others of its block. An event before this sample now plays at its start, and what is
					 * left after the last sample is applied there (below). */
					if (NopCountAfter > EVENT_AT(NopOffset))
#else
					if ((NopCountBefore<=(NopOffset<<16)) &&
						(NopCountAfter>(NopOffset<<16)))
#endif
					{
						do
						{
#ifndef NO_SNDAA
							{
#ifndef NO_EVKEEP
								unsigned long Fe = EVENT_AT(NopOffset) <= NopCountBefore ? 0 : (((unsigned long)((NopOffset<<16) - NopCountBefore) >> 8) * SpanRecip) >> 12;
#else
								unsigned long Fe = (((unsigned long)((NopOffset<<16) - NopCountBefore) >> 8) * SpanRecip) >> 12;
#endif
								if (Fe > 0x0ffff) Fe = 0x0ffff;
								if (Fe > SpanPos)
								{
									unsigned long L, R, Sp = Fe - SpanPos;
									L = PSG_RenderSpan(Sp, &R);
									AccL += L * Sp; AccR += R * Sp;
									SpanPos = Fe; Split = 1;
								}
							}
#endif
							/* we need to perform this event */
							switch (pCurrentEvent->Type)
							{
								case AUDIO_EVENT_PSG:
								{
										/* it is a PSG event */

									unsigned long TimeBefore;

									/* gets time before this value was written */
									TimeBefore = (NopOffset<<16) - NopCountBefore;



										PSG_UpdateState(pCurrentEvent->AudioEvent.PSG_Event.PSG_Register, pCurrentEvent->AudioEvent.PSG_Event.PSG_RegisterData);
								}
								break;
#if 0
								case AUDIO_EVENT_DIGIBLASTER:
								{
										/* it is a Digiblaster event */
										Digiblaster_Volume = pCurrentEvent->AudioEvent.Digiblaster_Event.Volume & 0x0ff;
								}
								break;
#endif					
							
								default:
									break;
							}

							EventCount--;

							/* have we run out of events? */
							if (EventCount<=0)
							{
									/* stop it looking for events */
									NopOffset = -1;
							}
							else
							{
									/* next event */
									pCurrentEvent++;

									/* get no of nops to this event */
									NopOffset = pCurrentEvent->NopCount - EventBufferNopCount;
    
							}
						}
#ifndef NO_EVKEEP
						while (EventCount > 0 && NopCountAfter > EVENT_AT(NopOffset));
#else
						while ((NopCountBefore<=(NopOffset<<16)) && 
								(NopCountAfter>(NopOffset<<16)) && (NopOffset!=-1));
#endif
					}
				}
			
#ifndef NO_SNDAA
				if (!Split)
					OutL = PSG_RenderSpan(0x10000, &OutR);
				else
				{
					unsigned long L, R, Sp = 0x10000 - SpanPos;
					L = PSG_RenderSpan(Sp, &R);
					OutL = (AccL + L * Sp) >> 16;
					OutR = (AccR + R * Sp) >> 16;
				}
				/* the mix (0..252) in byte 0/1, its 7-bit fraction in 2/3 */
				pAudioPtr[0] = (char)(OutL >> 7);
				pAudioPtr[1] = (char)(OutR >> 7);
				pAudioPtr[2] = (char)(OutL & 0x7f);
				pAudioPtr[3] = (char)(OutR & 0x7f);
				pAudioPtr += 4;
#else
				pAudioPtr = (char *)AudioEvent_UpdateCycle(pAudioPtr);
#endif
            
				NopCount.FixedPoint.L += NopsPerSampleScaled.FixedPoint.L;    
			}
#ifndef NO_EVKEEP
			for (; EventCount > 0; EventCount--, pCurrentEvent++)
				if (pCurrentEvent->Type == AUDIO_EVENT_PSG)
					PSG_UpdateState(pCurrentEvent->AudioEvent.PSG_Event.PSG_Register, pCurrentEvent->AudioEvent.PSG_Event.PSG_RegisterData);
#endif
		}

}

		AudioEvent_PreviousFraction = NopCount.FixedPoint.L & 0x0ffff;



		switch (AudioEvent_SampleBits)
		{
			case 8:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_8BitStereo((char *)pAudioBuffer2,(char *)pMixedSampleData,SamplesToGenerate);
/*					for (i=0; i<NoOfSamplesInSampleBuffer; i++)
					{
						pMixedSampleData[(i<<1)] = Digiblaster_Buffer[i];
						pMixedSampleData[(i<<1)+1] = Digiblaster_Buffer[i];
					}

*/
				}
				else
				{
/*					for (i=0; i<NoOfSamplesInSampleBuffer; i++)
					{
						unsigned char Digiblaster_DataByte;
						
						pMixedSampleData[(i<<1)] = pDigiblaster_Data;
						pMixedSampleData[(i<<1)+1] = pDigiblaster_Data;
					}
*/
					AudioEvent_ConvertToOutputFormat_8BitMono((char *)pAudioBuffer2, (char *)pMixedSampleData, SamplesToGenerate);
				}
			}
			break;

			case 16:
			{
				if (AudioEvent_SampleChannels == 2)
				{
					AudioEvent_ConvertToOutputFormat_16BitStereo((char *)pAudioBuffer2,(char *)pMixedSampleData,SamplesToGenerate);
				}
				else
				{
					AudioEvent_ConvertToOutputFormat_16BitMono((char *)pAudioBuffer2, (char *)pMixedSampleData, SamplesToGenerate);
				}
			}
			break;
		}




		/* if wave output is enabled, then dump sound data to a wav file */
/*		WavOutput_WriteBlock(pMixedSampleData, SamplesToGenerate); */
	

		/* convert PSG vol/Digiblaster data to sample data */
		AudioEvent_ConvertToOutputFormat();

		/* empty event buffer ready for next re-fill */
		AudioEvent_RestartEventBuffer(CPCNopCount);

        return CPCNopCount;
}


/***************/
/* DIGIBLASTER */
/***************/

#define NOPS_PER_SECOND 999997
/*#define DIGIBLASTER_SMOOTH */
static unsigned char Digiblaster_PreviousData = 0;
static unsigned char Digiblaster_SoundData = 0;
static unsigned long Digiblaster_CPCNopCountOfLastWrite = 0;
static unsigned long Digiblaster_PreviousFraction;
static unsigned char *pDigiblaster_Data;
static unsigned long Digiblaster_NumberOfSamplesPerNop;

void	Digiblaster_Reset(void)
{
	Digiblaster_CPCNopCountOfLastWrite = 0;
}

void	Digiblaster_Init(void)
{
	pDigiblaster_Data = Digiblaster_Buffer;
#ifndef NO_DIGIBOUND
	Digiblaster_CPCNopCountOfLastWrite = CPC_GetNopCount();   /* the sound starts now (see Digiblaster_Update) */
#endif

	Digiblaster_NumberOfSamplesPerNop = (SampleRate<<16)/NOPS_PER_SECOND;
}


static INLINE void	Digiblaster_Update(unsigned char Digiblaster_Data)
{
		unsigned long CurrentNopCount;
		unsigned long NopDifference;
		unsigned long NumberOfSamplesPassed;
		unsigned long CurrentFraction;
		unsigned long NumberOfSamplesToFill;

		/* get current nop count */
		CurrentNopCount = CPC_GetNopCount();

		/* number of nops between writes of different digiblaster data */
		NopDifference = CurrentNopCount - Digiblaster_CPCNopCountOfLastWrite;

		NumberOfSamplesPassed = (Digiblaster_NumberOfSamplesPerNop * NopDifference)+Digiblaster_PreviousFraction; /* 16:16 fraction */

		/* number of complete samples passed since last write */
		NumberOfSamplesToFill = (NumberOfSamplesPassed>>16);
#ifndef NO_DIGIBOUND
		/* Amiga port (24 Dec 2026): never past the buffer. The time since the last write grows while the
		 * sound is off, so switching it on (or loading a state saved without sound) filled up to 64 KB
		 * from the start of this one-block buffer, over whatever memory followed. */
		{
			unsigned long Room = Digiblaster_Buffer ? (unsigned long)(Digiblaster_Buffer + AudioBufSize - pDigiblaster_Data) : 0;
			if (NumberOfSamplesToFill > Room) NumberOfSamplesToFill = Room;
		}
#endif

		CurrentFraction = NumberOfSamplesPassed & 0x0ffff;

#ifdef DIGIBLASTER_SMOOTH
		if (NumberOfSamplesToFill>0)
		{
			/* at this point we have completed one or more samples */
			/* the first sample is filled with the contribution of the previous data up
			to the end of the sample time. The samples skipped are filled with the previous data,
			and the previous data ends up as far as CurrentFraction within this sample byte */

			/* add contribution of last byte written - the time this was active was up to the end of
			the current sample */
			Digiblaster_SoundData += (Digiblaster_PreviousData*((1<<16) - Digiblaster_PreviousFraction))>>16;

			/* write sound data */
			pDigiblaster_Data[0] = Digiblaster_SoundData;

			if ((NumberOfSamplesToFill-1)>0)
			{
				/* fill rest with previous data */
				memset(&pDigiblaster_Data[1], Digiblaster_PreviousData, NumberOfSamplesToFill-1);
			}

			pDigiblaster_Data += NumberOfSamplesToFill;

			/* setup data with contribution into this sample */
			Digiblaster_SoundData = (Digiblaster_PreviousData*CurrentFraction)>>16;

		}
		else
		{
			/* sound changed more than once within the same sample */

			/* add contribution from the previous value written  because now we know
			how long it was active for.
			
			Active_Time = CurrentFraction - Digiblaster_PreviousFraction */
			
			/* Data_Contribution = Data * Active_Time */
			Digiblaster_SoundData += (Digiblaster_PreviousData*(CurrentFraction - Digiblaster_PreviousFraction))>>16;

			/* next time here, we will have different data, and we can add the contribution from that */
		}
#else
	if (NumberOfSamplesToFill>0)
	{
		/* at this point we have completed one or more samples */
		/* the samples passed are filled with the previous data */

		memset(pDigiblaster_Data, Digiblaster_PreviousData, NumberOfSamplesToFill);
		pDigiblaster_Data += NumberOfSamplesToFill;
	}
#endif

		/* store current nop count */
		Digiblaster_CPCNopCountOfLastWrite = CurrentNopCount;

		/* store data written */
		Digiblaster_PreviousData = Digiblaster_Data;

		/* store the new fraction */
		Digiblaster_PreviousFraction = CurrentFraction;
}

void	Digiblaster_EndFrame(void)
{
	Digiblaster_Update(Digiblaster_PreviousData);

	pDigiblaster_Data = Digiblaster_Buffer;
}


void	Audio_Digiblaster_Write(unsigned char Digiblaster_Data)
{
/*	Digiblaster_Data ^=0x080; */

	/* data changed? */
	if (Digiblaster_Data!=Digiblaster_PreviousData)
	{
		Digiblaster_Update(Digiblaster_Data);
	}
}
					
void	AudioEvent_ConvertToOutputFormat_8BitStereo(char *pSrcBuffer, char *pDestBuffer, int Count)
{
	int i;

	char *pSrcAudioPtr = pSrcBuffer;
	char *pDestAudioPtr = pDestBuffer;

	for (i=0; i<Count; i++)
	{
		unsigned char PSG_LeftVolume, PSG_RightVolume;
		unsigned char Digiblaster_Vol = Digiblaster_Buffer[i];

		/* get left volume, get right volume */
		PSG_LeftVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		PSG_RightVolume = pSrcAudioPtr[0];
		pSrcAudioPtr++;
		pSrcAudioPtr+=2;

		{
			int Vol;

			Vol= PSG_LeftVolume + Digiblaster_Vol;

	/*		if (Vol>255)
			{
				Vol = 255;
			}
	*/	
			pDestAudioPtr[0] = Vol;
		}
		pDestAudioPtr++;
		{
			int Vol;

			Vol= PSG_RightVolume + Digiblaster_Vol;

	/*		if (Vol>255)
			{
				Vol = 255;
			}
	*/
			pDestAudioPtr[0] = Vol;
		}

		pDestAudioPtr++;
	}
}


#ifndef NO_SAVESTATE
/* Amiga port (save states, 28 Oct 2026): for cpc/savestate.c. The sample rate set-up
 * (the float and fixed-point steps, the buffers) is the host's; what is kept is
 * the event buffer (empty after each frame while sound is on; it fills up and
 * stays full while sound is off), the fraction carried between frames and the
 * Digiblaster's position (its block is only used by 8-bit output). Each event is
 * stored as its NOP time, type and the two values (PSG register and data). */
#include "savestate.h"
void SS_Audio(SS_IO *io)
{
	long n = NoOfEventsInBuffer, dig = 0, max = pEventBuffer ? (long)(EventBufferLength / sizeof(AUDIO_EVENT)) : 0;
	unsigned char *ev = NULL;
	int i;
	if (!io->load && Digiblaster_Buffer) dig = (long)(pDigiblaster_Data - Digiblaster_Buffer);
	SS_V(io, NopCount.FixedPoint.L); SS_V(io, EventBufferNopCount); SS_V(io, AudioEvent_PreviousFraction);
	SS_V(io, Digiblaster_PreviousData); SS_V(io, Digiblaster_CPCNopCountOfLastWrite); SS_V(io, Digiblaster_PreviousFraction);
	SS_V(io, Digiblaster_Volume); SS_V(io, Tape_Volume); SS_V(io, Vol); SS_V(io, DAC_AudioActive);
#ifndef NO_STATESAMPLES
	{	/* next25: the samples in a block are the host's as well (its rate). The saved count was used for the
		 * first block after a load: 0 (saved with the sound never opened) left the block as it was, and a
		 * count above this host's would run past pMixedSampleData. Still in the file: same format. */
		int samples = SamplesToGenerate;
		SS_V(io, samples);
	}
#else
	SS_V(io, SamplesToGenerate);   /* NO_SNDLUT_FIX: still 0 for the first block after start-up */
#endif
	dig = SS_Long(io, dig);
	if (dig > 0 && !io->err) {
		if (!Digiblaster_Buffer || dig > AudioBufSize) SS_Fail(io, "The state's Digiblaster data does not fit");
		else SS_Raw(io, Digiblaster_Buffer, dig);
	}
	n = SS_Long(io, n);
	if (io->err) return;
	if (n < 0 || n > max) { SS_Fail(io, "The state's sound events do not fit"); return; }
	if (n) {
		ev = (unsigned char *)malloc(n * 11);
		if (!ev) { SS_Fail(io, "Not enough memory for the sound events"); return; }
		if (!io->load)
			for (i = 0; i < n; i++) {
				AUDIO_EVENT *e = (AUDIO_EVENT *)pEventBuffer + i;
				unsigned long long t = e->NopCount;
				unsigned char *p = ev + i * 11;
				int k;
				if (e->Type > 255 || e->AudioEvent.PSG_Event.PSG_Register > 255 || e->AudioEvent.PSG_Event.PSG_RegisterData > 255) SS_Fail(io, "Save state: a sound event out of range");
				for (k = 7; k >= 0; k--) { p[k] = (unsigned char)t; t >>= 8; }
				p[8] = (unsigned char)e->Type; p[9] = (unsigned char)e->AudioEvent.PSG_Event.PSG_Register;
				p[10] = (unsigned char)e->AudioEvent.PSG_Event.PSG_RegisterData;
			}
		SS_Pack(io, ev, (unsigned long)n * 11);
		if (io->load && !io->err)
			for (i = 0; i < n; i++) {
				AUDIO_EVENT *e = (AUDIO_EVENT *)pEventBuffer + i;
				unsigned long long t = 0;
				unsigned char *p = ev + i * 11;
				int k;
				for (k = 0; k < 8; k++) t = (t << 8) | p[k];
				memset(e, 0, sizeof *e);
				e->NopCount = (unsigned long)t; e->Type = p[8];
				e->AudioEvent.PSG_Event.PSG_Register = p[9]; e->AudioEvent.PSG_Event.PSG_RegisterData = p[10];
			}
		free(ev);
	}
	if (io->load && !io->err) {
		NoOfEventsInBuffer = (int)n;
		pEventBufferPtr = pEventBuffer + n * sizeof(AUDIO_EVENT);
		if (Digiblaster_Buffer) pDigiblaster_Data = Digiblaster_Buffer + (dig > 0 ? dig : 0);
	}
}
#endif
