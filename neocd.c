/*
-  neocd.c - Main file
-  Copyright (C) 2001-2003 Foster (Original Code)
-  Copyright (C) 2004-2005 Olivier "Evilo" Biot (PS2 Port)
 */

#include <tamtypes.h>
#include <kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <sifcmd.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <malloc.h>
#include <iopcontrol.h>
#include <iopheap.h>
#include <libcdvd.h>
#include <libmc.h>
#include <sbv_patches.h>

extern unsigned char freesdIrx[];
extern unsigned int size_freesdIrx;
extern unsigned char audsrvIrx[];
extern unsigned int size_audsrvIrx;

#include "neocd.h"
#include "video/video.h"
#include "sound/sound.h"
#include "save/mc.h"
#include "static/patch.h"
#include "misc/timer.h"

int		neogeo_ipl_done = 0;
unsigned char	config_game_name[128]  __attribute__((aligned(64)));
char 		path_prefix[256]  __attribute__((aligned(64))) = "cdfs:\\NCDZ\\"; 

int 		boot_mode = BOOT_UNKNOW;
int 		game_boot_mode = BOOT_HOST;

static int frameskip_counter = 0;
volatile int frame_counter = 0;

int fps; 
extern unsigned vsync_freq; 
   
static unsigned lastime, mytime =0, elapsed, mycounter; 

struct_neocdSettings neocdSettings  = 
{
		(VERSION2_MAJOR * 10 + VERSION2_MINOR),
		REGION_USA,
		0,
		1,
#ifdef BETA
		1,
#else
		0,
#endif
		0,
		1,
		1,
		83, 40,
		83, 25,
		0,
		0,0,0
}; 

struct_machine machine_def = { 0,  0,   0,    0,
			       0,  0,   0,    0,
			       0,  0,   0,
			       NCD_MACHINE
			     };

int	mame_debug = 0;
int	previouspc = 0;

void	neogeo_init(void);
void	neogeo_reset(void);
void	neogeo_hreset(void);
void	MC68000_Cause_Interrupt(int);
void	neogeo_exception(void);
void	neogeo_run(void);
void	draw_main(void);
void	neogeo_quit(void);
void	not_implemented(void);
void	neogeo_machine_settings(void);
void	neogeo_debug_mode(void);
void	neogeo_cdda_check(void);
void	neogeo_cdda_control(void);
void	neogeo_do_cdda( int command, int trck_number_bcd);
void	neogeo_read_gamename(void);

