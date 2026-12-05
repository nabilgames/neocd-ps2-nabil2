/*
-  cdrom.c
-  Copyright (C) 2001-2003 Foster (Original Code)
-  Copyright (C) 2004-2005 Olivier "Evilo" Biot (PS2 Port)
 */

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <fcntl.h>
#include <libcdvd.h>
#include <sifcmd.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <kernel.h>
#include <audsrv.h> 

#include "cdrom.h"
#include "neocd.h"

extern void processEvents(void);
extern void convert_all_char(char *src, int size, unsigned char *usage_ptr);
extern unsigned int m68k_read_memory_32(unsigned int address);
extern unsigned int m68k_read_memory_16(unsigned int address);
extern unsigned int m68k_read_memory_8(unsigned int address);
extern void m68k_write_memory_32(unsigned int address, unsigned int value);
extern void m68k_write_memory_16(unsigned int address, unsigned int value);
extern void m68k_write_memory_8(unsigned int address, unsigned int value);
extern unsigned int M68K_GetAReg(int reg);
extern void cdda_pause(void);
extern void blitter(void);

char cdpath[128] __attribute__((aligned(64))) = "\\NCDZ\\"; 
char bootpath[128] __attribute__((aligned(64)));

#define BUFFER_SIZE 131072
#define PRG_TYPE    0
#define FIX_TYPE    1
#define SPR_TYPE    2
#define Z80_TYPE    3
#define PAT_TYPE    4
#define PCM_TYPE    5
#define OBJ_TYPE    6 
#define min(a, b) ((a) < (b)) ? (a) : (b)

int    cdrom_init1(void);
int    cdrom_load_prg_file(char *, unsigned int);
int    cdrom_load_z80_file(char *, unsigned int);
int    cdrom_load_fix_file(char *, unsigned int);
int    cdrom_load_spr_file(char *, unsigned int);
int    cdrom_load_obj_file(char *, unsigned int);
int    cdrom_load_pcm_file(char *, unsigned int);
int    cdrom_load_pat_file(char *, unsigned int, unsigned int);
int    cdrom_process_ipl(void);
void   cdrom_shutdown(void);
void   fix_conv(unsigned char *, unsigned char *, int, unsigned char *);
void   spr_conv(unsigned char *, unsigned char *, int, unsigned char *);
void   neogeo_upload(void);
void   cdrom_load_title(void);
void   cdrom_apply_patch(short *source, int offset, int bank);

static char    cdrom_buffer[BUFFER_SIZE] __attribute__((aligned(64)));
static int     recon_filetype(char *);

int spr_length;
int img_display = 1;

/* Helper : lit un fichier complet depuis l'ISO dans un buffer alloué */
static unsigned char *cd_read_entire_file(const char *filename, u32 *out_size)
{
	sceCdlFILE fp;
	sceCdRMode mode;
	char search_path[128];
	u32 sectors;
	unsigned char *buf;
	int i;

	mode.trycount = 0;
	mode.spindlctrl = SCECdSpinNom;
	mode.datapattern = SCECdSecS2048;

	sceCdDiskReady(0);

	/* Essayer en majuscules avec ;1 dans \NCDZ\ */
	snprintf(search_path, sizeof(search_path), "\\NCDZ\\%s;1", filename);
	for (i = 0; search_path[i]; i++) search_path[i] = toupper((unsigned char)search_path[i]);

	if (sceCdSearchFile(&fp, search_path) != 1) {
		/* Essayer en minuscules */
		snprintf(search_path, sizeof(search_path), "\\NCDZ\\%s;1", filename);
		for (i = 0; search_path[i]; i++) search_path[i] = tolower((unsigned char)search_path[i]);
		if (sceCdSearchFile(&fp, search_path) != 1) {
			/* Essayer à la racine */
			snprintf(search_path, sizeof(search_path), "\\%s;1", filename);
			for (i = 0; search_path[i]; i++) search_path[i] = toupper((unsigned char)search_path[i]);
			if (sceCdSearchFile(&fp, search_path) != 1) {
				printf("CDVD: File not found: %s\n", filename);
				fflush(stdout);
				return NULL;
			}
		}
	}

	sectors = (fp.size + 2047) / 2048;
	buf = (unsigned char *)memalign(64, sectors * 2048);
	if (!buf) return NULL;

	sceCdRead(fp.lsn, sectors, buf, &mode);
	sceCdSync(0);

	if (out_size) *out_size = fp.size;
	return buf;
}

