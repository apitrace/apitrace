#!/bin/bash

# Run the host's Python on behalf of python.exe (see python.c), inside WINE.
#
# Usage: python.sh <status file> <python arguments>...
#
# The exit status of Python is written to the status file, as WINE doesn't
# propagate the exit status of Unix programs.
#
# Arguments which are Windows paths are converted to Unix paths, and Windows
# executables (apitrace.exe) are wrapped so that they are run through WINE.
#
# Environment:
#   WINE         wine executable (default: wine from PATH)

WINE=${WINE:-wine}

statusFile=$(winepath -u "$1")
shift

tmpdir=$(mktemp -d)
trap 'rm -rf "$tmpdir"' EXIT

args=()
for arg
do
    if [[ $arg =~ ^[A-Za-z]:\\ ]]
    then
        arg=$(winepath -u "$arg")
        if [[ $arg == *.exe ]]
        then
            wrapper=$tmpdir/$(basename "$arg")
            printf '#!/bin/sh\nexec %s "%s" "$@"\n' "$(command -v "$WINE")" "$arg" > "$wrapper"
            chmod +x "$wrapper"
            arg=$wrapper
        fi
    elif [[ $arg == /* && $arg == *\\* && -e ${arg//\\//} ]]
    then
        # Unix path joined with backslashes (e.g., a source directory path)
        arg=${arg//\\//}
    fi
    args+=("$arg")
done

python3 "${args[@]}"
# Create the file atomically, so python.exe can wait for it.
echo $? > "$statusFile.tmp"
mv "$statusFile.tmp" "$statusFile"