int	main(int argc, char* argv[])
{
	int	result;
	
	printf(VERSION1);
	printf("%d.%d\n",VERSION2_MAJOR,VERSION2_MINOR);
	printf(VERSION3);
	printf(AUTHOR);
	fflush(stdout);
	
	if (argc == 0)
    	{
	        strcpy (path_prefix,"cdfs:\\NCDZ\\");
    	}
	else if (argc>=1)
	{
	    char *p;
	    if ((p = strrchr(argv[0], '/'))!=NULL) {
	      snprintf(path_prefix, sizeof(path_prefix), "%s", argv[0]);
	      p = strrchr(path_prefix, '/');
	      if (p!=NULL)
	        p[1]='\0';
	    } else if ((p = strrchr(argv[0], '\\'))!=NULL) {
	      snprintf(path_prefix, sizeof(path_prefix), "%s", argv[0]);
	      p = strrchr(path_prefix, '\\');
	      if (p!=NULL)
	        p[1]='\0';
	    } else if ((p = strchr(argv[0], ':'))!=NULL) {
	      snprintf(path_prefix, sizeof(path_prefix), "%s", argv[0]);
	      p = strchr(path_prefix, ':');
	      if (p!=NULL)
	        p[1]='\0';
	    }
	}
	
  	if (!strncmp(path_prefix, "cdrom", strlen("cdrom"))) 
  	{
        	printf("Booting from cd\n");
        	boot_mode = BOOT_CD;
        	strcpy (path_prefix,"cdfs:\\NCDZ\\");
        } else if(!strncmp(path_prefix, "mc", strlen("mc"))) {
        	printf("Booting from mc\n");
        	boot_mode = BOOT_MC;
    	} else if(!strncmp(path_prefix, "host", strlen("host"))) {
	        printf("Booting from host -> fallback to cdfs:\\NCDZ\\\n");
	        boot_mode = BOOT_CD;
	        strcpy (path_prefix,"cdfs:\\NCDZ\\");
	}  else if(!strncmp(path_prefix, "hdd", strlen("hdd"))) {
	        printf("Booting from hdd\n");
	        boot_mode = BOOT_HD;
	}  else if(!strncmp(path_prefix, "pfs", strlen("pfs"))) {
	        printf("Booting from hdd\n");
	        boot_mode = BOOT_HD;
    	}	

	SifInitRpc(0);
	printf("rpc init\n");
	fflush(stdout);
  	
  	loadModules();  	
  	printf("modules loaded\n");
  	fflush(stdout);
  	 	
  	sceCdInit(SCECdINIT);
  	sceCdMmode(SCECdCDDA);
  	sceCdDiskReady(0);
  	printf("CDVD init done\n");
  	fflush(stdout);

  	mcInit(MC_TYPE_MC);
  	printf("MC init done\n");
  	fflush(stdout);
  	  		
	printf("\n");
	printf("Initializing video.... ");
	fflush(stdout);
	result = video_init();
	if (result==-1) 
	{
		printf("failed !\n");
		return 0;
	}
	display_loadingscreen();
	
	if (result==PAL_MODE)
	   printf("PAL MODE SET\n");
	if (result==NTSC_MODE)
	   printf("NTSC MODE SET\n");
	fflush(stdout);
	
	if (initialize_memmap(machine_def.machine_type)==-1)
	{
		printf("failed !\n");
		return -1;
    	}
	
	if (initMachineBios(path_prefix, machine_def.machine_type)==-1)
	{
		printf("failed !\n");
		return -1;
    	}
    	
	printf("checking save on MC0...\n");
	mc_initSave();
	
	printf("checking neocd settings...\n");
	mc_readSettings();

	printf("Initialize input...\n");
	input_init();

	display_loadingscreen();
	
	printf("Initialize cdrom...\n");
	game_boot_mode = cdrom_init1();
	
	init_audio();
	cdda_init();
	timer_init();

	neogeo_init();
	pd4990a_init();
	neogeo_run();

	return 0;
}

void	neogeo_init(void)
{
 	printf("Reset M68K...\n");
	M68K_Init();
}

void	neogeo_hreset(void)
{
	printf("\nNEOGEO Hard Reset...\n");
	
	if (machine_def.machine_type == NCD_MACHINE)
	{
		neogeo_read_gamename();
		printf ("Game Name : %s\n",config_game_name);
	
		if (strcmp((char *)config_game_name, "TEST PROGRAM USA") == 0)
		{
	  		strcpy((char *)config_game_name, "SAMURAI SPIRITS RPG");
			printf ("Patching SAMURAI SPIRITS RPG....");
			memcpy(neogeo_prg_memory + 0x132000, patch, PATCH_LEN); 
			swab(neogeo_prg_memory + 0x132000, neogeo_prg_memory + 0x132000, PATCH_LEN);
			printf ("DONE \n");
		}
	}
	
	printf("m68K reset...\n");
	
   	M68K_Reset();
   	
   	M68K_SetPC(0xc0a822);
   	M68K_SetSR(0x2700);
   	M68K_SetAReg(7, 0x10F300);
   	M68K_SetMSP(0x10F300);
   	M68K_SetUSP(0x10F300);
    
	m68k_write_memory_32(0x10F6EE, m68k_read_memory_32(0x68L));
	if (m68k_read_memory_8(0x107)&0x7E)
	{
		if (m68k_read_memory_16(0x13A))
		{
			m68k_write_memory_32(0x10F6EA, (m68k_read_memory_16(0x13A)<<1) + 0xE00000);
		}
		else
		{
			m68k_write_memory_32(0x10F6EA, 0);
			m68k_write_memory_8(0x00013B, 0x01);
		}
	}
	else m68k_write_memory_32(0x10F6EA, 0xE1FDF0);

	if (machine_def.machine_type == NCD_MACHINE)	
	{
	     	m68k_write_memory_8(0x10FD83,neocdSettings.region);
	     	cdda_get_disk_info();	     
	}	
	else
	{
	     	*((short*)(neogeo_rom_memory+(0x0400))) = neocdSettings.region;
	}	
	
	printf("init z80...\n");
	_z80_init();
	printf("all done...\n");
}	