int cdrom_init1(void)
{    
    sceCdlFILE fp;
    printf("CD-ROM detect via sceCdSearchFile...\n");
    fflush(stdout);

    sceCdDiskReady(0);
    if (sceCdSearchFile(&fp, "\\NCDZ\\IPL.TXT;1") == 1 ||
        sceCdSearchFile(&fp, "\\NCDZ\\ipl.txt;1") == 1 ||
        sceCdSearchFile(&fp, "\\IPL.TXT;1") == 1) {
        printf("NeogeoCD Disc detected! (IPL.TXT size=%u)\n", (unsigned int)fp.size);
        fflush(stdout);
        return BOOT_CD;
    }

    printf("Warning: IPL.TXT not found on CD!\n");
    fflush(stdout);
    return BOOT_CD;
}

void cdrom_shutdown(void)
{
}

int cdrom_load_prg_file(char *FileName, unsigned int Offset)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    swab((char *)data, neogeo_prg_memory + Offset, size);
    free(data);
    return 1;
}

int cdrom_load_z80_file(char *FileName, unsigned int Offset)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    if (size > Z80_MEMSIZE) size = Z80_MEMSIZE;
    memcpy(&subcpu_memspace[Offset], data, size);
    free(data);
    return 1;
}

int cdrom_load_fix_file(char *FileName, unsigned int Offset)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    memcpy(neogeo_fix_memory + Offset, data, size);
    convert_all_char((neogeo_fix_memory + Offset), size, video_fix_usage + (Offset >> 5));
    free(data);
    return 1;
}

int cdrom_load_spr_file(char *FileName, unsigned int Offset)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    spr_conv(data, (unsigned char *)(neogeo_spr_memory + Offset), size, video_spr_usage + (Offset >> 7));
    free(data);
    return 1;
}

int cdrom_load_obj_file(char *FileName, unsigned int Offset)
{
    return cdrom_load_spr_file(FileName, Offset);
}

int cdrom_load_pcm_file(char *FileName, unsigned int Offset)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    if (size > 0x400000) size = 0x400000;
    memcpy(neogeo_pcm_memory + Offset, data, size);
    free(data);
    return 1;
}

int cdrom_load_pat_file(char *FileName, unsigned int Offset, unsigned int Bank)
{
    u32 size = 0;
    unsigned char *data = cd_read_entire_file(FileName, &size);
    if (!data) return 0;

    swab((char *)data, (char *)data, size);
    cdrom_apply_patch((short *)data, Offset, Bank);
    free(data);
    return 1;
}

int hextodec(char c) {
	switch (tolower((unsigned char)c)) {
	case '0': return 0;
	case '1': return 1;
	case '2': return 2;
	case '3': return 3;
	case '4': return 4;
	case '5': return 5;
	case '6': return 6;
	case '7': return 7;
	case '8': return 8;
	case '9': return 9;
	case 'a': return 10;
	case 'b': return 11;
	case 'c': return 12;
	case 'd': return 13;
	case 'e': return 14;
	case 'f': return 15;
	default:  return 0;
	}
}

