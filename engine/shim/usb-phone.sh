#!/bin/sh
# Runs a command on the USB-connected BB10 phone from inside the build container.
exec ssh bb10root "$@"
