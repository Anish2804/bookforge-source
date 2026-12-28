#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 2d6c8e30a8c3901ab10d1297dd16e29a26876614
exec tools/bf bench matrix --profile native