int cdrom_process_ipl(void)
{
    u32 ipl_size = 0;
    unsigned char *iplBuffer;
    char FileName[32];
    int FileType, Bnk, Off, i, j;

    printf("opening IPL.TXT...\n");
    fflush(stdout);

    iplBuffer = cd_read_entire_file("IPL.TXT", &ipl_size);
    if (!iplBuffer) {
        printf("Could not open IPL.TXT!\n");
        fflush(stdout);
        return 0;
    }

    i = 0;
    while (i < (int)(ipl_size - 2))
    {
        Bnk = 0;
        Off = 0;
        j = 0;

        processEvents();

        while ((i < (int)ipl_size) && (iplBuffer[i] != ',') && (iplBuffer[i] != 0) && (iplBuffer[i] != 0x0D) && (iplBuffer[i] != 0x0A))
            FileName[j++] = CHANGECASE(iplBuffer[i++]);
        FileName[j] = 0;

        if (j > 4 && iplBuffer[i] == ',')
        {
            FileType = recon_filetype(&FileName[j - 3]);
            i++;
            while ((i < (int)ipl_size) && (iplBuffer[i] != ','))
            {
                Bnk *= 10;
                Bnk += iplBuffer[i] - '0';
                i++;
            }
            i++;
            while ((i < (int)ipl_size) && (iplBuffer[i] != 0x0D) && (iplBuffer[i] != 0x0A) && (iplBuffer[i] != 0))
            {
                Off *= 16;
                Off += hextodec(iplBuffer[i++]);
            }
            Bnk &= 3;

            printf("Loading File: %s %02x %08x\n", FileName, Bnk, Off);
            fflush(stdout);

            switch (FileType) {
            case PRG_TYPE:
                if (!cdrom_load_prg_file(FileName, Off)) { free(iplBuffer); return 0; }
                break;
            case FIX_TYPE:
                if (!cdrom_load_fix_file(FileName, (Off >> 1))) { free(iplBuffer); return 0; }
                break;
            case SPR_TYPE:
                if (!cdrom_load_spr_file(FileName, (Bnk * 0x100000) + Off)) { free(iplBuffer); return 0; }
                break;
            case OBJ_TYPE:
                if (!cdrom_load_obj_file(FileName, (Bnk * 0x100000) + Off)) { free(iplBuffer); return 0; }
                break;
            case Z80_TYPE:
                if (!cdrom_load_z80_file(FileName, (Off >> 1))) { free(iplBuffer); return 0; }
                break;
            case PAT_TYPE:
                if (!cdrom_load_pat_file(FileName, Off, Bnk)) { free(iplBuffer); return 0; }
                break;
            case PCM_TYPE:
                if (!cdrom_load_pcm_file(FileName, (Bnk * 0x80000) + (Off >> 1))) { free(iplBuffer); return 0; }
                break;
            }
        }
        while ((i < (int)ipl_size) && (iplBuffer[i] == 0x0D || iplBuffer[i] == 0x0A || iplBuffer[i] == 0))
            i++;
    }

    free(iplBuffer);
    printf("LOADING COMPLETE...\n");
    fflush(stdout);
    return 1;
}

int recon_filetype(char *ext)
{    
    if (strcmp(ext, PRG) == 0) return PRG_TYPE;
    if (strcmp(ext, FIX) == 0) return FIX_TYPE;
    if (strcmp(ext, SPR) == 0) return SPR_TYPE;
    if (strcmp(ext, OBJ) == 0) return OBJ_TYPE;
    if (strcmp(ext, Z80) == 0) return Z80_TYPE;
    if (strcmp(ext, PAT) == 0) return PAT_TYPE;
    if (strcmp(ext, PCM) == 0) return PCM_TYPE;
    return -1;
}

unsigned int motorola_peek(unsigned char *address) 
{
    unsigned int a, b, c, d;
	a = address[0] << 24;
	b = address[1] << 16;
	c = address[2] << 8;
	d = address[3] << 0;
	return (a | b | c | d);
}

