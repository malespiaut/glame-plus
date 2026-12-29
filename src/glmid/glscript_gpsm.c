/*
 * glscript_gpsm.c
 *
 * Copyright (C) 2001, 2002, 2004 Richard Guenther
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

#include <glame_guile_compat.h>
#include "gpsm.h"
#include "gpsmop.h"
#include "export.h"
#include "import.h"
#include "glscript.h"


/* SMOB for gpsm_item_t.
 */

long gpsmitem_smob_tag = 0;
struct gpsmitem_smob {
	gpsm_item_t *item;
};
#define SCM2GPSMITEMSMOB(s) ((struct gpsmitem_smob *)SCM_SMOB_DATA(s))
SCM gpsmitem2scm(gpsm_item_t *item);
gpsm_item_t *scm2gpsmitem(SCM gpsmitem_smob);

static size_t free_gpsmitem(SCM gpsmitem_smob)
{
#if 0
	struct gpsmitem_smob *item = SCM2GPSMITEMSMOB(gpsmitem_smob);

	/* Delete the item if it is not the root item and
	 * has no parent. -- NOT. */
	if (item->item
	    && item->item != gpsm_root()
	    && !gpsm_item_parent(item->item)) {
		DPRINTF("GCing gpsm item %p (%s)\n", item->item,
			gpsm_item_label(item->item));
		gpsm_item_destroy(item->item);
		item->item = NULL;
	}
#endif

	return sizeof(struct gpsmitem_smob);
}

static int print_gpsmitem(SCM gpsmitem_smob, SCM port, scm_print_state *pstate)
{
	struct gpsmitem_smob *item = SCM2GPSMITEMSMOB(gpsmitem_smob);
	char buf[256];

	if (!item->item) {
		snprintf(buf, 255, "#< destroyed gpsm item >");
		scm_puts(buf, port);
	} else if (GPSM_ITEM_IS_SWFILE(item->item)) {
		snprintf(buf, 255, "#< gpsm-swfile \"%s\" file=%li rate=%i pos=%.3f (+%li) > ",
			 gpsm_item_label(item->item),
			 gpsm_swfile_filename(item->item),
			 gpsm_swfile_samplerate(item->item),
			 gpsm_swfile_position(item->item),
			 gpsm_item_hsize(item->item));
		scm_puts(buf, port);
	} else if (GPSM_ITEM_IS_GRP(item->item)) {
		snprintf(buf, 255, "#< gpsm-grp \"%s\" (+%li, +%li) > ",
			 gpsm_item_label(item->item),
			 gpsm_item_hsize(item->item),
			 gpsm_item_vsize(item->item));
		scm_puts(buf, port);
	}

	return 1;
}

static SCM equalp_gpsmitem(SCM gpsmitem_smob1, SCM gpsmitem_smob2)
{
	struct gpsmitem_smob *item1 = SCM2GPSMITEMSMOB(gpsmitem_smob1);
	struct gpsmitem_smob *item2 = SCM2GPSMITEMSMOB(gpsmitem_smob2);

	if (item1->item == item2->item)
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

SCM gpsmitem2scm(gpsm_item_t *item)
{
	struct gpsmitem_smob *smob;
	SCM gpsmitem_smob;

	if (!item)
		GLAME_THROW();

	smob = (struct gpsmitem_smob *)malloc(sizeof(struct gpsmitem_smob));
	smob->item = item;

	SCM_NEWSMOB(gpsmitem_smob, gpsmitem_smob_tag, smob);

	return gpsmitem_smob;
}

gpsm_item_t *scm2gpsmitem(SCM gpsmitem_smob)
{
	SCM_ASSERT(gpsmitem_p(gpsmitem_smob),
		   gpsmitem_smob, SCM_ARG1, "scm2gpsmitem");
	return SCM2GPSMITEMSMOB(gpsmitem_smob)->item;
}

void scminvalidategpsmitem(SCM gpsmitem_smob)
{
	struct gpsmitem_smob *item = SCM2GPSMITEMSMOB(gpsmitem_smob);

	SCM_ASSERT(gpsmitem_p(gpsmitem_smob),
		   gpsmitem_smob, SCM_ARG1, "scminvalidategpsmitem");

	item->item = NULL;
}




/*
 * The scriptable gpsm API part.
 */

/*
 * Types and access.
 */

static SCM gls_gpsm_is_item(SCM s_item)
{
	if (gpsmitem_p(s_item))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_item_parent(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-parent");
	item = scm2gpsmitem(s_item);
	return gpsmitem2scm((gpsm_item_t *)gpsm_item_parent(item));
}

static SCM gls_gpsm_item_label(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-label");
	item = scm2gpsmitem(s_item);
	return scm_makfrom0str(gpsm_item_label(item));
}

static SCM gls_gpsm_item_set_label(SCM s_item, SCM s_label)
{
	gpsm_item_t *item;
	char *label;
	int label_len;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-set-label!");
	SCM_ASSERT(gh_string_p(s_label), s_label,
		   SCM_ARG1, "gpsm-item-set-label!");
	item = scm2gpsmitem(s_item);
	label = gh_scm2newstr(s_label, &label_len);
	gpsm_item_set_label(item, label);
	free(label);
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_item_hposition(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-hposition");
	item = scm2gpsmitem(s_item);
	return scm_long2num(gpsm_item_hposition(item));
}

static SCM gls_gpsm_item_vposition(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-vposition");
	item = scm2gpsmitem(s_item);
	return scm_long2num(gpsm_item_vposition(item));
}

static SCM gls_gpsm_item_hsize(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-hsize");
	item = scm2gpsmitem(s_item);
	return scm_long2num(gpsm_item_hsize(item));
}

static SCM gls_gpsm_item_vsize(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-vsize");
	item = scm2gpsmitem(s_item);
	return scm_long2num(gpsm_item_vsize(item));
}


static SCM gls_gpsm_is_grp(SCM s_item)
{
	if (gpsmitem_p(s_item)
	    && GPSM_ITEM_IS_GRP(scm2gpsmitem(s_item)))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_grp_items(SCM s_item)
{
	gpsm_item_t *item, *it;
	SCM s_items = SCM_EOL;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-grp-items");
	item = scm2gpsmitem(s_item);
	if (GPSM_ITEM_IS_GRP(item)) {
		gpsm_grp_foreach_item(item, it)
			s_items = gh_cons(gpsmitem2scm(it), s_items);
	}
	return s_items;
}


static SCM gls_gpsm_is_swfile(SCM s_item)
{
	if (gpsmitem_p(s_item)
	    && GPSM_ITEM_IS_SWFILE(scm2gpsmitem(s_item)))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_swfile_filename(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item),
		       GPSM_ITEM_IS_SWFILE(item)), s_item,
		   SCM_ARG1, "gpsm-swfile-filename");
	return scm_long2num(gpsm_swfile_filename(item));
}

static SCM gls_gpsm_swfile_samplerate(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item),
		       GPSM_ITEM_IS_SWFILE(item)), s_item,
		   SCM_ARG1, "gpsm-swfile-samplerate");
	return scm_long2num(gpsm_swfile_samplerate(item));
}

