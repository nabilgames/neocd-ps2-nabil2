/*
-  bios.c - neocd/aes/mvs bios mngt
-  Copyright (C) 2004-2005 Olivier "Evilo" Biot (PS2 Port)
 *
-  This program is free software; you can redistribute it and/or modify
-  it under the terms of the GNU General Public License as published by
-  the Free Software Foundation; either version 2 of the License, or
-  (at your option) any later version.
 *
-  This program is distributed in the hope that it will be useful,
-  but WITHOUT ANY WARRANTY; without even the implied warranty of
-  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
-  GNU General Public License for more details.
 *
-  You should have received a copy of the GNU General Public License
-  along with this program; if not, write to the Free Software
-  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <libcdvd.h>

extern int fioOpen(const char *name, int mode);
extern int fioRead(int fd, void *ptr, int size);
extern int fioClose(int fd);

#include "neocd.h"
#include "bios.h"

// where the bios is stored
char	*neogeo_rom_memory __attribute__((aligned(64))) = NULL;
char	*neogeo_rom_fix_memory __attribute__((aligned(64))) = NULL;

static int try_open_bios(const char *path)
{
	int fd = fioOpen(path, O_RDONLY);
	if (fd >= 0) {
		printf("BIOS found: %s\n", path);
		fflush(stdout);
	}
	return fd;
}

static int try_read_bios_cdvd(char *dest_buf)
{
	sceCdlFILE fp;
	sceCdRMode mode;
	const char *cd_paths[] = {
		"\\NCDZ\\NEOCD.BIN;1",
		"\\NCDZ\\neocd.bin;1",
		"\\NEOCD.BIN;1",
		"\\neocd.bin;1",
		NULL
	};
	int i;

	mode.trycount = 0;
	mode.spindlctrl = SCECdSpinNom;
	mode.datapattern = SCECdSecS2048;

	sceCdDiskReady(0);
	for (i = 0; cd_paths[i] != NULL; i++) {
		if (sceCdSearchFile(&fp, cd_paths[i]) == 1) {
			printf("BIOS found via sceCdSearchFile: %s (size=%u)\n", cd_paths[i], fp.size);
			fflush(stdout);
			sceCdRead(fp.lsn, (0x80000 + 2047) / 2048, dest_buf, &mode);
			sceCdSync(0);
			return 1;
		}
	}
	return 0;
}

// patch the NGCD Bios
int ngcdPatchBios()
{
	unsigned short sig;

	printf("patching BIOS...");
	fflush(stdout);

	sig = *((unsigned short*)(neogeo_rom_memory + 0xA822));
	if (sig == 0xF94B)
	{
		printf(" (byte-swapped detected, fixing)... ");
		swab(neogeo_rom_memory, neogeo_rom_memory, 0x80000);
		sig = *((unsigned short*)(neogeo_rom_memory + 0xA822));
	}

	if (sig != 0x4BF9)
	{
		printf("Fatal Error: Invalid BIOS file (sig=0x%04X).\n", sig);
		fflush(stdout);
		display_errorMessage("NEOCD.BIN is not a valid BIOS !");
		return -1;
	}
	printf(" OK\n");

	// Patch BIOS load files w/ now loading message/
	*((short*)(neogeo_rom_memory+0x552)) = 0xFABF;
	*((short*)(neogeo_rom_memory+0x554)) = 0x4E75;
	// Patch BIOS load files w/out now loading/
	*((short*)(neogeo_rom_memory+0x564)) = 0xFAC0;
	*((short*)(neogeo_rom_memory+0x566)) = 0x4E75;
	// Patch BIOS CDROM Check/
	*((short*)(neogeo_rom_memory+0xB040)) = 0x4E71;
	*((short*)(neogeo_rom_memory+0xB042)) = 0x4E71;

	// Patch BIOS CDDA check/
	*((short*)(neogeo_rom_memory+0x56A)) = 0xFAC3;
	*((short*)(neogeo_rom_memory+0x56C)) = 0x4E75;

	// Full reset, please/
	*((short*)(neogeo_rom_memory+0xA87A)) = 0x4239;
	*((short*)(neogeo_rom_memory+0xA87C)) = 0x0010;
	*((short*)(neogeo_rom_memory+0xA87E)) = 0xFDAE;

	//Trap exceptions/
	*((short*)(neogeo_rom_memory+0xA5B6)) = 0x4AFC;
	
	printf("DONE!\n");
	fflush(stdout);
	return 0;
}

/*----------------------
- patch the AES Bios
- WIP !! 
 *----------------------*/
