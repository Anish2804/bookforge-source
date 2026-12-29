#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 0df9bbcf4fc461ba5d48ba592bc4b897e8dc63ed
exec tools/bf bench tail
