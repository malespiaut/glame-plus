/* A LADSPA plugin with one control for each kind of range hint. */

#include <ladspa.h>
#include <stdlib.h>

#define CONTROL (LADSPA_PORT_INPUT | LADSPA_PORT_CONTROL)

static const LADSPA_PortDescriptor ports[] = {
	LADSPA_PORT_INPUT | LADSPA_PORT_AUDIO,
	LADSPA_PORT_OUTPUT | LADSPA_PORT_AUDIO,
	CONTROL, CONTROL, CONTROL, CONTROL, CONTROL
};
static const char * const names[] = {
	"in", "out", "range", "minimum", "integer", "toggle", "free"
};
static const LADSPA_PortRangeHint hints[] = {
	{ 0 },
	{ 0 },
	{ LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE, -1.5, 20.0 },
	{ LADSPA_HINT_BOUNDED_BELOW, 0.25 },
	{ LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_INTEGER, 0.0, 8.0 },
	{ LADSPA_HINT_TOGGLED },
	{ 0 }
};

static LADSPA_Handle instantiate(const LADSPA_Descriptor *desc,
				 unsigned long rate)
{
	return malloc(1);
}

static void connect_port(LADSPA_Handle handle, unsigned long port,
			 LADSPA_Data *data)
{
}

static void run(LADSPA_Handle handle, unsigned long count)
{
}

static const LADSPA_Descriptor descriptor = {
	.UniqueID = 1,
	.Label = "ladspa_hints",
	.Name = "Hints",
	.Maker = "GLAME",
	.Copyright = "GPL",
	.PortCount = 7,
	.PortDescriptors = ports,
	.PortNames = names,
	.PortRangeHints = hints,
	.instantiate = instantiate,
	.connect_port = connect_port,
	.run = run,
	.cleanup = free
};

const LADSPA_Descriptor *ladspa_descriptor(unsigned long index)
{
	return index == 0 ? &descriptor : NULL;
}
