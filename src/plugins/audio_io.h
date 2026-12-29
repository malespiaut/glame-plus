#ifndef _AUDIO_IO_H
#define _AUDIO_IO_H

/*
 * audio_io.h
 * $Id: audio_io.h,v 1.1 2001/04/11 12:36:07 richi Exp $
 *
 * Copyright (C) 2001 Richard Guenther, Alexander Ehlert, Daniel Kobras
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "glplugin.h"
#include "filter.h"


/* Register f as an audio plugin, with the ports and parameters that every audio
 * plugin has. If pl is NULL, add a plugin called name. With pl set to
 * plugin_get("audio_in") or plugin_get("audio_out"), f replaces the plugin that
 * plays and records, which lets tests run without a sound card. */
filter_t *aio_generic_register_input(plugin_t *pl, char *name,
				     int (*f)(filter_t *),
				     const char *defaultdevice);


filter_t *aio_generic_register_output(plugin_t *pl, char *name,
				     int (*f)(filter_t *),
				     const char *defaultdevice);


/* Whether a device can play and record at a sample rate when it runs at real.
 * Allows 1% fuzz. */
static inline int aio_rate_fits(int rate, int real)
{
	return real >= rate - rate / 100 && real <= rate + rate / 100;
}


#endif
