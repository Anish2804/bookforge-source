#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout d27ed2207e08864c348ffbb2cfced49061000c8f
exec tools/bf bench matrix --profile native
