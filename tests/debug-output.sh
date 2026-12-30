#!/bin/sh
# Prints a result with debug output in the middle, for run-test.sh.

printf 'Result line '
echo 'some_function: handler failed.' >&2
echo 'passed.'