void cdrom_load_files(void)
{
    char Entry[32], FileName[13];
    char *Ptr, *Ext;
    int i, j, Bnk, Off, Type, Reliquat;
    
    if (m68k_read_memory_8(M68K_GetAReg(0)) == 0)
        return;

    if (neocdSettings.soundOn)
        audsrv_set_volume(MIN_VOLUME);

    cdda_pause();
    display_loadingscreen();
    sceCdDiskReady(0);

    m68k_write_memory_32(0x10F68C, 0x00000000);
    m68k_write_memory_8(0x10F6C3, 0x00);
    m68k_write_memory_8(0x10F6D9, 0x01);
    m68k_write_memory_8(0x10F6DB, 0x01);
    m68k_write_memory_32(0x10F742, 0x00000000);
    m68k_write_memory_32(0x10F746, 0x00000000);
    m68k_write_memory_8(0x10FDC2, 0x01);
    m68k_write_memory_8(0x10FDDC, 0x00);
    m68k_write_memory_8(0x10FDDD, 0x00);
    m68k_write_memory_8(0x10FE85, 0x01);
    m68k_write_memory_8(0x10FE88, 0x00);
    m68k_write_memory_8(0x10FEC4, 0x01);

    Ptr = neogeo_prg_memory + M68K_GetAReg(0);

    do {
        Reliquat = ((int)Ptr) & 1;
        if (Reliquat) Ptr--;

        swab(Ptr, Entry, 32);
        i = Reliquat;

        while ((Entry[i] != 0) && (Entry[i] != ';')) {
            FileName[i - Reliquat] = CHANGECASE(Entry[i]);
            i++;
        }
        FileName[i - Reliquat] = 0;

        if (Entry[i] == ';') i += 2;
        i++;
        Bnk = Entry[i++] & 3;
        if (i & 1) i++;

        Off = motorola_peek((unsigned char *)&Entry[i]);
        i += 4;
        Ptr += i;

        printf("Loading File: %s %02x %08x\n", FileName, Bnk, Off);
        fflush(stdout);

        j = 0;
        while (FileName[j] != '.' && FileName[j] != '\0') j++;
        if (FileName[j] == '\0') break;
        j++;
        Ext = &FileName[j];
        Type = recon_filetype(Ext);

        switch (Type) {
        case PRG_TYPE: cdrom_load_prg_file(FileName, Off); break;
        case FIX_TYPE: cdrom_load_fix_file(FileName, Off >> 1); break;
        case SPR_TYPE: cdrom_load_spr_file(FileName, (Bnk * 0x100000) + Off); break;
        case OBJ_TYPE: cdrom_load_obj_file(FileName, (Bnk * 0x100000) + Off); break;
        case Z80_TYPE: cdrom_load_z80_file(FileName, Off >> 1); break;
        case PAT_TYPE: cdrom_load_pat_file(FileName, Off, Bnk); break;
        case PCM_TYPE: cdrom_load_pcm_file(FileName, (Bnk * 0x80000) + (Off >> 1)); break;
        }
        processEvents();
    } while (Entry[i] != 0);
	
    if (neocdSettings.soundOn)
        audsrv_set_volume(MAX_VOLUME);
}

void fix_conv(unsigned char *Src, unsigned char *Ptr, int Taille, unsigned char *usage_ptr)
{
	int i;
	unsigned char usage;
	for(i=Taille;i>0;i-=32) {
		usage = 0;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src++;
		*Ptr++ = *(Src+16); usage |= *(Src+16);
		*Ptr++ = *(Src+24); usage |= *(Src+24);
		*Ptr++ = *(Src);    usage |= *(Src);
		*Ptr++ = *(Src+8);  usage |= *(Src+8);
		Src+=25;
		*usage_ptr++ = usage;
	}	
}

#define COPY_BIT(a, b) { \
    a <<= 1; \
    a |= (b & 0x01); \
    b >>= 1; }

