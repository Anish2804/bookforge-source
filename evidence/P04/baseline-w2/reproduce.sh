#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout f3cbc22753cbcca219306f66e783453c68cdcad4
exec tools/bf bench baseline --workload W2
