#!/bin/sh
# Print builtins.c, which registers all plugins defined in the given sources.

names=$(sed -n 's/^int \(.*\)_register(.*/\1/p' "$@")

echo '#include "glplugin.h"'
for name in $names; do
	echo "int ${name}_register(plugin_t *p);"
done
echo 'void register_builtins() {'
echo '	plugin_t *p;'
for name in $names; do
	echo "	if ((p = plugin_add(\"$name\"))) if (${name}_register(p) == -1) _plugin_delete(p);"
done
echo '}'