void extract8(char *src, char *dst) 
{ 
   int i;
   unsigned char bh = *src++;
   unsigned char bl = *src++;
   unsigned char ch = *src++;
   unsigned char cl = *src; 
   unsigned char al, ah; 

   for(i = 0; i < 4; i++)
   { 
      al = ah = 0; 
      COPY_BIT(al, ch) COPY_BIT(al, cl) COPY_BIT(al, bh) COPY_BIT(al, bl) 
      COPY_BIT(ah, ch) COPY_BIT(ah, cl) COPY_BIT(ah, bh) COPY_BIT(ah, bl) 
      *dst++ = ((ah << 4) | al);
   } 
}

void spr_conv(unsigned char *Src1, unsigned char *Ptr, int Taille, unsigned char *usage_ptr)
{
	unsigned char *Src2;
	unsigned char reference[128];
	int i, k;

	memset(reference, 0, 128);
	Src2 = Src1 + 64;

	for(i=Taille;i>0;i-=128) {
		for (k = 0; k < 16; k++) {
			extract8((char *)Src2, (char *)Ptr); Src2 += 4; Ptr += 4;
			extract8((char *)Src1, (char *)Ptr); Src1 += 4; Ptr += 4;
		}
		Src1 += 64;
		Src2 += 64;
		*usage_ptr++ = (memcmp(reference, Ptr - 128, 128) == 0) ? 0 : 1;
	}
}

void neogeo_upload(void)
{
    int Zone, Taille, Banque, Offset = 0;
    char *Source, *Dest;
 
    Zone = m68k_read_memory_8(0x10FEDA);

    switch (Zone & 0x0F)
    {
    case 0: // PRG
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        Dest = neogeo_prg_memory + m68k_read_memory_32(0x10FEF4);
        Taille = m68k_read_memory_32(0x10FEFC);
        memcpy(Dest, Source, Taille);
        m68k_write_memory_32(0x10FEF4, m68k_read_memory_32(0x10FEF4) + Taille);
        break;

    case 2: // SPR
        Banque = m68k_read_memory_8(0x10FEDB);
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        Offset = m68k_read_memory_32(0x10FEF4) + (Banque << 20);
        Dest = neogeo_spr_memory + Offset;
        Taille = m68k_read_memory_32(0x10FEFC);
        do {
            memset(cdrom_buffer, 0, BUFFER_SIZE);
            swab(Source, cdrom_buffer, min(BUFFER_SIZE, Taille));
            spr_conv((unsigned char *)cdrom_buffer, (unsigned char *)Dest, min(BUFFER_SIZE, Taille), video_spr_usage + (Offset >> 7));
            Source += min(BUFFER_SIZE, Taille);
            Dest += min(BUFFER_SIZE, Taille);
            Offset += min(BUFFER_SIZE, Taille);
            Taille -= min(BUFFER_SIZE, Taille);
        } while (Taille != 0);
        Offset = m68k_read_memory_32(0x10FEF4) + m68k_read_memory_8(0x10FEFC);
        Banque = m68k_read_memory_8(0x10FEDB);
        while (Offset > 0x100000) { Banque++; Offset -= 0x100000; }
        m68k_write_memory_32(0x10FEF4, Offset);
        m68k_write_memory_16(0x10FEDB, Banque);
        break;

    case 1: // FIX
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        Offset = m68k_read_memory_32(0x10FEF4) >> 1;
        Dest = neogeo_fix_memory + Offset;
        Taille = m68k_read_memory_32(0x10FEFC);
        do {
            memset(cdrom_buffer, 0, BUFFER_SIZE);
            swab(Source, cdrom_buffer, min(BUFFER_SIZE, Taille));
            fix_conv((unsigned char *)cdrom_buffer, (unsigned char *)Dest, min(BUFFER_SIZE, Taille), video_fix_usage + (Offset >> 5));
            Source += min(BUFFER_SIZE, Taille);
            Dest += min(BUFFER_SIZE, Taille);
            Offset += min(BUFFER_SIZE, Taille);
            Taille -= min(BUFFER_SIZE, Taille);
        } while (Taille != 0);
        m68k_write_memory_32(0x10FEF4, m68k_read_memory_32(0x10FEF4) + (m68k_read_memory_8(0x10FEFC) << 1));
        break;

    case 3: // Z80
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        Dest = subcpu_memspace + (m68k_read_memory_32(0x10FEF4) >> 1);
        Taille = m68k_read_memory_32(0x10FEFC);
        swab(Source, Dest, Taille);
        m68k_write_memory_32(0x10FEF4, m68k_read_memory_32(0x10FEF4) + (Taille << 1));
        break;

    case 5: // Z80 patch
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        cdrom_apply_patch((short *)Source, m68k_read_memory_32(0x10FEF4), m68k_read_memory_8(0x10FEDB));
        break;
    
    case 4: // PCM
        Banque = m68k_read_memory_8(0x10FEDB);
        Source = neogeo_prg_memory + m68k_read_memory_32(0x10FEF8);
        Offset = (m68k_read_memory_32(0x10FEF4) >> 1) + (Banque << 19);
        Dest = neogeo_pcm_memory + Offset;
        Taille = m68k_read_memory_32(0x10FEFC);
        swab(Source, Dest, Taille);
        Offset = m68k_read_memory_32(0x10FEF4) + (m68k_read_memory_8(0x10FEFC) << 1);
        Banque = m68k_read_memory_8(0x10FEDB);
        while (Offset > 0x100000) { Banque++; Offset -= 0x100000; }
        m68k_write_memory_32(0x10FEF4, Offset);
        m68k_write_memory_16(0x10FEDB, Banque);
        break;    
    }
}

