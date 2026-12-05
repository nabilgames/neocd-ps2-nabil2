/*
-  menu.c - GUI & Menu management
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
#include <tamtypes.h>
#include <kernel.h>

#include "../neocd.h"
#include "../video/video.h"
#include "../gs/gsDriver.h"
#include "../gs/gsPipe.h"
#include "../input/input.h"
#include "../save/mc.h"
#include "../cdaudio/cdaudio.h"
#include "../cdrom/cdrom.h"
#include "menu.h"
#include "ps2print.h"

void init_menu(void)
{
}

void display_loadingscreen(void)
{
	printf("display_loadingscreen: booting directly without raw buffer copy\n");
	fflush(stdout);
	gsClearScreen();
}

void display_insertscreen(void)
{
	gsClearScreen();
}

void display_errorMessage(char *msg)
{
	printf("ERROR MESSAGE: %s\n", msg);
	fflush(stdout);
}

int IngameMenu(void)
{
	return 0;
}

int ingame_menu(void)
{
	return 0;
}

void browser_menu(void)
{
}
