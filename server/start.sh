#!/bin/sh
# Starts the server from its own folder (its settings, resources, data and identity lie there).
cd "$(dirname "$0")" || exit 1
exec ./mdmp_server --config server.cfg "$@"
