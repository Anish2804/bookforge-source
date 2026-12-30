#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout ee218e3333cd2327fb84ed0fb05184121936f1e6
exec tools/bf bench engine-counters
