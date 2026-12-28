/*  Guile 1.4/1.6 compatibility layer -- part of GLAME
    Copyright (C) 2002, 2003, 2004  Clinton Ebadi, Richard Guenther

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

/* NEW_GUILE is set to 1 if we are using Guile > 1.5, 0 for Guile 1.4
   to make it possible to make localized compatibility that doesn't
   have to be in this header because the feature isn't use much.
*/

/* Big issues that need to be dealt with: 
 * - Guile 1.4, 1.6, and 1.7/8 compatibility? 
 *   maybe some other time...GLAME will work with 1.4 and
 *   1.6 and that is what matters right now
 * guile14, 16, and 17.h
 */
#ifndef GLAME_GUILE_COMPAT_H
#define GLAME_GUILE_COMPAT_H

#include <string.h>
#include <libguile.h>

#if SCM_MAJOR_VERSION < 2

#include <guile/gh.h>

/* Glame wrapper functions: */
#define glame_scm2newstr(obj, lenp) gh_scm2newstr (obj, lenp)
#define glame_scm2long(obj) scm_num2long (obj, SCM_ARG1, "somewhere")
#define glame_scm2double(obj) scm_num2dbl (obj, "somewhere")
#define scm_str2string(str) gh_str02scm (str)
#define glame_bytes2scm(bytes) scm_makfrom0str (bytes)
#define glame_scm2bytes(obj, lenp) gh_scm2newstr (obj, lenp)

#else

/* Guile 2 dropped the gh_ interface and the scm_*2num family.
 * Provide the parts GLAME uses, on top of the scm_ interface.
 */

#define glame_scm2newstr(obj, lenp) gh_scm2newstr (obj, lenp)
#define glame_scm2long(obj) scm_to_long (obj)
#define glame_scm2double(obj) scm_to_double (obj)
#define scm_str2string(str) scm_from_locale_string (str)

#define scm_long2num(val) scm_from_long (val)
#define scm_double2num(val) scm_from_double (val)

/* Unlike scm_from_locale_string(), maps NULL to #f. */
static inline SCM scm_makfrom0str(const char *str)
{
	return str ? scm_from_locale_string(str) : SCM_BOOL_F;
}

/* Type predicates. */
#define gh_boolean_p(obj) scm_is_bool (obj)
#define gh_exact_p(obj) scm_is_exact_integer (obj)
#define gh_list_p(obj) scm_is_true (scm_list_p (obj))
#define gh_null_p(obj) scm_is_null (obj)
#define gh_number_p(obj) scm_is_number (obj)
#define gh_procedure_p(obj) scm_is_true (scm_procedure_p (obj))
#define gh_string_p(obj) scm_is_string (obj)
/* Uniform float vectors count as vectors, sw-read-floatvec returns one. */
#define gh_vector_p(obj) \
	(scm_is_vector (obj) || scm_is_true (scm_f32vector_p (obj)))

/* Conversions. */
#define gh_double2scm(val) scm_from_double (val)
#define gh_scm2bool(obj) scm_to_bool (obj)
#define gh_scm2double(obj) scm_to_double (obj)
#define gh_scm2long(obj) scm_to_long (obj)
#define gh_symbol2scm(name) scm_from_utf8_symbol (name)

/* Returns a malloc()ed, zero terminated copy. */
static inline char *gh_scm2newstr(SCM s_str, int *lenp)
{
	size_t len;
	char *str = scm_to_locale_stringn(s_str, &len);

	str = scm_realloc(str, len + 1);
	str[len] = '\0';
	*lenp = len;

	return str;
}

#define gh_vector_length(vec) scm_to_long (scm_array_length (vec))

static inline SCM gh_floats2fvect(const float *vals, long length)
{
	SCM s_vec = scm_make_f32vector(scm_from_long(length), SCM_UNDEFINED);
	scm_t_array_handle handle;

	memcpy(scm_f32vector_writable_elements(s_vec, &handle, NULL, NULL),
	       vals, length * sizeof(float));
	scm_array_handle_release(&handle);

	return s_vec;
}

static inline void gh_scm2floats(SCM s_vec, float *vals)
{
	scm_t_array_handle handle;
	long i, length = gh_vector_length(s_vec);

	scm_array_get_handle(s_vec, &handle);
	for (i = 0; i < length; i++) {
		vals[i] = scm_to_double(scm_array_handle_ref(&handle, i));
	}
	scm_array_handle_release(&handle);
}

/* Raw swapfile contents: one character per byte, whatever the locale. */
#define glame_bytes2scm(bytes) scm_from_latin1_string (bytes)

static inline char *glame_scm2bytes(SCM s_str, int *lenp)
{
	size_t len;
	char *bytes = scm_to_latin1_stringn(s_str, &len);

	*lenp = len;

	return bytes;
}

/* Pairs and lists. */
#define gh_car(pair) scm_car (pair)
#define gh_cdr(pair) scm_cdr (pair)
#define gh_cons(car, cdr) scm_cons (car, cdr)
#define gh_length(list) scm_to_long (scm_length (list))
#define gh_list scm_list_n

/* Calling and evaluating. */
#define gh_call1(proc, a) scm_call_1 (proc, a)
#define gh_call2(proc, a, b) scm_call_2 (proc, a, b)
#define gh_call3(proc, a, b, c) scm_call_3 (proc, a, b, c)
#define gh_lookup(name) scm_variable_ref (scm_c_lookup (name))
#define gh_eval_str(str) scm_c_eval_string (str)

static inline SCM gh_eval_str_body(void *str)
{
	return scm_c_eval_string((const char *)str);
}

static inline SCM gh_eval_file_body(void *fname)
{
	return scm_c_primitive_load((const char *)fname);
}

/* The handler gets the evaluated string or file name as its data. */
#define gh_eval_str_with_catch(str, handler) \
	scm_internal_catch (SCM_BOOL_T, gh_eval_str_body, (void *)(str), \
			    handler, (void *)(str))
#define gh_eval_file_with_catch(fname, handler) \
	scm_internal_catch (SCM_BOOL_T, gh_eval_file_body, (void *)(fname), \
			    handler, (void *)(fname))

/* Startup. */
static inline void gh_enter_body(void *main_func, int argc, char **argv)
{
	((void (*)(int, char **))main_func)(argc, argv);
}

#define gh_enter(argc, argv, main_func) \
	scm_boot_guile (argc, argv, gh_enter_body, (void *)(main_func))

#endif /* SCM_MAJOR_VERSION */

#endif /* GLAME_GUILE_COMPAT_H */