static SCM gls_gpsm_swfile_set_samplerate(SCM s_item, SCM s_rate)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item),
		       GPSM_ITEM_IS_SWFILE(item)), s_item,
		   SCM_ARG1, "gpsm-swfile-set-samplerate!");
	SCM_ASSERT(gh_exact_p(s_rate), s_rate,
		   SCM_ARG2, "gpsm-swfile-set-samplerate!");
	gpsm_swfile_set_samplerate((gpsm_swfile_t *)item,
				   glame_scm2long(s_rate));
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_swfile_position(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item),
		       GPSM_ITEM_IS_SWFILE(item)), s_item,
		   SCM_ARG1, "gpsm-swfile-position");
	return gh_double2scm(gpsm_swfile_position(item));
}

static SCM gls_gpsm_swfile_set_position(SCM s_item, SCM s_pos)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item),
		       GPSM_ITEM_IS_SWFILE(item)), s_item,
		   SCM_ARG1, "gpsm-swfile-set-position!");
	SCM_ASSERT(gh_number_p(s_pos), s_pos,
		   SCM_ARG2, "gpsm-swfile-set-position!");
	gpsm_swfile_set_position((gpsm_swfile_t *)item,
				 gh_scm2double(s_pos));
	return SCM_UNSPECIFIED;
}

/*
 * Global control.
 */

static SCM gls_gpsm_init(SCM s_swapfile, SCM s_maxundo)
{
	char *swapfile;
	int res, swapfile_len, maxundo;
	SCM_ASSERT(gh_string_p(s_swapfile), s_swapfile,
		   SCM_ARG1, "gpsm-init");
	SCM_ASSERT(gh_exact_p(s_maxundo), s_maxundo,
		   SCM_ARG2, "gpsm-init");
	swapfile = gh_scm2newstr(s_swapfile, &swapfile_len);
	maxundo = glame_scm2long(s_maxundo);
	res = gpsm_init(swapfile, maxundo);
	if (res == -1)
		GLAME_THROW_ERRNO();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_set_max_saved_ops(SCM s_nr)
{
	SCM_ASSERT(gh_exact_p(s_nr), s_nr,
		   SCM_ARG1, "gpsm-set-max-saved-ops!");
	return scm_long2num(gpsm_set_max_saved_ops(glame_scm2long(s_nr)));
}

static SCM gls_gpsm_sync()
{
	gpsm_sync();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_close()
{
	gpsm_close();
	return SCM_UNSPECIFIED;
}


/*
 * Structuring.
 */

static SCM gls_gpsm_root()
{
	return gpsmitem2scm((gpsm_item_t *)gpsm_root());
}

static SCM gls_gpsm_newswfile(SCM s_label)
{
	gpsm_item_t *item;
	char *label;
	int label_len;
	SCM_ASSERT(gh_string_p(s_label), s_label,
		   SCM_ARG1, "gpsm-newswfile");
	label = gh_scm2newstr(s_label, &label_len);
	item = (gpsm_item_t *)gpsm_newswfile(label);
	free(label);
	return gpsmitem2scm(item);
}

static SCM gls_gpsm_swfile_cow(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item), GPSM_ITEM_IS_SWFILE(item)),
		   s_item, SCM_ARG1, "gpsm-swfile-cow");
	return gpsmitem2scm((gpsm_item_t *)gpsm_swfile_cow((gpsm_swfile_t *)item));
}