int aesPatchBios()
{
   /* Remove memory check for now */
   *((short*)(neogeo_rom_memory+(0x11b00))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11b02))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11b16))) = 0x4ef9;
   *((short*)(neogeo_rom_memory+(0x11b18))) = 0x00c1;
   
   if (neogeo_rom_memory[0x11b01] == 0xba)
   {
	*((short*)(neogeo_rom_memory+(0x11b1a))) = 0x1b6a;
   }		
   else 
   {
	*((short*)(neogeo_rom_memory+(0x11b1a))) = 0x0c94;
   }	
   
   /* Patch bios rom, for Calendar errors */
   *((short*)(neogeo_rom_memory+(0x11c14))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11c16))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11c1c))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11c1e))) = 0x4e71;

   /* Rom internal checksum fails for now.. */
   *((short*)(neogeo_rom_memory+(0x11c62))) = 0x4e71;
   *((short*)(neogeo_rom_memory+(0x11c64))) = 0x4e71;
	
   printf("DONE!\n");
   return 0;
}

// load requested Bios into memory
int initMachineBios(char *path_prefix, int bios) 
{
   int fd = -1, zfd = -1;
   char romfile[256] __attribute__((aligned(64)));
   char *fix_rom;
   int fixlen;
   int zipped_bios = 0;
   int loaded_via_cdvd = 0;
   const char *candidates[] = {
       "cdfs:\\NCDZ\\NEOCD.BIN;1",
       "cdfs:\\NCDZ\\neocd.bin;1",
       "cdfs:\\NCDZ\\NEOCD.BIN",
       "cdfs:\\NCDZ\\neocd.bin",
       "cdfs:\\NEOCD.BIN;1",
       "cdfs:\\neocd.bin;1",
       "cdfs:\\NEOCD.BIN",
       "cdfs:\\neocd.bin",
       NULL
   };
   int i;
   
   // free mem if was previously allocated
   if (neogeo_rom_memory != NULL)
   {
     free (neogeo_rom_memory);
     neogeo_rom_memory = NULL;
   }
     
   // (re)allocate it
   switch (bios)
   {
	case NCD_MACHINE :
	   printf("BIOS ROM (512kb) ... \n");
   	   neogeo_rom_memory = (char*)memalign(64, 0x80000);
   	   break;
   	 case AES_MACHINE : 
   	   printf("BIOS ROM (128kb) ... \n");
   	   neogeo_rom_memory = (char*)memalign(64, 0x20000);
   	   break;
   	 default :
		return -1;
   }
   if (neogeo_rom_memory==NULL)
	return -1;
   
   // Load BIOS
   printf("Loading BIOS from prefix: %s\n", path_prefix);
   fflush(stdout);
     	
   switch (bios)
   {
	case NCD_MACHINE :

		// Try zipped BIOS first
   		strcpy (romfile, path_prefix);
   		strcat (romfile, ZIP_NAME);
   		zfd = zip_open (romfile);
   		if (zfd < 0)
   		{
   		   zfd = zip_open ("cdfs:\\NCDZ\\NEOCD.ZIP;1");
   		}
   		if (zfd < 0)
   		{
   		   zfd = zip_open ("cdfs:\\NEOCD.ZIP;1");
   		}
   		
   		if (zfd >= 0)
   		{
		   zipped_bios = 1;
		   fd = zopen(NCD_BIOS);
		   if (fd < 0) fd = zopen("NEOCD.BIN");
		}
		else
		{
		   zipped_bios = 0;
		   strcpy (romfile, path_prefix);
   		   strcat (romfile, NCD_BIOS);
   		   fd = try_open_bios(romfile);
   		   for (i = 0; fd < 0 && candidates[i] != NULL; i++)
   		   {
   		      fd = try_open_bios(candidates[i]);
   		   }
		}
		   
		if (fd < 0)
   		{  
		   if (try_read_bios_cdvd(neogeo_rom_memory))
		   {
		      loaded_via_cdvd = 1;
		   }
		   else
		   {
		      printf("Fatal Error: Could not load NEOCD.BIN from CD!\n");
		      fflush(stdout);
		      display_errorMessage("BIOS file (neocd.bin) not found !");
		      return -1;
		   }
		}
		
		// read bios file
		if (!loaded_via_cdvd)
		{
		   if (zipped_bios)
		   {
		      zread(fd, neogeo_rom_memory, 0x80000);
		      zclose(fd);
		      zip_close();
		   }
		   else
		   {
		      fioRead(fd, neogeo_rom_memory, 0x80000);
		      fioClose(fd);
		   }
		}
		
		// at this point bios is loaded into neogeo_rom_memory		   		
   		fixlen = 0x10000;
   		
   		// fix data are in the NGCD BIOS @ 0x70000
   		fix_rom = &neogeo_rom_memory[0x70000];
   		
   		// free neogeo_rom_fix_memory (not used)
   		if (neogeo_rom_fix_memory!=NULL)
   		{
   		  free (neogeo_rom_fix_memory);
   		  neogeo_rom_fix_memory = NULL;
   		}
		
		break;
		
	case AES_MACHINE :
		// Load AES/MVS BIOS file
		strcpy (romfile, path_prefix);
		strcat (romfile,"neo-geo.rom");
    		fd = fioOpen(romfile, O_RDONLY);
    		if (fd < 0 ) 
    		{
			strcpy (romfile, path_prefix);
			strcat (romfile,"sp-s2.sp1");
			fd = fioOpen(romfile, O_RDONLY);
			if (fd < 0 ) 
			{
	    			printf("Can't find sp-s2.sp1 or neo-geo.rom\n");
	    			display_errorMessage("NEOGEO BIOS file not found !");
	    			return -1;
			}
    		}
    		fioRead(fd, neogeo_rom_memory, 0x20000);
    		fioClose(fd); 
    		
    		// allocate fix memory
   		if (neogeo_rom_fix_memory == NULL)
   		{
   			printf("BIOS FIX ROM (128kb) ... \n");
   			neogeo_rom_fix_memory = (char*)memalign(64, 0x20000);
   			if (neogeo_rom_fix_memory==NULL)
   			return -1;
   		}
    		
    		// load fix file
		strcpy (romfile, path_prefix);
		strcat (romfile,"ng-sfix.rom");
		fd = fioOpen(romfile, O_RDONLY);
		if (fd < 0 ) 
		{
			strcpy (romfile, path_prefix);
			strcat (romfile,"sfix.sfx");
			fd = fioOpen(romfile, O_RDONLY);
			if (fd < 0 ) 
			{
		   		printf("Can't find fix file\n");
		   		display_errorMessage("FIX file not found !");
				return -1;
			}
		}
		fioRead(fd, neogeo_rom_fix_memory, 0x20000);
		fioClose(fd); 
		
		fixlen = 0x20000;
   		fix_rom = neogeo_rom_fix_memory;
   		
		break;
		
	default :
		return -1;
   }
  
   // convert bios fix char
   convert_all_char(fix_rom, fixlen, rom_fix_usage); 
   
   // patch bios if necessary
   switch (bios)
   {
	case NCD_MACHINE :
		return ngcdPatchBios();
	case AES_MACHINE :
		return aesPatchBios();
	default :
		return -1;
   }
}
