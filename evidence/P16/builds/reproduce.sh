#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 4d3f52303eeb075451044e75156e955d2c592b0c
exec tools/bf bench builds
