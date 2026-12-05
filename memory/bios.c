#ifndef _BIOS_H_
#define _BIOS_H_

#ifndef O_RDONLY
#define O_RDONLY 0
#endif

extern char *neogeo_rom_memory;
extern char *neogeo_rom_fix_memory;

int ngcdPatchBios(void);
int aesPatchBios(void);
int initMachineBios(char *path_prefix, int bios);

#endif /* _BIOS_H_ */