void neogeo_reset(void)
{
	printf("NEOGEO Soft Reset...\n");
	
	M68K_Reset();
	
	M68K_SetPC(0x122);
	M68K_SetSR(0x2700);
	M68K_SetAReg(7, 0x10F300);
	M68K_SetMSP(0x10F300);
	M68K_SetUSP(0x10F300);

	m68k_write_memory_8(0x10FD80, 0x82);
	m68k_write_memory_8(0x10FDAF, 0x01);
	m68k_write_memory_8(0x10FEE1, 0x0A);
	m68k_write_memory_8(0x10F675, 0x01);
	m68k_write_memory_8(0x10FEBF, 0x00);
	m68k_write_memory_32(0x10FDB6, 0);
	m68k_write_memory_32(0x10FDBA, 0);
	
	if (machine_def.machine_type == NCD_MACHINE)	
	{
 	   	m68k_write_memory_8(0x10FD83,neocdSettings.region);
	}   
	else
	{
	   	*((short*)(neogeo_rom_memory+(0x0400))) = neocdSettings.region;
	}

	printf("init z80...\n");
	_z80_init();
	printf("done...\n");
}

void	neogeo_exception(void)
{
	printf("NEOGEO: Exception Trapped at %08x !\n", previouspc);
	exit(0);
}	

void MC68000_Cause_Interrupt(int level)
{
	if (level >= 1 && level <= 7)
	  M68K_SetIRQ(level);
}

void	neogeo_exit(void)
{
	printf("NEOGEO: Exit requested by software...\n");
	exit(0);
}

void	neogeo_run(void)
{
    	u16	i;

	printf("START EMULATION...\n");
	fflush(stdout);
	
	if (!neogeo_ipl_done)
	{
		if (!cdrom_process_ipl())
		{
			printf("Error: Error while processing IPL.TXT.\n");
			return;
		}
		
		memcpy(neogeo_game_vectors, neogeo_prg_memory, 0x80 );
		neogeo_ipl_done = 1;
		neogeo_hreset();
	}

	my_timer();

	for(;;)
	{
		 lastime = mytime;
		 mytime  = timer_gettime();  
		 elapsed = mytime-lastime;
		 if (elapsed>0xffff)
		   elapsed = elapsed-0xffff0000; 
		 mycounter += elapsed;
		 if(mycounter>=vsync_freq)
		 {
		    fps=frame_counter;
		    if (neocdSettings.frameskip)
		    	fps<<=1;
		    if (fps>machine_def.fps_rate)
		      fps = machine_def.fps_rate;
		      
		    frame_counter=0;
		    mycounter=0;   
		 }       
		 
		if (neocdSettings.soundOn || neocdSettings.CDDAOn)
		{
		    #ifdef CPUZ80_CZ80_CORE
		    _z80raise(0);
		    #endif
		    
		    for( i=256; i--; )
		    {
			      _z80exec(machine_def.z80_cycles_slice);
			      my_timer();   
		    }
		}

		M68K_Exec(machine_def.m68k_cycles);
		M68K_SetIRQ(2);
		pd4990a_addretrace();
		
		if (watchdog_counter > 0) {
		    if (--watchdog_counter == 0) {
			printf("reset caused by the watchdog\n");
			neogeo_reset();
		    }
		}
		
		if (memcard_write > 0) {
		   memcard_write--;
		   if(memcard_write==0)
		   {
		     printf("writing to memory card\n");
		     mc_writeSave();
		   }
		}

		if (neocdSettings.soundOn)
		  play_audio();
		
		if (++frameskip_counter > neocdSettings.frameskip) 
   		{
			video_draw_screen1();
			frameskip_counter = 0;
    		}  

		processEvents();
					
		if (neocdSettings.CDDAOn)
		{
		   neogeo_cdda_check();
		   cdda_loop_check();
		}
	}

	cdda_stop();
	return;
}