static SCM gls_gpsm_swfile_link(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item)
		   && (item = scm2gpsmitem(s_item), GPSM_ITEM_IS_SWFILE(item)),
		   s_item, SCM_ARG1, "gpsm-swfile-link");
	return gpsmitem2scm((gpsm_item_t *)gpsm_swfile_link((gpsm_swfile_t *)item));
}

static SCM gls_gpsm_newgrp(SCM s_label)
{
	gpsm_item_t *item;
	char *label;
	int label_len;
	SCM_ASSERT(gh_string_p(s_label), s_label,
		   SCM_ARG1, "gpsm-newgrp");
	label = gh_scm2newstr(s_label, &label_len);
	item = (gpsm_item_t *)gpsm_newgrp(label);
	free(label);
	return gpsmitem2scm(item);
}

static SCM gls_gpsm_item_destroy(SCM s_item)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-destroy");
	item = scm2gpsmitem(s_item);
	scminvalidategpsmitem(s_item);
	gpsm_item_destroy(item);
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_grp_is_hbox(SCM s_grp)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (item = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(item)),
		   s_grp, SCM_ARG1, "gpsm-grp-is-hbox?");
	if (gpsm_grp_is_hbox((gpsm_grp_t *)item))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_grp_is_vbox(SCM s_grp)
{
	gpsm_item_t *item;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (item = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(item)),
		   s_grp, SCM_ARG1, "gpsm-grp-is-vbox?");
	if (gpsm_grp_is_vbox((gpsm_grp_t *)item))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_item_can_place(SCM s_grp, SCM s_item,
				   SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp)),
		   s_grp, SCM_ARG1, "gpsm-item-can-place?");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-item-can-place?");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-item-can-place?");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-item-can-place?");
	if (gpsm_item_can_place((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
				glame_scm2long(s_hpos), glame_scm2long(s_vpos)))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_item_place(SCM s_grp, SCM s_item, SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp)),
		   s_grp, SCM_ARG1, "gpsm-item-place");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-item-place");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-item-place");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-item-place");
	if (gpsm_item_place((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
			    glame_scm2long(s_hpos), glame_scm2long(s_vpos)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_hbox_can_insert(SCM s_grp, SCM s_item,
				    SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp))
		   && (gpsm_grp_is_hbox((gpsm_grp_t *)grp)),
		   s_grp, SCM_ARG1, "gpsm-hbox-can-insert?");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-hbox-can-insert?");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-hbox-can-insert?");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-hbox-can-insert?");
	if (gpsm_hbox_can_insert((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
				 glame_scm2long(s_hpos), glame_scm2long(s_vpos)))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_hbox_insert(SCM s_grp, SCM s_item, SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp))
		   && (gpsm_grp_is_hbox((gpsm_grp_t *)grp)),
		   s_grp, SCM_ARG1, "gpsm-hbox-insert");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-hbox-insert");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-hbox-insert");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-hbox-insert");
	if (gpsm_hbox_insert((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
			     glame_scm2long(s_hpos), glame_scm2long(s_vpos)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_vbox_can_insert(SCM s_grp, SCM s_item,
				    SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp))
		   && (gpsm_grp_is_vbox((gpsm_grp_t *)grp)),
		   s_grp, SCM_ARG1, "gpsm-vbox-can-insert?");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-vbox-can-insert?");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-vbox-can-insert?");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-vbox-can-insert?");
	if (gpsm_vbox_can_insert((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
				 glame_scm2long(s_hpos), glame_scm2long(s_vpos)))
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_vbox_insert(SCM s_grp, SCM s_item, SCM s_hpos, SCM s_vpos)
{
	gpsm_item_t  *grp;
	SCM_ASSERT(gpsmitem_p(s_grp)
		   && (grp = scm2gpsmitem(s_grp), GPSM_ITEM_IS_GRP(grp))
		   && (gpsm_grp_is_vbox((gpsm_grp_t *)grp)),
		   s_grp, SCM_ARG1, "gpsm-vbox-insert");
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG2, "gpsm-vbox-insert");
	SCM_ASSERT(gh_exact_p(s_hpos), s_hpos,
		   SCM_ARG3, "gpsm-vbox-insert");
	SCM_ASSERT(gh_exact_p(s_vpos), s_vpos,
		   SCM_ARG4, "gpsm-vbox-insert");
	if (gpsm_vbox_insert((gpsm_grp_t *)grp, scm2gpsmitem(s_item),
			     glame_scm2long(s_hpos), glame_scm2long(s_vpos)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_item_remove(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-item-remove");
	gpsm_item_remove(scm2gpsmitem(s_item));
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_hbox_cut(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-hbox-cut");
	if (gpsm_hbox_cut(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_vbox_cut(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-vbox-cut");
	if (gpsm_vbox_cut(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}


/*
 * Notification.
 */

static SCM gls_gpsm_notify_swapfile_change(SCM s_filename,
					   SCM s_pos, SCM s_length)
{
	SCM_ASSERT(gh_exact_p(s_filename), s_filename,
		   SCM_ARG1, "gpsm-notify-swapfile-change");
	SCM_ASSERT(gh_exact_p(s_pos), s_pos,
		   SCM_ARG2, "gpsm-notify-swapfile-change");
	SCM_ASSERT(gh_exact_p(s_length), s_length,
		   SCM_ARG3, "gpsm-notify-swapfile-change");
	gpsm_notify_swapfile_change(glame_scm2long(s_filename),
				    glame_scm2long(s_pos), glame_scm2long(s_length));
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_notify_swapfile_cut(SCM s_filename,
					SCM s_pos, SCM s_length)
{
	SCM_ASSERT(gh_exact_p(s_filename), s_filename,
		   SCM_ARG1, "gpsm-notify-swapfile-cut");
	SCM_ASSERT(gh_exact_p(s_pos), s_pos,
		   SCM_ARG2, "gpsm-notify-swapfile-cut");
	SCM_ASSERT(gh_exact_p(s_length), s_length,
		   SCM_ARG3, "gpsm-notify-swapfile-cut");
	gpsm_notify_swapfile_cut(glame_scm2long(s_filename),
				 glame_scm2long(s_pos), glame_scm2long(s_length));
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_notify_swapfile_insert(SCM s_filename,
					   SCM s_pos, SCM s_length)
{
	SCM_ASSERT(gh_exact_p(s_filename), s_filename,
		   SCM_ARG1, "gpsm-notify-swapfile-insert");
	SCM_ASSERT(gh_exact_p(s_pos), s_pos,
		   SCM_ARG2, "gpsm-notify-swapfile-insert");
	SCM_ASSERT(gh_exact_p(s_length), s_length,
		   SCM_ARG3, "gpsm-notify-swapfile-insert");
	gpsm_notify_swapfile_insert(glame_scm2long(s_filename),
				    glame_scm2long(s_pos), glame_scm2long(s_length));
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_invalidate_swapfile(SCM s_filename)
{
	SCM_ASSERT(gh_exact_p(s_filename), s_filename,
		   SCM_ARG1, "gpsm-invalidate-swapfile");
	gpsm_invalidate_swapfile(glame_scm2long(s_filename));
	return SCM_UNSPECIFIED;
}


/*
 * Undo/redo.
 */

static SCM gls_gpsm_op_prepare(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-prepare");
	if (gpsm_op_prepare(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_op_can_undo(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-can-undo?");
	if (gpsm_op_can_undo(scm2gpsmitem(s_item)) == 1)
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_op_undo(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-undo");
	if (gpsm_op_undo(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_op_undo_and_forget(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-undo-and-forget");
	if (gpsm_op_undo_and_forget(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_op_can_redo(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-can-redo?");
	if (gpsm_op_can_redo(scm2gpsmitem(s_item)) == 1)
		return SCM_BOOL_T;
	return SCM_BOOL_F;
}

static SCM gls_gpsm_op_redo(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-redo");
	if (gpsm_op_redo(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_op_redo_and_forget(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-redo-and-forget");
	if (gpsm_op_redo_and_forget(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}

static SCM gls_gpsm_op_forget(SCM s_item)
{
	SCM_ASSERT(gpsmitem_p(s_item), s_item,
		   SCM_ARG1, "gpsm-op-forget");
	if (gpsm_op_forget(scm2gpsmitem(s_item)) == -1)
		GLAME_THROW();
	return SCM_UNSPECIFIED;
}


/*
 * Operations.
 */

/* A Scheme procedure that gets the progress and returns #f to cancel. */
typedef struct {
	SCM proc;
	double part;
	enum { OP_RUNNING, OP_CANCELLED } state;
} op_progress_t;

static void *call_progress(void *data)
{
	op_progress_t *p = data;

	if (scm_is_true(scm_call_1(p->proc, scm_from_double(p->part)))) {
		p->state = OP_RUNNING;
	}
	return NULL;
}

/* An error in the procedure must not jump over the running operation, so it
 * is printed and cancels. */
static int report_to_scm(double part, void *data)
{
	op_progress_t *p = data;

	if (SCM_UNBNDP(p->proc)) {
		return 0;
	}
	p->part = part;
	p->state = OP_CANCELLED;
	scm_c_with_continuation_barrier(call_progress, p);
	return p->state == OP_RUNNING ? 0 : -1;
}

static SCM op_result(int res, const op_progress_t *p)
{
	if (p->state == OP_CANCELLED) {
		return SCM_BOOL_F;
	}
	if (res == -1) {
		GLAME_THROW();
	}
	return SCM_BOOL_T;
}

static SCM gls_gpsm_normalize(SCM s_item, SCM s_start, SCM s_length,
			      SCM s_level, SCM s_freq, SCM s_proc)
{
	op_progress_t progress = { s_proc, 0.0, OP_RUNNING };
	int res;

	SCM_ASSERT(gpsmitem_p(s_item) && scm2gpsmitem(s_item), s_item,
		   SCM_ARG1, "gpsm-normalize");
	SCM_ASSERT(SCM_UNBNDP(s_proc) || scm_is_true(scm_procedure_p(s_proc)),
		   s_proc, SCM_ARG6, "gpsm-normalize");
	res = gpsmop_normalize(scm2gpsmitem(s_item),
			       scm_to_long(s_start), scm_to_long(s_length),
			       scm_to_double(s_level),
			       SCM_UNBNDP(s_freq) ? 0 : scm_to_long(s_freq),
			       report_to_scm, &progress);
	return op_result(res, &progress);
}

/* Reads (gain position [low [mid [high]]]), where a band is (freq gain). */
static gpsmop_channel_t scm2channel(SCM s_channel)
{
	gpsmop_channel_t channel = {
		.gain = scm_to_double(scm_car(s_channel)),
		.position = scm_to_double(scm_cadr(s_channel))
	};
	gpsmop_band_t *bands[] = { &channel.low, &channel.mid, &channel.high };
	SCM s_bands = scm_cddr(s_channel);
	int i;

	for (i = 0; i < 3 && scm_is_pair(s_bands); i++) {
		bands[i]->freq = scm_to_double(scm_caar(s_bands));
		bands[i]->gain = scm_to_double(scm_cadar(s_bands));
		s_bands = scm_cdr(s_bands);
	}
	SCM_ASSERT(scm_is_null(s_bands), s_channel, SCM_ARG5, "gpsm-mix");

	return channel;
}

static SCM gls_gpsm_mix(SCM s_item, SCM s_start, SCM s_length, SCM s_mode,
			SCM s_channels, SCM s_proc)
{
	op_progress_t progress = { s_proc, 0.0, OP_RUNNING };
	gpsmop_channel_t *channels = NULL;
	gpsm_grp_t *grp;
	int stereo, nr = 0, i;

	SCM_ASSERT(gpsmitem_p(s_item) && scm2gpsmitem(s_item), s_item,
		   SCM_ARG1, "gpsm-mix");
	stereo = scm_is_eq(s_mode, scm_from_utf8_symbol("stereo"));
	SCM_ASSERT(stereo || scm_is_eq(s_mode, scm_from_utf8_symbol("mono")),
		   s_mode, SCM_ARG4, "gpsm-mix");
	SCM_ASSERT(SCM_UNBNDP(s_proc) || scm_is_true(scm_procedure_p(s_proc)),
		   s_proc, SCM_ARG6, "gpsm-mix");

	if (!SCM_UNBNDP(s_channels) && !scm_is_null(s_channels)) {
		nr = scm_to_int(scm_length(s_channels));
		channels = scm_gc_malloc_pointerless(nr*sizeof(*channels),
						     "channels");
		for (i = 0; i < nr; i++) {
			channels[i] = scm2channel(scm_car(s_channels));
			s_channels = scm_cdr(s_channels);
		}
	}

	grp = gpsmop_mix(scm2gpsmitem(s_item),
			 scm_to_long(s_start), scm_to_long(s_length),
			 stereo ? GPSMOP_STEREO : GPSMOP_MONO, channels, nr,
			 report_to_scm, &progress);
	if (grp) {
		return gpsmitem2scm((gpsm_item_t *)grp);
	}
	return op_result(-1, &progress);
}

static SCM gls_gpsm_resample(SCM s_item, SCM s_rate, SCM s_proc)
{
	op_progress_t progress = { s_proc, 0.0, OP_RUNNING };
	int res;

	SCM_ASSERT(gpsmitem_p(s_item) && scm2gpsmitem(s_item), s_item,
		   SCM_ARG1, "gpsm-resample");
	SCM_ASSERT(SCM_UNBNDP(s_proc) || scm_is_true(scm_procedure_p(s_proc)),
		   s_proc, SCM_ARG3, "gpsm-resample");
	res = gpsmop_resample(scm2gpsmitem(s_item), scm_to_long(s_rate),
			      report_to_scm, &progress);
	return op_result(res, &progress);
}


/*
 * Import of audio files.
 */

/* Evaluates to s_result if res is 0, and shows the message as a warning. If res
 * is -1, throws the message, or evaluates to #f if the user cancelled. */
static SCM import_result(int res, SCM s_result, const char *message)
{
	if (res == -1 && message) {
		GLAME_THROW_OBJ(scm_makfrom0str(message));
	}
	if (res == -1) {
		return SCM_BOOL_F;
	}
	if (message) {
		scm_puts("Warning: ", scm_current_error_port());
		scm_puts(message, scm_current_error_port());
		scm_newline(scm_current_error_port());
	}
	return s_result;
}

static SCM gls_gpsm_import(SCM s_filename, SCM s_rate, SCM s_progress)
{
	op_progress_t progress = { s_progress, 0.0, OP_RUNNING };
	int filename_len, rate = 0;
	const char *message;
	char *filename;
	gpsm_grp_t *grp;

	SCM_ASSERT(gh_string_p(s_filename), s_filename,
		   SCM_ARG1, "gpsm-import");
	if (!SCM_UNBNDP(s_rate) && scm_is_true(s_rate)) {
		rate = scm_to_int(s_rate);
	}
	SCM_ASSERT(SCM_UNBNDP(s_progress) || gh_procedure_p(s_progress),
		   s_progress, SCM_ARG3, "gpsm-import");
	filename = gh_scm2newstr(s_filename, &filename_len);
	grp = import_file(filename, rate, IMPORT_KEEP_LEVEL, report_to_scm,
			  &progress, &message);
	free(filename);
	return import_result(grp ? 0 : -1,
			     grp ? gpsmitem2scm((gpsm_item_t *)grp) : SCM_BOOL_F,
			     message);
}

static SCM gls_import_get_info(SCM s_filename)
{
	import_info_t info = { 0 };
	const char *message;
	char *filename;
	int filename_len, res;

	SCM_ASSERT(gh_string_p(s_filename), s_filename,
		   SCM_ARG1, "import-get-info");
	filename = gh_scm2newstr(s_filename, &filename_len);
	res = import_get_info(filename, &info, &message);
	free(filename);
	return import_result(res,
			     scm_list_4(scm_makfrom0str(info.format),
					scm_from_int(info.rate),
					scm_from_int(info.channels),
					scm_from_long(info.frames)),
			     message);
}

static SCM gls_import_get_stats(SCM s_filename, SCM s_progress)
{
	op_progress_t progress = { s_progress, 0.0, OP_RUNNING };
	import_stats_t stats = { 0 };
	const char *message;
	char *filename;
	int filename_len, res;

	SCM_ASSERT(gh_string_p(s_filename), s_filename,
		   SCM_ARG1, "import-get-stats");
	SCM_ASSERT(SCM_UNBNDP(s_progress) || gh_procedure_p(s_progress),
		   s_progress, SCM_ARG2, "import-get-stats");
	filename = gh_scm2newstr(s_filename, &filename_len);
	res = import_get_stats(filename, &stats, report_to_scm, &progress,
			       &message);
	free(filename);
	return import_result(res,
			     scm_list_2(gh_double2scm(stats.rms),
					gh_double2scm(stats.dc_offset)),
			     message);
}

/*
 * Export.
 */

/* Evaluates to a list of (name extension (compression format ...) ...). */
static SCM gls_export_types()
{
	const export_type_t *type;
	const export_compression_t *compression;
	SCM s_types = SCM_EOL, s_type, s_formats;
	int i, j;

	for (type = export_types(); type->name; type++) {
		s_type = scm_list_2(scm_makfrom0str(type->extension),
				    scm_makfrom0str(type->name));
		for (i = 0; i < type->nr_compressions; i++) {
			compression = &type->compressions[i];
			s_formats = scm_list_1(
				scm_makfrom0str(compression->name));
			for (j = 0; export_formats[j].name; j++) {
				if (compression->formats & (1 << j)) {
					s_formats = scm_cons(scm_makfrom0str(
						export_formats[j].name),
						s_formats);
				}
			}
			s_type = scm_cons(scm_reverse(s_formats), s_type);
		}
		s_types = scm_cons(scm_reverse(s_type), s_types);
	}
	return scm_reverse(s_types);
}

static export_render_t scm2render(SCM s_render)
{
	if (scm_is_eq(s_render, scm_from_utf8_symbol("original"))) {
		return EXPORT_ORIGINAL;
	}
	if (scm_is_eq(s_render, scm_from_utf8_symbol("mono"))) {
		return EXPORT_MONO;
	}
	SCM_ASSERT(scm_is_eq(s_render, scm_from_utf8_symbol("stereo")),
		   s_render, SCM_ARG3, "gpsm-export");
	return EXPORT_STEREO;
}

/* The current dynwind context frees the string. */
static char *scm2tmpstr(SCM s_str)
{
	char *str = scm_to_locale_string(s_str);

	scm_dynwind_free(str);
	return str;
}

static void set_export_setting(export_settings_t *settings, SCM s_key,
			       SCM s_val)
{
	struct {
		const char *key;
		int *val;
	} ints[] = {
		{ "mp3-quality", &settings->mp3_quality },
		{ "mp3-mode", &settings->mp3_mode },
		{ "mp3-bitrate", &settings->mp3_bitrate },
		{ "ogg-quality", &settings->ogg_quality },
	};
	char *key = scm2tmpstr(scm_symbol_to_string(s_key));
	int i;

	if (!strcmp(key, "type")) {
		settings->type = scm2tmpstr(s_val);
		return;
	}
	if (!strcmp(key, "format")) {
		settings->format = scm2tmpstr(s_val);
		return;
	}
	if (!strcmp(key, "compression")) {
		settings->compression = scm2tmpstr(s_val);
		return;
	}
	if (!strcmp(key, "render")) {
		settings->render = scm2render(s_val);
		return;
	}
	for (i = 0; i < sizeof(ints)/sizeof(ints[0]); i++) {
		if (!strcmp(key, ints[i].key)) {
			*ints[i].val = scm_to_int(s_val);
			return;
		}
	}
	for (i = 0; i < EXPORT_NR_TAGS; i++) {
		if (!strcasecmp(key, export_tags[i])) {
			settings->tags[i] = scm2tmpstr(s_val);
			return;
		}
	}
	scm_wrong_type_arg("gpsm-export", SCM_ARG3, s_key);
}

static void cancel_export(void *exp)
{
	export_cancel((export_t *)exp);
}

static SCM gls_gpsm_export(SCM s_item, SCM s_filename, SCM s_settings,
			   SCM s_progress)
{
	export_settings_t settings = EXPORT_SETTINGS_INIT;
	const char *error = NULL;
	int cancelled = 0;
	export_t *exp;

	SCM_ASSERT(gpsmitem_p(s_item) && scm2gpsmitem(s_item), s_item,
		   SCM_ARG1, "gpsm-export");
	SCM_ASSERT(gh_string_p(s_filename), s_filename,
		   SCM_ARG2, "gpsm-export");
	if (SCM_UNBNDP(s_settings)) {
		s_settings = SCM_EOL;
	}
	SCM_ASSERT(gh_list_p(s_settings), s_settings,
		   SCM_ARG3, "gpsm-export");
	SCM_ASSERT(SCM_UNBNDP(s_progress) || gh_procedure_p(s_progress),
		   s_progress, SCM_ARG4, "gpsm-export");

	scm_dynwind_begin(0);
	for (; !gh_null_p(s_settings); s_settings = scm_cdr(s_settings)) {
		set_export_setting(&settings, scm_caar(s_settings),
				   scm_cdar(s_settings));
	}
	exp = export_start(scm2gpsmitem(s_item), scm2tmpstr(s_filename),
			   &settings, &error);
	if (exp) {
		/* In case the progress procedure throws. */
		scm_dynwind_unwind_handler(cancel_export, exp, 0);
		do {
			if (!SCM_UNBNDP(s_progress)
			    && scm_is_false(scm_call_1(s_progress,
				    scm_from_double(export_progress(exp))))) {
				cancelled = 1;
				break;
			}
			usleep(10000);
			scm_async_tick();	/* let Ctrl-C interrupt the export */
		} while (!export_is_ready(exp));

		if (cancelled) {
			export_cancel(exp);
		} else {
			error = export_finish(exp);
		}
	}
	scm_dynwind_end();

	if (error) {
		GLAME_THROW_OBJ(scm_makfrom0str(error));
	}
	return cancelled ? SCM_BOOL_F : SCM_BOOL_T;
}



int glscript_init_gpsm()
{
	/* Register gpsmitem, gpsmgrp and gpsmswfile SMOBs to guile. */
	gpsmitem_smob_tag = scm_make_smob_type("gpsmitem",
					       sizeof(struct gpsmitem_smob));
	scm_set_smob_free(gpsmitem_smob_tag, free_gpsmitem);
	scm_set_smob_print(gpsmitem_smob_tag, print_gpsmitem);
	scm_set_smob_equalp(gpsmitem_smob_tag, equalp_gpsmitem);

	/* gpsm types access. */
	glame_reg_export ("gpsm-item?", 1, 0, 0, gls_gpsm_is_item);
	glame_reg_export ("gpsm-item-parent", 1, 0, 0, gls_gpsm_item_parent);
	glame_reg_export ("gpsm-item-label", 1, 0, 0, gls_gpsm_item_label);
	glame_reg_export ("gpsm-item-set-label!", 2, 0, 0, 
			  gls_gpsm_item_set_label);
	glame_reg_export ("gpsm-item-hposition", 1, 0, 0, 
			  gls_gpsm_item_hposition);
	glame_reg_export ("gpsm-item-vposition", 1, 0, 0, 
			  gls_gpsm_item_vposition);
	glame_reg_export ("gpsm-item-hsize", 1, 0, 0, gls_gpsm_item_hsize);
	glame_reg_export ("gpsm-item-vsize", 1, 0, 0, gls_gpsm_item_vsize);
	glame_reg_export ("gpsm-grp?", 1, 0, 0, gls_gpsm_is_grp);
	glame_reg_export ("gpsm-grp-items", 1, 0, 0, gls_gpsm_grp_items);
	glame_reg_export ("gpsm-swfile?", 1, 0, 0, gls_gpsm_is_swfile);
	glame_reg_export ("gpsm-swfile-filename", 1, 0, 0, 
			  gls_gpsm_swfile_filename);
	glame_reg_export ("gpsm-swfile-samplerate",
			    1, 0, 0, gls_gpsm_swfile_samplerate);
	glame_reg_export ("gpsm-swfile-set-samplerate!",
			    2, 0, 0, gls_gpsm_swfile_set_samplerate);
	glame_reg_export ("gpsm-swfile-position", 1, 0, 0, 
			  gls_gpsm_swfile_position);
	glame_reg_export ("gpsm-swfile-set-position!",
			    2, 0, 0, gls_gpsm_swfile_set_position);

	/* gpsm global control. */
	glame_reg_export ("gpsm-init", 2, 0, 0, gls_gpsm_init);
	glame_reg_export ("gpsm-set-max-saved-ops!",
			    1, 0, 0, gls_gpsm_set_max_saved_ops);
	glame_reg_export ("gpsm-sync", 0, 0, 0, gls_gpsm_sync);
	glame_reg_export ("gpsm-close", 0, 0, 0, gls_gpsm_close);

	/* gpsm structuring. */
	glame_reg_export ("gpsm-root", 0, 0, 0, gls_gpsm_root);
	glame_reg_export ("gpsm-newswfile", 1, 0, 0, gls_gpsm_newswfile);
	glame_reg_export ("gpsm-swfile-cow", 1, 0, 0, gls_gpsm_swfile_cow);
	glame_reg_export ("gpsm-swfile-link", 1, 0, 0, gls_gpsm_swfile_link);
	glame_reg_export ("gpsm-newgrp", 1, 0, 0, gls_gpsm_newgrp);
	glame_reg_export ("gpsm-item-destroy", 1, 0, 0, gls_gpsm_item_destroy);
	glame_reg_export ("gpsm-grp-hbox?", 1, 0, 0, gls_gpsm_grp_is_hbox);
	glame_reg_export ("gpsm-grp-vbox?", 1, 0, 0, gls_gpsm_grp_is_vbox);
	glame_reg_export ("gpsm-item-can-place?", 4, 0, 0, 
			  gls_gpsm_item_can_place);
	glame_reg_export ("gpsm-item-place", 4, 0, 0, gls_gpsm_item_place);
	glame_reg_export ("gpsm-hbox-can-insert?", 4, 0, 0, 
			  gls_gpsm_hbox_can_insert);
	glame_reg_export ("gpsm-hbox-insert", 4, 0, 0, gls_gpsm_hbox_insert);
	glame_reg_export ("gpsm-vbox-can-insert?", 4, 0, 0, 
			  gls_gpsm_vbox_can_insert);
	glame_reg_export ("gpsm-vbox-insert", 4, 0, 0, gls_gpsm_vbox_insert);
	glame_reg_export ("gpsm-item-remove", 1, 0, 0, gls_gpsm_item_remove);
	glame_reg_export ("gpsm-hbox-cut", 1, 0, 0, gls_gpsm_hbox_cut);
	glame_reg_export ("gpsm-vbox-cut", 1, 0, 0, gls_gpsm_vbox_cut);

	/* Import. */
	glame_reg_export ("gpsm-import", 1, 2, 0, gls_gpsm_import);
	glame_reg_export ("import-get-info", 1, 0, 0, gls_import_get_info);
	glame_reg_export ("import-get-stats", 1, 1, 0, gls_import_get_stats);

	/* gpsm notification. */
	glame_reg_export ("gpsm-notify-swapfile-change",
			    3, 0, 0, gls_gpsm_notify_swapfile_change);
	glame_reg_export ("gpsm-notify-swapfile-cut",
			    3, 0, 0, gls_gpsm_notify_swapfile_cut);
	glame_reg_export ("gpsm-notify-swapfile-insert",
			    3, 0, 0, gls_gpsm_notify_swapfile_insert);
	glame_reg_export ("gpsm-invalidate-swapfile",
			    1, 0, 0, gls_gpsm_invalidate_swapfile);

	/* gpsm undo/redo. */
	glame_reg_export ("gpsm-op-prepare", 1, 0, 0, gls_gpsm_op_prepare);
	glame_reg_export ("gpsm-op-can-undo?", 1, 0, 0, gls_gpsm_op_can_undo);
	glame_reg_export ("gpsm-op-undo", 1, 0, 0, gls_gpsm_op_undo);
	glame_reg_export ("gpsm-op-undo-and-forget",
			    1, 0, 0, gls_gpsm_op_undo_and_forget);
	glame_reg_export ("gpsm-op-can-redo?", 1, 0, 0, gls_gpsm_op_can_redo);
	glame_reg_export ("gpsm-op-redo", 1, 0, 0, gls_gpsm_op_redo);
	glame_reg_export ("gpsm-op-redo-and-forget",
			    1, 0, 0, gls_gpsm_op_redo_and_forget);
	glame_reg_export ("gpsm-op-forget", 1, 0, 0, gls_gpsm_op_forget);

	/* gpsm operations. */
	glame_reg_export ("gpsm-normalize", 4, 2, 0, gls_gpsm_normalize);
	glame_reg_export ("gpsm-mix", 4, 2, 0, gls_gpsm_mix);
	glame_reg_export ("gpsm-resample", 2, 1, 0, gls_gpsm_resample);

	/* export. */
	glame_reg_export ("export-types", 0, 0, 0, gls_export_types);
	glame_reg_export ("gpsm-export", 2, 2, 0, gls_gpsm_export);

	/* FIXME: search, collect, flatten and transform tobe done
	 * in scheme.
	 */

	return 0;
}
