/* Build the OSS plugin as on a big-endian machine whose OSS header does not
 * define the native formats, and check which formats it picks. */
#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include OSS_HEADER
#undef AFMT_S16_NE
#undef AFMT_U16_NE
#include "../src/plugins/audio_io_oss.c"

int main(void)
{
	return AFMT_S16_NE != AFMT_S16_BE || AFMT_U16_NE != AFMT_U16_BE;
}