void inline neogeo_prio_switch(void)
{
   return;
}

void not_implemented(void)
{
		printf("Error: This function isn't implemented.\n");
}

void neogeo_quit(void)
{
		exit(0);
}

void neogeo_cdda_check(void)
{
	int		offset;
	
	offset = m68k_read_memory_32(0x10F6EA);
	if (offset < 0xE00000)
		return;

	offset -= 0xE00000;
	offset >>= 1;

	neogeo_do_cdda(subcpu_memspace[offset&0xFFFF], subcpu_memspace[(offset+1)&0xFFFF]);
}

void inline neogeo_cdda_control(void)
{
    neogeo_do_cdda( (M68K_GetDReg(0)>>8)&0xFF,
                     M68K_GetDReg(0)&0xFF );
}

void  neogeo_do_cdda( int command, int track_number_bcd)
{
	int		track_number;
	int		offset;

	if ((command == 0)&&(track_number_bcd == 0))
		return;

	m68k_write_memory_8(0x10F64B, track_number_bcd);
	m68k_write_memory_8(0x10F6F8, track_number_bcd);
	m68k_write_memory_8(0x10F6F7, command);
	m68k_write_memory_8(0x10F6F6, command);

	offset = m68k_read_memory_32(0x10F6EA);

	if (offset)
	{
		offset -= 0xE00000;
		offset >>= 1;

		m68k_write_memory_8(0x10F678, 1);

		subcpu_memspace[offset&0xFFFF] = 0;
		subcpu_memspace[(offset+1)&0xFFFF] = 0;
	}
	
	if (neocdSettings.CDDAOn)
	{
	   switch( command )
	   {
		case	0:
		case	1:
		case	5:
		case	4:
		case	3:
		case	7:
			track_number = ((track_number_bcd>>4)*10) + (track_number_bcd&0x0F);
			if (track_number == 0)
			{
				cdda_resume();
			}
			else if ((track_number>1)&&(track_number<99))
			{
				cdda_play(track_number);
				cdda_set_autoloop (!(command&1));
			}
			break;
		case	6:
		case	2:
			cdda_pause();
			break;
		default : break;
	    }
        }
}

void neogeo_read_gamename(void)
{
	unsigned char	*Ptr;
	int		temp;

	Ptr = (unsigned char *)(neogeo_prg_memory + m68k_read_memory_32(0x11A));
	swab(Ptr, config_game_name, 80);
	for(temp=0;temp<80;temp++) {
		if ((!isprint(config_game_name[temp]))||(config_game_name[temp]==0xFF)||
		((config_game_name[temp]==0x20)&&(config_game_name[temp+1]==0x20)))
		{
			config_game_name[temp]=0;
			break;
		}
	}
}

void loadModules(void)
{
    int ret;
        
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
        
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    SifLoadModule("rom0:MCMAN", 0, NULL);  	
    SifLoadModule("rom0:MCSERV", 0, NULL); 
    
    SifExecModuleBuffer(freesdIrx, size_freesdIrx, 0, NULL, &ret);
    if (ret < 0)
    {
	printf("Failed to load module: freesd.irx \n");    
    }
    SifExecModuleBuffer(audsrvIrx, size_audsrvIrx, 0, NULL, &ret);
    if (ret < 0)
    {
	printf("Failed to load module: audsrv.irx \n");    
    }
}