void cdrom_load_title(void)
{
    char jue[4] = JUE;
    char file[12] = TITLE_X_SYS;
    u32 size = 0;
    unsigned char *data;
    int Readed, x, y;

    file[6] = jue[m68k_read_memory_8(0x10FD83) & 3];
    data = cd_read_entire_file(file, &size);
    if (!data) return;

    memcpy(video_paletteram_pc, data, 0x5A0);
    swab((char *)video_paletteram_pc, (char *)video_paletteram_pc, 0x5A0);

    for (Readed = 0; Readed < 720; Readed++)
        video_paletteram_pc[Readed] = video_color_lut[video_paletteram_pc[Readed]];

    spr_conv(data + 0x5A0, (unsigned char *)neogeo_spr_memory, size - 0x5A0, video_spr_usage);
    free(data);

    Readed = 0;
    for (y = 0; y < 80; y += 16) {
        for (x = 0; x < 144; x += 16) {
            video_draw_spr(Readed, Readed, 0, 0, x + 16, y + 16, 15, 16);
            Readed++;
        }
    }
    blitter();

    memset(neogeo_spr_memory, 0, 4194304);
    memset(neogeo_fix_memory, 0, 131072);
    memset(video_spr_usage, 0, 32768);
    memset(video_fix_usage, 0, 4096);
}

#define PATCH_Z80(a, b) { \
    subcpu_memspace[(a)] = (b) & 0xFF; \
    subcpu_memspace[(a + 1)] = ((b) >> 8) & 0xFF; \
}

void cdrom_apply_patch(short *source, int offset, int bank)
{
    int master_offset = (((bank * 1048576) + offset) / 256) & 0xFFFF;
    while (*source != 0)
    {
        PATCH_Z80(source[0], ((source[1] + master_offset) >> 1));
        PATCH_Z80(source[0] + 2, (((source[2] + master_offset) >> 1) - 1));
        if ((source[3]) && (source[4]))
        {
            PATCH_Z80(source[0] + 5, ((source[3] + master_offset) >> 1));
            PATCH_Z80(source[0] + 7, (((source[4] + master_offset) >> 1) - 1));
        }
        source += 5;
    }
}
