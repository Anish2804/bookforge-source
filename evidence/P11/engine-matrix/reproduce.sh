#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 3cd92c19c2aa029d34f096de47c0e624746a7ecc
exec tools/bf bench matrix --profile native
